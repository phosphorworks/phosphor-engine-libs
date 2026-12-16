// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulemodel.h"
#include "placementi18n.h"

#include <PhosphorAnimation/ProfilePaths.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorEngineRules/Tags.h>

#include <QByteArray>
#include <QHash>
#include <QStringList>
#include <QVarLengthArray>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

namespace ActionType = PhosphorEngineRules::ActionType;
namespace Tag = PhosphorEngineRules::Tag;
using PhosphorRules::Field;
using PhosphorRules::MatchExpression;
using PhosphorRules::Operator;
using PhosphorRules::Rule;
using PhosphorRules::RuleAction;

/// True if @p actions carry an OverrideAnimation* action (Animation ∩ Effect).
bool hasAnimationAction(const QList<RuleAction>& actions)
{
    const auto& registry = PhosphorRules::ActionRegistry::instance();
    for (const RuleAction& a : actions) {
        if (registry.hasTag(a.type, Tag::Animation) && registry.hasTag(a.type, Tag::Effect)) {
            return true;
        }
    }
    return false;
}

/// True if @p actions carry a context-domain action (layout / engine / disable /
/// lock / gap / overlay): the actions resolved during the windowless context
/// pass, and the kind a Monitor & Layout / per-monitor rule produces. Classify by
/// ActionDomain rather than a single tag so a gap-only or overlay-only context
/// rule (e.g. a per-monitor gap override) is recognized too, not just LayoutEngine.
///
/// A mixed rule that carries BOTH a window-domain action (e.g. a border) and a
/// context-domain action (e.g. a gap) classifies as a context rule, so it lands in
/// the Monitor band rather than Advanced. That is intentional: the migrated
/// per-mode "appearance" rule (border + gap) reads naturally as a Monitor & Layout
/// rule. Its gap slots still resolve by specificity (band-independent), and its
/// border slot resolving at the Monitor band is the desired ordering.
bool hasContextAction(const QList<RuleAction>& actions)
{
    const auto& registry = PhosphorRules::ActionRegistry::instance();
    for (const RuleAction& a : actions) {
        if (registry.domainFor(a) == PhosphorRules::ActionDomain::Context) {
            return true;
        }
    }
    return false;
}

struct ContextFieldFlags
{
    bool pinsActivity = false;
    bool pinsScreen = false;
    bool pinsScreenScoped = false;
};

/// Scans all leaf fields in @p match iteratively to classify context fields.
/// Uses a 32-entry stack buffer and spills to heap storage past 32 nodes.
ContextFieldFlags classifyContextFields(const MatchExpression& match)
{
    ContextFieldFlags flags;
    QVarLengthArray<const MatchExpression*, 32> stack;
    stack.append(&match);
    while (!stack.isEmpty()) {
        const MatchExpression* node = stack.back();
        stack.pop_back();
        if (node->isLeaf()) {
            const Field field = node->predicate().field;
            if (field == Field::Activity) {
                flags.pinsActivity = true;
            } else if (field == Field::ScreenId) {
                flags.pinsScreen = true;
                flags.pinsScreenScoped = true;
            } else if (PhosphorRules::fieldIsContext(field) && field != Field::ColorScheme) {
                flags.pinsScreenScoped = true;
            }
            continue;
        }
        const auto& kids = node->children();
        for (qsizetype i = kids.size() - 1; i >= 0; --i) {
            stack.append(&kids.at(i));
        }
    }
    return flags;
}

/// Counts leaf predicates in @p match iteratively using a 32-entry stack
/// buffer (spilling to heap storage past 32 nodes).
int countMatchLeaves(const MatchExpression& match)
{
    int count = 0;
    QVarLengthArray<const MatchExpression*, 32> stack;
    stack.append(&match);
    while (!stack.isEmpty()) {
        const MatchExpression* node = stack.back();
        stack.pop_back();
        if (node->isLeaf()) {
            ++count;
            continue;
        }
        const auto& kids = node->children();
        for (qsizetype i = kids.size() - 1; i >= 0; --i) {
            stack.append(&kids.at(i));
        }
    }
    return count;
}

