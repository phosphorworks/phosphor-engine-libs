// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "stagingservice.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include "pages/pagekeys.h"
#include "utils/dbusutils.h"
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QChar>
#include <QDBusMessage>
#include <QLatin1String>
#include <QLoggingCategory>
#include <QStringLiteral>

#include <utility>

namespace PhosphorPlacementSettings {

// ─── Assignment staging ──────────────────────────────────────────────

QString StagingService::assignmentCacheKey(const QString& screen, int desktop, const QString& activity)
{
    // Resolve connector names to EDID-based screen IDs so cache keys
    // match regardless of whether the caller passes "DP-3" or the full ID.
    const QString resolved = PhosphorScreens::ScreenIdentity::idForName(screen);
    return resolved + QChar(0x1F) + QString::number(desktop) + QChar(0x1F) + activity;
}

StagingService::StagedAssignment& StagingService::assignmentEntry(const QString& screen, int desktop,
                                                                  const QString& activity)
{
    const QString key = assignmentCacheKey(screen, desktop, activity);
    auto it = m_assignments.find(key);
    if (it == m_assignments.end()) {
        StagedAssignment entry;
        entry.screenId = PhosphorScreens::ScreenIdentity::idForName(screen);
        entry.virtualDesktop = desktop;
        entry.activityId = activity;
        it = m_assignments.insert(key, entry);
    }
    return *it;
}

const StagingService::StagedAssignment* StagingService::assignmentEntryConst(const QString& screen, int desktop,
                                                                             const QString& activity) const
{
    const QString key = assignmentCacheKey(screen, desktop, activity);
    auto it = m_assignments.constFind(key);
    return it != m_assignments.constEnd() ? &(*it) : nullptr;
}

bool StagingService::renumberDesktops(const std::function<int(int)>& position)
{
    if (!position || m_assignments.isEmpty()) {
        return false;
    }
    bool changed = false;
    // Built fresh, so that a moving entry cannot land on a key that the walk
    // has not reached yet.
    QHash<QString, StagedAssignment> renumbered;
    renumbered.reserve(m_assignments.size());
    for (StagedAssignment entry : std::as_const(m_assignments)) {
        if (entry.virtualDesktop > 0) {
            const int to = position(entry.virtualDesktop);
            if (to <= 0) {
                qCInfo(lcCore) << "Virtual desktop" << entry.virtualDesktop << "removed: its staged assignment on"
                               << entry.screenId << "is dropped";
                changed = true;
                continue;
            }
            if (to != entry.virtualDesktop) {
                entry.virtualDesktop = to;
                changed = true;
            }
        }
        renumbered.insert(assignmentCacheKey(entry.screenId, entry.virtualDesktop, entry.activityId), entry);
    }
    m_assignments = std::move(renumbered);
    return changed;
}

void StagingService::clearAll()
{
    m_assignments.clear();
    m_snappingQuickSlots.clear();
    m_tilingQuickSlots.clear();
    m_scrollingQuickSlots.clear();
}

void StagingService::removeStagedAssignment(const QString& screen, int desktop, const QString& activity)
{
    // Erase the map entry entirely (keyed the same way assignmentEntry
    // keys it) so the flush never sees this context at all.
    m_assignments.remove(assignmentCacheKey(screen, desktop, activity));
}

void StagingService::stageAssignmentEntry(const QString& screen, int desktop, const QString& activity, int mode,
                                          const QString& snappingLayoutId, const QString& tilingAlgorithmId)
{
    auto& e = assignmentEntry(screen, desktop, activity);
    e.stagedMode = mode;
    e.snappingLayoutId = snappingLayoutId.isEmpty() ? std::nullopt : std::optional<QString>(snappingLayoutId);
    e.tilingAlgorithmId = tilingAlgorithmId.isEmpty() ? std::nullopt : std::optional<QString>(tilingAlgorithmId);
}

void StagingService::stageScrollingTemplate(const QString& screen, int desktop, const QString& activity,
                                            const QString& templateId)
{
    // Deliberately touches ONLY its own slot, leaving any staged mode and
    // layouts alone. The template is orthogonal to the snapping/tiling pair
    // that stageAssignmentEntry writes together: a scrolling context can carry
    // a preserved snapping layout AND a template, so there is nothing here to
    // clear for consistency's sake.
    assignmentEntry(screen, desktop, activity).scrollingTemplateId = templateId;
}

const StagingService::StagedAssignment* StagingService::stagedAssignmentFor(const QString& screen, int desktop,
                                                                            const QString& activity) const
{
    return assignmentEntryConst(screen, desktop, activity);
}

bool StagingService::flushAssignmentsToDaemon(const std::function<bool(const QString&)>& templateExists,
                                              QStringList* refusedTemplateIds)
{
    qCDebug(lcCore) << "flushStagedAssignments: count=" << m_assignments.size();
    bool ok = true;
    // Every branch below routes its reply through here so a failure on ANY
    // entry is both logged and carried out to the caller's commit gate.
    const auto check = [&ok](const QDBusMessage& reply, const char* what, const QString& screenId) {
        if (reply.type() == QDBusMessage::ErrorMessage) {
            qCWarning(lcCore) << "  " << what << "FAILED for screen" << screenId << ":" << reply.errorMessage();
            ok = false;
        }
    };
    // A MUTATING walk: a refused template id is erased from its entry below so
    // the retained map cannot re-refuse it forever. Only entry VALUES are
    // touched, never the key set, so the iterator stays valid throughout.
    for (auto it = m_assignments.begin(); it != m_assignments.end(); ++it) {
        auto& s = it.value();
        qCDebug(lcCore) << "  flush: screen=" << s.screenId << "mode="
                        << (s.stagedMode.has_value() ? QString::number(*s.stagedMode) : QStringLiteral("(none)"))
                        << "snapping="
                        << (s.snappingLayoutId.has_value() ? *s.snappingLayoutId : QStringLiteral("(none)"))
                        << "tiling="
                        << (s.tilingAlgorithmId.has_value() ? *s.tilingAlgorithmId : QStringLiteral("(none)"))
                        // The template is the one slot whose write is
                        // conditional (staged mode must be Scrolling) and the
                        // one that can be refused, so it is the slot most
                        // worth having in the trace.
                        << "template="
                        << (s.scrollingTemplateId.has_value() ? *s.scrollingTemplateId : QStringLiteral("(none)"));

        // Normalize the tiling id. Callers may store either the raw algo id
        // or the `autotile:` prefixed form, and the D-Bus surface wants the raw id.
        const auto normTile = [](const QString& val) {
            return PhosphorLayout::LayoutId::isAutotile(val) ? PhosphorLayout::LayoutId::extractAlgorithmId(val) : val;
        };

        // Explicit mode staging (Overview page). setAssignmentEntry targets
        // a full context triple, matching the KCM batch-save path.
        if (s.stagedMode.has_value()) {
            const int mode = *s.stagedMode;
            const QString snapping = s.snappingLayoutId.value_or(QString());
            const QString tiling = s.tilingAlgorithmId.has_value() ? normTile(*s.tilingAlgorithmId) : QString();

            // The template existence pre-check runs BEFORE the entry write, so
            // a refusal leaves the daemon untouched for the slot it refuses
            // rather than half-applying. It is needed at all because the
            // daemon's refusal is invisible on the wire: setScrollingTemplateLayout
            // is a void slot that warns and returns for an id naming no live
            // template, which replies successfully. Only a UUID form is
            // checked, because the empty string and the reserved "explicitly none"
            // word are both legal values the daemon always accepts.
            //
            // Gated on the staged mode being Scrolling for the same reason the
            // write below is: setScrollingTemplateLayout stamps Scrolling on
            // the entry it upserts (its own contract), so a template staged
            // against a context the user then switched AWAY from scrolling is
            // never sent, and must not be refused either.
            if (s.scrollingTemplateId.has_value()
                && mode == static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling)) {
                const QString& templateId = *s.scrollingTemplateId;
                const bool needsExistenceCheck =
                    templateExists && !templateId.isEmpty() && templateId != PhosphorZones::NoScrollingTemplate;
                if (needsExistenceCheck && !templateExists(templateId)) {
                    qCWarning(lcCore) << "flushAssignmentsToDaemon: staged scrolling template" << templateId
                                      << "for screen" << s.screenId << "no longer exists, dropping the template pick";
                    if (refusedTemplateIds) {
                        refusedTemplateIds->append(templateId);
                    }
                    // Erased, not retained. The verdict below still goes false
                    // so the badge stays lit and the caller can tell the user,
                    // but a deleted template never comes back: keeping the id
                    // would make every future Save refuse the same entry
                    // forever with no way out but Discard. The mode and layout
                    // slots survive and re-flush normally.
                    s.scrollingTemplateId.reset();
                    ok = false;
                }
            }

            check(DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                         QStringLiteral("setAssignmentEntry"),
                                         {s.screenId, s.virtualDesktop, s.activityId, mode, snapping, tiling}),
                  "setAssignmentEntry", s.screenId);
            // The template rides its own setter AFTER the entry write, because
            // setAssignmentEntry carries no template argument. Order matters:
            // the entry write stamps the mode and both preserved siblings, and
            // this second call touches only the template slot. A slot the
            // pre-check just erased reads as unstaged here and is skipped.
            if (s.scrollingTemplateId.has_value()
                && mode == static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling)) {
                check(DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                             QStringLiteral("setScrollingTemplateLayout"),
                                             {s.screenId, s.virtualDesktop, s.activityId, *s.scrollingTemplateId}),
                      "setScrollingTemplateLayout", s.screenId);
            }
            continue;
        }

        // Nothing to do for an entry with no staged mode. Only two writers
        // reach this map: stageAssignmentEntry always sets the mode and so
        // takes the branch above, and stageScrollingTemplate sets only the
        // template slot, which the daemon writes through setAssignmentEntry's
        // companion setter and never on its own. So a template staged against
        // a context whose mode was never staged is deliberately not sent.
        //
        // Per-field snapping / tiling branches used to stand here for the
        // retired stageSnapping / stageTiling / stageTilingClear mutators.
        // They were deleted with those mutators rather than kept as
        // scaffolding for a caller that does not exist.
    }
    // Retain the whole map on failure. Partial retention would need per-entry
    // bookkeeping for no gain: the daemon setters are idempotent, so re-sending
    // the entries that already landed costs one round trip each and leaves the
    // same state behind.
    if (ok) {
        m_assignments.clear();
    }
    return ok;
}

