// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own workspaces: a window that goes fullscreen, or that the
// user maximizes, moves to a temporary workspace of its own directly after the
// one it was on, and goes back when it leaves that state.
//
// The workspace is the screen's trailing empty one. The window moves there,
// which makes the reconciler cut a new trailing empty, and on arrival the
// filled one is moved in the map to sit after the origin. When the window
// leaves the state it moves back and the screen shows the origin again; the
// emptied workspace then goes by the ordinary destroy-on-empty. Every switch
// here is the daemon's own (Correction), so it plays no desktop-switch
// transition and raises no OSD.

#include <PhosphorEngineRuntime/WorkspaceController.h>

#include "ownworkspacedecisions.h"

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <PhosphorPaths/SuiteDirectories.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGlobalStatic>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QTimer>

#include <utility>

Q_DECLARE_LOGGING_CATEGORY(lcWorkspaceCtl)

namespace PhosphorEngineRuntime {

namespace OWD = OwnWorkspaceDecisions;

namespace {

/// The rule check of each controller (setOwnWorkspaceRefusal). It is kept
/// beside the controller, not in it, so that the layout of the class does not
/// change on this release branch.
using OwnWorkspaceRefusals = QHash<const WorkspaceController*, std::function<bool(const QString&)>>;
Q_GLOBAL_STATIC(OwnWorkspaceRefusals, ownWorkspaceRefusals)

/// The return mark and the reveal of each controller
/// (setOwnWorkspaceReturnHandler, setRevealHandler), kept beside the
/// controller for the same reason.
struct OwnWorkspaceReturnHandlers
{
    std::function<void(const QString&)> markReturning;
    std::function<void(const QString&, int)> reveal;
};
using OwnWorkspaceReturns = QHash<const WorkspaceController*, OwnWorkspaceReturnHandlers>;
Q_GLOBAL_STATIC(OwnWorkspaceReturns, ownWorkspaceReturns)

/// The entry of @p controller in the table, made on first use and removed
/// when the controller goes. Null once the table is gone at exit.
OwnWorkspaceReturnHandlers* returnHandlersOf(WorkspaceController* controller)
{
    if (ownWorkspaceReturns.isDestroyed()) {
        return nullptr;
    }
    if (!ownWorkspaceReturns->contains(controller)) {
        const WorkspaceController* const key = controller;
        QObject::connect(controller, &QObject::destroyed, [key]() {
            if (!ownWorkspaceReturns.isDestroyed()) {
                ownWorkspaceReturns->remove(key);
            }
        });
    }
    return &(*ownWorkspaceReturns)[controller];
}

OWD::WindowKind windowKindOf(const PhosphorEngine::WindowMetadata& meta)
{
    return OWD::WindowKind{meta.isTransient.value_or(false), meta.isNotification.value_or(false),
                           meta.skipTaskbar.value_or(false)};
}

} // namespace

void WorkspaceController::setOwnWorkspaceStateProvider(
    std::function<OwnWorkspaceWindowState(const QString& instanceId)> provider)
{
    m_ownWorkspaceState = std::move(provider);
}

void WorkspaceController::setOwnWorkspaceRefusal(std::function<bool(const QString& instanceId)> refuses)
{
    if (ownWorkspaceRefusals.isDestroyed()) {
        return;
    }
    if (!ownWorkspaceRefusals->contains(this)) {
        const WorkspaceController* const key = this;
        connect(this, &QObject::destroyed, [key]() {
            if (!ownWorkspaceRefusals.isDestroyed()) {
                ownWorkspaceRefusals->remove(key);
            }
        });
    }
    ownWorkspaceRefusals->insert(this, std::move(refuses));
}

void WorkspaceController::setOwnWorkspaceReturnHandler(std::function<void(const QString& instanceId)> handler)
{
    if (OwnWorkspaceReturnHandlers* handlers = returnHandlersOf(this)) {
        handlers->markReturning = std::move(handler);
    }
}

void WorkspaceController::setRevealHandler(std::function<void(const QString& screenId, int desktop)> handler)
{
    if (OwnWorkspaceReturnHandlers* handlers = returnHandlersOf(this)) {
        handlers->reveal = std::move(handler);
    }
}

void WorkspaceController::setOwnWorkspaceHoldHandler(std::function<void(const QString& instanceId, bool hold)> handler)
{
    m_ownWorkspaceHold = std::move(handler);
}

void WorkspaceController::setOwnWorkspaceHoldCodec(
    std::function<QJsonObject(const QString& instanceId)> exportHolds,
    std::function<void(const QString& instanceId, const QJsonObject& holds)> importHolds)
{
    m_ownWorkspaceHoldExport = std::move(exportHolds);
    m_ownWorkspaceHoldImport = std::move(importHolds);
}

QString WorkspaceController::ownWorkspacesFilePath()
{
    return PhosphorPaths::appStateDir() + QStringLiteral("/own-workspaces.json");
}

void WorkspaceController::saveOwnWorkspaces() const
{
    QJsonArray records;
    for (auto it = m_ownWorkspaces.constBegin(); it != m_ownWorkspaces.constEnd(); ++it) {
        QJsonObject obj;
        obj[QLatin1String("window")] = it.key();
        obj[QLatin1String("screen")] = it->screenId;
        obj[QLatin1String("origin")] = it->originDesktopId;
        obj[QLatin1String("own")] = it->ownDesktopId;
        obj[QLatin1String("lastActive")] = it->originLastActive;
        obj[QLatin1String("arrived")] = it->arrived;
        // Holds still waiting for the desktop list are not in the engines
        // yet, so they go back to the file as they came from it.
        if (const auto awaiting = m_ownWorkspaceHoldsAwaitingDesktops.constFind(it.key());
            awaiting != m_ownWorkspaceHoldsAwaitingDesktops.constEnd()) {
            obj[QLatin1String("holds")] = awaiting.value();
        } else if (m_ownWorkspaceHoldExport) {
            obj[QLatin1String("holds")] = m_ownWorkspaceHoldExport(it.key());
        }
        records.append(obj);
    }
    const QString path = ownWorkspacesFilePath();
    if (records.isEmpty()) {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcWorkspaceCtl) << "cannot write own-workspace state file" << path;
        return;
    }
    QJsonObject root;
    root[QLatin1String("version")] = 1;
    root[QLatin1String("records")] = records;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        qCWarning(lcWorkspaceCtl) << "could not commit own-workspace state file" << path << ":" << file.errorString();
    }
}

