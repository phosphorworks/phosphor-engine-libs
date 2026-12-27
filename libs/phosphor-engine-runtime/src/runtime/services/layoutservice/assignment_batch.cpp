// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The batch-assignment family of the LayoutRegistry adaptor: the four
// setAll* verbs plus the changed-screen marking they share. Split out of
// assignment.cpp by concern when that file crossed the size ceiling; the
// single-context verbs, readers, and scrolling-template verbs stay there.

#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <QHash>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSet>
#include <algorithm>
#include <array>
#include <utility>

namespace PhosphorEngineRuntime {

void LayoutService::stageOrApply(const QString& resolvedId)
{
    m_changedScreenIds.insert(resolvedId);
    // A save batch is open (the settings app brackets its writes with
    // setSaveBatchMode); its closing applyAssignmentChanges drains the set.
    if (m_suppressScreenLayoutSignal) {
        return;
    }
    // A single write from a bus peer with no batch open (a script, qdbus, a
    // shortcut daemon) is complete in itself and gets the same apply pass
    // the batch close would give it: the mode switch alone left the
    // screen's windows wherever the previous engine put them, since only
    // the apply pass resnaps them into the new layout and restores the
    // snap zones of windows a tiling engine released.
    m_changedScreenIds.remove(resolvedId);
    const QStringList screens = screensOfAssignment(resolvedId, 0, m_layoutManager->currentActivity());
    applyAssignmentChangesFor(QSet<QString>(screens.cbegin(), screens.cend()));
}

void LayoutService::markScreensWithStoredAssignments(AssignmentFamily family)
{
    // Every batch setter routes through LayoutRegistry::applyBatchAssignments,
    // which clears each context of the family that is not in the incoming
    // map. A screen whose assignment is removed by being absent from that map
    // therefore changes, but marking only the map's own keys never recorded it —
    // so it was never resnapped and never appeared in assignmentChangesApplied,
    // and it kept its old placement until something unrelated moved it.
    //
    // Scoped to the family being replaced. A setter that rebuilds the Desktop
    // rules leaves the Monitor-only, Activity and Combined rules untouched, so
    // marking a screen because it holds one of THOSE costs a resnap and a
    // per-screen OSD for a screen whose resolved assignment cannot have moved.
    //
    // The three context families are read from the registry's own family
    // readers, the round-trip counterparts of the batch setters. That also
    // closes the old coverage gap: those readers enumerate every context a
    // family holds, where probing one context per screen from here missed a
    // screen whose only stored entry was for a desktop the user is not
    // currently on. The base family has no such reader, so it is probed per
    // screen with the exact monitor-only tuple.
    //
    // The three family readers return every screen id the registry has EVER stored
    // a rule for, including monitors that are not connected now. The base branch is
    // naturally free of those because it walks the live screen list; the readers are
    // not, so they are intersected with it. Marking a disconnected monitor would put
    // it into the resnap set and the per-screen OSD run for a screen that cannot be
    // resnapped or shown anything, widening the blast radius past what this pass had
    // before the readers replaced the per-screen probe.
    const QStringList liveScreenIds = m_screenManager ? m_screenManager->effectiveScreenIds() : QStringList();
    const QSet<QString> liveScreens(liveScreenIds.cbegin(), liveScreenIds.cend());
    // Without a screen manager (degraded single-argument-constructor mode, test
    // fixtures) there is no live set to filter against. Mark unfiltered, as this
    // pass always did, rather than silently marking nothing.
    const bool filterToLiveScreens = m_screenManager != nullptr;
    const auto markScreen = [this, &liveScreens, filterToLiveScreens](const QString& screenId) {
        if (!filterToLiveScreens || liveScreens.contains(screenId)) {
            m_changedScreenIds.insert(screenId);
        }
    };
    switch (family) {
    case AssignmentFamily::Base: {
        if (!m_screenManager) {
            // Degraded single-argument-constructor mode (test fixtures). Say so
            // rather than returning silently: the batch still replaces the base
            // family, so a screen dropped from the incoming map goes unmarked.
            qCWarning(lcDbusLayout) << "markScreensWithStoredAssignments: no screen manager — base-family screens "
                                       "dropped by this batch will not be marked as changed";
            return;
        }
        for (const QString& screenId : liveScreenIds) {
            // Exact monitor-only shape (desktop 0, no activity) — not the
            // cascade, which would also report a Desktop or Activity rule this
            // setter does not touch.
            if (m_layoutManager->hasExplicitAssignment(screenId, 0, QString())) {
                m_changedScreenIds.insert(screenId);
            }
        }
        break;
    }
    case AssignmentFamily::Desktop: {
        const auto assignments = m_layoutManager->desktopAssignments();
        for (auto it = assignments.constBegin(); it != assignments.constEnd(); ++it) {
            markScreen(it.key().first);
        }
        break;
    }
    case AssignmentFamily::Activity: {
        const auto assignments = m_layoutManager->activityAssignments();
        for (auto it = assignments.constBegin(); it != assignments.constEnd(); ++it) {
            markScreen(it.key().first);
        }
        break;
    }
    case AssignmentFamily::Combined: {
        const auto assignments = m_layoutManager->combinedAssignments();
        for (auto it = assignments.constBegin(); it != assignments.constEnd(); ++it) {
            markScreen(it.key().screenId);
        }
        break;
    }
    }
}

void LayoutService::setAllScreenAssignments(const QVariantMap& assignments)
{
    markScreensWithStoredAssignments(AssignmentFamily::Base);
    QHash<QString, QString> parsedAssignments;
    for (auto it = assignments.begin(); it != assignments.end(); ++it) {
        const QString& screenIdOrName = it.key();
        QString layoutId = it.value().toString();
        // The reserved snapping opt-out word is a storable value, not a UUID:
        // rejecting it here is DATA LOSS, because the paired getter emits it
        // and the batch apply clears a context that is not in the list. A
        // skipped key deletes the stored
        // opt-out on a get->set round trip. Same exemption setAssignmentEntry
        // gives the word.
        if (!layoutId.isEmpty() && requiresManualLayoutValidation(layoutId)) {
            auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("batch screen assignment"));
            if (!uuidOpt) {
                continue;
            }
        }
        const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(screenIdOrName);
        parsedAssignments[resolvedId] = layoutId;
        m_changedScreenIds.insert(resolvedId);
    }

