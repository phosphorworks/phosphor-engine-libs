// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The session layer of LayoutRegistry: the layout switches that apply until
// the process ends and are never saved. See the "Session-only layout
// switches" section of LayoutRegistry.h for the contract. The write routing
// (writeAssignment / eraseAssignment) is the one place that chooses between
// this layer and the rule store, so the assignment mutators stay unaware of
// the setting.

#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include "layoutregistry_rulehelpers_p.h"

#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include "zoneslogging.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace PhosphorZones {

using namespace RuleHelpers;

namespace {

/// True when a session entry stored at @p key applies to the context
/// (@p screenId, @p virtualDesktop, @p activity). Desktop 0 and an empty
/// activity mean "any", as they do for a context rule.
bool keyCovers(const CombinedAssignmentKey& key, const QString& screenId, int virtualDesktop, const QString& activity)
{
    return key.screenId == screenId && (key.virtualDesktop == 0 || key.virtualDesktop == virtualDesktop)
        && (key.activity.isEmpty() || key.activity == activity);
}

} // namespace

void LayoutRegistry::setSessionOnlyLayoutSwitchProvider(std::function<bool()> provider)
{
    m_sessionOnlyLayoutSwitchProvider = std::move(provider);
}

void LayoutRegistry::renameScreen(const QString& oldId, const QString& newId,
                                  const std::optional<QList<PhosphorRules::Rule>>& renamedRules)
{
    if (oldId.isEmpty() || newId.isEmpty() || oldId == newId) {
        return;
    }
    // The screen itself or a virtual screen of it ("<id>/vs:N").
    const auto renamed = [oldId, newId](const QString& screenId) -> QString {
        if (screenId == oldId) {
            return newId;
        }
        if (screenId.startsWith(oldId + PhosphorIdentity::VirtualScreenId::Separator)) {
            return newId + screenId.mid(oldId.size());
        }
        return QString();
    };
    const auto renameIn = [renamed](QStringList& screens) {
        bool changed = false;
        for (QString& screen : screens) {
            const QString to = renamed(screen);
            if (!to.isEmpty()) {
                screen = to;
                changed = true;
            }
        }
        if (changed) {
            screens.removeDuplicates();
        }
        return changed;
    };
    QList<std::pair<CombinedAssignmentKey, AssignmentEntry>> moved;
    for (auto it = m_sessionAssignments.begin(); it != m_sessionAssignments.end();) {
        const QString screen = renamed(it.key().screenId);
        if (screen.isEmpty()) {
            ++it;
            continue;
        }
        moved.append({CombinedAssignmentKey{screen, it.key().virtualDesktop, it.key().activity}, it.value()});
        it = m_sessionAssignments.erase(it);
    }
    for (const auto& [key, entry] : std::as_const(moved)) {
        m_sessionAssignments.insert(key, entry);
    }
    QList<MovedLayout> edited;
    for (Layout* layout : std::as_const(m_layouts)) {
        if (!layout) {
            continue;
        }
        QStringList screens = layout->allowedScreens();
        if (renameIn(screens)) {
            edited.append({layout, layout->isDirty()});
            layout->beginBatchModify();
            layout->setAllowedScreens(screens);
        }
    }
    // The rules last, as the registry's own write: an outside edit of an
    // assignment rule drops the session entries that it covers, and here the
    // session entries move with the rules. A listener of the rule change then
    // finds the session entries and the allowed screens moved already.
    if (renamedRules && m_ruleStore) {
        const OwnRuleWrite ownWrite(this);
        if (!m_ruleStore->setAllRules(*renamedRules)) {
            qCWarning(lcZonesLib) << "renameScreen: could not save the rules of" << oldId << "moved to" << newId;
        }
    }
    // After the rules. Until then the new id has no assignment, and a listener of layoutModified would find the
    // default layout on the screen.
    finishLayoutMoves(edited, [renameIn](QJsonObject& layout) {
        QStringList screens = layout.value(ZoneJsonKeys::AllowedScreens).toVariant().toStringList();
        if (!renameIn(screens)) {
            return false;
        }
        layout.insert(ZoneJsonKeys::AllowedScreens, QJsonArray::fromStringList(screens));
        return true;
    });
    if (!moved.isEmpty()) {
        qCInfo(lcZonesLib) << "renameScreen:" << moved.size() << "session assignment(s) moved from" << oldId << "to"
                           << newId;
    }
}