/// Appends each non-empty ScreenId leaf value in @p match to @p out in
/// pre-order. Uses a 32-entry stack buffer and spills to heap storage past 32
/// nodes. Only scalar Equals leaves outside a `none` group pin a monitor.
void collectScreenIds(const MatchExpression& match, QStringList& out)
{
    QVarLengthArray<const MatchExpression*, 32> stack;
    stack.append(&match);
    while (!stack.isEmpty()) {
        const MatchExpression* node = stack.back();
        stack.pop_back();
        if (node->isLeaf()) {
            const auto& predicate = node->predicate();
            if (predicate.field == Field::ScreenId && predicate.op == Operator::Equals) {
                const QString value = predicate.value.toString();
                if (!value.isEmpty()) {
                    out.append(value);
                }
            }
            continue;
        }
        if (node->kind() == MatchExpression::Kind::None) {
            continue;
        }
        const auto& kids = node->children();
        for (qsizetype i = kids.size() - 1; i >= 0; --i) {
            stack.append(&kids.at(i));
        }
    }
}

/// True if @p match is a flat AND of leaf predicates (or a bare leaf, or the
/// empty catch-all). A specialized section can edit exactly this shape;
/// anything deeper graduates to Advanced.
bool matchIsSimpleConjunction(const MatchExpression& match)
{
    if (match.isLeaf()) {
        return true;
    }
    if (match.kind() != MatchExpression::Kind::All) {
        return false;
    }
    for (const MatchExpression& child : match.children()) {
        if (!child.isLeaf()) {
            return false;
        }
    }
    return true;
}

// True when a rule carries only context-domain actions (e.g. gaps). For such a
// rule a catch-all match means "every context" rather than "any window", so the
// summary reads "Everywhere" instead of the window-oriented "Any window".
bool ruleActionsAreContextOnly(const QList<RuleAction>& actions)
{
    if (actions.isEmpty()) {
        return false;
    }
    const PhosphorRules::ActionRegistry& registry = PhosphorRules::ActionRegistry::instance();
    for (const RuleAction& action : actions) {
        if (registry.domainFor(action) != PhosphorRules::ActionDomain::Context) {
            return false;
        }
    }
    return true;
}

/// How many of @p rule's actions name an animation event no rule can drive.
///
/// A rule's animation action is resolved through the rule evaluator, which
/// needs a window to match against. On an event the compositor resolves
/// windowless the resolvers short-circuit before the evaluator runs, so such an
/// action is stored, listed, and never consulted. The rule editor's picker no
/// longer OFFERS those events, so a rule can only carry one if it was authored
/// before that filter existed or by hand.
///
/// The three action types are spelled out rather than tested as "carries an
/// event param", because a future action could carry an event for some other
/// purpose. That is the same reasoning InertAnimationEventChip.qml gives for its own
/// list. An event this build does not know is NOT counted: that is not "not per
/// window", it is not an event, and the editor renders it as missing instead.
int inertAnimationActionCount(const Rule& rule)
{
    int count = 0;
    bool loadedKnown = false;
    QStringList known;
    for (const RuleAction& action : rule.actions) {
        if (action.type != ActionType::OverrideAnimationShader && action.type != ActionType::OverrideAnimationTiming
            && action.type != ActionType::OverrideAnimationCurve) {
            continue;
        }
        const QString event = action.params.value(PhosphorEngineRules::ActionParam::Event).toString();
        if (event.isEmpty()) {
            continue;
        }
        if (!loadedKnown) {
            known = PhosphorAnimation::ProfilePaths::allBuiltInPaths();
            loadedKnown = true;
        }
        if (!known.contains(event)) {
            continue;
        }
        if (!PhosphorAnimation::ProfilePaths::eventPathResolvesPerWindow(event)) {
            ++count;
        }
    }
    return count;
}

} // namespace

RuleModel::RuleRowHot RuleModel::buildRowHot(const Rule& rule)
{
    RuleRowHot hot;
    hot.idString = rule.id.toString();
    hot.section = sectionFor(rule);
    hot.conditionCount = countMatchLeaves(rule.match);
    hot.validationIssueCount = static_cast<int>(rule.validationIssues().size());
    hot.inertAnimationActionCount = inertAnimationActionCount(rule);
    hot.isComposite = !matchIsSimpleConjunction(rule.match);
    hot.actionsContextOnly = ruleActionsAreContextOnly(rule.actions);
    return hot;
}

