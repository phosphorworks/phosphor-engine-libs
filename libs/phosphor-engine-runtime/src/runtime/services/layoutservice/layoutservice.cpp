// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Lookups.h>
#include <PhosphorEngineRuntime/RuntimeI18n.h>
#include <PhosphorEngineRuntime/Interfaces.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutFactory.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorEngineRuntime/LayoutPreviewSerialize.h>
#include <PhosphorEngineRuntime/UnifiedLayoutList.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorTiles/AutotilePreviewRender.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/ZoneJsonKeys.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorEngineRuntime/Utils.h>

#include <PhosphorLayoutApi/AlgorithmMetadata.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorLayoutApi/ILayoutSource.h>
#include <PhosphorLayoutApi/LayoutPreview.h>
#include <QScopedValueRollback>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QScreen>
#include <QThread>
#include <PhosphorScreens/ScreenIdentity.h>
#include <QUuid>

#include <memory>
#include <optional>
#include <utility>

// The D-Bus boundary validates quick-layout slot numbers against the protocol
// constant and the registry it forwards to validates against its own. They
// have to agree, or the boundary accepts a slot the registry refuses.
static_assert(PhosphorZones::LayoutRegistry::QuickSlotCount == PhosphorProtocol::Service::QuickLayoutSlotCount,
              "LayoutRegistry::QuickSlotCount must equal PhosphorProtocol::Service::QuickLayoutSlotCount");

