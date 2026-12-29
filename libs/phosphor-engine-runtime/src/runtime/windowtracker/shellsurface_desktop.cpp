// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// WindowTracker — Phosphor shell surface, per-desktop reads
//
// The dashboard draws every desktop's placement map at once and the polkit
// prompt attaches to the window whose process asked, so two reads that the
// live (current-desktop) surfaces never needed: the window states of one
// desktop, and the window behind a pid. Both answer from a small ledger
// the registry mirror in shellsurface.cpp refreshes whenever a window's registry
// record changes (desktop, spanned desktops, sticky, pid, change order) and drops on close.
// The ledger is the only extra state. The rows of the windows that an engine
// holds come from getAllWindowStates, filtered. A free window on a snapping
// desktop (one that no engine holds, such as each window after a change from
// tiling to snapping) is not in that list, so its row is made here, with no zone.
// ═══════════════════════════════════════════════════════════════════════════════

#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include "runtime/windowtracker/evacueeledger.h"
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QSet>

#include <algorithm>
#include <utility>

namespace PhosphorEngineRuntime {

void WindowTracker::recordShellWindowFacts(const QString& windowId, const PhosphorEngine::WindowMetadata& current)
{
    ShellWindowFacts facts;
    facts.pid = current.pid;
    facts.virtualDesktop = current.virtualDesktop;
    facts.virtualDesktops = current.virtualDesktops;
    // The push's own sticky flag, and the "all desktops" spelling of the
    // desktop field (0), read the same way: the window is on every desktop.
    // NOTE: this is the compositor push feed, where 0 means all desktops. It
    // is NOT WindowRegistry::WindowContext::effectiveDesktop, which reads a 0
    // in the metadata feed as "unknown" and falls back to the current desktop.
    // Same spelling, two feeds, two meanings; do not unify them.
    facts.sticky = current.isSticky.value_or(false) || current.virtualDesktop == 0;
    facts.activity = current.activity;
    facts.activities = current.activities;
    facts.application = current.windowType == PhosphorProtocol::WindowType::Normal
        && !current.isTransient.value_or(false) && !current.isNotification.value_or(false)
        && !current.skipTaskbar.value_or(false);
    facts.skipTaskbar = current.skipTaskbar.value_or(false);
    facts.seq = ++m_shellWindowFactsSeq;
    const auto known = m_shellWindowFacts.constFind(windowId);
    facts.firstSeq = known == m_shellWindowFacts.cend() ? facts.seq : known->firstSeq;
    m_shellWindowFacts.insert(windowId, facts);
}

bool WindowTracker::factsOnDesktop(const ShellWindowFacts& facts, int desktop)
{
    if (facts.sticky) {
        return true;
    }
    if (facts.virtualDesktop == desktop) {
        return true;
    }
    return facts.virtualDesktops.contains(desktop);
}

PhosphorProtocol::WindowStateList WindowTracker::getWindowStatesForDesktop(const QString& screenId, int virtualDesktop)
{
    PhosphorProtocol::WindowStateList out;
    if (virtualDesktop < 0) {
        qCDebug(lcDbusWindow) << "getWindowStatesForDesktop: ignoring desktop" << virtualDesktop;
        return out;
    }
    // 0 is "current" here (a consumer asking about the desktop it is on
    // without knowing its number), never "all": the screen's resolved
    // desktop stands in. Without a screen there is no current desktop to
    // resolve, so 0 answers nothing rather than guessing.
    int desktop = virtualDesktop;
    if (desktop == 0) {
        if (screenId.isEmpty()) {
            qCDebug(lcDbusWindow) << "getWindowStatesForDesktop: desktop 0 needs a screen";
            return out;
        }
        desktop = currentDesktopForScreen(screenId);
        if (desktop < 1) {
            return out;
        }
    }
    const QList<OpenWindow> windows = openWindows(screenId, desktop);
    out.reserve(windows.size());
    for (const OpenWindow& window : windows) {
        if (!window.isWaiting) {
            out.append(window.state);
        }
    }
    return out;
}

void WindowTracker::setWaitingScreenResolver(std::function<QString(const QString& windowId)> screenOf)
{
    m_waitingScreenOf = std::move(screenOf);
}

QList<WindowTracker::OpenWindow> WindowTracker::openWindows(const QString& screenId, int desktop)
{
    QList<OpenWindow> out;
    const auto waitingScreen = [this](const QString& windowId) {
        return m_waitingScreenOf ? m_waitingScreenOf(windowId) : QString();
    };
    // The engine parked the window when the monitor went off, and holds it no more.
    const auto parkedEntry = [this](const QString& windowId, const QString& monitor) -> const EvacueeLedger::Entry* {
        const auto entries = m_evacuees->entries.constFind(windowId);
        if (entries == m_evacuees->entries.cend()) {
            return nullptr;
        }
        const auto entry = std::ranges::find_if(*entries, [&monitor](const EvacueeLedger::Entry& known) {
            return PhosphorIdentity::VirtualScreenId::samePhysical(known.physicalId, monitor);
        });
        return entry == entries->cend() ? nullptr : &*entry;
    };
    // A dialog has a row only when an engine holds it, or held it until the monitor went off.
    const auto isPlacedWhileWaiting = [&](const QString& windowId) {
        const QString waitsFor = waitingScreen(windowId);
        return !waitsFor.isEmpty() && (isHeldByEngine(windowId) || parkedEntry(windowId, waitsFor));
    };
    const PhosphorProtocol::WindowStateList all = getAllWindowStates();
    QSet<QString> held;
    held.reserve(all.size());
    for (PhosphorProtocol::WindowStateEntry entry : all) {
        if (!waitingScreen(entry.windowId).isEmpty()) {
            // The loop below adds it.
            continue;
        }
        held.insert(entry.windowId);
        // Snapping keeps no screen for some floats, as after their output went away. They are where their frame is.
        if (entry.isFloating && entry.screenId.isEmpty()) {
            entry.screenId = liveScreenForWindow(entry.windowId);
        }
        if (!screenId.isEmpty() && entry.screenId != screenId) {
            continue;
        }
        const auto facts = m_shellWindowFacts.constFind(entry.windowId);
        if (facts == m_shellWindowFacts.cend()) {
            // No push, no desktop: the window is tracked by the service but
            // the compositor never registered it, or it is already gone.
            continue;
        }
        // Each activity has its own windows, as for the free windows below.
        if (!factsOnCurrentActivity(*facts)) {
            continue;
        }
        // The service's sticky flag is the same fact from the other feed
        // (setWindowSticky), so either source lands the window everywhere.
        if (desktop > 0 && !entry.isSticky && !factsOnDesktop(*facts, desktop)) {
            continue;
        }
        // A float has no place in the layout, so the taskbar decides, as it does for a free window.
        if (entry.isFloating && entry.zoneId.isEmpty() && facts->skipTaskbar) {
            continue;
        }
        out.append({.state = entry, .free = false});
    }
    // The free windows, in the order in which they opened, so two reads of an
    // unchanged set are equal.
    QList<std::pair<quint64, QString>> freeWindows;
    for (auto it = m_shellWindowFacts.cbegin(); it != m_shellWindowFacts.cend(); ++it) {
        if ((!it->application && !isPlacedWhileWaiting(it.key())) || held.contains(it.key())
            || !factsOnCurrentActivity(*it)) {
            continue;
        }
        if (desktop <= 0 || factsOnDesktop(*it, desktop) || (m_service && m_service->isWindowSticky(it.key()))) {
            freeWindows.append({it->firstSeq, it.key()});
        }
    }
    std::sort(freeWindows.begin(), freeWindows.end());
    for (const auto& [seq, windowId] : std::as_const(freeWindows)) {
        PhosphorProtocol::WindowStateEntry entry = freeWindowRow(windowId);
        const QString waitsFor = waitingScreen(windowId);
        if (!waitsFor.isEmpty()) {
            entry.screenId = waitsFor;
            const EvacueeLedger::Entry* const parked = parkedEntry(windowId, waitsFor);
            entry.isFloating =
                parked ? parked->isFloating : m_service && m_service->floatingWindows().contains(windowId);
            if (entry.isFloating && m_shellWindowFacts.value(windowId).skipTaskbar) {
                continue;
            }
        }
        if (!screenId.isEmpty() && entry.screenId != screenId) {
            continue;
        }
        // Only a snapping desktop has windows in no zone. In the other modes,
        // a window that the engine does not hold is not in the layout, and a
        // row with no zone is the row of a tile there.
        if (waitsFor.isEmpty() && !isOnSnappingDesktop(entry, desktop)) {
            continue;
        }
        out.append({.state = entry, .free = waitsFor.isEmpty(), .isWaiting = !waitsFor.isEmpty()});
    }
    return out;
}

bool WindowTracker::isOnSnappingDesktop(const PhosphorProtocol::WindowStateEntry& window, int desktop) const
{
    if (!m_layoutManager) {
        return true;
    }
    const auto isSnapping = [this, &window](int number) {
        return m_layoutManager->assignmentEntryForScreen(window.screenId, number, m_layoutManager->currentActivity())
                   .effectiveModeId()
            == PhosphorLayout::ModeId::Snapping;
    };
    if (desktop > 0) {
        return isSnapping(desktop);
    }
    const ShellWindowFacts facts = m_shellWindowFacts.value(window.windowId);
    if (window.isSticky || facts.sticky) {
        const int count = m_virtualDesktopManager ? m_virtualDesktopManager->desktopCount() : 0;
        for (int number = 1; number <= count; ++number) {
            if (isSnapping(number)) {
                return true;
            }
        }
        return count < 1 && isSnapping(0);
    }
    return isSnapping(facts.virtualDesktop)
        || std::any_of(facts.virtualDesktops.cbegin(), facts.virtualDesktops.cend(), isSnapping);
}

bool WindowTracker::factsOnCurrentActivity(const ShellWindowFacts& facts) const
{
    const QString current = m_layoutManager ? m_layoutManager->currentActivity() : QString();
    return current.isEmpty() || facts.activity.isEmpty() || facts.activity == current
        || facts.activities.contains(current);
}

bool WindowTracker::isFreeApplicationWindow(const QString& windowId) const
{
    const auto facts = m_shellWindowFacts.constFind(windowId);
    return facts != m_shellWindowFacts.cend() && facts->application && !isHeldByEngine(windowId);
}

void WindowTracker::noteWindowCloses(const QString& windowId)
{
    const QString canonical = shadowWindowId(windowId);
    const auto facts = m_shellWindowFacts.find(canonical);
    if (facts == m_shellWindowFacts.end() || !isHeldByEngine(canonical)) {
        return;
    }
    // A float that skips the taskbar has no row.
    if (!facts->skipTaskbar || !m_service || !m_service->floatingWindows().contains(canonical)) {
        facts->closesListed = true;
    }
}

bool WindowTracker::isHeldByEngine(const QString& windowId) const
{
    for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine != m_snapEngine.data() && engine->isWindowTracked(windowId)) {
            return true;
        }
    }
    return m_service
        && (m_service->snappedWindows().contains(windowId) || m_service->floatingWindows().contains(windowId));
}

