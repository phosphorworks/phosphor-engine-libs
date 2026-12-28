// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "assignmentstarget.h"

#include "assignmentchanges.h"
#include "placementreads.h"
#include "placementwrites.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>

#include <QJsonDocument>

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngine::WindowRegistry;
using PhosphorEngineRuntime::LayoutService;
using PhosphorEngineRuntime::TilingService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorScreens::ScreenManager;
using PhosphorWorkspaces::VirtualDesktopManager;
using PhosphorZones::AssignmentEntry;
using PhosphorZones::LayoutRegistry;

namespace {

/// The ID of the algorithm in the target `layouts`.
QString algorithmLayout(const QString& algorithm)
{
    return algorithm.isEmpty() || algorithm == PhosphorZones::NoTilingAlgorithm
        ? algorithm
        : PhosphorLayout::LayoutId::makeAutotileId(algorithm);
}

AssignmentInfo toInfo(const AssignmentEntry& entry, const QString& screen, int desktop, const QString& activity,
                      QLatin1StringView source)
{
    AssignmentInfo info{.screen = screen,
                        .desktop = desktop,
                        .activity = activity,
                        .mode = modeName(entry.mode),
                        .layout = {},
                        .templateId = {},
                        .source = QString(source)};
    if (entry.mode == AssignmentEntry::Snapping) {
        info.layout = entry.snappingLayout;
    } else if (entry.mode == AssignmentEntry::Autotile) {
        info.layout = algorithmLayout(entry.tilingAlgorithm);
    } else {
        info.templateId = entry.scrollingTemplateLayout;
    }
    return info;
}

} // namespace

AssignmentsTarget::AssignmentsTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
    , m_known(contents())
    , m_knownSlots(slotLists())
    , m_knownTileCounts(tileCounts())
{
    const auto watchFor = [this](auto* sender, auto signal) {
        watch(sender, signal, [this] {
            m_isChanged = true;
            m_areSlotsChanged = true;
            startTimer();
        });
    };
    LayoutService* const service = engine()->layoutService();
    watchFor(service, &LayoutService::screenStatesChanged);
    watchFor(service, &LayoutService::assignmentChangesApplied);
    watchFor(service, &LayoutService::quickLayoutSlotsChanged);
    // The default layout of a screen can be another one.
    watchFor(service, &LayoutService::layoutListChanged);
    watchFor(service, &LayoutService::scrollingTemplatesChanged);
    watchFor(engine()->layoutManager(), &LayoutRegistry::layoutAssigned);
    watchFor(engine()->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged);
    // The defaults of each mode.
    watchFor(engine()->settings(), &PhosphorEngineRuntime::Settings::settingsChanged);
    // A rule can depend on the color scheme.
    watchFor(engine()->settings(), &PhosphorEngineRuntime::Settings::systemColorSchemeChanged);
    ScreenManager* const screens = engine()->screenManager();
    watchFor(screens, &ScreenManager::screenAdded);
    watchFor(screens, &ScreenManager::screenRemoved);
    watchFor(screens, &ScreenManager::virtualScreensChanged);
    watchFor(screens, &ScreenManager::screenIdentifierChanged);
    // A rule can depend on the size and the shape of a screen.
    watchFor(screens, &ScreenManager::screenGeometryChanged);
    watchFor(screens, &ScreenManager::virtualScreenRegionsChanged);
    watchFor(screens, &ScreenManager::acceptedPixelSizeChanged);
    if (VirtualDesktopManager* const desktops = engine()->virtualDesktopManager()) {
        watchFor(desktops, &VirtualDesktopManager::desktopsChanged);
        watchFor(desktops, &VirtualDesktopManager::desktopCountChanged);
        watchFor(desktops, &VirtualDesktopManager::currentDesktopChanged);
        watchFor(desktops, &VirtualDesktopManager::screenDesktopChanged);
        watchFor(desktops, &VirtualDesktopManager::screenDesktopSeeded);
    }
    if (PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager()) {
        watchFor(activities, &PhosphorWorkspaces::ActivityManager::currentActivityChanged);
    }
    // Each of them can change the number of tiles, also on a hidden desktop.
    // refreshAwaited() looks if it did, because most of them do not.
    watch(engine()->tilingService(), &TilingService::tilingChanged);
    watch(engine()->windowTracker(), &WindowTracker::windowStateChanged);
    watch(engine()->windowTracker(), &WindowTracker::windowFloatingChanged);
    watch(engine()->windowRegistry(), &WindowRegistry::windowDisappeared);
    watch(engine()->windowRegistry(), &WindowRegistry::metadataChanged);
}