void RuleModel::ensureHotCacheCurrent() const
{
    const quint64 actionRev = PhosphorRules::ActionRegistry::instance().revision();
    const quint64 fieldRev = PhosphorRules::FieldRegistry::instance().revision();
    if (m_hot.size() == static_cast<std::size_t>(m_rules.size()) && m_cachedActionRevision == actionRev
        && m_cachedFieldRevision == fieldRev) {
        return;
    }
    m_hot.resize(static_cast<std::size_t>(m_rules.size()));
    for (int i = 0; i < m_rules.size(); ++i) {
        m_hot[static_cast<std::size_t>(i)] = buildRowHot(m_rules.at(i));
    }
    m_cachedActionRevision = actionRev;
    m_cachedFieldRevision = fieldRev;
}

void RuleModel::rebuildRowIndex()
{
    m_rowById.clear();
    m_rowById.reserve(m_rules.size());
    for (int i = 0; i < m_rules.size(); ++i) {
        const QUuid& id = m_rules.at(i).id;
        if (!m_rowById.contains(id)) {
            m_rowById.insert(id, i);
        }
    }
}

RuleModel::RuleModel(QObject* parent)
    : QAbstractListModel(parent)
{
}

int RuleModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_rules.size();
}

QHash<int, QByteArray> RuleModel::roleNames() const
{
    static const QHash<int, QByteArray> kRoleNames = {
        {IdRole, QByteArrayLiteral("ruleId")},
        {NameRole, QByteArrayLiteral("name")},
        {EnabledRole, QByteArrayLiteral("enabled")},
        {PriorityRole, QByteArrayLiteral("priority")},
        {SectionRole, QByteArrayLiteral("section")},
        {MatchSummaryRole, QByteArrayLiteral("matchSummary")},
        {ActionSummaryRole, QByteArrayLiteral("actionSummary")},
        {ConditionCountRole, QByteArrayLiteral("conditionCount")},
        {ActionCountRole, QByteArrayLiteral("actionCount")},
        {IsCompositeRole, QByteArrayLiteral("isComposite")},
        {ScreenIdsRole, QByteArrayLiteral("screenIds")},
        {ValidationIssueCountRole, QByteArrayLiteral("validationIssueCount")},
        {InertAnimationActionCountRole, QByteArrayLiteral("inertAnimationActionCount")},
        {ManagedRole, QByteArrayLiteral("managed")},
    };
    return kRoleNames;
}

QVariant RuleModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rules.size()) {
        return {};
    }
    const int row = index.row();
    const Rule& rule = m_rules.at(row);
    switch (role) {
    case IdRole:
        ensureHotCacheCurrent();
        return m_hot[static_cast<std::size_t>(row)].idString;
    case NameRole:
        return displayName(rule);
    case EnabledRole:
        return rule.enabled;
    case PriorityRole:
        return rule.priority;
    case SectionRole:
        ensureHotCacheCurrent();
        return QVariant::fromValue(m_hot[static_cast<std::size_t>(row)].section);
    case MatchSummaryRole:
        // A catch-all rule whose actions are all context-domain (gaps) applies to
        // every context, not "any window". Label it accordingly.
        ensureHotCacheCurrent();
        if (rule.match.isCatchAll() && m_hot[static_cast<std::size_t>(row)].actionsContextOnly) {
            return PlacementI18n::tr("Everywhere");
        }
        return matchSummary(rule.match);
    case ActionSummaryRole:
        return actionSummary(rule.actions);
    case ConditionCountRole:
        ensureHotCacheCurrent();
        return m_hot[static_cast<std::size_t>(row)].conditionCount;
    case ActionCountRole:
        return rule.actions.size();
    case IsCompositeRole:
        ensureHotCacheCurrent();
        return m_hot[static_cast<std::size_t>(row)].isComposite;
    case ScreenIdsRole:
        return screenIdsOf(rule.match);
    case ValidationIssueCountRole:
        ensureHotCacheCurrent();
        return m_hot[static_cast<std::size_t>(row)].validationIssueCount;
    case InertAnimationActionCountRole:
        ensureHotCacheCurrent();
        return m_hot[static_cast<std::size_t>(row)].inertAnimationActionCount;
    case ManagedRole:
        return rule.managed;
    default:
        return {};
    }
}