bool WindowTracker::isSnappingScreen(const QString& screenId) const
{
    return m_layoutManager
        && m_layoutManager
               ->assignmentEntryForScreen(screenId, currentDesktopForScreen(screenId),
                                          m_layoutManager->currentActivity())
               .effectiveModeId()
        == PhosphorLayout::ModeId::Snapping;
}

QString WindowTracker::freeWindowScreen(const QString& windowId) const
{
    const QString screen = liveScreenForWindow(windowId);
    PhosphorScreens::ScreenManager* const screens = m_service ? m_service->screenManager() : nullptr;
    if (!screen.isEmpty() || !screens || !m_windowRegistry) {
        return screen;
    }
    // Before its first frame report, the window is where its registry record
    // says that it is.
    const auto meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
    if (!meta || !meta->positionX || !meta->positionY || !meta->width || !meta->height) {
        return screen;
    }
    const QRect frame(*meta->positionX, *meta->positionY, *meta->width, *meta->height);
    return WindowTrackingInternal::screenContaining(screens, frame.center());
}

PhosphorProtocol::WindowStateEntry WindowTracker::freeWindowRow(const QString& windowId,
                                                                const QString& changeType) const
{
    return PhosphorProtocol::WindowStateEntry{
        windowId,
        QString(),
        freeWindowScreen(windowId),
        false,
        changeType,
        QStringList(),
        m_service && m_service->isWindowSticky(windowId),
    };
}