QList<AssignmentInfo> AssignmentsTarget::assignments() const
{
    const LayoutRegistry* const layouts = engine()->layoutManager();
    QList<AssignmentInfo> result;
    const auto screens = layouts->screenAssignments();
    for (auto it = screens.cbegin(); it != screens.cend(); ++it) {
        result.append(toInfo(it.value(), it.key(), 0, {}, AssignmentSource::Saved));
    }
    const auto desktops = layouts->desktopAssignments();
    for (auto it = desktops.cbegin(); it != desktops.cend(); ++it) {
        result.append(toInfo(it.value(), it.key().first, it.key().second, {}, AssignmentSource::Saved));
    }
    const auto activities = layouts->activityAssignments();
    for (auto it = activities.cbegin(); it != activities.cend(); ++it) {
        result.append(toInfo(it.value(), it.key().first, 0, it.key().second, AssignmentSource::Saved));
    }
    const auto combined = layouts->combinedAssignments();
    for (auto it = combined.cbegin(); it != combined.cend(); ++it) {
        result.append(
            toInfo(it.value(), it.key().screenId, it.key().virtualDesktop, it.key().activity, AssignmentSource::Saved));
    }
    const auto& session = layouts->sessionAssignments();
    for (auto it = session.cbegin(); it != session.cend(); ++it) {
        result.append(toInfo(it.value(), it.key().screenId, it.key().virtualDesktop, it.key().activity,
                             AssignmentSource::Session));
    }
    std::sort(result.begin(), result.end(), [](const AssignmentInfo& a, const AssignmentInfo& b) {
        return std::tie(a.screen, a.desktop, a.activity, a.source)
            < std::tie(b.screen, b.desktop, b.activity, b.source);
    });
    return result;
}

AssignmentInfo AssignmentsTarget::inEffect(const QString& screen, int desktop, const QString& activity) const
{
    LayoutRegistry* const layouts = engine()->layoutManager();
    AssignmentEntry entry = layouts->assignmentEntryForScreen(screen, desktop, activity);
    // The IDs that the engine uses, with the defaults filled in.
    if (entry.mode == AssignmentEntry::Snapping) {
        const PhosphorZones::Layout* const layout = layouts->isContextActiveLayoutSuppressed(screen, desktop, activity)
            ? nullptr
            : layouts->layoutForScreen(screen, desktop, activity);
        entry.snappingLayout = layout ? layout->id().toString() : QString(PhosphorZones::NoSnappingLayout);
    } else if (entry.mode == AssignmentEntry::Autotile) {
        if (entry.tilingAlgorithm.isEmpty()) {
            if (layouts->isDefaultAssignmentSuppressedForContext(screen, desktop, activity)) {
                entry.tilingAlgorithm = QString(PhosphorZones::NoTilingAlgorithm);
            } else {
                const QString algorithm = engine()->settings()->defaultAutotileAlgorithm();
                entry.tilingAlgorithm =
                    algorithm.isEmpty() ? PhosphorEngineRuntime::ConfigDefaults::defaultAutotileAlgorithm() : algorithm;
            }
        }
    } else {
        const PhosphorZones::ScrollingTemplate running =
            layouts->scrollingTemplateForContext(screen, desktop, activity);
        entry.scrollingTemplateLayout =
            running.isValid() ? running.id.toString() : QString(PhosphorZones::NoScrollingTemplate);
    }
    QLatin1StringView source = AssignmentSource::Default;
    switch (layouts->assignmentSource(screen, desktop, activity)) {
    case LayoutRegistry::AssignmentSource::Saved:
        source = AssignmentSource::Saved;
        break;
    case LayoutRegistry::AssignmentSource::Session:
        source = AssignmentSource::Session;
        break;
    case LayoutRegistry::AssignmentSource::Default:
        break;
    }
    AssignmentInfo info = toInfo(entry, screen, desktop, activity, source);
    info.enabled = !engine()->layoutService()->isPlacementOff(entry.mode, screen, desktop, activity);
    return info;
}