void RuleModel::setRules(const QList<Rule>& rules)
{
    beginResetModel();
    m_rules = rules;
    rebuildRowIndex();
    m_hot.clear();
    m_hot.reserve(static_cast<std::size_t>(m_rules.size()));
    for (const Rule& rule : std::as_const(m_rules)) {
        m_hot.push_back(buildRowHot(rule));
    }
    m_cachedActionRevision = PhosphorRules::ActionRegistry::instance().revision();
    m_cachedFieldRevision = PhosphorRules::FieldRegistry::instance().revision();
    endResetModel();
    Q_EMIT countChanged();
}

Rule RuleModel::ruleById(const QUuid& id) const
{
    const int row = indexOf(id);
    return row < 0 ? Rule{} : m_rules.at(row);
}

bool RuleModel::contains(const QUuid& id) const
{
    return indexOf(id) >= 0;
}

int RuleModel::indexOf(const QUuid& id) const
{
    const auto it = m_rowById.constFind(id);
    return it != m_rowById.constEnd() ? it.value() : -1;
}

bool RuleModel::addRule(const Rule& rule)
{
    if (rule.id.isNull() || !rule.isValid() || contains(rule.id)) {
        return false;
    }
    ensureHotCacheCurrent();
    const int row = m_rules.size();
    beginInsertRows(QModelIndex(), row, row);
    m_rules.append(rule);
    m_hot.push_back(buildRowHot(rule));
    m_rowById.insert(rule.id, row);
    endInsertRows();
    Q_EMIT countChanged();
    return true;
}

bool RuleModel::addRuleAt(const Rule& rule, int insertIndex)
{
    if (rule.id.isNull() || !rule.isValid() || contains(rule.id)) {
        return false;
    }
    ensureHotCacheCurrent();
    const qsizetype clampedRow = std::clamp(static_cast<qsizetype>(insertIndex), qsizetype{0}, m_rules.size());
    const int row = static_cast<int>(clampedRow);
    beginInsertRows(QModelIndex(), row, row);
    m_rules.insert(row, rule);
    m_hot.insert(m_hot.begin() + row, buildRowHot(rule));
    for (int i = row; i < m_rules.size(); ++i) {
        m_rowById.insert(m_rules.at(i).id, i);
    }
    endInsertRows();
    Q_EMIT countChanged();
    return true;
}

RuleModel::UpdateResult RuleModel::updateRule(const Rule& rule)
{
    const int row = indexOf(rule.id);
    if (row < 0 || !rule.isValid()) {
        return UpdateResult::NotFound;
    }
    if (m_rules.at(row) == rule) {
        return UpdateResult::Unchanged; // no-op, so the caller must not dirty the page
    }
    ensureHotCacheCurrent();
    const Section before = m_hot[static_cast<std::size_t>(row)].section;
    m_rules[row] = rule;
    m_hot[static_cast<std::size_t>(row)] = buildRowHot(rule);
    const Section after = m_hot[static_cast<std::size_t>(row)].section;
    const QModelIndex idx = index(row, 0);
    Q_EMIT dataChanged(idx, idx);
    if (after != before) {
        Q_EMIT ruleSectionChanged();
        return UpdateResult::AppliedSectionChanged;
    }
    return UpdateResult::Applied;
}

bool RuleModel::removeRule(const QUuid& id)
{
    const int row = indexOf(id);
    if (row < 0) {
        return false;
    }
    if (m_rules.at(row).managed) {
        return false;
    }
    ensureHotCacheCurrent();
    beginRemoveRows(QModelIndex(), row, row);
    m_rules.removeAt(row);
    m_hot.erase(m_hot.begin() + row);
    rebuildRowIndex();
    endRemoveRows();
    Q_EMIT countChanged();
    return true;
}

