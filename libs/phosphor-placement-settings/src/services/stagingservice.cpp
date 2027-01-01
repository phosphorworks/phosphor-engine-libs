// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "stagingservice.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include "pages/pagekeys.h"
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QLoggingCategory>
#include <QStringLiteral>
#include <QUuid>

#include <cstddef>
#include <utility>

namespace PhosphorPlacementSettings {

// ─── Assignment staging ──────────────────────────────────────────────

StagingService::StagedAssignment& StagingService::assignmentEntry(const QString& screen, int desktop,
                                                                  const QString& activity)
{
    // Resolve connector names to EDID-based screen IDs once so staged lookups
    // match whether callers pass "DP-3" or the full ID.
    const QString resolved = PhosphorScreens::ScreenIdentity::idForName(screen);
    for (StagedAssignment& entry : m_assignments) {
        if (entry.virtualDesktop == desktop && entry.screenId == resolved && entry.activityId == activity) {
            return entry;
        }
    }
    StagedAssignment entry;
    entry.screenId = resolved;
    entry.virtualDesktop = desktop;
    entry.activityId = activity;
    m_assignments.push_back(std::move(entry));
    return m_assignments.back();
}

const StagingService::StagedAssignment* StagingService::assignmentEntryConst(const QString& screen, int desktop,
                                                                             const QString& activity) const
{
    if (m_assignments.empty()) {
        return nullptr;
    }
    const QString resolved = PhosphorScreens::ScreenIdentity::idForName(screen);
    for (const StagedAssignment& entry : m_assignments) {
        if (entry.virtualDesktop == desktop && entry.screenId == resolved && entry.activityId == activity) {
            return &entry;
        }
    }
    return nullptr;
}

bool StagingService::renumberDesktops(const std::function<int(int)>& position)
{
    if (!position || m_assignments.empty()) {
        return false;
    }
    bool changed = false;
    std::size_t writeIdx = 0;
    for (std::size_t readIdx = 0; readIdx < m_assignments.size(); ++readIdx) {
        StagedAssignment& entry = m_assignments[readIdx];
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
        // Preserve map overwrite semantics if a non-injective remap maps two
        // entries onto the same context triple.
        bool merged = false;
        for (std::size_t prev = 0; prev < writeIdx; ++prev) {
            StagedAssignment& existing = m_assignments[prev];
            if (existing.virtualDesktop == entry.virtualDesktop && existing.screenId == entry.screenId
                && existing.activityId == entry.activityId) {
                existing = std::move(entry);
                merged = true;
                break;
            }
        }
        if (!merged) {
            if (writeIdx != readIdx) {
                m_assignments[writeIdx] = std::move(entry);
            }
            ++writeIdx;
        }
    }
    m_assignments.resize(writeIdx);
    return changed;
}

void StagingService::clearAll()
{
    m_assignments.clear();
    for (auto& slotList : m_quickSlots) {
        slotList.clear();
    }
}

void StagingService::clearAssignments()
{
    m_assignments.clear();
}

void StagingService::removeStagedAssignment(const QString& screen, int desktop, const QString& activity)
{
    if (m_assignments.empty()) {
        return;
    }
    const QString resolved = PhosphorScreens::ScreenIdentity::idForName(screen);
    for (std::size_t i = 0; i < m_assignments.size(); ++i) {
        const StagedAssignment& entry = m_assignments[i];
        if (entry.virtualDesktop == desktop && entry.screenId == resolved && entry.activityId == activity) {
            if (i + 1 < m_assignments.size()) {
                m_assignments[i] = std::move(m_assignments.back());
            }
            m_assignments.pop_back();
            return;
        }
    }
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

bool StagingService::flushAssignments(PhosphorZones::LayoutRegistry& registry,
                                      const std::function<bool(const QString&)>& templateExists,
                                      QStringList* refusedTemplateIds)
{
    qCDebug(lcCore) << "flushAssignments: count=" << m_assignments.size();
    bool ok = true;
    // The entries below start from the saved ones, so read a repaired file first.
    registry.rereadRulesAfterFailure();

    QList<PhosphorZones::LayoutRegistry::AssignmentUpdate> updates;
    updates.reserve(static_cast<qsizetype>(m_assignments.size()));

    const auto normTile = [](const QString& val) {
        return PhosphorLayout::LayoutId::isAutotile(val) ? PhosphorLayout::LayoutId::extractAlgorithmId(val) : val;
    };

    for (StagedAssignment& s : m_assignments) {
        if (!s.stagedMode.has_value()) {
            continue;
        }
        const int mode = *s.stagedMode;
        if (mode < 0 || mode > static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling)) {
            qCWarning(lcCore) << "flushAssignments: out-of-range mode" << mode << "for screen" << s.screenId;
            ok = false;
            continue;
        }
        const QString resolvedId = PhosphorScreens::ScreenIdentity::idForName(s.screenId);
        if (resolvedId.isEmpty() || s.virtualDesktop < 0) {
            qCWarning(lcCore) << "flushAssignments: invalid screen or desktop for" << s.screenId << s.virtualDesktop;
            ok = false;
            continue;
        }

        const auto entryMode = static_cast<PhosphorZones::AssignmentEntry::Mode>(mode);
        const QString snapping = s.snappingLayoutId.value_or(QString());
        if (!snapping.isEmpty() && snapping != PhosphorZones::NoSnappingLayout
            && QUuid::fromString(snapping).isNull()) {
            qCWarning(lcCore) << "flushAssignments: invalid snapping layout UUID:" << snapping;
            ok = false;
            continue;
        }
        const QString tiling = s.tilingAlgorithmId.has_value() ? normTile(*s.tilingAlgorithmId) : QString();

        // Seed from the existing exact context rule so an untouched scrolling
        // template slot survives a mode/snapping/tiling edit.
        PhosphorZones::AssignmentEntry entry = registry.exactContextEntry(resolvedId, s.virtualDesktop, s.activityId);
        entry.mode = entryMode;
        entry.snappingLayout = snapping.isEmpty() || snapping == PhosphorZones::NoSnappingLayout
            ? snapping
            : QUuid::fromString(snapping).toString();
        entry.tilingAlgorithm = tiling;

        if (s.scrollingTemplateId.has_value() && entryMode == PhosphorZones::AssignmentEntry::Scrolling) {
            const QString& templateId = *s.scrollingTemplateId;
            const bool needsExistenceCheck =
                templateExists && !templateId.isEmpty() && templateId != PhosphorZones::NoScrollingTemplate;
            if (needsExistenceCheck && !templateExists(templateId)) {
                qCWarning(lcCore) << "flushAssignments: staged scrolling template" << templateId << "for screen"
                                  << s.screenId << "no longer exists, dropping the template pick";
                if (refusedTemplateIds) {
                    refusedTemplateIds->append(templateId);
                }
                s.scrollingTemplateId.reset();
                ok = false;
            } else if (templateId.isEmpty() || templateId == PhosphorZones::NoScrollingTemplate) {
                entry.scrollingTemplateLayout = templateId;
            } else {
                const QUuid parsed = QUuid::fromString(templateId);
                if (parsed.isNull()) {
                    qCWarning(lcCore) << "flushAssignments: malformed scrolling template id" << templateId
                                      << "for screen" << s.screenId << "- dropping invalid template pick";
                    s.scrollingTemplateId.reset();
                    ok = false;
                } else {
                    entry.scrollingTemplateLayout = parsed.toString();
                }
            }
        }

        updates.append({resolvedId, s.virtualDesktop, s.activityId, entry});
    }

    if (!updates.isEmpty() && !registry.saveAssignmentEntries(updates)) {
        qCWarning(lcCore) << "flushAssignments: failed to persist assignment entries to rules.json";
        ok = false;
    }

    if (ok) {
        m_assignments.clear();
    }
    return ok;
}

// ─── Quick layout slots ──────────────────────────────────────────────

int StagingService::quickSlotModeIndex(int mode) noexcept
{
    switch (mode) {
    case QuickSlotModeSnapping:
        return 0;
    case QuickSlotModeTiling:
        return 1;
    case QuickSlotModeScrolling:
        return 2;
    default:
        return -1;
    }
}

const std::vector<StagingService::QuickSlotEntry>* StagingService::quickSlotsFor(int mode) const noexcept
{
    const int idx = quickSlotModeIndex(mode);
    return idx >= 0 ? &m_quickSlots[static_cast<std::size_t>(idx)] : nullptr;
}

std::vector<StagingService::QuickSlotEntry>* StagingService::quickSlotsFor(int mode) noexcept
{
    const int idx = quickSlotModeIndex(mode);
    return idx >= 0 ? &m_quickSlots[static_cast<std::size_t>(idx)] : nullptr;
}

void StagingService::stageQuickSlot(int mode, int slotNumber, const QString& layoutId)
{
    std::vector<QuickSlotEntry>* slotList = quickSlotsFor(mode);
    if (!slotList) {
        qCWarning(lcCore) << "stageQuickSlot: unknown quick slot mode" << mode;
        return;
    }
    for (QuickSlotEntry& entry : *slotList) {
        if (entry.slot == slotNumber) {
            entry.layoutId = layoutId;
            return;
        }
    }
    slotList->push_back(QuickSlotEntry{slotNumber, layoutId});
}

bool StagingService::stagedQuickSlot(int mode, int slotNumber, QString& out) const
{
    const std::vector<QuickSlotEntry>* slotList = quickSlotsFor(mode);
    if (!slotList) {
        return false;
    }
    for (const QuickSlotEntry& entry : *slotList) {
        if (entry.slot == slotNumber) {
            out = entry.layoutId;
            return true;
        }
    }
    return false;
}

bool StagingService::hasStagedQuickSlots(int mode) const
{
    const std::vector<QuickSlotEntry>* slotList = quickSlotsFor(mode);
    return slotList && !slotList->empty();
}

void StagingService::clearQuickSlots(int mode)
{
    if (std::vector<QuickSlotEntry>* slotList = quickSlotsFor(mode)) {
        slotList->clear();
    }
}

bool StagingService::hasAnyStagedQuickSlots() const
{
    return !m_quickSlots[0].empty() || !m_quickSlots[1].empty() || !m_quickSlots[2].empty();
}

bool StagingService::flushQuickSlots(PhosphorZones::LayoutRegistry& registry)
{
    QList<PhosphorZones::LayoutRegistry::QuickSlotEdit> edits;
    const auto collect = [&edits](PhosphorZones::AssignmentEntry::Mode mode,
                                  const std::vector<QuickSlotEntry>& slotList) {
        for (const QuickSlotEntry& entry : slotList) {
            edits.append({mode, entry.slot, entry.layoutId});
        }
    };
    collect(PhosphorZones::AssignmentEntry::Snapping, m_quickSlots[0]);
    collect(PhosphorZones::AssignmentEntry::Autotile, m_quickSlots[1]);
    collect(PhosphorZones::AssignmentEntry::Scrolling, m_quickSlots[2]);

    if (edits.isEmpty()) {
        return true;
    }
    if (!registry.applyQuickLayoutSlotEdits(edits)) {
        qCWarning(lcCore) << "flushQuickSlots: failed to persist quick layout slots to quicklayouts.json";
        return false;
    }
    for (auto& slotList : m_quickSlots) {
        slotList.clear();
    }
    return true;
}

} // namespace PhosphorPlacementSettings