QHash<QString, QByteArray> AssignmentsTarget::contents() const
{
    QHash<QString, QByteArray> result;
    const auto add = [&result](const AssignmentInfo& info) {
        result[info.screen] += QJsonDocument(info.toJson()).toJson(QJsonDocument::Compact);
    };
    const QList<AssignmentInfo> stored = assignments();
    for (const AssignmentInfo& info : stored) {
        add(info);
    }
    const PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager();
    const QString activity = activities ? activities->currentActivity() : QString();
    const QStringList screens = engine()->screenManager()->effectiveScreenIds();
    const VirtualDesktopManager* const manager = engine()->virtualDesktopManager();
    const int desktops = manager ? std::max(1, manager->desktopCount()) : 1;
    for (const QString& screen : screens) {
        // First the one that an empty argument gives.
        add(inEffect(screen, currentDesktop(*engine(), screen), activity));
        for (int desktop = 1; desktop <= desktops; ++desktop) {
            add(inEffect(screen, desktop, activity));
        }
    }
    // states() gives both. When the user turns the last mode off, `layoutsAvailable` changes on each screen, also where
    // another mode is assigned. Tiling that the user turns off ends the algorithm, also where the desktop snaps in its
    // place.
    const QJsonArray rows = QJsonDocument::fromJson(engine()->layoutService()->getScreenStates().toUtf8()).array();
    for (const QJsonValue& value : rows) {
        const QJsonObject row = value.toObject();
        QByteArray& content = result[row.value(QLatin1StringView("screenId")).toString()];
        if (row.value(QLatin1StringView("layoutsAvailable")).toBool()) {
            content += "layouts";
        }
        content += row.value(QLatin1StringView("activeAlgorithmId")).toString().toUtf8();
    }
    return result;
}

QJsonObject AssignmentsTarget::slotLists() const
{
    const auto list = [this](AssignmentEntry::Mode mode) {
        QJsonObject object;
        const QHash<int, QString> entries = engine()->layoutManager()->quickLayoutSlots(mode);
        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            if (!it.value().isEmpty()) {
                object.insert(QString::number(it.key()), it.value());
            }
        }
        return object;
    };
    return {{Mode::Snapping, list(AssignmentEntry::Snapping)},
            {Mode::Tiling, list(AssignmentEntry::Autotile)},
            {Mode::Scrolling, list(AssignmentEntry::Scrolling)}};
}

QList<int> AssignmentsTarget::tileCounts() const
{
    const PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager();
    const QString activity = activities ? activities->currentActivity() : QString();
    const VirtualDesktopManager* const manager = engine()->virtualDesktopManager();
    const int desktops = manager ? std::max(1, manager->desktopCount()) : 1;
    QList<int> result;
    const QStringList screens = engine()->screenManager()->effectiveScreenIds();
    for (const QString& screen : screens) {
        for (int desktop = 1; desktop <= desktops; ++desktop) {
            for (const PhosphorEngine::PlacementEngineBase* const placement :
                 {engine()->autotileEngine(), engine()->scrollEngine()}) {
                const PhosphorEngine::IPlacementState* const state =
                    placement ? placement->stateForContext(screen, desktop, activity) : nullptr;
                result.append(state ? state->tiledWindowCount() : -1);
            }
        }
    }
    return result;
}