// ─── Quick layout slots ──────────────────────────────────────────────

const QHash<int, QString>* StagingService::quickSlotsFor(int mode) const
{
    switch (mode) {
    case QuickSlotModeSnapping:
        return &m_snappingQuickSlots;
    case QuickSlotModeTiling:
        return &m_tilingQuickSlots;
    case QuickSlotModeScrolling:
        return &m_scrollingQuickSlots;
    default:
        return nullptr;
    }
}

QHash<int, QString>* StagingService::quickSlotsFor(int mode)
{
    return const_cast<QHash<int, QString>*>(std::as_const(*this).quickSlotsFor(mode));
}

void StagingService::stageQuickSlot(int mode, int slotNumber, const QString& layoutId)
{
    QHash<int, QString>* slotMap = quickSlotsFor(mode);
    if (!slotMap) {
        qCWarning(lcCore) << "stageQuickSlot: unknown quick slot mode" << mode;
        return;
    }
    (*slotMap)[slotNumber] = layoutId;
}

bool StagingService::stagedQuickSlot(int mode, int slotNumber, QString& out) const
{
    const QHash<int, QString>* slotMap = quickSlotsFor(mode);
    if (!slotMap) {
        return false;
    }
    auto it = slotMap->constFind(slotNumber);
    if (it == slotMap->constEnd()) {
        return false;
    }
    out = *it;
    return true;
}