void LayoutRegistry::renumberDesktops(const std::function<int(int)>& position,
                                      const std::optional<QList<PhosphorRules::Rule>>& renumberedRules)
{
    int moved = 0;
    int dropped = 0;
    if (position && !m_sessionAssignments.isEmpty()) {
        // Built fresh, so that a moving entry cannot land on a key that the
        // walk has not reached yet.
        QHash<CombinedAssignmentKey, AssignmentEntry> renumbered;
        renumbered.reserve(m_sessionAssignments.size());
        for (auto it = m_sessionAssignments.cbegin(); it != m_sessionAssignments.cend(); ++it) {
            CombinedAssignmentKey key = it.key();
            if (key.virtualDesktop > 0) {
                const int to = position(key.virtualDesktop);
                if (to <= 0) {
                    ++dropped;
                    continue;
                }
                if (to != key.virtualDesktop) {
                    key.virtualDesktop = to;
                    ++moved;
                }
            }
            renumbered.insert(key, it.value());
        }
        m_sessionAssignments = std::move(renumbered);
    }
    // The rules last, as the registry's own write, for the reason
    // renameScreen gives.
    if (renumberedRules && m_ruleStore) {
        const OwnRuleWrite ownWrite(this);
        if (!m_ruleStore->setAllRules(*renumberedRules)) {
            qCWarning(lcZonesLib) << "renumberDesktops: could not save the renumbered rules";
        }
    }
    if (moved > 0 || dropped > 0) {
        qCInfo(lcZonesLib) << "renumberDesktops:" << moved << "session assignment(s) moved," << dropped
                           << "of a removed desktop dropped";
    }
}

int LayoutRegistry::renumberAllowedDesktops(const std::function<int(int)>& settingTarget,
                                            const std::function<bool(const Layout&)>& applies)
{
    if (!settingTarget) {
        return 0;
    }
    // The desktops of a file move only when its layout in memory passes @p applies and the file has the same list.
    QHash<QUuid, QList<int>> applied;
    QList<MovedLayout> edited;
    int changed = 0;
    for (Layout* layout : std::as_const(m_layouts)) {
        if (!layout || layout->allowedDesktops().isEmpty() || (applies && !applies(*layout))) {
            continue;
        }
        const QList<int> before = layout->allowedDesktops();
        applied.insert(layout->id(), before);
        const QList<int> after = LayoutUtils::renumberAllowedDesktopList(before, settingTarget);
        if (after == before) {
            continue;
        }
        if (after.isEmpty()) {
            qCInfo(lcZonesLib) << "renumberAllowedDesktops: every desktop that" << layout->name()
                               << "was allowed on was removed, it is allowed on every desktop again";
        }
        edited.append({layout, layout->isDirty()});
        layout->beginBatchModify();
        layout->setAllowedDesktops(after);
        ++changed;
    }
    finishLayoutMoves(edited, [settingTarget, applied, picks = bool(applies)](QJsonObject& layout) {
        QList<int> before;
        for (const QJsonValue& desktop : layout.value(ZoneJsonKeys::AllowedDesktops).toArray()) {
            before.append(desktop.toInt());
        }
        const auto id = QUuid::fromString(layout.value(ZoneJsonKeys::Id).toString());
        if (before.isEmpty() || (picks && applied.value(id) != before)) {
            return false;
        }
        const QList<int> after = LayoutUtils::renumberAllowedDesktopList(before, settingTarget);
        if (after == before) {
            return false;
        }
        layout.insert(ZoneJsonKeys::AllowedDesktops,
                      QJsonArray::fromVariantList(QVariantList(after.cbegin(), after.cend())));
        return true;
    });
    if (changed > 0) {
        Q_EMIT layoutsChanged();
    }
    return changed;
}

bool LayoutRegistry::hasSessionAssignment(const QString& screenId, int virtualDesktop, const QString& activity) const
{
    return m_sessionAssignments.contains(CombinedAssignmentKey{screenId, virtualDesktop, activity});
}

bool LayoutRegistry::sessionLayoutSwitchActive() const
{
    return m_layoutSwitchDepth > 0 && m_sessionOnlyLayoutSwitchProvider && m_sessionOnlyLayoutSwitchProvider();
}

