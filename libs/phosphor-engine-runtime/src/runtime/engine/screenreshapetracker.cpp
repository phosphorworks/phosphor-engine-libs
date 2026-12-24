// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ScreenReshapeTracker.h>

#include <PhosphorEngineRuntime/ScreenScale.h>

#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/PhysicalScreen.h>

#include <iterator>
#include <utility>

namespace PhosphorEngineRuntime {

ScreenReshapeTracker::ScreenReshapeTracker(Lookups lookups)
    : m_lookups(std::move(lookups))
{
}

QStringList ScreenReshapeTracker::noteReshaped(const QStringList& screenIds)
{
    QStringList reshaped;
    for (const QString& screenId : screenIds) {
        const std::optional<SnapshotEntry> snapshot = m_lookups.snapshot(screenId);
        if (!snapshot || snapshot->shapeToken == m_lookups.shapeToken(screenId)) {
            continue;
        }
        auto record = m_records.find(screenId);
        if (record == m_records.end()) {
            record = m_records.insert(screenId, Record{snapshot->assignmentId, snapshot->desktop});
        }
        record->reshaped = true;
        reshaped.append(screenId);
    }
    return reshaped;
}

void ScreenReshapeTracker::noteEdited(const QStringList& screenIds)
{
    for (const QString& screenId : screenIds) {
        auto record = m_records.find(screenId);
        if (record == m_records.end()) {
            const std::optional<SnapshotEntry> snapshot = m_lookups.snapshot(screenId);
            if (!snapshot) {
                continue;
            }
            record = m_records.insert(screenId, Record{snapshot->assignmentId, snapshot->desktop});
        }
        record->movedByEdit = m_lookups.assignmentId(screenId) != record->assignmentId;
    }
}

void ScreenReshapeTracker::dropSwitchedModes()
{
    const auto isTiling = [](const QString& assignmentId) {
        return PhosphorLayout::LayoutId::isAutotile(assignmentId)
            || PhosphorLayout::LayoutId::isScrolling(assignmentId);
    };
    for (auto it = m_records.begin(); it != m_records.end();) {
        const std::optional<SnapshotEntry> snapshot = m_lookups.snapshot(it.key());
        const bool tiles = snapshot && isTiling(snapshot->assignmentId);
        const bool waitsForZones = it->leftTiling && !tiles;
        const bool switched =
            snapshot && !it->reshaped && !it->movedByEdit && !waitsForZones && tiles != isTiling(it->assignmentId);
        it = switched ? m_records.erase(it) : std::next(it);
    }
}

void ScreenReshapeTracker::noteLeftTiling(const QSet<QString>& screenIds)
{
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        it->leftTiling = it->leftTiling || screenIds.contains(it.key());
    }
}

void ScreenReshapeTracker::noteBackOnZones(const QSet<QString>& screenIds)
{
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        it->leftTiling = it->leftTiling && !screenIds.contains(it.key());
    }
}

QSet<QString> ScreenReshapeTracker::leftTiling() const
{
    QSet<QString> screenIds;
    for (auto it = m_records.constBegin(); it != m_records.constEnd(); ++it) {
        if (it->leftTiling) {
            screenIds.insert(it.key());
        }
    }
    return screenIds;
}

void ScreenReshapeTracker::remapDesktops(const std::function<int(int desktop)>& newNumber)
{
    for (auto it = m_records.begin(); it != m_records.end();) {
        it->desktop = newNumber(it->desktop);
        it = it->desktop == 0 ? m_records.erase(it) : std::next(it);
    }
}

QSet<QString> ScreenReshapeTracker::takeVerdictChanges(QSet<QString> moved)
{
    for (auto it = m_records.constBegin(); it != m_records.constEnd(); ++it) {
        const std::optional<SnapshotEntry> snapshot = m_lookups.snapshot(it.key());
        if (!snapshot) {
            continue;
        }
        if (snapshot->assignmentId != it->assignmentId) {
            moved.insert(it.key());
        } else {
            moved.remove(it.key());
        }
    }
    m_records.clear();
    return moved;
}

void ScreenReshapeTracker::dropRecords(const QStringList& screenIds)
{
    for (const QString& screenId : screenIds) {
        m_records.remove(screenId);
    }
}

void ScreenReshapeTracker::dropRecordsWhere(const std::function<bool(const QString& screenId)>& matches)
{
    for (auto it = m_records.begin(); it != m_records.end();) {
        it = matches(it.key()) ? m_records.erase(it) : std::next(it);
    }
}

void ScreenReshapeTracker::clearRecords()
{
    m_records.clear();
}

bool ScreenReshapeTracker::isEmpty() const
{
    return m_records.isEmpty();
}

void ScreenReshapeTracker::renameRecords(const QString& oldId, const QString& newId)
{
    PhosphorEngine::renameScreenKeys(m_records, oldId, newId);
}

bool ScreenReshapeTracker::hasRecord(const QString& screenId) const
{
    return m_records.value(screenId).reshaped;
}