QJsonArray AssignmentsTarget::list()
{
    refreshAssignments();
    return listToJson(assignments());
}

QJsonArray AssignmentsTarget::states()
{
    refreshAssignments();
    if (!engine() || !engine()->layoutService()) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(engine()->layoutService()->getScreenStates().toUtf8());
    if (!doc.isArray()) {
        return {};
    }
    const QJsonArray raw = doc.array();
    QList<ScreenStateInfo> result;
    result.reserve(raw.size());
    for (const QJsonValue& value : raw) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject obj = value.toObject();
        ScreenStateInfo info;
        info.screen = obj.value(QLatin1StringView("screenId")).toString();
        if (info.screen.isEmpty()) {
            continue;
        }
        info.desktop = obj.value(QLatin1StringView("virtualDesktop")).toInt();
        info.activity = obj.value(QLatin1StringView("activity")).toString();
        info.assignedMode =
            modeName(static_cast<AssignmentEntry::Mode>(obj.value(QLatin1StringView("assignedMode")).toInt()));
        info.mode = obj.value(QLatin1StringView("mode")).toInt() == LayoutService::PlacementOffMode ? QString(Mode::Off)
                                                                                                    : info.assignedMode;
        info.layoutsAvailable = obj.value(QLatin1StringView("layoutsAvailable")).toBool();
        info.layoutId = obj.value(QLatin1StringView("layoutId")).toString();
        info.layoutName = obj.value(QLatin1StringView("layoutName")).toString();
        info.snappingLayoutId = obj.value(QLatin1StringView("snappingLayoutId")).toString();
        info.layoutIdExplicit = obj.value(QLatin1StringView("layoutIdExplicit")).toBool();
        info.algorithmId = obj.value(QLatin1StringView("algorithmId")).toString();
        info.algorithmName = obj.value(QLatin1StringView("algorithmName")).toString();
        info.algorithmIdExplicit = obj.value(QLatin1StringView("algorithmIdExplicit")).toBool();
        info.scrollingTemplateId = obj.value(QLatin1StringView("scrollingTemplateId")).toString();
        info.scrollingTemplateName = obj.value(QLatin1StringView("scrollingTemplateName")).toString();
        info.scrollingTemplateExplicit = obj.value(QLatin1StringView("scrollingTemplateExplicit")).toBool();
        info.activeScrollingTemplateId = obj.value(QLatin1StringView("activeScrollingTemplateId")).toString();
        info.activeAlgorithmId = obj.value(QLatin1StringView("activeAlgorithmId")).toString();
        const QJsonValue count = obj.value(QLatin1StringView("tiledWindowCount"));
        if (count.isDouble()) {
            info.tiledWindowCount = count.toInt();
        }
        result.append(std::move(info));
    }
    return listToJson(result);
}

QJsonObject AssignmentsTarget::resolve(const QString& screen, int desktop, const QString& activity)
{
    refreshAssignments();
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    if (desktop < 0) {
        return failArgument(QStringLiteral("desktop"), QStringLiteral("a desktop is a number from 1"));
    }
    const PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager();
    const QString current = activities ? activities->currentActivity() : QString();
    return inEffect(*id, desktop == 0 ? currentDesktop(*engine(), *id) : desktop,
                    activity.isEmpty() ? current : activity)
        .toJson();
}

QJsonObject AssignmentsTarget::apply(const QJsonArray& changes, bool sessionOnly)
{
    const auto updates = readAssignmentChanges(*engine(), changes, sessionOnly);
    if (!updates) {
        return failArgument(QStringLiteral("changes"), updates.error().message, updates.error().index,
                            updates.error().path);
    }
    if (!engine()->layoutService()->applyAssignmentUpdates(*updates, sessionOnly)) {
        return fail(PhosphorIpc::ErrorCode::WriteFailed,
                    notWritten(engine()->ruleService()->fileInUse(), QStringLiteral("the rules were not written")));
    }
    refreshAssignments();
    return {{QStringLiteral("revision"), m_revision}};
}