AssignmentEntry LayoutRegistry::seedEntryForWrite(const QString& screenId, int virtualDesktop,
                                                  const QString& activity) const
{
    if (sessionLayoutSwitchActive()) {
        const auto it = m_sessionAssignments.constFind(CombinedAssignmentKey{screenId, virtualDesktop, activity});
        if (it != m_sessionAssignments.constEnd()) {
            return it.value();
        }
    }
    // A wider cascade entry must not bleed its fields into a new narrower
    // entry, so only the rules that pin exactly this tuple seed it. A session
    // write starts from it too: the session entry then carries the fields
    // that a saved write would have kept.
    return RuleHelpers::storedEntry(m_ruleStore->ruleSet().rules(), screenId, virtualDesktop, activity)
        .value_or(AssignmentEntry());
}

bool LayoutRegistry::writeAssignment(const QString& screenId, int virtualDesktop, const QString& activity,
                                     const AssignmentEntry& entry)
{
    if (!sessionLayoutSwitchActive()) {
        // A saved assignment replaces the session switches that would hide it.
        // They go also when the rule does not change, because an identical
        // save must still bring the saved assignment back into force.
        const auto sessionBefore = m_sessionAssignments;
        const auto dropped = dropSessionAssignmentsCovering(screenId, virtualDesktop, activity);
        if (m_undoesRefusedSave) {
            const OwnRuleWrite ownWrite(this);
            QList<PhosphorRules::Rule> rules = m_ruleStore->ruleSet().rules();
            RuleHelpers::assignContext(rules, screenId, virtualDesktop, activity, entry);
            // Also for rules that did not change, because an earlier save can still be missing.
            if (!m_ruleStore->commitAllRules(rules)) {
                m_sessionAssignments = sessionBefore;
                m_wasSaveRefused = true;
                return false;
            }
        } else {
            upsertAssignmentRule(screenId, virtualDesktop, activity, entry);
        }
        announceDroppedSessionAssignments(dropped, screenId, virtualDesktop);
        return true;
    }
    m_sessionAssignments.insert(CombinedAssignmentKey{screenId, virtualDesktop, activity}, entry);
    qCDebug(lcZonesLib) << "Session layout switch: screen=" << screenId << "desktop=" << virtualDesktop
                        << "activity=" << activity << "id=" << entry.activeLayoutId();
    return true;
}

LayoutRegistry::Erased LayoutRegistry::eraseAssignment(const QString& screenId, int virtualDesktop,
                                                       const QString& activity)
{
    if (!sessionLayoutSwitchActive()) {
        // Clearing a saved assignment clears the session switches that cover
        // it too, so the context shows the result of the clear. A clear that
        // removed only a session switch still changed what the context
        // resolves to, so that counts in the result.
        const auto sessionBefore = m_sessionAssignments;
        const auto dropped = dropSessionAssignmentsCovering(screenId, virtualDesktop, activity);
        const Erased erased = removeAssignmentRule(screenId, virtualDesktop, activity);
        if (erased == Erased::Refused) {
            m_sessionAssignments = sessionBefore;
            return erased;
        }
        announceDroppedSessionAssignments(dropped, screenId, virtualDesktop);
        return dropped.isEmpty() ? erased : Erased::Removed;
    }
    // A session switch never changes a saved assignment, so it removes only
    // its own entry. A saved rule of this tuple stays, and the session entry
    // of the wider tuple that the caller writes next hides it.
    return m_sessionAssignments.remove(CombinedAssignmentKey{screenId, virtualDesktop, activity}) ? Erased::Removed
                                                                                                  : Erased::Nothing;
}

const AssignmentEntry* LayoutRegistry::sessionAssignmentFor(const QString& screenId, int virtualDesktop,
                                                            const QString& activity) const
{
    if (m_sessionAssignments.isEmpty()) {
        return nullptr;
    }
    // Most specific first. A key that pins a dimension the context leaves
    // open (desktop 0 or an empty activity) does not apply to it.
    const CombinedAssignmentKey candidates[] = {
        {screenId, virtualDesktop, activity},
        {screenId, virtualDesktop, QString()},
        {screenId, 0, activity},
        {screenId, 0, QString()},
    };
    for (const CombinedAssignmentKey& key : candidates) {
        if ((key.virtualDesktop != 0 && virtualDesktop == 0) || (!key.activity.isEmpty() && activity.isEmpty())) {
            continue;
        }
        const auto it = m_sessionAssignments.constFind(key);
        if (it != m_sessionAssignments.constEnd()) {
            return &it.value();
        }
    }
    return nullptr;
}