void WorkspaceController::loadOwnWorkspaces()
{
    QFile file(ownWorkspacesFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QLatin1String("version")).toInt() != 1) {
        return;
    }
    for (const QJsonValue& v : root.value(QLatin1String("records")).toArray()) {
        const QJsonObject obj = v.toObject();
        const QString window = obj.value(QLatin1String("window")).toString();
        OwnWorkspace record;
        record.screenId = obj.value(QLatin1String("screen")).toString();
        record.originDesktopId = obj.value(QLatin1String("origin")).toString();
        record.ownDesktopId = obj.value(QLatin1String("own")).toString();
        record.originLastActive = obj.value(QLatin1String("lastActive")).toString();
        record.arrived = obj.value(QLatin1String("arrived")).toBool(false);
        if (window.isEmpty() || record.screenId.isEmpty() || record.originDesktopId.isEmpty()
            || record.ownDesktopId.isEmpty()) {
            continue;
        }
        m_ownWorkspaces.insert(window, record);
        const QJsonObject holds = obj.value(QLatin1String("holds")).toObject();
        if (m_vdm->desktopIds().isEmpty()) {
            m_ownWorkspaceHoldsAwaitingDesktops.insert(window, holds);
        } else {
            importOwnWorkspaceHolds(window, holds);
        }
    }
    if (!m_ownWorkspaces.isEmpty()) {
        qCInfo(lcWorkspaceCtl) << "restored" << m_ownWorkspaces.size() << "own workspace(s) from the last run";
        // The compositor re-announces its windows after the daemon is up. A
        // record whose window has not come back by then belongs to a window
        // that closed while the daemon was down.
        QTimer::singleShot(OwnWorkspacePruneDelayMs, this, &WorkspaceController::pruneAbsentOwnWorkspaces);
    }
}