QJsonObject AssignmentsTarget::choose(const QString& screen, int desktop, const QString& activity, const QString& mode,
                                      const QString& layout)
{
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    const VirtualDesktopManager* const desktops = engine()->virtualDesktopManager();
    if (desktop < 0 || desktop > (desktops ? std::max(1, desktops->desktopCount()) : 1)) {
        return failArgument(QStringLiteral("desktop"), QStringLiteral("no desktop %1").arg(desktop));
    }
    const PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager();
    if (!activity.isEmpty() && !(activities && activities->activities().contains(activity))) {
        return failArgument(QStringLiteral("activity"), QStringLiteral("no activity '%1'").arg(activity));
    }
    const std::optional<AssignmentEntry::Mode> known = modeFromName(mode);
    if (!known) {
        return failArgument(QStringLiteral("mode"), QStringLiteral("no mode '%1'").arg(mode));
    }
    std::optional<QString> stored = layout;
    if (!layout.isEmpty() && layout != PhosphorZones::NoSnappingLayout) {
        stored = knownLayout(*engine(), *known, layout);
    }
    if (!stored) {
        return failArgument(QStringLiteral("layout"),
                            QStringLiteral("no layout '%1' for the mode '%2'").arg(layout, mode));
    }
    const int number = desktop == 0 ? currentDesktop(*engine(), *id) : desktop;
    if (const auto chosen = engine()->layoutService()->chooseMode(*id, number, activity, int(*known), *stored);
        !chosen) {
        return fail(refusalOf(*engine(), chosen.error(),
                              QStringLiteral("the desktop %1 of '%2' cannot have the mode '%3'")
                                  .arg(QString::number(number), *id, mode)));
    }
    return resolve(*id, number, activity);
}

QJsonObject AssignmentsTarget::slots()
{
    refreshSlots();
    return slotLists();
}

QJsonObject AssignmentsTarget::setSlots(const QJsonArray& changes)
{
    const auto edits = readSlotChanges(*engine(), changes);
    if (!edits) {
        return failArgument(QStringLiteral("changes"), edits.error().message, edits.error().index, edits.error().path);
    }
    if (!engine()->layoutManager()->applyQuickLayoutSlotEdits(*edits)) {
        return fail(PhosphorIpc::ErrorCode::WriteFailed,
                    notWritten(engine()->layoutManager()->quickLayoutsFileInUse(),
                               QStringLiteral("the number keys were not written")));
    }
    return slots();
}

QJsonObject AssignmentsTarget::applySlot(const QString& mode, int slot, const QString& screen)
{
    const std::optional<AssignmentEntry::Mode> known = modeFromName(mode);
    if (!known) {
        return failArgument(QStringLiteral("mode"), QStringLiteral("no mode '%1'").arg(mode));
    }
    if (slot < 1 || slot > LayoutRegistry::QuickSlotCount) {
        return failArgument(QStringLiteral("slot"),
                            QStringLiteral("a slot is a number from 1 to %1").arg(LayoutRegistry::QuickSlotCount));
    }
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    if (const Outcome<void> done = PhosphorPlacementIpc::applySlot(*engine(), *known, slot, *id); !done) {
        return fail(done.error());
    }
    return resolve(*id);
}

void AssignmentsTarget::refreshAwaited()
{
    // A subscriber can come after the engine stopped.
    if (!engine()) {
        return;
    }
    const auto areTilesChanged = [this] {
        logRead("tile counts");
        return tileCounts() != m_knownTileCounts;
    };
    // The change of the other event stays for its next subscriber.
    if (hasSubscribers(Event::Changed) && (m_isChanged || areTilesChanged())) {
        refreshAssignments();
    }
    if (hasSubscribers(Event::SlotsChanged) && m_areSlotsChanged) {
        refreshSlots();
    }
}