namespace PhosphorEngineRuntime {

namespace {

// Map the D-Bus quick-slot mode wire value (0 = Snapping, 1 = Autotile,
// 2 = Scrolling) to the registry's AssignmentEntry::Mode, or nullopt for
// anything else. Every mode owns a SEPARATE slot array
// (LayoutRegistry::slotIndexFor is the one authority; Scrolling is index 2):
// the scrolling slots hold native ScrollingTemplate UUIDs, validated against
// the template store on write, and applying one swaps the context's template
// rather than its layout. Out-of-range values are still rejected rather than
// clamped (input validation at the system boundary).
std::optional<PhosphorZones::AssignmentEntry::Mode> quickSlotMode(int mode)
{
    switch (mode) {
    case PhosphorZones::AssignmentEntry::Snapping:
        return PhosphorZones::AssignmentEntry::Snapping;
    case PhosphorZones::AssignmentEntry::Autotile:
        return PhosphorZones::AssignmentEntry::Autotile;
    case PhosphorZones::AssignmentEntry::Scrolling:
        return PhosphorZones::AssignmentEntry::Scrolling;
    default:
        return std::nullopt;
    }
}

// `getLayout` is contractually a *Layout*-schema endpoint: its sole consumer
// (the editor's loadLayout parser, DBusLayoutService::loadLayout → getLayout)
// reads the layout name under `name` and each zone's geometry nested under
// `relativeGeometry`. Autotile "layouts" are synthesized on the fly from a
// LayoutPreview, whose own wire shape (PhosphorEngineRuntime::toJson) is the *flat*
// preview schema consumed by the layout picker / OSD (getLayoutPreview*).
// Returning that flat shape from getLayout left the editor parsing every zone
// to a (0,0,0,0) rect — a blank canvas in preview mode. Project the preview
// into the Layout schema the editor expects instead.
QJsonObject autotilePreviewToLayoutJson(const PhosphorLayout::LayoutPreview& preview)
{
    QJsonObject layout;
    layout[::PhosphorZones::ZoneJsonKeys::Id] = preview.id;
    layout[::PhosphorZones::ZoneJsonKeys::Name] = preview.displayName;

    QJsonArray zones;
    for (int i = 0; i < preview.zones.size(); ++i) {
        const QRectF& r = preview.zones.at(i);
        QJsonObject relGeo;
        relGeo[::PhosphorZones::ZoneJsonKeys::X] = r.x();
        relGeo[::PhosphorZones::ZoneJsonKeys::Y] = r.y();
        relGeo[::PhosphorZones::ZoneJsonKeys::Width] = r.width();
        relGeo[::PhosphorZones::ZoneJsonKeys::Height] = r.height();

        QJsonObject zone;
        // Synthetic per-zone id: autotile previews are read-only in the editor
        // (previewMode is forced for autotile ids), but the editor's zone model
        // and QML key zones by id, never index — so each needs a stable id. The
        // same zone of the same algorithm has the same one in each answer.
        zone[::PhosphorZones::ZoneJsonKeys::Id] =
            QUuid::createUuidV5(QUuid(), preview.id + QLatin1Char('#') + QString::number(i + 1)).toString();
        zone[::PhosphorZones::ZoneJsonKeys::ZoneNumber] =
            (i < preview.zoneNumbers.size()) ? preview.zoneNumbers.at(i) : (i + 1);
        zone[::PhosphorZones::ZoneJsonKeys::RelativeGeometry] = relGeo;
        zones.append(zone);
    }
    layout[::PhosphorZones::ZoneJsonKeys::Zones] = zones;
    return layout;
}

} // namespace

// ═══════════════════════════════════════════════════════════════════════════════
// Constructor and Signal Setup
// ═══════════════════════════════════════════════════════════════════════════════

LayoutService::LayoutService(PhosphorZones::LayoutRegistry* manager, QObject* parent)
    : QObject(parent)
    , m_layoutManager(manager)
{
    if (!m_layoutManager) {
        // Every bus-reachable slot dereferences m_layoutManager unguarded, so
        // there is no inert degradation available here — only a null-deref on
        // the first D-Bus call, far from the composition root that caused it.
        // The construction-time pattern in runtime/windowtracker/enginewiring.cpp
        // uses qFatal for the same class of misconfiguration; mirror it so debug
        // AND release both halt loudly at the point of the mistake.
        qFatal(
            "LayoutService: constructed with a null PhosphorZones::LayoutRegistry — "
            "every D-Bus slot would dereference it");
    }
    connectLayoutManagerSignals();
    initCoalesceTimer();
}

LayoutService::LayoutService(PhosphorZones::LayoutRegistry* manager, PhosphorWorkspaces::VirtualDesktopManager* vdm,
                             PhosphorScreens::ScreenManager* screenManager, QObject* parent)
    : QObject(parent)
    , m_layoutManager(manager)
    , m_virtualDesktopManager(vdm)
    , m_screenManager(screenManager)
{
    if (!m_layoutManager) {
        qFatal(
            "LayoutService: constructed with a null PhosphorZones::LayoutRegistry — "
            "every D-Bus slot would dereference it");
    }
    connectLayoutManagerSignals();
    connectVirtualDesktopSignals();
    initCoalesceTimer();
}

void LayoutService::initCoalesceTimer()
{
    m_layoutSourceCoalesce.setSingleShot(true);
    m_layoutSourceCoalesce.setInterval(200);
    connect(&m_layoutSourceCoalesce, &QTimer::timeout, this, [this]() {
        Q_EMIT layoutListChanged();
    });
    // The next event-loop pass: compresses a burst of checks in one turn.
    m_screenStatesCheck.setSingleShot(true);
    m_screenStatesCheck.setInterval(0);
    connect(&m_screenStatesCheck, &QTimer::timeout, this, &LayoutService::checkScreenStates);
}

void LayoutService::connectLayoutManagerSignals()
{
    connect(m_layoutManager, &PhosphorZones::LayoutRegistry::activeLayoutChanged, this,
            &LayoutService::onActiveLayoutChanged);
    connect(m_layoutManager, &PhosphorZones::LayoutRegistry::layoutsChanged, this, &LayoutService::onLayoutsChanged);
    connect(m_layoutManager, &PhosphorZones::LayoutRegistry::layoutAssigned, this, &LayoutService::onLayoutAssigned);
    connect(m_layoutManager, &PhosphorZones::LayoutRegistry::quickLayoutSlotsChanged, this,
            &LayoutService::quickLayoutSlotsChanged);
    // Coalesce sidecar-only settings changes: when a manual layout flag edit
    // emits layoutSettingsChanged() followed by layoutsChanged(), onLayoutsChanged()
    // stops this timer so layoutListChanged() broadcasts once. Autotile-only
    // sidecar updates fire no layoutsChanged() and broadcast via the timer.
    connect(m_layoutManager, &PhosphorZones::LayoutRegistry::layoutSettingsChanged, this, [this]() {
        invalidateCache();
        if (!m_savesProperty) {
            m_layoutSourceCoalesce.start();
        }
    });
}

void LayoutService::onActiveLayoutChanged(PhosphorZones::Layout* layout)
{
    m_cachedActiveLayoutId = QUuid();
    m_cachedActiveLayoutJson.clear();
    if (layout) {
        const QString layoutIdStr = layout->id().toString();
        // Compact serialization: this is the hottest layoutChanged emit path
        // (fires on every active-layout switch). Pretty-printing drops ~30%
        // of the payload over the bus with no functional difference —
        // QJsonDocument::fromJson round-trips either form identically.
        Q_EMIT layoutChanged(QString::fromUtf8(QJsonDocument(layout->toJson()).toJson(QJsonDocument::Compact)));
        // Cheap companion to layoutChanged(json): carries only the UUID so
        // subscribers that re-load from disk (editor) can bind to the UUID
        // signal and skip the 5–20 KB JSON marshalling on context switches.
        // Additive — existing consumers of layoutChanged(json) are unaffected.
        Q_EMIT activeLayoutChanged(layoutIdStr);
        qCInfo(lcDbusLayout) << "Emitting activeLayoutIdChanged D-Bus signal for:" << layoutIdStr;
        Q_EMIT activeLayoutIdChanged(layoutIdStr);
    }
}

void LayoutService::onLayoutsChanged()
{
    if (m_savesProperty) {
        invalidateCache();
        return;
    }
    m_layoutSourceCoalesce.stop();
    invalidateCache();
    Q_EMIT layoutListChanged();
}

void LayoutService::onLayoutAssigned(const QString& screen, int virtualDesktop, PhosphorZones::Layout* layout)
{
    // With the change of the "off" lists.
    if (m_choosesMode) {
        const QSet<QPair<QString, int>> context{qMakePair(screen, virtualDesktop)};
        m_editedContexts.unite(context);
        scheduleScreenStatesCheck();
        // The end of a switch for all desktops in this session. It also changes the parts of a split monitor.
        if (virtualDesktop == 0) {
            announceRuleEdit(context);
        }
        return;
    }
    // Don't echo back to the KCM during setAssignmentEntry — the KCM initiated the
    // change and will reload from KConfig. The daemon's internal layoutAssigned signal
    // still fires for geometry recalc, but the D-Bus screenLayoutChanged is suppressed.
    if (m_suppressScreenLayoutSignal)
        return;

    QString layoutId;
    if (layout) {
        layoutId = layout->id().toString();
    } else {
        // layout is nullptr for autotile assignments or cleared assignments.
        // Resolve the assignment ID at the EXACT level that changed:
        // - virtualDesktop > 0: per-desktop change → resolve at that desktop
        // - virtualDesktop == 0: base/display-default change → resolve at base (desktop=0)
        // Using currentDesktop() for base changes would leak per-desktop entries
        // into the display-default signal, causing the KCM to show wrong values.
        const QString activity =
            (virtualDesktop > 0 && m_activityManager) ? m_activityManager->currentActivity() : QString();
        layoutId = m_layoutManager->assignmentIdForScreen(screen, virtualDesktop, activity);
    }

    // A rule edit of the same pass does not announce the context again. But this layout can be one that does not apply
    // now, for example one of another activity. Then the signal of the rule edit still has to tell the layout.
    const auto edited = m_editedContexts.constFind(qMakePair(screen, virtualDesktop));
    if (edited != m_editedContexts.constEnd()
        && layoutId
            == m_layoutManager->assignmentIdForScreen(screen, virtualDesktop, m_layoutManager->currentActivity())) {
        m_editedContexts.erase(edited);
    }
    Q_EMIT screenLayoutChanged(screen, layoutId, virtualDesktop);
}

void LayoutService::setVirtualDesktopManager(PhosphorWorkspaces::VirtualDesktopManager* vdm)
{
    if (m_virtualDesktopManager) {
        disconnect(m_virtualDesktopManager, nullptr, this, nullptr);
    }

    m_virtualDesktopManager = vdm;
    connectVirtualDesktopSignals();
}

void LayoutService::connectVirtualDesktopSignals()
{
    if (m_virtualDesktopManager) {
        connect(m_virtualDesktopManager, &PhosphorWorkspaces::VirtualDesktopManager::desktopCountChanged, this,
                &LayoutService::virtualDesktopCountChanged);
        // The count and the names normally commit together at KWin's count
        // change, but in the manager's fallback (KWin's desktop signals not
        // adding up to a list) a growing count can still go out before the
        // list that names the new desktop, so a reader of the count alone
        // keeps the old names and the names are relayed on their own (F1101).
        m_relayedDesktopNames = displayDesktopNames();
        m_relayedDesktopIds = m_virtualDesktopManager->desktopIds();
        connect(m_virtualDesktopManager, &PhosphorWorkspaces::VirtualDesktopManager::desktopsChanged, this, [this]() {
            // The ids first: a client that keeps desktop numbers moves them
            // through the old and the new list before it reads the names.
            const QStringList ids = m_virtualDesktopManager->desktopIds();
            if (ids != m_relayedDesktopIds) {
                m_relayedDesktopIds = ids;
                Q_EMIT virtualDesktopIdsChanged(ids);
            }
            const QStringList names = displayDesktopNames();
            if (names != m_relayedDesktopNames) {
                m_relayedDesktopNames = names;
                Q_EMIT virtualDesktopNamesChanged(names);
            }
        });
    }
}

void LayoutService::invalidateCache()
{
    m_cachedActiveLayoutJson.clear();
    m_cachedActiveLayoutId = QUuid();
    m_cachedLayoutJson.clear();
}

void LayoutService::notifyLayoutListChanged()
{
    invalidateCache();
    Q_EMIT layoutListChanged();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Helper Methods
// ═══════════════════════════════════════════════════════════════════════════════

std::optional<QUuid> LayoutService::parseAndValidateUuid(const QString& id, const QString& operation) const
{
    return Lookups::parseAndValidateUuid(id, operation, lcDbusLayout);
}

bool LayoutService::requiresManualLayoutValidation(const QString& layoutId)
{
    return !PhosphorLayout::LayoutId::isAutotile(layoutId) && !PhosphorLayout::LayoutId::isScrolling(layoutId)
        && layoutId != PhosphorZones::NoSnappingLayout;
}

PhosphorZones::Layout* LayoutService::getValidatedLayout(const QString& id, const QString& operation)
{
    auto uuidOpt = parseAndValidateUuid(id, operation);
    if (!uuidOpt) {
        return nullptr;
    }

    auto* layout = m_layoutManager->layoutById(*uuidOpt);
    if (!layout) {
        qCWarning(lcDbusLayout) << "Cannot" << operation << "- layout not found:" << id;
        return nullptr;
    }

    return layout;
}

bool LayoutService::validateNonEmpty(const QString& value, const QString& paramName, const QString& operation) const
{
    return Lookups::validateNonEmpty(value, paramName, operation, lcDbusLayout);
}

bool LayoutService::validateDesktopNumber(int virtualDesktop, const QString& operation, bool allowZero) const
{
    return Lookups::validateDesktopNumber(virtualDesktop, operation, lcDbusLayout, allowZero);
}

std::optional<QJsonObject> LayoutService::parseJsonObject(const QString& jsonString, const QString& operation) const
{
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(jsonString.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        qCWarning(lcDbusLayout) << "Invalid JSON for" << operation << "- parse error:" << parseError.errorString()
                                << "at offset" << parseError.offset;
        return std::nullopt;
    }

    if (!doc.isObject()) {
        qCWarning(lcDbusLayout) << "JSON for" << operation << "is not an object";
        return std::nullopt;
    }

    return doc.object();
}

// ═══════════════════════════════════════════════════════════════════════════════
// PhosphorZones::Layout Queries
// ═══════════════════════════════════════════════════════════════════════════════

QString LayoutService::getActiveLayout()
{
    // Return the default layout (settings-based fallback) rather than
    // the transient internal active layout, so KCM and other D-Bus
    // consumers see the user's configured default.
    auto* layout = m_layoutManager->defaultLayout();
    if (!layout) {
        return QString();
    }

    if (m_cachedActiveLayoutId == layout->id() && !m_cachedActiveLayoutJson.isEmpty()) {
        return m_cachedActiveLayoutJson;
    }

    m_cachedActiveLayoutJson = QString::fromUtf8(QJsonDocument(layout->toJson()).toJson());
    m_cachedActiveLayoutId = layout->id();
    return m_cachedActiveLayoutJson;
}

QStringList LayoutService::getLayoutList()
{
    // Sort order is pull-model: this re-sorts from the current ordering
    // settings on every call, and no layoutListChanged is wired to an
    // ordering change (none of the three order signals reaches the emit
    // sites — same contract as the pre-existing snapping/tiling orders).
    // A client that caches the list keeps its old order until the next
    // layout mutation broadcast; the shipping settings app is unaffected
    // because it writes orders through its own in-process Settings.
    QStringList result;

    const auto entries = PhosphorZones::LayoutUtils::buildUnifiedLayoutList(
        m_layoutManager, m_algorithmRegistry, /*includeAutotile=*/true,
        PhosphorZones::LayoutUtils::buildCustomOrder(m_settings, /*includeManual=*/true, /*includeAutotile=*/true,
                                                     /*includeScrollingTemplates=*/true),
        m_autotileLayoutSource, /*autotilePreviewCanvas=*/{}, m_layoutManager->scrollingTemplateStore());
    for (const auto& entry : entries) {
        QJsonObject json = PhosphorEngineRuntime::toJson(entry);

        // Enrich manual-layout entries with Layout-specific fields that
        // LayoutPreview doesn't carry (hasSystemOrigin, hiddenFromSelector,
        // defaultOrder, allow-lists).
        auto uuidOpt = Utils::parseUuid(entry.id);
        if (uuidOpt && entry.isScrollingTemplate) {
            // Template entries share the unprefixed braced-UUID id form with layouts but
            // have no Layout object; their one enrichment is the shadow mark
            // (a user copy of a bundled template), read from the store.
            if (const auto* store = m_layoutManager->scrollingTemplateStore()) {
                json[PhosphorZones::ZoneJsonKeys::HasSystemOrigin] = store->templateById(*uuidOpt).hasSystemOrigin;
            }
        } else if (uuidOpt) {
            PhosphorZones::Layout* layout = m_layoutManager->layoutById(*uuidOpt);
            if (layout) {
                json[PhosphorZones::ZoneJsonKeys::HasSystemOrigin] = layout->hasSystemOrigin();
                json[PhosphorZones::ZoneJsonKeys::HiddenFromSelector] = layout->hiddenFromSelector();
                if (layout->defaultOrder() != PhosphorZones::Layout::DefaultOrderUnset) {
                    json[PhosphorZones::ZoneJsonKeys::DefaultOrder] = layout->defaultOrder();
                }

                // Include allow-lists so KCM can show the filter badge
                PhosphorZones::LayoutUtils::serializeAllowLists(json, layout->allowedScreens(),
                                                                layout->allowedDesktops(), layout->allowedActivities());
            }
        } else if (PhosphorLayout::LayoutId::isAutotile(entry.id)) {
            // Autotile entries have no Layout object; their hiddenFromSelector
            // (curated-picker state) lives in the unified sidecar keyed by
            // "autotile:<id>". Surface it so the settings list shows the eye
            // toggle's true state.
            const QString algoId = PhosphorLayout::LayoutId::extractAlgorithmId(entry.id);
            if (!algoId.isEmpty()) {
                const QJsonObject overrides = m_layoutManager->loadAutotileOverrides(algoId);
                json[PhosphorZones::ZoneJsonKeys::HiddenFromSelector] =
                    overrides.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(false);
            }
        }

        result.append(QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact)));
    }