void WorkspaceController::importOwnWorkspaceHolds(const QString& instanceId, const QJsonObject& holds)
{
    const auto record = m_ownWorkspaces.constFind(instanceId);
    if (!m_ownWorkspaceHoldImport || holds.isEmpty() || record == m_ownWorkspaces.constEnd()) {
        return;
    }
    // The engines key a hold on the origin's number. The file keeps the
    // number of its last write, and a desktop removed before the origin since
    // then has moved the origin down. The id does not move.
    const int desktop = m_vdm->desktopIndexOf(record->originDesktopId);
    if (desktop <= 0) {
        qCInfo(lcWorkspaceCtl) << "origin" << record->originDesktopId << "of window" << instanceId
                               << "is gone, so its engine holds are not restored";
        return;
    }
    QJsonObject renumbered;
    for (auto it = holds.constBegin(); it != holds.constEnd(); ++it) {
        QJsonObject hold = it.value().toObject();
        hold[QLatin1String("desktop")] = desktop;
        renumbered[it.key()] = hold;
    }
    m_ownWorkspaceHoldImport(instanceId, renumbered);
}

void WorkspaceController::importAwaitingOwnWorkspaceHolds()
{
    if (m_ownWorkspaceHoldsAwaitingDesktops.isEmpty() || m_vdm->desktopIds().isEmpty()) {
        return;
    }
    const QHash<QString, QJsonObject> awaiting = std::exchange(m_ownWorkspaceHoldsAwaitingDesktops, {});
    for (auto it = awaiting.constBegin(); it != awaiting.constEnd(); ++it) {
        importOwnWorkspaceHolds(it.key(), it.value());
    }
}

void WorkspaceController::pruneAbsentOwnWorkspaces()
{
    bool changed = false;
    for (auto it = m_ownWorkspaces.begin(); it != m_ownWorkspaces.end();) {
        if (m_registry->metadata(it.key())) {
            ++it;
            continue;
        }
        if (m_ownWorkspaceHold) {
            m_ownWorkspaceHold(it.key(), false);
        }
        m_ownWorkspaceHoldsAwaitingDesktops.remove(it.key());
        it = m_ownWorkspaces.erase(it);
        changed = true;
    }
    if (changed) {
        saveOwnWorkspaces();
    }
}

void WorkspaceController::setOwnWorkspaceOptions(bool fullscreen, bool maximized, bool borderless)
{
    if (m_ownFullscreen == fullscreen && m_ownMaximized == maximized && m_ownBorderless == borderless) {
        return;
    }
    m_ownFullscreen = fullscreen;
    m_ownMaximized = maximized;
    m_ownBorderless = borderless;
    // An option turned on applies to a window already in the state the next
    // time its state changes, not at once: a switch the user did not cause
    // would land under them. An option turned off ends nothing either.
}

void WorkspaceController::noteWindowActivated(const QString& instanceId)
{
    const QStringList desktops = m_windowCensusDesktopIds.value(instanceId);
    if (desktops.size() == 1) {
        m_lastActiveByDesktop.insert(desktops.first(), instanceId);
    }
}

void WorkspaceController::noteWindowStateChanged(const QString& instanceId)
{
    if (m_registry->metadata(instanceId)) {
        evaluateOwnWorkspace(instanceId);
    }
}

QString WorkspaceController::ownWorkspaceOf(const QString& instanceId) const
{
    const auto it = m_ownWorkspaces.constFind(instanceId);
    return it == m_ownWorkspaces.constEnd() ? QString() : it->ownDesktopId;
}