ScreenReshapeTracker::ReportVerdict ScreenReshapeTracker::evaluateReport(const QString& connectorName,
                                                                         const ReportFacts& facts)
{
    ReportVerdict verdict;
    if (!facts.tracked) {
        // Nothing the daemon tracks to apply it to. The connector's add
        // evaluates whatever report it holds by then.
        m_parkedReports.remove(connectorName);
        return verdict;
    }
    if (facts.pendingSize.isEmpty()) {
        // The compositor dropped the output, or a seed moved under a screen
        // with no report pending. Either way, once the daemon accepts the
        // clear, the screen answers a stand-in (its seed, or no size) until
        // its next report, which settles it like a first one, and the move to
        // the stand-in is no change the user made.
        m_parkedReports.remove(connectorName);
        m_awaitingFirstReport.insert(connectorName);
        verdict.action = ReportAction::Apply;
        verdict.silent = true;
        return verdict;
    }
    // Applied unchecked without a sensor, parked unchecked before it maps:
    // see the declaration.
    const bool consistent = !facts.scaleSensor
        || (facts.scaleSensorMapped
            && pixelSizeMatchesLogicalSize(facts.pendingSize, facts.logicalSize, facts.logicalScale));
    if (!consistent) {
        // A mode the logical geometry has not caught up with, another monitor
        // on the same connector, or a sensor that has not mapped. The awaited
        // state stays as it is, so the report applies as the first one when
        // it does apply.
        m_parkedReports.insert(connectorName);
        verdict.action = ReportAction::Park;
        return verdict;
    }
    m_parkedReports.remove(connectorName);
    verdict.action = ReportAction::Apply;
    verdict.silent = m_awaitingFirstReport.remove(connectorName);
    verdict.persist = true;
    return verdict;
}

void ScreenReshapeTracker::screenAdded(const QString& connectorName)
{
    m_awaitingFirstReport.insert(connectorName);
}

void ScreenReshapeTracker::screenRemoved(const QString& connectorName)
{
    m_awaitingFirstReport.remove(connectorName);
    m_parkedReports.remove(connectorName);
}

bool ScreenReshapeTracker::isParked(const QString& connectorName) const
{
    return m_parkedReports.contains(connectorName);
}

bool ScreenReshapeTracker::isAwaitingFirstReport(const QString& connectorName) const
{
    return m_awaitingFirstReport.contains(connectorName);
}

void ScreenReshapeTracker::markSilent(const QStringList& screenIds)
{
    for (const QString& screenId : screenIds) {
        m_silentScreens.insert(screenId);
    }
}

bool ScreenReshapeTracker::isSilent(const QString& screenId) const
{
    return m_silentScreens.contains(screenId);
}

void ScreenReshapeTracker::clearSilent()
{
    m_silentScreens.clear();
}

void ScreenReshapeTracker::reset()
{
    m_records.clear();
    m_awaitingFirstReport.clear();
    m_parkedReports.clear();
    m_silentScreens.clear();
}

ScreenReshapeTracker::ReportVerdict admitPixelSizeReport(ScreenReshapeTracker& tracker,
                                                         PhosphorScreens::ScreenManager& screens,
                                                         const QString& connectorName,
                                                         const PixelSizePersistSink& persist,
                                                         const ReportScaleReader& readScale)
{
    // A report for an output the host does not track yet (the compositor and
    // the host see an output arrive in no fixed order) is left to that
    // output's add, which evaluates it against the screen it then has.
    const PhosphorScreens::PhysicalScreen screen = screens.physicalScreenFor(connectorName);
    ScreenReshapeTracker::ReportFacts facts;
    facts.tracked = screen.isValid() && !screen.identifier.isEmpty();
    // The PENDING report: nothing reads it until it is accepted below, so a
    // report this call parks moves no rule, no verdict and no seed.
    const QSize pendingSize = screens.pendingPixelSize(connectorName).value_or(QSize());
    if (facts.tracked) {
        facts.pendingSize = pendingSize;
        facts.logicalSize = screen.geometry.size();
        if (readScale) {
            readScale(screen, facts);
        } else {
            facts.logicalScale = screens.logicalScale(screen);
            facts.scaleSensor = screens.hasLogicalScaleSensor(screen);
            facts.scaleSensorMapped = screens.isLogicalScaleSensorMapped(screen);
        }
    }
    const ScreenReshapeTracker::ReportVerdict verdict = tracker.evaluateReport(connectorName, facts);
    if (verdict.action != ScreenReshapeTracker::ReportAction::Apply) {
        return verdict;
    }
    // The report (or the clear) becomes what ScreenManager::pixelSize answers
    // for this screen, the registry's shape provider and getScreenInfo
    // included, before the caller notes the reshape it causes.
    screens.acceptCompositorPixelSize(connectorName);
    if (verdict.persist) {
        // What the compositor reports now is next session's seed, and this
        // session's too: re-seeding a monitor with an accepted report answers
        // nothing new (an accepted report outranks a seed, so the manager
        // stays silent), but it is what a replug of the same monitor reads
        // until a report is accepted for it again. Only this screen's, under
        // its own identifier, and only once the report agrees with it: another
        // connector's report may be parked, describing a monitor that has not
        // arrived. The host merges, so a monitor unplugged now keeps the size
        // it last had.
        screens.seedPixelSize(screen.identifier, pendingSize);
        if (persist) {
            persist(screen.identifier, pendingSize);
        }
    }
    return verdict;
}

} // namespace PhosphorEngineRuntime