std::optional<AssignmentEntry> LayoutRegistry::applySessionAssignment(const QString& screenId, int virtualDesktop,
                                                                      const QString& activity, const ScreenShape& shape,
                                                                      std::optional<AssignmentEntry> rules) const
{
    const AssignmentEntry* session = sessionAssignmentFor(screenId, virtualDesktop, activity);
    if (!session) {
        return rules;
    }
    // The same merge as a saved rule at the top priority: the mode slot
    // always, and each layout slot that the entry fills. A rule leaves a slot
    // empty by having no action for it, so an empty field here leaves the
    // slot to the rules too.
    AssignmentEntry entry =
        rules ? *rules : resolveDefaultAssignmentEntryForContext(screenId, virtualDesktop, activity, shape);
    entry.mode = session->mode;
    if (!session->snappingLayout.isEmpty()) {
        entry.snappingLayout = session->snappingLayout;
    }
    if (!session->tilingAlgorithm.isEmpty()) {
        entry.tilingAlgorithm = session->tilingAlgorithm;
    }
    if (!session->scrollingTemplateLayout.isEmpty()) {
        entry.scrollingTemplateLayout = session->scrollingTemplateLayout;
    }
    return entry;
}

QSet<QPair<QString, int>> LayoutRegistry::dropSessionAssignmentsCovering(const QString& screenId, int virtualDesktop,
                                                                         const QString& activity)
{
    QSet<QPair<QString, int>> dropped;
    for (auto it = m_sessionAssignments.begin(); it != m_sessionAssignments.end();) {
        if (keyCovers(it.key(), screenId, virtualDesktop, activity)) {
            qCDebug(lcZonesLib) << "Saved assignment replaces the session switch of screen=" << it.key().screenId
                                << "desktop=" << it.key().virtualDesktop << "activity=" << it.key().activity;
            dropped.insert(qMakePair(it.key().screenId, it.key().virtualDesktop));
            it = m_sessionAssignments.erase(it);
        } else {
            ++it;
        }
    }
    return dropped;
}

void LayoutRegistry::announceDroppedSessionAssignments(QSet<QPair<QString, int>> dropped,
                                                       const QString& writtenScreenId, int writtenDesktop)
{
    dropped.remove(qMakePair(writtenScreenId, writtenDesktop));
    for (const auto& [sid, desk] : std::as_const(dropped)) {
        emitLayoutAssigned(sid, desk, assignmentIdForScreen(sid, desk, m_currentActivity));
    }
}

QSet<QPair<QString, int>> LayoutRegistry::dropSessionAssignmentsNaming(const QString& layoutId)
{
    // Dropped, not rewritten to the reserved no-layout word as the saved
    // rules are: without its session entry the context goes back to its
    // saved assignment, which is a choice the user made.
    QSet<QPair<QString, int>> affected;
    for (auto it = m_sessionAssignments.begin(); it != m_sessionAssignments.end();) {
        if (it.value().snappingLayout == layoutId || it.value().scrollingTemplateLayout == layoutId) {
            affected.insert(qMakePair(it.key().screenId, it.key().virtualDesktop));
            it = m_sessionAssignments.erase(it);
        } else {
            ++it;
        }
    }
    return affected;
}

AssignmentEntry LayoutRegistry::assignmentWriteSeed(const QString& screenId, int virtualDesktop,
                                                    const QString& activity) const
{
    return seedEntryForWrite(screenId, virtualDesktop, activity);
}

/// The rule fills an assignment slot, or decides if the default layout applies. Of two such rules with one priority,
/// the first one wins.
static bool isOrderedRule(const PhosphorRules::Rule& rule)
{
    return hasAnyAssignmentSlotAction(rule)
        || std::ranges::any_of(rule.actions, [](const PhosphorRules::RuleAction& action) {
               return action.type == PhosphorEngineRules::ActionType::DefaultLayoutAssignment;
           });
}

/// The rule can change the mode or the layout of a context. A rule that turns off a mode does this too, and its place
/// in the list has no effect.
static bool isPlacementRule(const PhosphorRules::Rule& rule)
{
    return isOrderedRule(rule) || std::ranges::any_of(rule.actions, [](const PhosphorRules::RuleAction& action) {
               return action.type == PhosphorEngineRules::ActionType::DisableEngine;
           });
}