void WindowTracker::noteFreeWindowChange(const QString& windowId, const FreeWindowNotice& notice)
{
    if (m_freeWindowNotices.isEmpty()) {
        QMetaObject::invokeMethod(this, &WindowTracker::flushFreeWindowNotices, Qt::QueuedConnection);
    }
    const auto kept = m_freeWindowNotices.find(windowId);
    if (kept == m_freeWindowNotices.end()) {
        m_freeWindowNotices.insert(windowId, notice);
        return;
    }
    kept->wasFree |= notice.wasFree;
    kept->taskbarChanged |= notice.taskbarChanged;
    if (!notice.toScreen.isEmpty()) {
        kept->toScreen = notice.toScreen;
    }
}

void WindowTracker::flushFreeWindowNotices()
{
    const QHash<QString, FreeWindowNotice> notices = std::exchange(m_freeWindowNotices, {});
    for (auto it = notices.cbegin(); it != notices.cend(); ++it) {
        const QString& windowId = it.key();
        const auto facts = m_shellWindowFacts.constFind(windowId);
        // The engines tell of a snapped window, and a notice with no zone would
        // take the zone of the window away from the receiver.
        if (facts == m_shellWindowFacts.cend() || (m_service && m_service->snappedWindows().contains(windowId))) {
            continue;
        }
        // The engines tell of a float too, but not that it leaves the taskbar.
        const bool floating = m_service && m_service->floatingWindows().contains(windowId);
        if (floating && !it->taskbarChanged) {
            continue;
        }
        const bool application = facts->application;
        const bool isFree = isFreeApplicationWindow(windowId);
        QString change;
        if (floating) {
            change = facts->skipTaskbar ? QStringLiteral("closed") : QStringLiteral("opened");
        } else if (application && !it->wasApplication) {
            change = isFree ? QStringLiteral("opened") : QString();
        } else if (!application && it->wasApplication) {
            change = it->wasFree ? QStringLiteral("closed") : QString();
        } else if (application && (isFree || it->wasFree)) {
            change = it->toScreen.isEmpty() ? QStringLiteral("desktop_changed") : QStringLiteral("screen_changed");
        }
        if (change.isEmpty()) {
            continue;
        }
        PhosphorProtocol::WindowStateEntry row = freeWindowRow(windowId, change);
        if (!it->toScreen.isEmpty()) {
            row.screenId = it->toScreen;
        }
        row.isFloating = floating;
        row.isSticky = false;
        Q_EMIT windowStateChanged(windowId, row);
    }
}

QString WindowTracker::findWindowByPid(int pid)
{
    if (pid <= 0) {
        return QString();
    }
    QString best;
    quint64 bestSeq = 0;
    for (auto it = m_shellWindowFacts.cbegin(); it != m_shellWindowFacts.cend(); ++it) {
        if (it->pid != pid) {
            continue;
        }
        if (best.isEmpty() || it->seq > bestSeq) {
            best = it.key();
            bestSeq = it->seq;
        }
    }
    return best;
}

} // namespace PhosphorEngineRuntime