    m_layoutManager->setAllScreenAssignments(parsedAssignments);
    // The primary screen's layout becomes the global active one so the zone
    // overlay and drag follow it. Its assignments wait for the closing
    // applyAssignmentChanges, so the active layout does too (F724).
    const QString primaryId = Utils::primaryScreenId(m_screenManager);
    if (!primaryId.isEmpty()) {
        PhosphorZones::Layout* primaryLayout = m_layoutManager->resolveLayoutForScreen(primaryId);
        if (primaryLayout) {
            m_pendingActiveLayout = primaryLayout;
        }
    }

    qCInfo(lcDbusLayout) << "Batch set" << parsedAssignments.size() << "screen assignments";
}

void LayoutService::setAllDesktopAssignments(const QVariantMap& assignments)
{
    markScreensWithStoredAssignments(AssignmentFamily::Desktop);
    QHash<QPair<QString, int>, QString> parsedAssignments;

    for (auto it = assignments.begin(); it != assignments.end(); ++it) {
        // Split on '|' delimiter (screen IDs contain colons, so ':' is not safe)
        const int sep = it.key().lastIndexOf(QLatin1Char('|'));
        if (sep < 1) {
            qCWarning(lcDbusLayout) << "Invalid desktop assignment key format:" << it.key();
            continue;
        }

        QString screenIdOrName = it.key().left(sep);
        bool ok;
        int virtualDesktop = it.key().mid(sep + 1).toInt(&ok);
        if (!ok || virtualDesktop < 1) {
            qCWarning(lcDbusLayout) << "Invalid virtual desktop number:" << it.key().mid(sep + 1);
            continue;
        }

        QString layoutId = it.value().toString();
        // The reserved snapping opt-out word is a storable value, not a UUID:
        // rejecting it here is DATA LOSS, because the paired getter emits it
        // and the batch apply clears a context that is not in the list. A
        // skipped key deletes the stored
        // opt-out on a get->set round trip. Same exemption setAssignmentEntry
        // gives the word.
        if (!layoutId.isEmpty() && requiresManualLayoutValidation(layoutId)) {
            auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("batch desktop assignment"));
            if (!uuidOpt) {
                continue;
            }
        }
        const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(screenIdOrName);
        parsedAssignments[qMakePair(resolvedId, virtualDesktop)] = layoutId;
        m_changedScreenIds.insert(resolvedId);
    }

    m_layoutManager->setAllDesktopAssignments(parsedAssignments);
    qCInfo(lcDbusLayout) << "Batch set" << parsedAssignments.size() << "desktop assignments";
}