    return result;
}

QString LayoutService::getLayout(const QString& id)
{
    // Handle autotile algorithm preview layouts
    if (PhosphorLayout::LayoutId::isAutotile(id)) {
        QString algoId = PhosphorLayout::LayoutId::extractAlgorithmId(id);
        auto* algo = m_algorithmRegistry ? m_algorithmRegistry->algorithm(algoId) : nullptr;
        if (!algo) {
            qCWarning(lcDbusLayout) << "Autotile algorithm not found:" << algoId;
            return QString();
        }
        // previewFromAlgorithm applies configured params (active-algorithm
        // maxWindows, master-count, split-ratio) when the caller passes a
        // non-positive windowCount, so no adapter helper is needed here.
        PhosphorLayout::LayoutPreview preview =
            PhosphorTiles::previewFromAlgorithm(algoId, algo, -1, m_algorithmRegistry);
        // getLayout returns a Layout-schema document (editor parser contract);
        // the flat preview schema belongs to getLayoutPreview*, not here.
        QJsonObject json = autotilePreviewToLayoutJson(preview);
        // Apply stored per-algorithm overrides (gaps, visibility, shader)
        QJsonObject overrides = m_layoutManager->loadAutotileOverrides(algoId);
        for (auto it = overrides.constBegin(); it != overrides.constEnd(); ++it) {
            json[it.key()] = it.value();
        }
        return QString::fromUtf8(QJsonDocument(json).toJson());
    }

    auto uuidOpt = parseAndValidateUuid(id, QStringLiteral("get layout"));
    if (!uuidOpt) {
        return QString();
    }
    QUuid uuid = *uuidOpt;

    if (m_cachedLayoutJson.contains(uuid)) {
        return m_cachedLayoutJson[uuid];
    }

    auto* layout = m_layoutManager->layoutById(uuid);
    if (!layout) {
        qCWarning(lcDbusLayout) << "Layout not found:" << id;
        return QString();
    }

    QString json = QString::fromUtf8(QJsonDocument(layout->toJson()).toJson());
    m_cachedLayoutJson[uuid] = json;
    return json;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Visibility Filtering
// ═══════════════════════════════════════════════════════════════════════════════

void LayoutService::invalidateLayoutJsonCacheFor(const QUuid& uuid)
{
    m_cachedLayoutJson.remove(uuid);
    if (m_cachedActiveLayoutId == uuid) {
        m_cachedActiveLayoutId = QUuid();
        m_cachedActiveLayoutJson.clear();
    }
}

// Property-name constants for the compact layoutPropertyChanged signal.
// Centralizes the wire format so the three mutators and any future
// subscriber-side dispatcher cannot drift on spelling. Stored as
// `const QString` (via QStringLiteral's static UTF-16 storage) so the
// emit sites don't allocate a temporary QString on every property change.
namespace {
const QString kPropHidden = QStringLiteral("hidden");
const QString kPropAutoAssign = QStringLiteral("autoAssign");
const QString kPropAspectRatioClass = QStringLiteral("aspectRatioClass");
} // namespace

bool LayoutService::saveProperty(const PhosphorZones::Layout* layout, const std::function<bool(const QUuid&)>& save)
{
    const QUuid id = layout->id();
    const QVector<PhosphorZones::Layout*> before = m_layoutManager->layouts();
    const bool isSaved = [&] {
        // layoutPropertyChanged tells of the change, and the list is the same.
        const QScopedValueRollback quiet(m_savesProperty, true);
        return save(id);
    }();
    // The save found changes of another program in the file and loaded the
    // layouts anew, so there is more to tell. The old layouts go later. One
    // whose file cannot be read stays, so this compares all of them.
    if (m_layoutManager->layouts() != before) {
        Q_EMIT layoutListChanged();
    }
    // A later getLayout() serializes the layout with the new value.
    invalidateLayoutJsonCacheFor(id);
    return isSaved;
}

bool LayoutService::setLayoutHidden(const QString& layoutId, bool hidden)
{
    // Autotile algorithms have no backing Layout object — their per-id settings
    // (here, hiddenFromSelector for the curated picker) live in the unified
    // layout-settings.json sidecar keyed by "autotile:<id>".
    if (PhosphorLayout::LayoutId::isAutotile(layoutId)) {
        const QString algoId = PhosphorLayout::LayoutId::extractAlgorithmId(layoutId);
        // A bare "autotile:" id yields an empty algorithm key; writing under it
        // would create an orphan sidecar entry no algorithm maps to. Mirror
        // updateLayout's guard and reject it.
        if (algoId.isEmpty()) {
            qCWarning(lcDbusLayout) << "setLayoutHidden: autotile id with empty algorithm id rejected:" << layoutId;
            return false;
        }
        const QString hiddenKey = PhosphorZones::ZoneJsonKeys::HiddenFromSelector;
        m_layoutManager->rereadLayoutSettingsAfterFailure();
        QJsonObject overrides = m_layoutManager->loadAutotileOverrides(algoId);
        if (overrides.value(hiddenKey).toBool(false) == hidden) {
            return true;
        }
        // Persist only the hiding state; drop the key on re-show so the entry
        // collapses back to the algorithm default instead of storing "false".
        if (hidden) {
            overrides.insert(hiddenKey, true);
        } else {
            overrides.remove(hiddenKey);
        }
        if (!m_layoutManager->saveAutotileOverrides(algoId, overrides)) {
            return false;
        }
        qCInfo(lcDbusLayout) << "Set autotile" << layoutId << "hidden:" << hidden;
        Q_EMIT layoutPropertyChanged(layoutId, kPropHidden, QVariant(hidden));
        return true;
    }

    return setLayoutFlags(layoutId, {.hidden = hidden, .autoAssign = {}, .aspectRatioClass = {}});
}

bool LayoutService::setLayoutAutoAssign(const QString& layoutId, bool enabled)
{
    return setLayoutFlags(layoutId, {.hidden = {}, .autoAssign = enabled, .aspectRatioClass = {}});
}

bool LayoutService::setLayoutAspectRatioClass(const QString& layoutId, int aspectRatioClass)
{
    return setLayoutFlags(layoutId, {.hidden = {}, .autoAssign = {}, .aspectRatioClass = aspectRatioClass});
}

bool LayoutService::setLayoutFlags(const QString& layoutId, PhosphorZones::LayoutRegistry::LayoutFlags flags)
{
    m_layoutManager->rereadLayoutSettingsAfterFailure();
    const auto* layout = getValidatedLayout(layoutId, QStringLiteral("set layout flags"));
    if (!layout) {
        return false;
    }
    // The bus hands us a raw int and any session process can reach it, so
    // normalize once, up front: the emitted value must be the stored one.
    if (flags.aspectRatioClass) {
        flags.aspectRatioClass =
            static_cast<int>(PhosphorLayout::ScreenClassification::fromJsonValue(QJsonValue(*flags.aspectRatioClass)));
    }
    // A flag that has its value is no change: a settled checkbox must not send
    // no-op reloads to the subscribers.
    if (flags.hidden == layout->hiddenFromSelector()) {
        flags.hidden.reset();
    }
    if (flags.autoAssign == layout->autoAssign()) {
        flags.autoAssign.reset();
    }
    if (flags.aspectRatioClass == static_cast<int>(layout->aspectRatioClass())) {
        flags.aspectRatioClass.reset();
    }
    if (!flags.hidden && !flags.autoAssign && !flags.aspectRatioClass) {
        return true;
    }
    if (!saveProperty(layout, [this, &flags](const QUuid& id) {
            return m_layoutManager->setLayoutFlags(id, flags);
        })) {
        return false;
    }

    // The compact property signal (3 strings + 1 value over the wire) instead of
    // layoutChanged with the full 5–20 KB JSON payload. layoutListChanged is
    // likewise not emitted — the list didn't change.
    const auto announce = [this, &layoutId](const QString& property, const QVariant& value) {
        qCInfo(lcDbusLayout) << "Set layout" << layoutId << property << value;
        Q_EMIT layoutPropertyChanged(layoutId, property, value);
    };
    if (flags.hidden) {
        announce(kPropHidden, *flags.hidden);
    }
    if (flags.autoAssign) {
        announce(kPropAutoAssign, *flags.autoAssign);
    }
    if (flags.aspectRatioClass) {
        announce(kPropAspectRatioClass, *flags.aspectRatioClass);
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════════
// PhosphorZones::Layout Management
// ═══════════════════════════════════════════════════════════════════════════════

void LayoutService::setActiveLayout(const QString& id)
{
    auto* layout = getValidatedLayout(id, QStringLiteral("set active layout"));
    if (!layout) {
        return;
    }

    m_layoutManager->setActiveLayoutById(layout->id());
}

void LayoutService::applyQuickLayout(int mode, int number, const QString& screenId)
{
    // Same range refusal as the get/set/batch slot verbs. The registry treats
    // an out-of-range number as an unset slot and no-ops silently, so without
    // this the caller gets no trace of a typo'd slot number.
    if (number < 1 || number > PhosphorProtocol::Service::QuickLayoutSlotCount) {
        qCWarning(lcDbusLayout)
            << "Invalid quick layout slot number:" << number
            << QStringLiteral("(must be 1-%1)").arg(PhosphorProtocol::Service::QuickLayoutSlotCount);
        return;
    }

    const auto slotMode = quickSlotMode(mode);
    if (!slotMode) {
        qCWarning(lcDbusLayout) << "applyQuickLayout: mode" << mode << "carries no quick slots — ignored";
        return;
    }
    // No screenId guard: an empty screen is legal here, and LayoutRegistry
    // documents it as such. applyLayoutToScreen skips the per-screen assignment
    // and just updates the global active layout, which is what the caller with no
    // focused screen wants (LayoutRegistry::cycleLayoutImpl relies on the same
    // behavior).
    m_layoutManager->applyQuickLayout(*slotMode, number, PhosphorScreens::ScreenIdentity::idForName(screenId));
}

QString LayoutService::createLayout(const QString& name, const QString& type)
{
    if (!validateNonEmpty(name, QStringLiteral("name"), QStringLiteral("create layout"))) {
        return QString();
    }

    std::unique_ptr<PhosphorZones::Layout> layout(PhosphorZones::LayoutFactory::create(type, m_layoutManager));
    if (!layout) {
        qCWarning(lcDbusLayout) << "Failed to create layout of type:" << type;
        return QString();
    }

    // D-Bus boundary clamp: callers can bypass the editor UI's name cap.
    layout->setName(clampName(name));

    // Auto-detect aspect ratio class from the primary screen (virtual-screen-aware)
    const QString primaryId = Utils::primaryScreenId(m_screenManager);
    QRect geo = (!primaryId.isEmpty() && m_screenManager) ? m_screenManager->screenGeometry(primaryId) : QRect{};
    if (!geo.isValid()) {
        if (QScreen* screen = Utils::primaryScreen()) {
            geo = screen->geometry();
        }
    }
    if (geo.isValid()) {
        layout->setAspectRatioClass(PhosphorLayout::ScreenClassification::classify(geo.width(), geo.height()));
    }

    const PhosphorZones::Layout* const added = m_layoutManager->addSavedLayout(std::move(layout));
    if (!added) {
        qCWarning(lcDbusLayout) << "Failed to save the new layout" << name;
        return QString();
    }

    qCInfo(lcDbusLayout) << "Created layout" << name << "of type" << type;
    // Addition-specific companion to layoutListChanged (emitted by the
    // PhosphorZones::LayoutRegistry::layoutsChanged fan-out). Subscribers that only care
    // about new layouts — e.g. the settings list auto-select path — can
    // react without diffing the full list.
    const QString newId = added->id().toString();
    Q_EMIT layoutCreated(newId);
    return newId;
}

bool LayoutService::deleteLayout(const QString& id)
{
    auto* layout = getValidatedLayout(id, QStringLiteral("delete layout"));
    if (!layout) {
        return false;
    }

    if (layout->isSystemLayout()) {
        qCWarning(lcDbusLayout) << "Cannot delete system layout:" << id;
        return false;
    }

    QUuid uuid = layout->id();
    const QString deletedId = uuid.toString();
    // The registry REFUSES the removal when it cannot keep the layout, its
    // file and its settings sidecar mutually consistent (an unwritable
    // sidecar, an undeletable layout file). The layout is then still
    // registered and still in the list, so announcing the deletion would make
    // subscribers evict per-layout state for a layout that still exists —
    // and no layoutsChanged follows to put it back.
    if (!m_layoutManager->removeLayoutById(uuid)) {
        qCWarning(lcDbusLayout) << "Layout removal refused by the registry — keeping layout" << id;
        return false;
    }

    m_cachedLayoutJson.remove(uuid);
    if (m_cachedActiveLayoutId == uuid) {
        m_cachedActiveLayoutId = QUuid();
        m_cachedActiveLayoutJson.clear();
    }
    qCInfo(lcDbusLayout) << "Deleted layout" << id;
    // removeLayoutById's purge already emits LayoutRegistry::quickLayoutSlotsChanged
    // (forwarded by connectLayoutManagerSignals) whenever a slot actually changed.
    // Deletion-specific companion to layoutListChanged — lets subscribers
    // evict per-layout state keyed by UUID before the list refresh lands.
    Q_EMIT layoutDeleted(deletedId);
    return true;
}

QString LayoutService::duplicateLayout(const QString& id)
{
    m_layoutManager->rereadLayoutSettingsAfterFailure();
    auto* source = getValidatedLayout(id, QStringLiteral("duplicate layout"));
    if (!source) {
        return QString();
    }

    // The registry has no name limit of its own, so the name gets the boundary
    // clamp here, like every other name-producing entry point. Trim the BASE,
    // not the result: a tail clamp on a long name would cut the suffix off and
    // leave the copy visually identical to its source. clampName's surrogate
    // back-off keeps the reduced-budget cut from splitting a pair.
    const QString suffix = PhosphorZones::LayoutRegistry::duplicateNameSuffix();
    const auto* duplicate = m_layoutManager->duplicateLayout(
        source, clampName(source->name(), MaxLayoutNameLength - suffix.size()) + suffix);
    if (!duplicate) {
        qCWarning(lcDbusLayout) << "Failed to duplicate layout:" << id;
        return QString();
    }

    qCInfo(lcDbusLayout) << "Duplicated layout" << id << "to" << duplicate->id();
    const QString dupId = duplicate->id().toString();
    Q_EMIT layoutCreated(dupId);
    return dupId;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Quick PhosphorZones::Layout Slots
// ═══════════════════════════════════════════════════════════════════════════════

QString LayoutService::getQuickLayoutSlot(int mode, int slotNumber)
{
    if (slotNumber < 1 || slotNumber > PhosphorProtocol::Service::QuickLayoutSlotCount) {
        qCWarning(lcDbusLayout)
            << "Invalid quick layout slot number:" << slotNumber
            << QStringLiteral("(must be 1-%1)").arg(PhosphorProtocol::Service::QuickLayoutSlotCount);
        return QString();
    }

    // Return raw assignment ID (UUID string or autotile ID)
    const auto slotMode = quickSlotMode(mode);
    if (!slotMode) {
        qCWarning(lcDbusLayout) << "getQuickLayoutSlot: mode" << mode << "carries no quick slots";
        return QString();
    }
    auto slots = m_layoutManager->quickLayoutSlots(*slotMode);
    return slots.value(slotNumber);
}

void LayoutService::setQuickLayoutSlot(int mode, int slotNumber, const QString& layoutId)
{
    if (slotNumber < 1 || slotNumber > PhosphorProtocol::Service::QuickLayoutSlotCount) {
        qCWarning(lcDbusLayout)
            << "Invalid quick layout slot number:" << slotNumber
            << QStringLiteral("(must be 1-%1)").arg(PhosphorProtocol::Service::QuickLayoutSlotCount);
        return;
    }

    // Validate UUID format for manual layouts (skip for autotile IDs)
    if (!layoutId.isEmpty() && !PhosphorLayout::LayoutId::isAutotile(layoutId)) {
        auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("set quick layout slot"));
        if (!uuidOpt) {
            return;
        }
    }

    const auto slotMode = quickSlotMode(mode);
    if (!slotMode) {
        qCWarning(lcDbusLayout) << "setQuickLayoutSlot: mode" << mode << "carries no quick slots — ignored";
        return;
    }
    m_layoutManager->setQuickLayoutSlot(*slotMode, slotNumber, layoutId);
    // Attempt wording, not success: the registry returns void and refuses a
    // layout/template id it cannot resolve, warning on its own way out. A
    // "Set ... to" line here would claim a write that never happened.
    qCInfo(lcDbusLayout) << "Requested quick layout slot" << slotNumber << "mode" << mode << "set to" << layoutId;
}

void LayoutService::setAllQuickLayoutSlots(int mode, const QVariantMap& slots)
{
    QHash<int, QString> parsedSlots;

    for (auto it = slots.begin(); it != slots.end(); ++it) {
        bool ok;
        int slotNumber = it.key().toInt(&ok);
        if (!ok || slotNumber < 1 || slotNumber > PhosphorProtocol::Service::QuickLayoutSlotCount) {
            qCWarning(lcDbusLayout)
                << "Invalid slot key:" << it.key()
                << QStringLiteral("(must be 1-%1)").arg(PhosphorProtocol::Service::QuickLayoutSlotCount);
            continue;
        }

        QString layoutId = it.value().toString();
        if (!layoutId.isEmpty() && !PhosphorLayout::LayoutId::isAutotile(layoutId)) {
            auto uuidOpt = parseAndValidateUuid(layoutId, QStringLiteral("batch quick layout slot"));
            if (!uuidOpt) {
                continue;
            }
        }
        parsedSlots[slotNumber] = layoutId;
    }

    const auto slotMode = quickSlotMode(mode);
    if (!slotMode) {
        qCWarning(lcDbusLayout) << "setAllQuickLayoutSlots: mode" << mode << "carries no quick slots — ignored";
        return;
    }
    m_layoutManager->setAllQuickLayoutSlots(*slotMode, parsedSlots);
    qCInfo(lcDbusLayout) << "Batch set" << parsedSlots.size() << "quick layout slots mode" << mode;
}

QVariantMap LayoutService::getAllQuickLayoutSlots(int mode)
{
    QVariantMap result;
    const auto slotMode = quickSlotMode(mode);
    if (!slotMode) {
        qCWarning(lcDbusLayout) << "getAllQuickLayoutSlots: mode" << mode << "carries no quick slots";
        return result;
    }
    auto slots = m_layoutManager->quickLayoutSlots(*slotMode);
    for (auto it = slots.begin(); it != slots.end(); ++it) {
        result[QString::number(it.key())] = it.value();
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Virtual Desktop Info
// ═══════════════════════════════════════════════════════════════════════════════

int LayoutService::getVirtualDesktopCount()
{
    return m_virtualDesktopManager ? m_virtualDesktopManager->desktopCount() : 1;
}

QStringList LayoutService::getVirtualDesktopNames()
{
    return displayDesktopNames();
}

QStringList LayoutService::getVirtualDesktopIds()
{
    return m_virtualDesktopManager ? m_virtualDesktopManager->desktopIds() : QStringList();
}

QStringList LayoutService::displayDesktopNames() const
{
    const auto fallback = [](int position) {
        return RuntimeI18n::tr("Desktop %1").arg(position);
    };
    if (!m_virtualDesktopManager) {
        return QStringList{fallback(1)};
    }
    QStringList names = m_virtualDesktopManager->rawDesktopNames();
    const int count = qMax(m_virtualDesktopManager->desktopCount(), static_cast<int>(names.size()));
    for (int i = 0; i < count; ++i) {
        if (i >= names.size()) {
            names.append(fallback(i + 1));
        } else if (names.at(i).isEmpty()) {
            names[i] = fallback(i + 1);
        }
    }
    return names;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Settings Access
// ═══════════════════════════════════════════════════════════════════════════════

void LayoutService::setSettings(ISettings* settings)
{
    m_settings = settings;
}

void LayoutService::setAlgorithmRegistry(PhosphorTiles::ITileAlgorithmRegistry* registry)
{
    m_algorithmRegistry = registry;
}

void LayoutService::setAutotileLayoutSource(PhosphorLayout::ILayoutSource* source)
{
    m_autotileLayoutSource = source;
}

void LayoutService::setTiledWindowCountProvider(std::function<std::optional<int>(const QString& screenId)> provider)
{
    m_tiledWindowCountProvider = std::move(provider);
}

void LayoutService::setRunningModeResolver(RunningModeResolver resolver)
{
    m_runningModeResolver = std::move(resolver);
}

void LayoutService::setDefaultAlgorithmProvider(std::function<QString()> provider)
{
    m_defaultAlgorithmProvider = std::move(provider);
}

void LayoutService::scheduleScreenStatesCheck()
{
    // Already queued for this pass: the one comparison covers this call too.
    if (!m_screenStatesCheck.isActive()) {
        m_screenStatesCheck.start();
    }
}

void LayoutService::cancelScreenStatesCheck()
{
    m_screenStatesCheck.stop();
    m_editedContexts.clear();
}

void LayoutService::announceRuleEdit(const QSet<QPair<QString, int>>& contexts)
{
    if (contexts.isEmpty() || !m_screenManager) {
        return;
    }
    const QStringList screenIds = m_screenManager->effectiveScreenIds();
    for (const auto& [ruleScreenId, desktop] : contexts) {
        // A rule that turns off a mode can also name the connector. The variants of a virtual screen have its monitor,
        // and that would also match the other parts of the monitor.
        const QStringList names = PhosphorIdentity::VirtualScreenId::isVirtual(ruleScreenId)
            ? QStringList{ruleScreenId}
            : PhosphorScreens::ScreenIdentity::variantsFor(ruleScreenId);
        for (const QString& screenId : screenIds) {
            // A rule of a monitor is also the one of its virtual screens.
            if (names.isEmpty() || names.contains(screenId)
                || names.contains(PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId))) {
                m_editedContexts.insert(qMakePair(screenId, desktop));
            }
        }
    }
    scheduleScreenStatesCheck();
}

void LayoutService::checkScreenStates()
{
    // During a save batch these signals wait for its end. Taken first, because a receiver can call back into this
    // service.
    if (!m_suppressScreenLayoutSignal) {
        const QSet<QPair<QString, int>> edited = std::exchange(m_editedContexts, {});
        for (const auto& [screenId, desktop] : edited) {
            Q_EMIT screenLayoutChanged(
                screenId, m_layoutManager->assignmentIdForScreen(screenId, desktop, m_layoutManager->currentActivity()),
                desktop);
        }
    }
    // The whole answer, so a field added to getScreenStates later is covered
    // without touching this. A handful of screens, once per turn at most.
    const QString states = getScreenStates();
    if (states == m_lastScreenStatesJson) {
        return;
    }
    m_lastScreenStatesJson = states;
    Q_EMIT screenStatesChanged();
}

void LayoutService::setLayoutSource(PhosphorLayout::ILayoutSource* source)
{
    // The adaptor is a QDBusAbstractAdaptor child of the service-owning
    // QObject — signal plumbing and the coalesce QTimer live on this
    // thread only. Catch cross-thread setters at dev time before they
    // cause subtle double-emit races.
    Q_ASSERT(QThread::currentThread() == thread());
    // The daemon/editor/settings each call setLayoutSource exactly once
    // during init(); allow idempotent re-assignment with the same pointer
    // but trip on a silent swap that would leave stale connections wired.
    // Release-build behavior is intentionally lenient: the disconnect-
    // by-receiver block below already drops the prior connection, so a
    // re-wire that escapes debug only loses the OLD source's coalesced
    // emissions (the new source's are wired on the next branch). Asserts
    // catch the dev-time programmer error; release degrades to single-
    // source-wins rather than a hard crash so a misconfigured
    // composition root stays observable instead of unkillable.
    Q_ASSERT_X(!m_layoutSource || m_layoutSource == source, "LayoutService::setLayoutSource",
               "rebinding to a different ILayoutSource is a programmer error — debug asserts; release silently "
               "swaps to the new source (old source's coalesce-timer connection is dropped first)");

    if (m_layoutSource == source)
        return;

    // Drop any prior connection into the coalesce timer before rebinding.
    // Disconnect-by-receiver: the timer is the only sink we ever wire
    // contentsChanged into, so the narrow target keeps unrelated signal
    // fan-outs on @p source intact.
    if (m_layoutSource) {
        disconnect(m_layoutSource, nullptr, &m_layoutSourceCoalesce, nullptr);
    }

    m_layoutSource = source;

    if (!m_layoutSource) {
        // Explicit clear: stop any in-flight coalesce so the next
        // setLayoutSource(non-null) doesn't trip its initial timeout()
        // for stale state. Mirrors invalidateCache() above — the cache
        // is already nuked because subsequent getLayoutPreviewList()
        // bails on the null source check.
        m_layoutSourceCoalesce.stop();
        return;
    }

    // Coalesce bursts of contentsChanged (AlgorithmRegistry churn on
    // startup, scripted-algorithm hot-reload) into one layoutListChanged
    // D-Bus emission — see m_layoutSourceCoalesce member comment.
    // The timer is the context, so that the disconnect above finds it.
    connect(m_layoutSource, &PhosphorLayout::ILayoutSource::contentsChanged, &m_layoutSourceCoalesce, [this]() {
        if (!m_savesProperty) {
            m_layoutSourceCoalesce.start();
        }
    });
    // Kick the coalesce timer once on bind so a fully-populated source
    // (typical for AutotileLayoutSource over a registry that's been
    // populated synchronously by the built-in registration sweep) still
    // produces a layoutListChanged D-Bus emission for any client that
    // attached before this bind. One extra signal at startup is cheap;
    // a never-invalidated client cache is not.
    m_layoutSourceCoalesce.start();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Source-agnostic PhosphorZones::Layout Preview (PhosphorLayout::ILayoutSource bridge)
// ═══════════════════════════════════════════════════════════════════════════════

QString LayoutService::getLayoutPreviewList()
{
    if (!m_layoutSource) {
        return QStringLiteral("[]");
    }
    QJsonArray array;
    const auto previews = m_layoutSource->availableLayouts();
    for (const auto& preview : previews) {
        array.append(PhosphorEngineRuntime::toJson(preview));
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QString LayoutService::getLayoutPreview(const QString& id, int windowCount)
{
    if (!m_layoutSource || id.isEmpty()) {
        return QStringLiteral("{}");
    }
    const auto preview = m_layoutSource->previewAt(id, windowCount);
    if (preview.id.isEmpty()) {
        // ILayoutSource contract: empty id signals "unknown to this source".
        return QStringLiteral("{}");
    }
    return QString::fromUtf8(QJsonDocument(PhosphorEngineRuntime::toJson(preview)).toJson(QJsonDocument::Compact));
}

} // namespace PhosphorEngineRuntime