int WorkspaceController::othersOnDesktop(const QString& desktopId, const QString& exceptInstanceId) const
{
    int count = 0;
    for (auto it = m_windowCensusDesktopIds.constBegin(); it != m_windowCensusDesktopIds.constEnd(); ++it) {
        if (it.key() != exceptInstanceId && it.value().contains(desktopId)) {
            ++count;
        }
    }
    return count;
}

void WorkspaceController::evaluateOwnWorkspace(const QString& instanceId)
{
    if (!m_ownWorkspaceState || !m_adopted) {
        return;
    }
    const OwnWorkspaceWindowState state = m_ownWorkspaceState(instanceId);
    // A window that holds an own workspace keeps it while any of the states
    // holds (the options are read as all on for it).
    const OWD::Options options = m_ownWorkspaces.contains(instanceId)
        ? OWD::Options::all()
        : OWD::Options{m_ownFullscreen, m_ownMaximized, m_ownBorderless};
    const OWD::Trigger trigger =
        OWD::triggerFor(options, OWD::State{state.fullscreen, state.maximized, state.borderless});
    if (m_ownWorkspaces.contains(instanceId)) {
        // A window that holds an own workspace keeps it while either state
        // holds (the options are read as on for it), so leaving fullscreen
        // into a maximize does not bounce the window back and out again.
        if (trigger == OWD::Trigger::None) {
            leaveOwnWorkspace(instanceId, /*closed=*/false);
        }
        return;
    }
    if (trigger != OWD::Trigger::None) {
        enterOwnWorkspace(instanceId);
    }
}

void WorkspaceController::enterOwnWorkspace(const QString& instanceId)
{
    if (m_ownWorkspaceEnterPending.contains(instanceId)) {
        return;
    }
    m_ownWorkspaceEnterPending.insert(instanceId);
    // Deferred behind structural churn, like every verb here: the trailing
    // empty and the slice indices must be the settled ones.
    runWhenQuiet([this, instanceId]() {
        m_ownWorkspaceEnterPending.remove(instanceId);
        const auto meta = m_registry->metadata(instanceId);
        if (!meta || m_ownWorkspaces.contains(instanceId) || !m_ownWorkspaceState) {
            return;
        }
        const OwnWorkspaceWindowState state = m_ownWorkspaceState(instanceId);
        if (OWD::triggerFor(OWD::Options{m_ownFullscreen, m_ownMaximized, m_ownBorderless},
                            OWD::State{state.fullscreen, state.maximized, state.borderless})
            == OWD::Trigger::None) {
            return;
        }
        const QStringList desktops = m_windowCensusDesktopIds.value(instanceId);
        const QString origin = desktops.size() == 1 ? desktops.first() : QString();
        const QString screenId = origin.isEmpty() ? QString() : m_reconciler.map().ownerOf(origin);
        const QList<PhosphorWorkspaces::WorkspaceEntry> slice =
            screenId.isEmpty() ? QList<PhosphorWorkspaces::WorkspaceEntry>() : m_reconciler.map().slice(screenId);
        const QString trailing = slice.isEmpty() ? QString() : slice.last().desktopId;
        bool originIsOwn = false;
        for (const OwnWorkspace& record : std::as_const(m_ownWorkspaces)) {
            originIsOwn = originIsOwn || record.ownDesktopId == origin;
        }
        OWD::EnterFacts facts;
        facts.accessory = windowKindOf(*meta).isAccessory();
        facts.sticky = isStickyWindow(instanceId);
        facts.singleDesktop = !origin.isEmpty();
        facts.originShown = !screenId.isEmpty() && m_reconciler.currentDesktopIdOf(screenId) == origin;
        facts.originIsOwnWorkspace = originIsOwn;
        facts.othersOnOrigin = origin.isEmpty() ? 0 : othersOnDesktop(origin, instanceId);
        facts.trailingEmpty = !trailing.isEmpty() && trailing != origin && m_populationById.value(trailing, 0) == 0;
        facts.movePending = m_pendingWindowMoves.contains(instanceId);
        // The rules last, and only when nothing else refuses: they cost the
        // most. A copy, so that a change to the table cannot touch the call.
        if (OWD::mayEnter(facts) && !ownWorkspaceRefusals.isDestroyed()) {
            const std::function<bool(const QString&)> refuses = ownWorkspaceRefusals->value(this);
            facts.excludedByRule = refuses && refuses(instanceId);
        }
        if (!OWD::mayEnter(facts)) {
            qCDebug(lcWorkspaceCtl) << "own workspace for window" << instanceId << "not opened: accessory"
                                    << facts.accessory << "excluded by rule" << facts.excludedByRule << "sticky"
                                    << facts.sticky << "single desktop" << facts.singleDesktop << "origin shown"
                                    << facts.originShown << "origin is own" << facts.originIsOwnWorkspace << "others"
                                    << facts.othersOnOrigin << "trailing empty" << facts.trailingEmpty << "move pending"
                                    << facts.movePending;
            return;
        }
        const int desktop = m_vdm->desktopIndexOf(trailing);
        if (desktop <= 0) {
            return;
        }
        OwnWorkspace record;
        record.screenId = screenId;
        record.originDesktopId = origin;
        record.ownDesktopId = trailing;
        const QString lastActive = m_lastActiveByDesktop.value(origin);
        record.originLastActive = lastActive == instanceId ? QString() : lastActive;
        m_ownWorkspaces.insert(instanceId, record);
        saveOwnWorkspaces();
        qCInfo(lcWorkspaceCtl) << "opening own workspace" << trailing << "for window" << instanceId << "from" << origin
                               << "on" << screenId;
        // The engine keeps the window's place and its maximize first, since
        // the move's handoff releases both.
        if (m_ownWorkspaceHold) {
            m_ownWorkspaceHold(instanceId, true);
            saveOwnWorkspaces();
        }
        // Not the subject of a verb, so the move leaves the window's
        // fullscreen alone, and the desktop half only: the own workspace is on
        // the window's monitor.
        issueWindowMove(instanceId, screenId, desktop, trailing, QStringLiteral("down"), /*moveOutput=*/false,
                        /*subjectOfVerb=*/false);
        switchScreenToDesktop(screenId, trailing, PhosphorProtocol::ScreenDesktopSwitchPurpose::Correction);
    });
}