void LayoutService::setAllActivityAssignments(const QVariantMap& assignments)
{
    markScreensWithStoredAssignments(AssignmentFamily::Activity);
    QHash<QPair<QString, QString>, QString> parsedAssignments;

    for (auto it = assignments.begin(); it != assignments.end(); ++it) {
        // Split on '|' delimiter (screen IDs contain colons, so ':' is not safe)
        const int sep = it.key().indexOf(QLatin1Char('|'));
        if (sep < 1) {
            qCWarning(lcDbusLayout) << "Invalid activity assignment key format:" << it.key();
            continue;
        }

        QString screenIdOrName = it.key().left(sep);
        QString activityId = it.key().mid(sep + 1);
        if (screenIdOrName.isEmpty() || activityId.isEmpty()) {
            qCWarning(lcDbusLayout) << "Empty screen or activity in assignment key:" << it.key();
            continue;
        }

        QString layoutId = it.value().toString();
        // The reserved snapping opt-out word is a storable value, not a UUID:
        // rejecting it here is DATA LOSS, because the paired getter emits it
        // and the batch apply clears a context that is not in the list. A
        // skipped key deletes the stored
        // opt-out on a get->set round trip. Same exemption setAssignmentEntry
        // gives the word.
        if (!layoutId.isEmpty() && requiresManualLayoutValidation(layoutId)) {
            auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("batch activity assignment"));
            if (!uuidOpt) {
                continue;
            }
        }
        const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(screenIdOrName);
        parsedAssignments[qMakePair(resolvedId, activityId)] = layoutId;
        m_changedScreenIds.insert(resolvedId);
    }

    m_layoutManager->setAllActivityAssignments(parsedAssignments);
    qCInfo(lcDbusLayout) << "Batch set" << parsedAssignments.size() << "activity assignments";
}

void LayoutService::setAllCombinedAssignments(const QVariantMap& assignments)
{
    markScreensWithStoredAssignments(AssignmentFamily::Combined);
    QHash<PhosphorZones::CombinedAssignmentKey, QString> parsed;
    for (auto it = assignments.cbegin(); it != assignments.cend(); ++it) {
        const QString& rawKey = it.key();
        // Split on '|' boundaries — exactly three segments
        // (screen, desktop, activity). Anything else is malformed.
        const int firstSep = rawKey.indexOf(QLatin1Char('|'));
        const int secondSep = (firstSep >= 0) ? rawKey.indexOf(QLatin1Char('|'), firstSep + 1) : -1;
        if (firstSep < 1 || secondSep <= firstSep + 1 || secondSep == rawKey.size() - 1) {
            qCWarning(lcDbusLayout) << "Invalid combined assignment key format:" << rawKey;
            continue;
        }
        const QString screenIdOrName = rawKey.left(firstSep);
        bool ok = false;
        const int virtualDesktop = rawKey.mid(firstSep + 1, secondSep - firstSep - 1).toInt(&ok);
        const QString activityId = rawKey.mid(secondSep + 1);
        if (!ok || virtualDesktop <= 0 || activityId.isEmpty()) {
            qCWarning(lcDbusLayout) << "Invalid combined assignment key fields:" << rawKey;
            continue;
        }
        const QString layoutId = it.value().toString();
        // The reserved snapping opt-out word is a storable value, not a UUID:
        // rejecting it here is DATA LOSS, because the paired getter emits it
        // and the batch apply clears a context that is not in the list. A
        // skipped key deletes the stored
        // opt-out on a get->set round trip. Same exemption setAssignmentEntry
        // gives the word.
        if (!layoutId.isEmpty() && requiresManualLayoutValidation(layoutId)) {
            auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("batch combined assignment"));
            if (!uuidOpt) {
                continue;
            }
        }
        const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(screenIdOrName);
        parsed.insert(PhosphorZones::CombinedAssignmentKey{resolvedId, virtualDesktop, activityId}, layoutId);
        m_changedScreenIds.insert(resolvedId);
    }
    m_layoutManager->setAllCombinedAssignments(parsed);
    qCInfo(lcDbusLayout) << "Batch set" << parsed.size() << "combined assignments";
}

