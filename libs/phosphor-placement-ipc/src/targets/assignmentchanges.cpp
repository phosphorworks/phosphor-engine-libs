// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "assignmentchanges.h"

#include "placementreads.h"
#include "placementwrites.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngineRuntime/AutotileService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QJsonObject>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorZones::AssignmentEntry;
using PhosphorZones::LayoutRegistry;
using AssignmentUpdate = LayoutRegistry::AssignmentUpdate;
using QuickSlotEdit = LayoutRegistry::QuickSlotEdit;

namespace {

constexpr QLatin1StringView kScreen("screen");
constexpr QLatin1StringView kDesktop("desktop");
constexpr QLatin1StringView kActivity("activity");
constexpr QLatin1StringView kMode("mode");
constexpr QLatin1StringView kLayout("layout");
constexpr QLatin1StringView kTemplate("template");
constexpr QLatin1StringView kSlot("slot");
constexpr QLatin1StringView kClear("clear");
constexpr QLatin1StringView kNone("none");

/// A fault without its index.
std::unexpected<ListFault> fault(QLatin1StringView path, const QString& message)
{
    return std::unexpected(ListFault{.message = message, .path = QString(path)});
}

/// Refuses a member that is not in @p known, which can be a wrong spelling.
std::expected<void, ListFault> checkMembers(const QJsonObject& change, std::initializer_list<QLatin1StringView> known)
{
    for (auto it = change.begin(); it != change.end(); ++it) {
        if (std::find(known.begin(), known.end(), it.key()) == known.end()) {
            return std::unexpected(
                ListFault{.message = QStringLiteral("no member '%1' here").arg(it.key()), .path = it.key()});
        }
    }
    return {};
}

std::expected<bool, ListFault> readClear(const QJsonObject& change)
{
    const QJsonValue value = change.value(kClear);
    if (!value.isUndefined() && !value.isBool()) {
        return fault(kClear, QStringLiteral("'clear' is not a bool"));
    }
    return value.toBool();
}

std::expected<AssignmentEntry::Mode, ListFault> readMode(const QJsonObject& change)
{
    const std::optional<AssignmentEntry::Mode> mode = modeFromName(change.value(kMode).toString());
    if (!mode) {
        return fault(kMode, QStringLiteral("'mode' is not `snapping`, `tiling` or `scrolling`"));
    }
    return *mode;
}

/// The ID as the engine stores it for the mode, or nothing when no such layout exists.
std::optional<QString> knownLayout(const EngineRuntime& engine, AssignmentEntry::Mode mode, const QString& id)
{
    if (mode == AssignmentEntry::Autotile) {
        if (!PhosphorLayout::LayoutId::isAutotile(id)) {
            return std::nullopt;
        }
        const QString algorithm = PhosphorLayout::LayoutId::extractAlgorithmId(id);
        return engine.autotileService()->availableAlgorithms().contains(algorithm) ? std::optional(algorithm)
                                                                                   : std::nullopt;
    }
    const QUuid uuid = QUuid::fromString(id);
    const LayoutRegistry* const layouts = engine.layoutManager();
    const bool exists = !uuid.isNull()
        && (mode == AssignmentEntry::Scrolling
                ? layouts->scrollingTemplateStore() && layouts->scrollingTemplateStore()->contains(uuid)
                : layouts->layoutById(uuid) != nullptr);
    return exists ? std::optional(uuid.toString()) : std::nullopt;
}

/// Where the entry has the layout of its mode.
QString& layoutOf(AssignmentEntry& entry)
{
    switch (entry.mode) {
    case AssignmentEntry::Autotile:
        return entry.tilingAlgorithm;
    case AssignmentEntry::Scrolling:
        return entry.scrollingTemplateLayout;
    case AssignmentEntry::Snapping:
        break;
    }
    return entry.snappingLayout;
}

/// What a write to the context starts from, so that the other modes keep their layouts.
AssignmentEntry seedOf(const LayoutRegistry& layouts, const AssignmentUpdate& context, bool sessionOnly)
{
    if (sessionOnly) {
        const auto& session = layouts.sessionAssignments();
        const auto it = session.constFind({context.screenId, context.virtualDesktop, context.activity});
        if (it != session.cend()) {
            return it.value();
        }
    }
    return layouts.exactContextEntry(context.screenId, context.virtualDesktop, context.activity);
}

/// The context of the change, without its entry.
std::expected<AssignmentUpdate, ListFault> readContext(const EngineRuntime& engine, const QJsonObject& change)
{
    const QJsonValue desktop = change.value(kDesktop);
    const QJsonValue activity = change.value(kActivity);
    AssignmentUpdate context;
    context.screenId = change.value(kScreen).toString();
    if (context.screenId.isEmpty()) {
        return fault(kScreen, QStringLiteral("'screen' is not the ID of a screen"));
    }
    if (!desktop.isUndefined()) {
        context.virtualDesktop = desktop.toInt(-1);
        if (context.virtualDesktop < 1) {
            return fault(kDesktop, QStringLiteral("'desktop' is not a number from 1"));
        }
    }
    if (!activity.isUndefined()) {
        context.activity = activity.toString();
        if (context.activity.isEmpty()) {
            return fault(kActivity, QStringLiteral("'activity' is not the ID of an activity"));
        }
    }
    const LayoutRegistry& layouts = *engine.layoutManager();
    if (layouts.hasExplicitAssignment(context.screenId, context.virtualDesktop, context.activity)
        || layouts.hasSessionAssignment(context.screenId, context.virtualDesktop, context.activity)) {
        return context;
    }
    // A part uses the assignment of its monitor when it has none.
    const QStringList screens = engine.screenManager()->effectiveScreenIds();
    if (std::none_of(screens.cbegin(), screens.cend(), [&context](const QString& screen) {
            return screen == context.screenId
                || PhosphorIdentity::VirtualScreenId::extractPhysicalId(screen) == context.screenId;
        })) {
        return fault(kScreen, QStringLiteral("no screen '%1'").arg(context.screenId));
    }
    const PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine.virtualDesktopManager();
    if (context.virtualDesktop > (desktops ? std::max(1, desktops->desktopCount()) : 1)) {
        return fault(kDesktop, QStringLiteral("no desktop %1").arg(context.virtualDesktop));
    }
    const PhosphorWorkspaces::ActivityManager* const activities = engine.activityManager();
    if (!context.activity.isEmpty() && !(activities && activities->activities().contains(context.activity))) {
        return fault(kActivity, QStringLiteral("no activity '%1'").arg(context.activity));
    }
    return context;
}

std::expected<AssignmentUpdate, ListFault> readAssignment(const EngineRuntime& engine, const QJsonObject& change,
                                                          bool sessionOnly)
{
    const std::expected<bool, ListFault> clear = readClear(change);
    if (!clear) {
        return std::unexpected(clear.error());
    }
    const auto members = *clear
        ? checkMembers(change, {kScreen, kDesktop, kActivity, kClear})
        : checkMembers(change, {kScreen, kDesktop, kActivity, kClear, kMode, kLayout, kTemplate});
    if (!members) {
        return std::unexpected(members.error());
    }
    std::expected<AssignmentUpdate, ListFault> update = readContext(engine, change);
    if (!update || *clear) {
        if (update) {
            update->isCleared = true;
        }
        return update;
    }
    const std::expected<AssignmentEntry::Mode, ListFault> mode = readMode(change);
    if (!mode) {
        return std::unexpected(mode.error());
    }
    const bool scrolls = *mode == AssignmentEntry::Scrolling;
    const QLatin1StringView member = scrolls ? kTemplate : kLayout;
    const QLatin1StringView other = scrolls ? kLayout : kTemplate;
    if (change.contains(other)) {
        return fault(other, QStringLiteral("the mode '%1' has no '%2'").arg(modeName(*mode), other));
    }
    // Without a layout, the context uses the one of a wider assignment for the
    // same mode, or the default one.
    QString layout;
    if (const QJsonValue value = change.value(member); !value.isUndefined()) {
        const QString id = value.toString();
        const std::optional<QString> known = id == kNone ? std::optional(id) : knownLayout(engine, *mode, id);
        if (!known) {
            return fault(member, QStringLiteral("no %1 '%2' for the mode '%3'").arg(member, id, modeName(*mode)));
        }
        layout = *known;
    }
    update->entry = seedOf(*engine.layoutManager(), *update, sessionOnly);
    update->entry.mode = *mode;
    layoutOf(update->entry) = layout;
    return update;
}

std::expected<QuickSlotEdit, ListFault> readSlot(const EngineRuntime& engine, const QJsonObject& change)
{
    const std::expected<bool, ListFault> clear = readClear(change);
    if (!clear) {
        return std::unexpected(clear.error());
    }
    const auto members =
        *clear ? checkMembers(change, {kMode, kSlot, kClear}) : checkMembers(change, {kMode, kSlot, kClear, kLayout});
    if (!members) {
        return std::unexpected(members.error());
    }
    const std::expected<AssignmentEntry::Mode, ListFault> mode = readMode(change);
    if (!mode) {
        return std::unexpected(mode.error());
    }
    const int slot = change.value(kSlot).toInt();
    if (slot < 1 || slot > LayoutRegistry::QuickSlotCount) {
        return fault(kSlot, QStringLiteral("'slot' is not a number from 1 to %1").arg(LayoutRegistry::QuickSlotCount));
    }
    if (*clear) {
        return QuickSlotEdit{.mode = *mode, .slot = slot, .layoutId = {}};
    }
    const QString id = change.value(kLayout).toString();
    const std::optional<QString> known = knownLayout(engine, *mode, id);
    if (!known) {
        return fault(kLayout, QStringLiteral("no layout '%1' for the mode '%2'").arg(id, modeName(*mode)));
    }
    return QuickSlotEdit{
        .mode = *mode,
        .slot = slot,
        .layoutId = *mode == AssignmentEntry::Autotile ? PhosphorLayout::LayoutId::makeAutotileId(*known) : *known};
}

/// Reads each change with @p read. @p isSame finds two changes of the same thing,
/// of which only one could win.
template<typename Change, typename Read, typename IsSame>
std::expected<QList<Change>, ListFault> readList(const QJsonArray& changes, Read read, IsSame isSame)
{
    QList<Change> result;
    result.reserve(changes.size());
    for (qsizetype i = 0; i < changes.size(); ++i) {
        const int index = static_cast<int>(i);
        const QJsonValue value = changes.at(i);
        if (!value.isObject()) {
            return std::unexpected(ListFault{.message = QStringLiteral("a change is an object"), .index = index});
        }
        std::expected<Change, ListFault> change = read(value.toObject());
        if (!change) {
            ListFault wrong = std::move(change).error();
            wrong.index = index;
            return std::unexpected(std::move(wrong));
        }
        if (std::any_of(result.cbegin(), result.cend(), [&](const Change& before) {
                return isSame(before, *change);
            })) {
            return std::unexpected(
                ListFault{.message = QStringLiteral("an earlier change is for the same place"), .index = index});
        }
        result.append(*std::move(change));
    }
    return result;
}

} // namespace