QHash<QUuid, PhosphorRules::Rule> LayoutRegistry::placementRulesById() const
{
    QHash<QUuid, PhosphorRules::Rule> rules;
    for (const PhosphorRules::Rule& rule : m_ruleStore->ruleSet().rules()) {
        if (isPlacementRule(rule)) {
            rules.insert(rule.id, rule);
        }
    }
    return rules;
}

QList<QUuid> LayoutRegistry::ruleOrder(const QHash<QUuid, PhosphorRules::Rule>& rules) const
{
    QList<QUuid> order;
    order.reserve(rules.size());
    for (const PhosphorRules::Rule& rule : m_ruleStore->ruleSet().rules()) {
        if (rule.enabled && rules.contains(rule.id) && isOrderedRule(rule)) {
            order.append(rule.id);
        }
    }
    return order;
}

void LayoutRegistry::onRulesChangedForSession()
{
    QHash<QUuid, PhosphorRules::Rule> current = placementRulesById();
    const QHash<QUuid, PhosphorRules::Rule> previous = std::exchange(m_placementRuleSnapshot, current);
    QList<QUuid> order = ruleOrder(current);
    QList<QUuid> previousOrder = std::exchange(m_placementRuleOrder, order);
    // The registry's own writes keep the session layer as their callers
    // decided: a saved assignment already dropped what covers it, and a
    // delete or an autotile flip treats the session entries itself.
    if (m_ownRuleWriteDepth > 0) {
        return;
    }
    QSet<QPair<QString, int>> contexts;
    QSet<QPair<QString, int>> affected;
    // A rule that is off changes nothing.
    const auto noteRule = [this, &contexts, &affected](const PhosphorRules::Rule& rule) {
        if (!rule.enabled) {
            return;
        }
        // A match with another shape gives each screen and each desktop.
        const ContextDims dims = decodeDims(rule.match);
        if (dims.activity.isEmpty() || dims.activity == m_currentActivity) {
            contexts.insert(qMakePair(dims.screenId, dims.virtualDesktop));
        }
        // Only an assignment of a context replaces a session switch. A rule with no screen pin covers no session key:
        // every key names a screen.
        if (dims.screenId.isEmpty() || !rule.match.isContextOnly() || !hasAnyAssignmentSlotAction(rule)) {
            return;
        }
        const auto dropped = dropSessionAssignmentsCovering(dims.screenId, dims.virtualDesktop, dims.activity);
        if (!dropped.isEmpty()) {
            affected.unite(dropped);
            affected.insert(qMakePair(dims.screenId, dims.virtualDesktop));
        }
    };
    // An edit can move a rule to another context, turn it off or take its assignment out, so the old rule counts too.
    for (auto it = current.constBegin(); it != current.constEnd(); ++it) {
        const auto before = previous.constFind(it.key());
        if (before == previous.constEnd()) {
            noteRule(it.value());
        } else if (!(before.value() == it.value())) {
            noteRule(before.value());
            noteRule(it.value());
        }
    }
    for (auto it = previous.constBegin(); it != previous.constEnd(); ++it) {
        if (!current.contains(it.key())) {
            noteRule(it.value());
        }
    }
    // Rules that only change places can change any context.
    const QSet<QUuid> now(order.cbegin(), order.cend());
    const QSet<QUuid> before(previousOrder.cbegin(), previousOrder.cend());
    order.removeIf([&before](const QUuid& id) {
        return !before.contains(id);
    });
    previousOrder.removeIf([&now](const QUuid& id) {
        return !now.contains(id);
    });
    if (order != previousOrder) {
        contexts.insert(qMakePair(QString(), 0));
    }
    // A session switch that ends can be wider than the rule that ends it.
    contexts.unite(affected);
    Q_EMIT outsideRuleEdit(contexts);
    for (const auto& [sid, desk] : std::as_const(affected)) {
        emitLayoutAssigned(sid, desk, assignmentIdForScreen(sid, desk, m_currentActivity));
    }
}

QSet<QPair<QString, int>>
LayoutRegistry::flipSessionAssignmentModes(AssignmentEntry::Mode target,
                                           const std::function<bool(const AssignmentEntry&)>& shouldFlip)
{
    QSet<QPair<QString, int>> affected;
    for (auto it = m_sessionAssignments.begin(); it != m_sessionAssignments.end(); ++it) {
        if (shouldFlip(it.value())) {
            it.value().mode = target;
            affected.insert(qMakePair(it.key().screenId, it.key().virtualDesktop));
        }
    }
    return affected;
}

} // namespace PhosphorZones