void LayoutService::setSaveBatchMode(bool enabled)
{
    if (!enabled) {
        clearSaveBatchMode();
        return;
    }
    m_suppressScreenLayoutSignal = true;
}

void LayoutService::clearSaveBatchMode()
{
    // Self-healing counterpart to setSaveBatchMode(true). The XML calls the pair
    // "always paired", but nothing enforced it: a settings app that crashes
    // between the two calls, or any session peer calling the setter directly,
    // muted screenLayoutChanged for the daemon's whole remaining lifetime. Since
    // applyAssignmentChanges is the close of every legitimate batch, releasing
    // the flag there bounds the damage to one batch without changing the
    // behavior of a well-behaved client, which sets it back to false itself.
    m_suppressScreenLayoutSignal = false;
    // The rule edits from outside that came during the batch.
    if (!m_editedContexts.isEmpty()) {
        scheduleScreenStatesCheck();
    }
}

void LayoutService::applyAssignmentChanges()
{
    // Drains the CLIENT's buffer only — the set accumulated by this adaptor's
    // own assignment slots since the last apply. Nothing else writes it.
    //
    // Release the batch suppression FIRST, above the empty-buffer return: a
    // client that called setSaveBatchMode(true) and then died before staging
    // anything is exactly the case this release exists for, and it stages
    // nothing, so releasing after the return would never fire for it.
    clearSaveBatchMode();
    if (m_changedScreenIds.isEmpty()) {
        // Nothing was staged, so there is nothing to apply. The early return
        // matters because downstream an EMPTY set means "every screen"
        // (populateResnapBufferForAllScreens skips its include filter, and the
        // OSD loop treats empty as match-all). Without this, a bus peer calling
        // applyAssignmentChanges with no preceding mutation would force a full
        // resnap of every window plus a per-screen OSD.
        flushPendingActiveLayout();
        return;
    }
    // The parts of a split monitor take the assignment of the monitor, and the windows are on the parts.
    QSet<QString> changed;
    for (const QString& screenId : std::exchange(m_changedScreenIds, {})) {
        const QStringList screens = screensOfAssignment(screenId, 0, m_layoutManager->currentActivity());
        changed.unite(QSet<QString>(screens.cbegin(), screens.cend()));
    }
    applyAssignmentChangesFor(changed);
    flushPendingActiveLayout();
}

void LayoutService::applyAssignmentChangesFor(const QSet<QString>& screenIds, bool announcesMissingLayout)
{
    if (screenIds.isEmpty()) {
        return;
    }
    const QScopedValueRollback<bool> announcing(m_announcesMissingLayout, announcesMissingLayout);
    // Signal is typed as QStringList for D-Bus compatibility (QSet is not
    // marshallable). Receivers that need set semantics convert back.
    Q_EMIT assignmentChangesApplied(QStringList(screenIds.begin(), screenIds.end()));
}

QStringList LayoutService::screensOfAssignment(const QString& screenId, int virtualDesktop,
                                               const QString& activity) const
{
    QStringList screens{screenId};
    for (const QString& screen : m_screenManager ? m_screenManager->effectiveScreenIds() : QStringList()) {
        if (screen == screenId || PhosphorIdentity::VirtualScreenId::extractPhysicalId(screen) != screenId) {
            continue;
        }
        // A part with an assignment of its own does not change.
        QString assigned;
        const int desktop =
            virtualDesktop > 0 ? virtualDesktop : m_layoutManager->currentVirtualDesktopForScreen(screen);
        m_layoutManager->assignmentSource(screen, desktop, activity, &assigned);
        if (assigned != screen) {
            screens.append(screen);
        }
    }
    return screens;
}