bool RuleModel::moveRule(const QUuid& id, const QUuid& beforeId)
{
    const int from = indexOf(id);
    if (from < 0) {
        return false;
    }
    if (m_rules.at(from).managed) {
        return false;
    }
    int dest = beforeId.isNull() ? m_rules.size() : indexOf(beforeId);
    if (dest < 0) {
        dest = m_rules.size();
    }
    if (dest == from || dest == from + 1) {
        return true;
    }
    ensureHotCacheCurrent();
    if (!beginMoveRows(QModelIndex(), from, from, QModelIndex(), dest)) {
        return false;
    }
    const Rule moved = m_rules.takeAt(from);
    RuleRowHot movedHot = std::move(m_hot[static_cast<std::size_t>(from)]);
    m_hot.erase(m_hot.begin() + from);
    const int insertAt = dest > from ? dest - 1 : dest;
    m_rules.insert(insertAt, moved);
    m_hot.insert(m_hot.begin() + insertAt, std::move(movedHot));
    const int lo = std::min(from, insertAt);
    const int hi = std::max(from, insertAt);
    for (int i = lo; i <= hi; ++i) {
        m_rowById.insert(m_rules.at(i).id, i);
    }
    endMoveRows();
    return true;
}

void RuleModel::setPriorities(const QList<int>& priorities)
{
    if (priorities.size() != m_rules.size() || m_rules.isEmpty()) {
        return;
    }
    // Compute the narrowest [firstChanged..lastChanged] range that covers
    // every actually-modified row, then emit one dataChanged over that range.
    // A no-op call (no priorities differ) skips the emit entirely.
    int firstChanged = -1;
    int lastChanged = -1;
    for (int i = 0; i < m_rules.size(); ++i) {
        if (m_rules[i].priority != priorities.at(i)) {
            m_rules[i].priority = priorities.at(i);
            if (firstChanged < 0) {
                firstChanged = i;
            }
            lastChanged = i;
        }
    }
    if (firstChanged < 0) {
        return;
    }
    Q_EMIT dataChanged(index(firstChanged, 0), index(lastChanged, 0), {PriorityRole});
}

RuleModel::Section RuleModel::sectionFor(const Rule& rule)
{
    // App-managed baseline rules (the seeded Default borders / title bars / gaps)
    // are System rules, grouped apart from user-authored ones regardless of
    // their match/actions.
    if (rule.managed) {
        return Section::System;
    }

    // Animation actions are decisive. A rule that touches an animation slot
    // belongs to the Animations group regardless of its match shape.
    if (hasAnimationAction(rule.actions)) {
        // A composite match a section cannot represent still graduates.
        return matchIsSimpleConjunction(rule.match) ? Section::Animation : Section::Advanced;
    }

    const bool simple = matchIsSimpleConjunction(rule.match);
    if (!simple) {
        return Section::Advanced; // composite: only Advanced can edit it
    }

    if (rule.match.isContextOnly()) {
        // Context-only rule. If it pins an Activity, the chip filter wants
        // it under Activity; otherwise it is a Monitor & Layout rule.
        if (!hasContextAction(rule.actions)) {
            return Section::Advanced; // context match but non-context action
        }
        const ContextFieldFlags flags = classifyContextFields(rule.match);
        // A rule pinned to an Activity but no monitor reads naturally as an
        // Activity rule; a monitor-pinned one is Monitor & Layout.
        if (flags.pinsActivity && !flags.pinsScreen) {
            return Section::Activity;
        }
        return flags.pinsScreenScoped ? Section::Monitor : Section::Advanced;
    }

    // Window-property match with no animation action: Applications. The
    // section is the per-window one, not only rules that name an app: a match
    // on window state (the zone a window sits in, whether it is snapped,
    // floating or maximized) lands here too. The section also seeds where a
    // new rule is inserted (RuleController::bandSeededInsertIndex), and the
    // Application band keeps a state-only rule below the Advanced rules a
    // user ordered by hand instead of putting it on top of them.
    return Section::Application;
}