std::optional<AssignmentEntry::Mode> modeFromName(const QString& name)
{
    for (const AssignmentEntry::Mode mode :
         {AssignmentEntry::Snapping, AssignmentEntry::Autotile, AssignmentEntry::Scrolling}) {
        if (modeName(mode) == name) {
            return mode;
        }
    }
    return std::nullopt;
}

std::expected<QList<AssignmentUpdate>, ListFault> readAssignmentChanges(const EngineRuntime& engine,
                                                                        const QJsonArray& changes, bool sessionOnly)
{
    // The entries start from the rules, so a repaired file is read before them.
    engine.layoutManager()->rereadRulesAfterFailure();
    return readList<AssignmentUpdate>(
        changes,
        [&](const QJsonObject& change) {
            return readAssignment(engine, change, sessionOnly);
        },
        [](const AssignmentUpdate& a, const AssignmentUpdate& b) {
            return a.screenId == b.screenId && a.virtualDesktop == b.virtualDesktop && a.activity == b.activity;
        });
}

std::expected<QList<QuickSlotEdit>, ListFault> readSlotChanges(const EngineRuntime& engine, const QJsonArray& changes)
{
    engine.layoutManager()->rereadQuickLayoutsAfterFailure();
    return readList<QuickSlotEdit>(
        changes,
        [&](const QJsonObject& change) {
            return readSlot(engine, change);
        },
        [](const QuickSlotEdit& a, const QuickSlotEdit& b) {
            return a.mode == b.mode && a.slot == b.slot;
        });
}