void WorkspaceController::noteOwnWorkspaceCensus(const QString& instanceId)
{
    const auto it = m_ownWorkspaces.find(instanceId);
    if (it == m_ownWorkspaces.end()) {
        return;
    }
    const QStringList desktops = m_windowCensusDesktopIds.value(instanceId);
    if (desktops.contains(it->ownDesktopId)) {
        if (it->arrived) {
            return;
        }
        it->arrived = true;
        saveOwnWorkspaces();
        const QString own = it->ownDesktopId;
        const QString origin = it->originDesktopId;
        // Placed after the origin once the arrival has cut the new trailing
        // empty and the list has settled. Map order only: KWin's global order
        // is not rewritten.
        runWhenQuiet([this, own, origin]() {
            const int originIndex = m_reconciler.map().sliceIndexOf(origin);
            if (originIndex >= 0 && m_reconciler.map().ownerOf(own) == m_reconciler.map().ownerOf(origin)) {
                m_reconciler.reorderWorkspace(own, originIndex + 1);
            }
        });
        return;
    }
    // Not there (yet). Before the arrival this is the move still on its way.
    // After it, the window went somewhere else: the user moved it on, and the
    // workspace is an ordinary one from now on.
    if (it->arrived && !desktops.isEmpty()) {
        qCInfo(lcWorkspaceCtl) << "window" << instanceId << "left its own workspace" << it->ownDesktopId
                               << "— forgetting the record";
        m_ownWorkspaces.erase(it);
        m_ownWorkspaceHoldsAwaitingDesktops.remove(instanceId);
        if (m_ownWorkspaceHold) {
            m_ownWorkspaceHold(instanceId, false);
        }
        saveOwnWorkspaces();
    }
}