bool LayoutService::applyAssignmentUpdates(const QList<PhosphorZones::LayoutRegistry::AssignmentUpdate>& updates,
                                           bool sessionOnly)
{
    if (sessionOnly) {
        m_layoutManager->setSessionAssignmentEntries(updates);
    } else if (!m_layoutManager->saveAssignmentEntries(updates)) {
        return false;
    }
    QSet<QString> screens;
    bool isWholePrimary = false;
    const QString primary = Utils::primaryScreenId(m_screenManager);
    for (const auto& update : updates) {
        const QStringList changed = screensOfAssignment(update.screenId, 0, m_layoutManager->currentActivity());
        screens.unite(QSet<QString>(changed.cbegin(), changed.cend()));
        isWholePrimary |= update.virtualDesktop == 0 && update.activity.isEmpty()
            && (update.screenId == primary
                || update.screenId == PhosphorIdentity::VirtualScreenId::extractPhysicalId(primary));
    }
    applyAssignmentChangesFor(screens);
    // After the windows left the zones of the old layout, as in
    // setActiveLayoutAtApply().
    if (isWholePrimary
        && m_layoutManager->modeForScreen(primary, m_layoutManager->currentVirtualDesktopForScreen(primary),
                                          m_layoutManager->currentActivity())
            == PhosphorZones::AssignmentEntry::Snapping) {
        if (PhosphorZones::Layout* const layout = m_layoutManager->resolveLayoutForScreen(primary)) {
            m_layoutManager->setActiveLayout(layout);
        }
    }
    return true;
}

QString LayoutService::modeChoiceFaultName(ModeChoiceFault fault)
{
    switch (fault) {
    case ModeChoiceFault::WrongValue:
        return QStringLiteral("wrong_value");
    case ModeChoiceFault::ModeOff:
        return QStringLiteral("mode_off");
    case ModeChoiceFault::ScreenOff:
        return QStringLiteral("screen_off");
    case ModeChoiceFault::ActivityOff:
        return QStringLiteral("activity_off");
    case ModeChoiceFault::ModeRule:
        return QStringLiteral("mode_rule");
    case ModeChoiceFault::NotSaved:
        return QStringLiteral("not_saved");
    case ModeChoiceFault::NoLayout:
        return QStringLiteral("no_layout");
    }
    return {};
}

std::optional<LayoutService::ModeChoiceFault> LayoutService::widerOffEntry(PhosphorZones::AssignmentEntry::Mode mode,
                                                                           const QString& screenId,
                                                                           const QString& activity) const
{
    if (m_settings && m_settings->isMonitorDisabled(mode, screenId)) {
        return ModeChoiceFault::ScreenOff;
    }
    if (m_settings && m_settings->isActivityDisabled(mode, screenId, activity)) {
        return ModeChoiceFault::ActivityOff;
    }
    return std::nullopt;
}

bool LayoutService::setChosenLayout(PhosphorZones::AssignmentEntry& entry, const QString& layoutId) const
{
    const QUuid uuid = QUuid::fromString(layoutId);
    switch (entry.mode) {
    case PhosphorZones::AssignmentEntry::Snapping:
        if (layoutId != PhosphorZones::NoSnappingLayout && !m_layoutManager->layoutById(uuid)) {
            return false;
        }
        entry.snappingLayout = uuid.isNull() ? layoutId : uuid.toString();
        return true;
    case PhosphorZones::AssignmentEntry::Autotile:
        if (layoutId != PhosphorZones::NoTilingAlgorithm
            && (!m_algorithmRegistry || !m_algorithmRegistry->algorithm(layoutId))) {
            return false;
        }
        entry.tilingAlgorithm = layoutId;
        return true;
    case PhosphorZones::AssignmentEntry::Scrolling: {
        const auto* const store = m_layoutManager->scrollingTemplateStore();
        if (layoutId != PhosphorZones::NoScrollingTemplate && (uuid.isNull() || !store || !store->contains(uuid))) {
            return false;
        }
        entry.scrollingTemplateLayout = uuid.isNull() ? layoutId : uuid.toString();
        return true;
    }
    }
    return false;
}