Outcome<void> applySlot(const EngineRuntime& engine, AssignmentEntry::Mode mode, int slot, const QString& screen)
{
    const LayoutRegistry& layouts = *engine.layoutManager();
    const QString id = layouts.quickLayoutSlots(mode).value(slot);
    if (id.isEmpty()) {
        return std::unexpected(Refusal{
            .code = QString(Error::EmptySlot),
            .message = QStringLiteral("the number %1 has no layout for the mode '%2'").arg(slot).arg(modeName(mode))});
    }
    const auto refused = [](const QString& message, const QString& reason) {
        return std::unexpected(Refusal{.code = QString(Error::Refused), .message = message, .reason = reason});
    };
    const std::optional<QString> layout = knownLayout(engine, mode, id);
    if (!layout) {
        return refused(QStringLiteral("the layout '%1' of the number %2 is gone").arg(id).arg(slot),
                       QStringLiteral("no_layout"));
    }
    if (!isModeOn(engine, screen, mode)) {
        return refused(QStringLiteral("the user turned the mode '%1' on '%2' off").arg(modeName(mode), screen),
                       QStringLiteral("mode_disabled"));
    }
    const PhosphorContext::ContextResolver* const contexts = engine.contextResolver();
    if (contexts->isLocked(contexts->handleFor(screen))) {
        return refused(QStringLiteral("the user locked the layout of '%1'").arg(screen), QStringLiteral("locked"));
    }
    const bool sessionOnly = engine.settings()->sessionOnlyLayoutSwitches();
    if (!sessionOnly) {
        engine.layoutManager()->rereadRulesAfterFailure();
    }
    AssignmentUpdate update;
    update.screenId = screen;
    update.virtualDesktop = currentDesktop(engine, screen);
    update.activity = layouts.currentActivity();
    update.entry = seedOf(layouts, update, sessionOnly);
    update.entry.mode = mode;
    layoutOf(update.entry) = *layout;
    if (!engine.layoutService()->applyAssignmentUpdates({update}, sessionOnly)) {
        return std::unexpected(Refusal{.code = QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                                       .message = QStringLiteral("the rules were not written")});
    }
    return {};
}

} // namespace PhosphorPlacementIpc