void AssignmentsTarget::refresh()
{
    refreshAssignments();
    refreshSlots();
}

void AssignmentsTarget::refreshAssignments()
{
    if (!engine()) {
        return;
    }
    m_isChanged = false;
    m_knownTileCounts = tileCounts();
    logRead("assignments");
    const QHash<QString, QByteArray> now = contents();
    QStringList screens;
    for (auto it = now.cbegin(); it != now.cend(); ++it) {
        if (m_known.value(it.key()) != it.value()) {
            screens.append(it.key());
        }
    }
    for (auto it = m_known.cbegin(); it != m_known.cend(); ++it) {
        if (!now.contains(it.key())) {
            screens.append(it.key());
        }
    }
    screens.sort();
    m_known = now;
    if (!screens.isEmpty()) {
        Q_EMIT changed({{QStringLiteral("revision"), ++m_revision},
                        {QStringLiteral("screens"), QJsonArray::fromStringList(screens)}});
    }
}

void AssignmentsTarget::refreshSlots()
{
    if (!engine()) {
        return;
    }
    m_areSlotsChanged = false;
    logRead("slots");
    const QJsonObject now = slotLists();
    if (now != m_knownSlots) {
        m_knownSlots = now;
        Q_EMIT slotsChanged({{QStringLiteral("revision"), ++m_slotRevision}});
    }
}