std::expected<void, LayoutService::ModeChoiceFault> LayoutService::chooseMode(const QString& screenId,
                                                                              int virtualDesktop,
                                                                              const QString& activity, int mode,
                                                                              const QString& layoutId)
{
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    const auto fault = [&](ModeChoiceFault reason) {
        qCInfo(lcDbusLayout) << "chooseMode: refused" << modeChoiceFaultName(reason) << "screen=" << screenId
                             << "desktop=" << virtualDesktop << "activity=" << activity << "mode=" << mode;
        return std::unexpected(reason);
    };
    const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(screenId);
    if (resolvedId.isEmpty() || mode < 0 || mode > static_cast<int>(Mode::Scrolling)
        || !validateDesktopNumber(virtualDesktop, QStringLiteral("choose a mode"))) {
        return fault(ModeChoiceFault::WrongValue);
    }
    const auto chosen = static_cast<Mode>(mode);
    // The user can have repaired the file, and the entry and the lists start from it.
    m_layoutManager->rereadRulesAfterFailure();
    const QString shownActivity = activity.isEmpty() ? m_layoutManager->currentActivity() : activity;
    if (m_isModeEnabled && !m_isModeEnabled(chosen)) {
        return fault(ModeChoiceFault::ModeOff);
    }
    PhosphorZones::LayoutRegistry::AssignmentUpdate update;
    update.screenId = resolvedId;
    update.virtualDesktop = virtualDesktop;
    // An assignment for the current activity, on this desktop or on each one, can go before one for each activity.
    const bool hasNarrower = std::ranges::any_of(std::array{virtualDesktop, 0}, [&](int desktop) {
        return m_layoutManager->hasEnabledAssignment(resolvedId, desktop, shownActivity)
            || m_layoutManager->hasSessionAssignment(resolvedId, desktop, shownActivity);
    });
    update.activity = hasNarrower ? shownActivity : activity;
    // The desktop keeps the layouts that it uses, also those of a wider assignment or of this session only.
    using Source = PhosphorZones::LayoutRegistry::AssignmentSource;
    QString matched;
    const Source source = m_layoutManager->assignmentSource(resolvedId, virtualDesktop, shownActivity, &matched);
    const bool hasOwn = m_layoutManager->hasEnabledAssignment(resolvedId, virtualDesktop, update.activity);
    const PhosphorZones::AssignmentEntry own = hasOwn
        ? m_layoutManager->assignmentWriteSeed(resolvedId, virtualDesktop, update.activity)
        : PhosphorZones::AssignmentEntry();
    if (source == Source::Default || (source == Source::Saved && hasOwn && matched == resolvedId)) {
        update.entry = own;
    } else {
        update.entry = m_layoutManager->assignmentEntryForScreen(resolvedId, virtualDesktop, shownActivity);
        // A part that uses the assignment of its monitor can still have layouts of its own for the other modes.
        if (matched != resolvedId) {
            for (const auto slot :
                 {&PhosphorZones::AssignmentEntry::snappingLayout, &PhosphorZones::AssignmentEntry::tilingAlgorithm,
                  &PhosphorZones::AssignmentEntry::scrollingTemplateLayout}) {
                if (!(own.*slot).isEmpty()) {
                    update.entry.*slot = own.*slot;
                }
            }
        }
    }
    update.entry.mode = chosen;
    if (!layoutId.isEmpty() && !setChosenLayout(update.entry, layoutId)) {
        return fault(ModeChoiceFault::WrongValue);
    }
    // The user can have no algorithm as the default. The desktop then has the mode tiling, and that is no refusal.
    if (chosen == Mode::Autotile && update.entry.tilingAlgorithm.isEmpty() && m_defaultAlgorithmProvider
        && m_defaultAlgorithmProvider() == PhosphorZones::NoTilingAlgorithm
        && !m_layoutManager->isDefaultAssignmentSuppressedForContext(resolvedId, virtualDesktop, shownActivity)) {
        update.entry.tilingAlgorithm = QString(PhosphorZones::NoTilingAlgorithm);
    }
    // The windows of a split monitor are on its parts, and one part that comes on is enough. When each part has an
    // assignment of its own, the choice for the monitor changes none of them.
    const QStringList screens = screensOfAssignment(resolvedId, virtualDesktop, shownActivity);
    const bool isSplit = m_screenManager && m_screenManager->hasVirtualScreens(resolvedId);
    QStringList cameOn;
    std::optional<ModeChoiceFault> reason;
    for (const QString& screen : isSplit ? screens.sliced(1) : screens) {
        std::optional<ModeChoiceFault> kept = widerOffEntry(chosen, screen, shownActivity);
        if (!kept && m_layoutManager->modeAfterSaving(update, screen, shownActivity) != chosen) {
            kept = ModeChoiceFault::ModeRule;
        }
        if (!kept) {
            cameOn.append(screen);
        } else if (!reason) {
            reason = kept;
        }
    }
    if (cameOn.isEmpty()) {
        return fault(reason.value_or(ModeChoiceFault::ModeRule));
    }
    // The entries of other desktops, of whole screens and of activities stay in the lists.
    QStringList entries;
    for (const QString& screen : isSplit ? QStringList{resolvedId} + cameOn : cameOn) {
        // The lists also take the name of the connector for a screen.
        for (const QString& name : PhosphorScreens::ScreenIdentity::variantsFor(screen)) {
            entries.append(name + QLatin1Char('/') + QString::number(virtualDesktop));
        }
    }
    // An assignment of the monitor and an entry with its connector also apply to screens that the choice does not name.
    const auto placementOf = [&](const QString& screen) {
        const auto isOff = [&](Mode m) {
            return m_settings && m_settings->isDesktopDisabled(m, screen, virtualDesktop);
        };
        return std::pair(m_layoutManager->assignmentEntryForScreen(screen, virtualDesktop, shownActivity),
                         std::array{isOff(Mode::Snapping), isOff(Mode::Autotile), isOff(Mode::Scrolling)});
    };
    QHash<QString, decltype(placementOf(resolvedId))> before{{resolvedId, placementOf(resolvedId)}};
    for (const QString& screen : m_screenManager ? m_screenManager->effectiveScreenIds() : QStringList()) {
        before.insert(screen, placementOf(screen));
    }
    const auto save = [&](const QList<PhosphorRules::Rule>& rules) {
        return m_layoutManager->saveAssignmentEntries({update}, rules);
    };
    {
        const QScopedValueRollback<bool> choosing(m_choosesMode, true);
        if (!(m_settings ? m_settings->removeDisabledDesktops(entries, save)
                         : m_layoutManager->saveAssignmentEntries({update}))) {
            return fault(ModeChoiceFault::NotSaved);
        }
    }
    for (const auto& [screen, placement] : before.asKeyValueRange()) {
        if (placementOf(screen) != placement) {
            m_editedContexts.insert(qMakePair(screen, virtualDesktop));
            scheduleScreenStatesCheck();
        }
    }
    // The desktop has the mode tiling now, but nothing tiles without an algorithm. The caller tells the user.
    const bool lacksAlgorithm =
        chosen == Mode::Autotile && m_runningModeResolver && std::ranges::none_of(cameOn, [&](const QString& screen) {
            return m_runningModeResolver(screen, virtualDesktop, shownActivity) == chosen;
        });
    applyAssignmentChangesFor(QSet<QString>(screens.cbegin(), screens.cend()), !lacksAlgorithm);
    if (lacksAlgorithm) {
        return fault(ModeChoiceFault::NoLayout);
    }
    return {};
}

void LayoutService::setActiveLayoutAtApply(PhosphorZones::Layout* layout)
{
    // Inside a save batch the global active layout lands at the close, after
    // the apply resnapped the windows out of the zones they hold. Set at once,
    // its change pruned those zones first and the apply had nothing to carry
    // (F724).
    if (m_suppressScreenLayoutSignal) {
        m_pendingActiveLayout = layout;
        return;
    }
    m_layoutManager->setActiveLayout(layout);
}

void LayoutService::flushPendingActiveLayout()
{
    if (PhosphorZones::Layout* layout = std::exchange(m_pendingActiveLayout, nullptr).data()) {
        m_layoutManager->setActiveLayout(layout);
    }
}

} // namespace PhosphorEngineRuntime