int RuleModel::conditionCount(const MatchExpression& match)
{
    return countMatchLeaves(match);
}

QStringList RuleModel::screenIdsOf(const MatchExpression& match)
{
    QStringList out;
    collectScreenIds(match, out);
    return out;
}

void RuleModel::setScreenLabelLookup(LabelLookup fn)
{
    // Setters are install-once: the controller installs the closure during
    // construction. Re-emitting dataChanged here would force a full-row
    // rebind on every install, but the closures already read live state via
    // their captured `this`, so re-installing is redundant. Callers route
    // upstream change notifications through `refreshLabels()` instead, which
    // emits a single dataChanged covering every label-derived role.
    m_screenLookup = std::move(fn);
}

void RuleModel::setActivityLabelLookup(LabelLookup fn)
{
    m_activityLookup = std::move(fn);
}

void RuleModel::setZoneLabelLookup(LabelLookup fn)
{
    m_zoneLookup = std::move(fn);
}

void RuleModel::setVirtualDesktopLabelLookup(LabelLookup fn)
{
    m_virtualDesktopLookup = std::move(fn);
}

void RuleModel::setWorkspaceLabelLookup(LabelLookup fn)
{
    m_workspaceLookup = std::move(fn);
}

void RuleModel::setSnappingLayoutLabelLookup(LabelLookup fn)
{
    m_snappingLayoutLookup = std::move(fn);
}

void RuleModel::setTilingAlgorithmLabelLookup(LabelLookup fn)
{
    m_tilingAlgorithmLookup = std::move(fn);
}

void RuleModel::setShaderEffectLabelLookup(LabelLookup fn)
{
    m_shaderEffectLookup = std::move(fn);
}

void RuleModel::setAnimationEventLabelLookup(LabelLookup fn)
{
    m_animationEventLookup = std::move(fn);
}

void RuleModel::setDecorationPackLabelLookup(LabelLookup fn)
{
    m_decorationPackLookup = std::move(fn);
}

void RuleModel::setOverlayShaderLabelLookup(LabelLookup fn)
{
    m_overlayShaderLookup = std::move(fn);
}

void RuleModel::setCurveLabelLookup(LabelLookup fn)
{
    m_curveLookup = std::move(fn);
}

void RuleModel::refreshLabels()
{
    if (m_rules.isEmpty()) {
        return;
    }
    // One dataChanged covering every role whose value derives from a label
    // lookup. Coalesces the three-signal cascade (screens/activities/layouts
    // change) that previously ran nine separate emits.
    const QModelIndex top = index(0);
    const QModelIndex bottom = index(m_rules.size() - 1);
    Q_EMIT dataChanged(top, bottom, {NameRole, MatchSummaryRole, ActionSummaryRole});
}

QString RuleModel::displayName(const PhosphorRules::Rule& rule) const
{
    // A rule whose stored name matches the auto-stamped form is treated as
    // "no name" so the row's title falls back to the (lookup-resolved) match
    // summary. Without this, every legacy context rule shows raw connector
    // strings and activity UUIDs as its primary label.
    if (rule.name.isEmpty() || !rule.match.isContextOnly()) {
        return rule.name;
    }
    QString screenId;
    int virtualDesktop = 0;
    QString activity;
    PhosphorEngineRules::ContextRuleBridge::contextDimsOf(rule.match, screenId, virtualDesktop, activity);
    if (rule.name == PhosphorEngineRules::ContextRuleBridge::contextRuleName(screenId, virtualDesktop, activity)) {
        return QString();
    }
    return rule.name;
}

QString RuleModel::titleFor(const PhosphorRules::Rule& rule) const
{
    const QString name = displayName(rule);
    if (!name.isEmpty()) {
        return name;
    }
    // Mirror MatchSummaryRole's special case so a context-only catch-all
    // reads "Everywhere" here too, not "Any window".
    if (rule.match.isCatchAll() && ruleActionsAreContextOnly(rule.actions)) {
        return PlacementI18n::tr("Everywhere");
    }
    return matchSummary(rule.match);
}

} // namespace PhosphorPlacementSettings