bool StagingService::hasStagedQuickSlots(int mode) const
{
    const QHash<int, QString>* slotMap = quickSlotsFor(mode);
    return slotMap && !slotMap->isEmpty();
}

void StagingService::clearQuickSlots(int mode)
{
    if (QHash<int, QString>* slotMap = quickSlotsFor(mode)) {
        slotMap->clear();
    }
}

bool StagingService::flushQuickSlotsToDaemon()
{
    // Quick slots are mode-keyed in the daemon's LayoutRegistry: snapping
    // slots hold zone-layout UUIDs, tiling slots hold autotile algorithm
    // IDs, and scrolling slots hold native template ids. The wire mode comes
    // from the shared QuickSlotMode* aliases of AssignmentEntry::Mode.
    const auto flush = [](int mode, QHash<int, QString>& slots) {
        bool ok = true;
        for (auto it = slots.constBegin(); it != slots.constEnd(); ++it) {
            const QDBusMessage reply =
                DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                       QStringLiteral("setQuickLayoutSlot"), {mode, it.key(), it.value()});
            if (reply.type() == QDBusMessage::ErrorMessage) {
                qCWarning(lcCore) << "flushQuickSlotsToDaemon: setQuickLayoutSlot failed for mode" << mode << "slot"
                                  << it.key() << ":" << reply.errorMessage();
                ok = false;
            }
        }
        // Per-mode retention: a snapping-side failure must not throw away the
        // tiling slots that did land, and vice versa.
        if (ok) {
            slots.clear();
        }
        return ok;
    };
    // All three modes are attempted before the verdict, because `&&` would
    // short-circuit the later flushes on a snapping failure and silently skip
    // them.
    const bool snappingOk = flush(QuickSlotModeSnapping, m_snappingQuickSlots);
    const bool tilingOk = flush(QuickSlotModeTiling, m_tilingQuickSlots);
    const bool scrollingOk = flush(QuickSlotModeScrolling, m_scrollingQuickSlots);
    return snappingOk && tilingOk && scrollingOk;
}

} // namespace PhosphorPlacementSettings