void WorkspaceController::noteOwnWorkspaceVisitor(const QString& instanceId)
{
    if (!m_adopted || m_ownWorkspaces.isEmpty() || m_ownWorkspaces.contains(instanceId)
        || m_ownWorkspaceVisitors.contains(instanceId)) {
        return;
    }
    const auto meta = m_registry->metadata(instanceId);
    // A dialog, a notification or a helper window belongs with the window it
    // serves: a game's own dialogs stay with the game.
    if (!meta || windowKindOf(*meta).isAccessory()) {
        return;
    }
    const QStringList desktops = m_windowCensusDesktopIds.value(instanceId);
    if (desktops.size() != 1) {
        return;
    }
    QString owner;
    for (auto it = m_ownWorkspaces.constBegin(); it != m_ownWorkspaces.constEnd(); ++it) {
        if (it->arrived && it->ownDesktopId == desktops.first()) {
            owner = it.key();
            break;
        }
    }
    if (owner.isEmpty()) {
        return;
    }
    // A window that opens in a state of its own (fullscreen itself) is no
    // visitor: it takes an own workspace of its own once it can.
    if (m_ownWorkspaceState) {
        const OwnWorkspaceWindowState state = m_ownWorkspaceState(instanceId);
        if (OWD::triggerFor(OWD::Options{m_ownFullscreen, m_ownMaximized, m_ownBorderless},
                            OWD::State{state.fullscreen, state.maximized, state.borderless})
            != OWD::Trigger::None) {
            return;
        }
    }
    const OwnWorkspace& record = m_ownWorkspaces[owner];
    const OwnWorkspaceVisitor noted{record.screenId, record.originDesktopId, record.ownDesktopId, owner};
    runWhenQuiet([this, instanceId, noted]() {
        // The identifier of the screen can change while the visit waits for
        // the structure to settle. So the screen comes from the owner's record
        // as it is now, while that record still holds the same own workspace.
        OwnWorkspaceVisitor visit = noted;
        if (const auto live = m_ownWorkspaces.constFind(noted.owner);
            live != m_ownWorkspaces.constEnd() && live->ownDesktopId == noted.ownDesktopId) {
            visit.screenId = live->screenId;
        }
        const int originDesktop = m_vdm->desktopIndexOf(visit.originDesktopId);
        if (originDesktop <= 0 || !m_registry->metadata(instanceId)
            || !m_windowCensusDesktopIds.value(instanceId).contains(visit.ownDesktopId)) {
            return;
        }
        qCInfo(lcWorkspaceCtl) << "window" << instanceId << "opened on the own workspace of" << visit.owner
                               << "— moving it to" << visit.originDesktopId;
        m_ownWorkspaceVisitors.insert(instanceId, visit);
        issueWindowMove(instanceId, visit.screenId, originDesktop, visit.originDesktopId, QStringLiteral("up"),
                        /*moveOutput=*/false, /*subjectOfVerb=*/false);
        if (m_reconciler.currentDesktopIdOf(visit.screenId) == visit.ownDesktopId) {
            switchScreenToDesktop(visit.screenId, visit.originDesktopId,
                                  PhosphorProtocol::ScreenDesktopSwitchPurpose::Correction);
        }
        Q_EMIT windowActivationRequested(instanceId);
    });
}

void WorkspaceController::endOwnWorkspaceVisit(const QString& instanceId)
{
    const auto it = m_ownWorkspaceVisitors.constFind(instanceId);
    if (it == m_ownWorkspaceVisitors.constEnd()) {
        return;
    }
    const OwnWorkspaceVisitor visit = *it;
    m_ownWorkspaceVisitors.erase(it);
    const auto owner = m_ownWorkspaces.constFind(visit.owner);
    // Only while the screen still shows the origin the visit took it to, and
    // the own workspace it left is still the owner's.
    if (owner == m_ownWorkspaces.constEnd() || owner->ownDesktopId != visit.ownDesktopId
        || m_reconciler.currentDesktopIdOf(visit.screenId) != visit.originDesktopId
        || m_vdm->desktopIndexOf(visit.ownDesktopId) <= 0) {
        return;
    }
    qCInfo(lcWorkspaceCtl) << "visitor" << instanceId << "closed — back to the own workspace of" << visit.owner;
    switchScreenToDesktop(visit.screenId, visit.ownDesktopId, PhosphorProtocol::ScreenDesktopSwitchPurpose::Correction);
    Q_EMIT windowActivationRequested(visit.owner);
}