QList<PhosphorIpc::IpcFunctionInfo> AssignmentsTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const auto field = [](const char* name, const char* type, const char* description) {
        return IpcResultField{.name = QString::fromLatin1(name),
                              .description = QString::fromLatin1(description),
                              .type = QString::fromLatin1(type)};
    };
    const QList<IpcResultField> slotFields{field("snapping", "object", "Layouts with zones."),
                                           field("tiling", "object", "Algorithms."),
                                           field("scrolling", "object", "Templates.")};
    const QList<IpcResultField> effectFields{
        field("screen", "string", "The ID of the screen."),
        field("desktop", "integer", "The number of the desktop."),
        field("activity", "string", "The ID of the activity. It is missing without activities."),
        field("mode", "string", "`snapping`, `tiling` or `scrolling`."),
        field("layout", "string",
              "The ID in `layouts`, or `none` when nothing places them. It is missing in the mode `scrolling`."),
        field("template", "string", "The same for the mode `scrolling`. It is missing in each other mode."),
        field("source", "string", "`saved`, `session`, or `default` without an assignment."),
        field(
            "enabled", "boolean",
            "False where nothing places windows because the user turned the placement off for this screen, desktop or "
            "activity. A desktop where only tiling or scrolling is off snaps, and `mode` stays the assigned one. "
            "`layoutsAvailable` of `states` tells about the main switches of all modes.")};
    const IpcErrorInfo badChange{QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                                 QStringLiteral("A change is wrong. The detail has its position in `index` and its "
                                                "member in `path`. No change was made.")};
    const IpcErrorInfo writeFailed{QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                                   QStringLiteral("The file was not written. No change was made.")};
    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The assignments. One whose rule is off is in the list too."),
         .result = {.description = QStringLiteral("One entry for each assignment."),
                    .fields = {field("screen", "string", "The ID of the screen."),
                               field("desktop", "integer", "The number of the desktop. Without it, each desktop."),
                               field("activity", "string", "The ID of the activity. Without it, each activity."),
                               field("mode", "string", "`snapping`, `tiling` or `scrolling`."),
                               field("layout", "string",
                                     "The ID in `layouts`, or `none`. Without it, the one of a wider assignment, or "
                                     "the default one."),
                               field("template", "string", "The same for a screen that scrolls."),
                               field("source", "string", "`saved`, or `session` until the host stops.")}}},
        {.name = QStringLiteral("states"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "The live assignment state of each effective screen on its active desktop. The event changed tells "
             "another assignment or algorithm in effect. Another layout of a mode that does not run there, or a mode "
             "that the user turns on or off, brings the event rules.changed or settings.changed. The events "
             "desktops.changed, layouts.changed and "
             "placement.windowsChanged tell another desktop, name or number of windows."),
         .result =
             {.description = QStringLiteral("One ScreenStateInfo entry for each effective screen."),
              .fields =
                  {field("screen", "string", "The ID of the screen."),
                   field("desktop", "integer", "The active desktop of the screen, or 0 without a desktop manager."),
                   field("activity", "string", "The active activity ID, or empty without activities."),
                   field("mode", "string",
                         "`snapping`, `tiling`, `scrolling`, or `off` where the user turned the placement "
                         "off."),
                   field("assignedMode", "string", "The mode of the assignment, which runs when the placement is on."),
                   field("layoutsAvailable", "boolean", "Whether layouts are available on the screen."),
                   field("layoutId", "string", "The resolved snapping layout ID, or empty."),
                   field("layoutName", "string", "The display name of `layoutId`, or empty."),
                   field("snappingLayoutId", "string", "The raw cascade snapping layout ID (`none`, ID, or empty)."),
                   field("layoutIdExplicit", "boolean", "Whether the saved exact context pins the snapping layout."),
                   field("algorithmId", "string", "The resolved tiling algorithm ID (`none`, ID, or empty)."),
                   field("algorithmName", "string", "The display name of `algorithmId`, or empty."),
                   field("algorithmIdExplicit", "boolean", "Whether the saved exact context pins the algorithm."),
                   field("scrollingTemplateId", "string",
                         "The raw cascade scrolling template ID (`none`, ID, or empty)."),
                   field("scrollingTemplateName", "string", "The display name of `scrollingTemplateId`, or empty."),
                   field("scrollingTemplateExplicit", "boolean", "Whether the saved exact context pins the template."),
                   field("activeScrollingTemplateId", "string", "The resolved scrolling template ID in use, or empty."),
                   field("activeAlgorithmId", "string", "The algorithm that tiles, or empty when nothing tiles."),
                   field("tiledWindowCount", "integer",
                         "The live tiled window count. Missing when no tiling engine runs on the screen.")}}},
        {.name = QStringLiteral("resolve"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "What places the windows of a screen. The event changed tells another answer in the current activity. "
             "No event tells that an empty `screen` is another one, because placement.focusChanged tells only another "
             "window."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")},
                       {.name = QStringLiteral("desktop"),
                        .description = QStringLiteral("The number. 0 is the one that the screen shows."),
                        .minimum = 0},
                       {.name = QStringLiteral("activity"),
                        .description = QStringLiteral("The ID. Empty is the current one.")}},
         .result = {.description = QStringLiteral("The entry in effect."), .fields = effectFields},
         .errors = {noScreenInfo(),
                    {QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                     QStringLiteral("The desktop is less than 0.")}}},
        {.name = QStringLiteral("apply"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Changes assignments, all of them or none, and then moves the windows."),
         .arguments = {{.name = QStringLiteral("changes"),
                        .description = QStringLiteral(
                            "Objects with `screen`, `desktop` and `activity`, as `list` has them, and `mode` with "
                            "`layout` or `template`, or `clear` as true. Without `desktop` or `activity`, it is for "
                            "each one. `none` is no layout. Without a layout, it is the one of a wider assignment for "
                            "the mode, or the default one. For the session, a saved assignment is wider.")},
                       {.name = QStringLiteral("sessionOnly"),
                        .description = QStringLiteral("Until the host stops. The saved assignments stay.")}},
         .result = {.description = QStringLiteral("The state after it."),
                    .fields = {field("revision", "integer", "The one of the last event `changed`.")}},
         .errors = {badChange, writeFailed}},
        {.name = QStringLiteral("choose"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Gives a desktop the mode that the user picks, and turns the placement on where "
                                       "the user turned it off for this desktop. A choice of only the mode goes past a "
                                       "lock of the layout."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")},
                       {.name = QStringLiteral("desktop"),
                        .description = QStringLiteral("The number. 0 is the one that the screen shows."),
                        .minimum = 0},
                       {.name = QStringLiteral("activity"),
                        .description = QStringLiteral("The ID. Empty is each one, except where the current one has an "
                                                      "assignment of its own.")},
                       {.name = QStringLiteral("mode"),
                        .description = QStringLiteral("The mode."),
                        .allowedValues = {Mode::Snapping, Mode::Tiling, Mode::Scrolling}},
                       {.name = QStringLiteral("layout"),
                        .description = QStringLiteral("The layout, the algorithm or the template for the mode. `none` "
                                                      "is none of them. Empty keeps the one that the desktop has.")}},
         .result = {.description = QStringLiteral("The entry in effect."), .fields = effectFields},
         .errors = {noScreenInfo(),
                    {QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                     QStringLiteral("There is no such desktop, activity, mode or layout.")},
                    {QString(Error::Refused),
                     QStringLiteral(
                         "The `reason` is in the detail. With `mode_off`, `screen_off`, `activity_off`, `mode_rule` or "
                         "`wrong_value`, nothing changed. With `no_layout`, the assignment is saved with the mode "
                         "tiling, but the desktop has no algorithm. It snaps until it gets one.")},
                    {QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                     QStringLiteral("The file was not written. No change was made. The `reason` is `not_saved`.")}},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("slots"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The layouts of the number keys."),
         .result = {.description = QStringLiteral("For each mode, an object from the number to the ID of the layout."),
                    .fields = slotFields}},
        {.name = QStringLiteral("setSlots"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Changes the layouts of the number keys, all of them or none."),
         .arguments = {{.name = QStringLiteral("changes"),
                        .description = QStringLiteral("Objects with `mode`, `slot` from 1 to 9, and `layout`, or "
                                                      "`clear` as true. A template is a `layout` too.")}},
         .result = {.description = QStringLiteral("The same as from `slots`."), .fields = slotFields},
         .errors = {badChange, writeFailed},
         .effect = IpcEffect::Saved},
        {.name = QStringLiteral("applySlot"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Gives the layout of a number key, and its mode, to the desktop that the screen "
                                       "shows. A user setting decides whether it is saved."),
         .arguments = {{.name = QStringLiteral("mode"),
                        .description = QStringLiteral("The mode of the layout."),
                        .allowedValues = {Mode::Snapping, Mode::Tiling, Mode::Scrolling}},
                       {.name = QStringLiteral("slot"),
                        .description = QStringLiteral("The number."),
                        .minimum = 1,
                        .maximum = LayoutRegistry::QuickSlotCount},
                       {.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")}},
         .result = {.description = QStringLiteral("The entry in effect."), .fields = effectFields},
         .errors = {noScreenInfo(),
                    {QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                     QStringLiteral("There is no such mode or number.")},
                    {QString(Error::EmptySlot), QStringLiteral("The number has no layout for the mode.")},
                    {QString(Error::Refused),
                     QStringLiteral("The mode is off, the layout is locked or gone. The detail has the `reason`.")},
                    writeFailed}},
    };
}

QList<PhosphorIpc::IpcEventInfo> AssignmentsTarget::eventInfo()
{
    return {
        {.name = QString(Event::Changed),
         .description = QStringLiteral("The assignments of a screen changed, or another one is in effect on one of its "
                                       "desktops in the current activity, or the user turned the placement on or off "
                                       "there. The event also comes when the algorithm that tiles changes. "
                                       "`states` and `resolve` have what is in effect."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral(
                            "`revision` grows by one with each event. `screens` has the IDs of the screens.")}},
         .query = QStringLiteral("list")},
        {.name = QString(Event::SlotsChanged),
         .description = QStringLiteral("A number key has another layout."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`revision` grows by one with each event.")}},
         .query = QStringLiteral("slots")},
    };
}

} // namespace PhosphorPlacementIpc