void WorkspaceController::leaveOwnWorkspace(const QString& instanceId, bool closed)
{
    const OwnWorkspace record = m_ownWorkspaces.take(instanceId);
    m_ownWorkspaceHoldsAwaitingDesktops.remove(instanceId);
    // Its visitors have no own workspace to go back to any more.
    for (auto it = m_ownWorkspaceVisitors.begin(); it != m_ownWorkspaceVisitors.end();) {
        it = it->owner == instanceId ? m_ownWorkspaceVisitors.erase(it) : std::next(it);
    }
    saveOwnWorkspaces();
    const int originDesktop = m_vdm->desktopIndexOf(record.originDesktopId);
    // On its own workspace, or on its way there: a state that ends before the
    // move lands still owes the way back.
    const bool onOwn = m_windowCensusDesktopIds.value(instanceId).contains(record.ownDesktopId)
        || m_pendingWindowMoves.value(instanceId) == record.ownDesktopId;
    const bool showsOwn = m_reconciler.currentDesktopIdOf(record.screenId) == record.ownDesktopId;
    switch (OWD::leaveActionFor(closed, onOwn, originDesktop > 0)) {
    case OWD::LeaveAction::ReturnWindow:
        qCInfo(lcWorkspaceCtl) << "closing own workspace" << record.ownDesktopId << "of window" << instanceId
                               << "— back to" << record.originDesktopId;
        {
            // A copy, so that a change to the table cannot touch the calls.
            const OwnWorkspaceReturnHandlers handlers =
                ownWorkspaceReturns.isDestroyed() ? OwnWorkspaceReturnHandlers{} : ownWorkspaceReturns->value(this);
            for (const OWD::ReturnStep step : OWD::returnStepsFor(showsOwn)) {
                switch (step) {
                case OWD::ReturnStep::MarkReturning:
                    if (handlers.markReturning) {
                        handlers.markReturning(instanceId);
                    }
                    break;
                case OWD::ReturnStep::RevealOrigin:
                    if (handlers.reveal) {
                        handlers.reveal(record.screenId, originDesktop);
                    }
                    break;
                case OWD::ReturnStep::MoveWindow:
                    issueWindowMove(instanceId, record.screenId, originDesktop, record.originDesktopId,
                                    QStringLiteral("up"), /*moveOutput=*/false, /*subjectOfVerb=*/false);
                    break;
                case OWD::ReturnStep::ShowOrigin:
                    switchScreenToDesktop(record.screenId, record.originDesktopId,
                                          PhosphorProtocol::ScreenDesktopSwitchPurpose::Correction);
                    break;
                case OWD::ReturnStep::ActivateWindow:
                    Q_EMIT windowActivationRequested(instanceId);
                    break;
                }
            }
            return;
        }
    case OWD::LeaveAction::ReturnScreen:
        qCInfo(lcWorkspaceCtl) << "window" << instanceId << "closed on its own workspace" << record.ownDesktopId
                               << "— back to" << record.originDesktopId;
        if (!showsOwn) {
            return;
        }
        switchScreenToDesktop(record.screenId, record.originDesktopId,
                              PhosphorProtocol::ScreenDesktopSwitchPurpose::Correction);
        if (!record.originLastActive.isEmpty()
            && m_windowCensusDesktopIds.value(record.originLastActive).contains(record.originDesktopId)) {
            Q_EMIT windowActivationRequested(record.originLastActive);
        }
        return;
    case OWD::LeaveAction::Forget:
        if (m_ownWorkspaceHold) {
            m_ownWorkspaceHold(instanceId, false);
        }
        return;
    }
}

} // namespace PhosphorEngineRuntime
