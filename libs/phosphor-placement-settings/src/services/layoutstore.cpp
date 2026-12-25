// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "layoutstore.h"

#include <PhosphorEngineRuntime/DaemonScreenScale.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include "placementsettingsnamespace.h"
#include "placementi18n.h"
#include "rules/ruleauthoring.h"
#include "utils/dbusutils.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/LayoutPreviewSerialize.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorProtocol/ClientHelpers.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutComputeService.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScreen>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {
/// Upper bound on a scrolling-template file this app will read into memory.
/// Matches the profile-tree bound in the settings D-Bus adaptor.
constexpr qint64 kMaxTemplateFileBytes = 64 * 1024;
// The largest file of another program's layouts that the import hands to the
// host's source (PlacementSettingsHost.h, LayoutImportSource::importFile).
constexpr qint64 kMaxLayoutImportFileBytes = 1024 * 1024;
} // namespace

// ── The layout list ─────────────────────────────────────────────────────────

void beginDaemonRead(LayoutList& list)
{
    ++list.pendingDaemonReads;
    // Whatever an earlier cycle held back is superseded by the reload that
    // follows, which re-stashes the freshly-scanned view.
    list.withheldLocal.reset();
}

bool adoptLocalLayouts(LayoutList& list, QVariantList local)
{
    // Withhold the local view while a D-Bus getLayoutList call is in flight.
    // It carries no daemon-side enrichment, so publishing it now would drop
    // that off every entry for the length of the round trip and force a
    // second full model rebuild when the reply lands. The last reply adopts
    // what is held here only if the daemon turns out to be unreachable.
    if (list.pendingDaemonReads > 0) {
        list.withheldLocal = std::move(local);
        return false;
    }
    // Skip when the disk view matches what we already have: a daemon save
    // batch fires a reload per layout write, and identical payloads would
    // re-emit the model on each one. An empty view is published like any
    // other, so a wipe to zero layouts reaches the pages.
    if (list.layouts == local) {
        return false;
    }
    list.layouts = std::move(local);
    return true;
}

DaemonReplyOutcome adoptDaemonReply(LayoutList& list, std::optional<QVariantList> reply)
{
    DaemonReplyOutcome outcome;
    // Count this reply out first, so the local path resumes once nothing is
    // in flight. Guarded rather than a bare decrement: a stray second reply
    // must not drive the count negative and un-gate the local path while a
    // call is still pending.
    if (list.pendingDaemonReads > 0) {
        --list.pendingDaemonReads;
    }
    const bool lastInFlight = list.pendingDaemonReads == 0;
    // The replies come in the order of the reads, so the old ones come first.
    const bool isStale = list.staleDaemonReads > 0;
    if (isStale) {
        --list.staleDaemonReads;
    }
    // An error of an old read is no answer to the change either.
    if (isStale) {
        outcome.readAgain = lastInFlight;
        return outcome;
    }
    if (!reply) {
        if (!lastInFlight) {
            // A newer read is still in flight and owns the refresh.
            // Publishing the withheld local view here would strip the
            // enrichment off every card for the rest of that round trip.
            return outcome;
        }
        // Adopt the withheld local view. It is the only refresh the user gets
        // on this path, and it is newer than the list by definition. It is
        // absent when a successful reply already published enriched data for
        // this burst.
        std::optional<QVariantList> withheld;
        withheld.swap(list.withheldLocal);
        if (withheld && list.layouts != *withheld) {
            list.layouts = std::move(*withheld);
        }
        // Drop a pending selection, so a later successful reload does not
        // select an id that the user has already left (or that another
        // session deleted).
        list.pendingSelectId.clear();
        // Announce even when the withheld view matched: local reloads that
        // landed inside the gate were held back too, and without this the
        // page waits for the next disk change to refresh.
        outcome.layoutsChanged = true;
        return outcome;
    }
    // Enriched data supersedes anything the local path held back, so a later
    // error in this burst cannot downgrade the page to the un-enriched view.
    list.withheldLocal.reset();
    // Skip the swap and the announce when the reply matches: the daemon is
    // the authority on the list, and every trigger of a read is a daemon
    // broadcast or a mutation that went through the daemon. The selection
    // below fires even then.
    if (list.layouts != *reply) {
        list.layouts = std::move(*reply);
        outcome.layoutsChanged = true;
    }
    outcome.selectId = std::exchange(list.pendingSelectId, QString());
    return outcome;
}

void sortMergedLayoutList(QVariantList& list)
{
    std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap mapA = a.toMap();
        const QVariantMap mapB = b.toMap();
        const bool aIsAutotile = mapA.value(QStringLiteral("isAutotile")).toBool();
        const bool bIsAutotile = mapB.value(QStringLiteral("isAutotile")).toBool();
        if (aIsAutotile != bIsAutotile)
            return !aIsAutotile;
        return mapA.value(QStringLiteral("displayName")).toString().toLower()
            < mapB.value(QStringLiteral("displayName")).toString().toLower();
    });
}

QVariantList activeLayoutMatchOptions(const QVariantList& layouts)
{
    // Every row (manual layouts and autotile entries pass through unchanged),
    // with the NATIVE template rows transformed: a template entry's raw UUID
    // is not an ActiveLayout value (the context resolvers stamp the PREFIXED
    // "scrolling:<uuid>" form), so each template row is rewritten to that
    // wire id with a "Template: …" label.
    //
    // The bare "scrolling:" sentinel leads the list. It is the value a
    // Scrolling context stamps when it resolves NO template, so without an
    // entry for it the documented `ActiveLayout Equals "scrolling:"` rule
    // shape is unauthorable in the picker. Index 0 is the one slot that does
    // not shift as templates are added and renamed.
    QVariantList out;
    out.reserve(layouts.size() + 1);
    QVariantMap sentinel;
    sentinel[QStringLiteral("id")] = QString(PhosphorLayout::LayoutId::ScrollingId);
    sentinel[QStringLiteral("displayName")] = PlacementI18n::tr("Scrolling (no template)");
    out.append(sentinel);
    for (const QVariant& lv : layouts) {
        const QVariantMap m = lv.toMap();
        const QString id = m.value(QStringLiteral("id")).toString();
        if (m.value(QStringLiteral("isScrollingTemplate")).toBool()) {
            QVariantMap derived;
            derived[QStringLiteral("id")] = PhosphorLayout::LayoutId::makeScrollingId(id);
            derived[QStringLiteral("displayName")] =
                RuleAuthoring::templateDisplayLabel(m.value(QStringLiteral("displayName")).toString());
            out.append(derived);
            continue;
        }
        out.append(lv);
    }
    return out;
}

// ── LayoutStore ─────────────────────────────────────────────────────────────

LayoutStore::LayoutStore(PhosphorZones::LayoutRegistry& registry, const PhosphorLayout::LayoutSourceBundle& sources,
                         PhosphorZones::ScrollingTemplateStore& templates, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
    , m_sources(sources)
    , m_templates(templates)
{
    m_loadTimer.setSingleShot(true);
    m_loadTimer.setInterval(50);
    connect(&m_loadTimer, &QTimer::timeout, this, &LayoutStore::loadAsync);
    // Wired BEFORE the first loadLayouts(), so that load is routed through
    // it. On every registry reload, refresh the list from the local composite
    // (manual + autotile), so the pages rebind even when the daemon does not
    // broadcast (or is down). loadAsync also replaces the list with the
    // daemon-enriched view when the daemon is up. The two paths converge at
    // the list.
    connect(&m_registry, &PhosphorZones::LayoutRegistry::layoutsChanged, this, &LayoutStore::onRegistryReloaded);
    connect(&m_registry, &PhosphorZones::LayoutRegistry::layoutSettingsChanged, this,
            &LayoutStore::onLayoutSettingsChanged);
    // Seed the primary scale that recalcLocalLayouts reads. The first local
    // load runs before any answer can arrive, so a device-pixel layout's first
    // preview keeps its last scale until this reply reloads it. A new primary
    // screen invalidates the cache, which keys on the screen.
    if (auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(guiApp, &QGuiApplication::primaryScreenChanged, this, &LayoutStore::refreshPrimaryScreenScale);
    }
}

QVariantList LayoutStore::layouts() const
{
    return m_list.layouts;
}

QVariantList LayoutStore::activeLayoutMatchOptions() const
{
    return PhosphorPlacementSettings::activeLayoutMatchOptions(m_list.layouts);
}

PhosphorZones::LayoutRegistry& LayoutStore::registry() const
{
    return m_registry;
}

void LayoutStore::loadLocal()
{
    // Populate the in-process registry at startup and arm its directory and
    // sidecar watchers so later edits on disk reload live. loadLayouts() emits
    // layoutsChanged synchronously, which onRegistryReloaded routes through
    // recalcLocalLayouts(), so fixed-geometry layouts have their geometry on
    // the first read.
    m_registry.loadLayouts();
}

void LayoutStore::subscribeToDaemon(QStringList& failed)
{
    // Route every layout signal through the 50 ms scheduleLoad() debounce,
    // so a burst (an editor save sends layoutChanged and layoutListChanged
    // together) folds into one loadAsync() instead of a full preview
    // recompute and D-Bus round trip for each.
    const QString layoutIface = QString(PhosphorProtocol::Service::Interface::LayoutRegistry);
    DaemonDBus::subscribe(layoutIface, QStringLiteral("layoutCreated"), this, SLOT(scheduleLoad()), failed);
    DaemonDBus::subscribe(layoutIface, QStringLiteral("layoutDeleted"), this, SLOT(scheduleLoad()), failed);
    // layoutChanged fires when a layout is modified (editor saves, zone
    // changes, rename).
    DaemonDBus::subscribe(layoutIface, QStringLiteral("layoutChanged"), this, SLOT(scheduleLoad()), failed);
    // layoutPropertyChanged fires on compact property mutations (hidden,
    // autoAssign, aspectRatioClass).
    DaemonDBus::subscribe(layoutIface, QStringLiteral("layoutPropertyChanged"), this, SLOT(scheduleLoad()), failed);
    // layoutListChanged fires when the layout list changes (editor, import,
    // system layout reload).
    DaemonDBus::subscribe(layoutIface, QStringLiteral("layoutListChanged"), this, SLOT(scheduleLoad()), failed);
    // scrollingTemplatesChanged fires on template store CRUD (save, delete,
    // duplicate, rescan): reload the LOCAL read view first, so the bundle's
    // template source and export/open-file answer fresh, then the debounced
    // layout reload refreshes the cards.
    DaemonDBus::subscribe(layoutIface, QStringLiteral("scrollingTemplatesChanged"), this, SLOT(onTemplatesChanged()),
                          failed);
    // Screen geometry changes, a settled fractional scale among them,
    // refresh the cached primary scale that recalcLocalLayouts reads. Not
    // filtered to the primary screen: the refresh asks for the current
    // primary and reloads only on a real change.
    DaemonDBus::subscribe(QString(PhosphorProtocol::Service::Interface::Screen),
                          QStringLiteral("screenGeometryChanged"), this, SLOT(refreshPrimaryScreenScale()), failed);
}

void LayoutStore::scheduleLoad()
{
    m_loadTimer.start();
}

void LayoutStore::loadAsync()
{
    // Count this read in BEFORE the local reload: loadLayouts() drives
    // onRegistryReloaded synchronously, and that view carries none of the
    // daemon-side enrichment that the reply brings back. The gate withholds
    // it, and the last reply in flight adopts it only if the daemon turns
    // out to be unreachable.
    beginDaemonRead(m_list);
    // Refresh the in-process registry from disk before issuing the D-Bus read
    // so the local fallback preview stays current even if a filesystem watcher
    // event has not fired yet.
    m_registry.loadLayouts();

    auto* watcher = new QDBusPendingCallWatcher(
        PhosphorProtocol::ClientHelpers::asyncCall(PhosphorProtocol::Service::Interface::LayoutRegistry,
                                                   QStringLiteral("getLayoutList")),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        QDBusPendingReply<QStringList> reply = *w;
        std::optional<QVariantList> layouts;
        if (!reply.isError()) {
            QVariantList list;
            const QStringList layoutJsonList = reply.value();
            for (const QString& layoutJson : layoutJsonList) {
                const QJsonDocument doc = QJsonDocument::fromJson(layoutJson.toUtf8());
                if (!doc.isNull() && doc.isObject()) {
                    list.append(doc.object().toVariantMap());
                }
            }
            sortMergedLayoutList(list);
            layouts = std::move(list);
        }
        const DaemonReplyOutcome outcome = adoptDaemonReply(m_list, std::move(layouts));
        if (reply.isError()) {
            qCWarning(lcCore) << "Failed to load layouts (D-Bus):" << reply.error().message()
                              << (outcome.layoutsChanged
                                      ? "— falling back to the local manual-layout previews."
                                      : "— a newer request is still in flight, leaving the refresh to it.");
        }
        if (outcome.readAgain) {
            loadAsync();
        }
        if (outcome.layoutsChanged) {
            Q_EMIT layoutsChanged();
        }
        // Select after the model is populated.
        if (!outcome.selectId.isEmpty()) {
            Q_EMIT layoutAdded(outcome.selectId);
        }
    });
}

void LayoutStore::onRegistryReloaded()
{
    recalcLocalLayouts();
    // The zone-name list and the zone options come from the registry's Zone
    // objects, not from the LayoutPreview projection below (which carries
    // geometry and numbers only), so a rename that changes no preview still
    // has to reach them. Announced BEFORE the gates below, which key off the
    // preview list.
    Q_EMIT registryReloaded();
    QVariantList local = localLayoutPreviews();
    sortMergedLayoutList(local);
    if (adoptLocalLayouts(m_list, std::move(local))) {
        Q_EMIT layoutsChanged();
    }
}

void LayoutStore::onLayoutSettingsChanged()
{
    QVariantList local = localLayoutPreviews();
    sortMergedLayoutList(local);
    if (adoptLocalLayouts(m_list, std::move(local))) {
        Q_EMIT layoutsChanged();
    }
}

// Loads the on-disk layouts through the in-process LayoutRegistry and its
// source bundle, so the previews render even when the daemon is down (early
// launch, crash). Enriches each entry with the same per-layout metadata that
// LayoutService::getLayoutList adds (hasSystemOrigin, hiddenFromSelector,
// autoAssign, defaultOrder, allow-lists, and autotile hiddenFromSelector) so
// direct flag mutations and watcher reloads never strip card metadata.
//
// @note The local AlgorithmRegistry is independent of the daemon's, so
// daemon-side tuning (master count, split ratio, per-algorithm settings) does
// NOT reach these previews: they render with built-in defaults.
QVariantList LayoutStore::localLayoutPreviews() const
{
    QVariantList list;
    if (!m_sources.composite()) {
        return list;
    }
    const auto previews = m_sources.composite()->availableLayouts();
    list.reserve(previews.size());
    for (const auto& preview : previews) {
        QVariantMap map = toVariantMap(preview);
        const QUuid uuid = QUuid::fromString(preview.id);
        if (!uuid.isNull() && preview.isScrollingTemplate) {
            map[PhosphorZones::ZoneJsonKeys::HasSystemOrigin] = m_templates.templateById(uuid).hasSystemOrigin;
        } else if (!uuid.isNull()) {
            if (PhosphorZones::Layout* layout = m_registry.layoutById(uuid)) {
                map[PhosphorZones::ZoneJsonKeys::HasSystemOrigin] = layout->hasSystemOrigin();
                map[PhosphorZones::ZoneJsonKeys::HiddenFromSelector] = layout->hiddenFromSelector();
                map[PhosphorZones::ZoneJsonKeys::AutoAssign] = layout->autoAssign();
                if (layout->defaultOrder() != PhosphorZones::Layout::DefaultOrderUnset) {
                    map[PhosphorZones::ZoneJsonKeys::DefaultOrder] = layout->defaultOrder();
                }
                QJsonObject allowLists;
                PhosphorZones::LayoutUtils::serializeAllowLists(allowLists, layout->allowedScreens(),
                                                                layout->allowedDesktops(), layout->allowedActivities());
                for (auto it = allowLists.constBegin(); it != allowLists.constEnd(); ++it) {
                    map[it.key()] = it.value().toVariant();
                }
            }
        } else if (PhosphorLayout::LayoutId::isAutotile(preview.id)) {
            const QString algoId = PhosphorLayout::LayoutId::extractAlgorithmId(preview.id);
            if (!algoId.isEmpty()) {
                const QJsonObject overrides = m_registry.loadAutotileOverrides(algoId);
                map[PhosphorZones::ZoneJsonKeys::HiddenFromSelector] =
                    overrides.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(false);
            }
        }
        list.append(std::move(map));
    }
    return list;
}

void LayoutStore::recalcLocalLayouts()
{
    QScreen* primary = Utils::primaryScreen();
    if (!primary) {
        return;
    }
    // A layout counting fixed sizes in device pixels is laid out at the
    // output's logical scale; without it, its pixels are previewed as logical
    // ones. The scale is the one refreshPrimaryScreenScale cached, because
    // this runs on every local reload and must not block on the daemon. Zero
    // until the daemon has answered for the current primary screen, which
    // recalculateSync reads as "keep the layout's last scale".
    const qreal primaryScale =
        PhosphorScreens::ScreenIdentity::identifierFor(primary) == m_primaryScreenScaleId ? m_primaryScreenScale : 0.0;
    for (PhosphorZones::Layout* layout : m_registry.layouts()) {
        if (!layout) {
            continue;
        }
        // Settings app is a separate process without a daemon ScreenManager. Pass
        // nullptr and accept the Qt-availableGeometry fallback (this preview code
        // path doesn't need VS-aware sub-regions).
        PhosphorZones::LayoutComputeService::recalculateSync(
            layout, GeometryUtils::effectiveScreenGeometry(nullptr, layout, primary), primaryScale);
    }
}

void LayoutStore::refreshPrimaryScreenScale()
{
    // Numbered before the early return, so a request made while there is no
    // primary screen still retires any older one still in flight.
    const quint64 request = ++m_primaryScreenScaleRequest;
    QScreen* primary = Utils::primaryScreen();
    const QString screenId = primary ? PhosphorScreens::ScreenIdentity::identifierFor(primary) : QString();
    if (screenId.isEmpty()) {
        return;
    }
    auto* watcher = new QDBusPendingCallWatcher(
        PhosphorProtocol::ClientHelpers::asyncCall(PhosphorProtocol::Service::Interface::Screen,
                                                   QStringLiteral("getScreenInfo"), {screenId}),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, request, screenId](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (request != m_primaryScreenScaleRequest) {
            return;
        }
        // A failed or implausible reply keeps the last good scale, the same
        // "keep what you had" the recalc applies to a zero one.
        const qreal scale = parseDaemonScreenScale(w->reply(), screenId);
        if (scale <= 0.0 || (screenId == m_primaryScreenScaleId && scale == m_primaryScreenScale)) {
            return;
        }
        m_primaryScreenScaleId = screenId;
        m_primaryScreenScale = scale;
        // The reload runs recalcLocalLayouts again with the new scale and
        // republishes the cards. Only a device-pixel layout reads the scale,
        // so any other change leaves nothing to redo.
        const auto layouts = m_registry.layouts();
        if (std::any_of(layouts.cbegin(), layouts.cend(), [](const PhosphorZones::Layout* layout) {
                return layout && layout->fixedGeometryInDevicePixels();
            })) {
            scheduleLoad();
        }
    });
}

bool LayoutStore::createLayout(const QString& name, const QString& type, int aspectRatioClass, bool openInEditor)
{
    QString sanitizedName = name.trimmed();
    if (sanitizedName.isEmpty())
        sanitizedName = PlacementI18n::tr("New Layout");
    // Clamp client-side to the daemon's cap so the pending-select name matches
    // what the daemon actually stores (it silently truncates at this length).
    sanitizedName = clampName(sanitizedName);

    const QString layoutType = type.isEmpty() ? QStringLiteral("custom") : type;

    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("createLayout"), {sanitizedName, layoutType});

    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        QString newLayoutId = reply.arguments().first().toString();
        if (!newLayoutId.isEmpty()) {
            if (aspectRatioClass >= 0) {
                QDBusMessage arReply = DaemonDBus::callDaemon(
                    QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                    QStringLiteral("setLayoutAspectRatioClass"), {newLayoutId, aspectRatioClass});
                if (arReply.type() == QDBusMessage::ErrorMessage) {
                    qCWarning(lcCore) << "setLayoutAspectRatioClass failed:" << arReply.errorMessage();
                    // Surface to QML. The layout was created but its aspect-ratio
                    // class wasn't applied. Mirror the other layout-mutation
                    // paths (setLayoutHidden / setLayoutAutoAssign / standalone
                    // setLayoutAspectRatio) which all emit layoutOperationFailed
                    // on partial failure.
                    Q_EMIT operationFailed(PlacementI18n::tr("Layout created, but aspect-ratio class could not be "
                                                             "applied: %1")
                                               .arg(arReply.errorMessage()));
                } else if (!arReply.arguments().isEmpty() && !arReply.arguments().constFirst().toBool()) {
                    Q_EMIT operationFailed(PlacementI18n::tr("Failed to update aspect ratio."));
                }
            }
            if (openInEditor) {
                editLayout(newLayoutId);
            }
            m_list.pendingSelectId = newLayoutId;
            scheduleLoad();
            return true;
        }
        // Daemon returned a reply but with an empty layout ID
        Q_EMIT operationFailed(
            PlacementI18n::tr("Could not create the layout. The daemon returned an empty layout ID."));
        scheduleLoad();
        return false;
    }
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "createLayout failed:" << reply.errorMessage();
        Q_EMIT operationFailed(reply.errorMessage());
    } else {
        Q_EMIT operationFailed(PlacementI18n::tr("Could not create the layout. The daemon may not be running."));
    }
    // Still refresh, because the daemon may have partially processed the request
    scheduleLoad();
    return false;
}

void LayoutStore::deleteLayout(const QString& layoutId)
{
    // Drop any pending select-after-create id. If the user deletes
    // a layout that was just created (and is still in the
    // create→reply→select pipeline), the trailing layoutAdded() emit
    // would name an id the user just removed.
    if (m_list.pendingSelectId == layoutId) {
        m_list.pendingSelectId.clear();
    }
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("deleteLayout"), {layoutId});
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "deleteLayout failed:" << reply.errorMessage();
        Q_EMIT operationFailed(PlacementI18n::tr("Could not delete layout: %1").arg(reply.errorMessage()));
    } else if (!reply.arguments().isEmpty() && !reply.arguments().constFirst().toBool()) {
        // An older engine gives no value, and its answer is no refusal.
        qCWarning(lcCore) << "deleteLayout: daemon refused" << layoutId;
        Q_EMIT operationFailed(PlacementI18n::tr("Could not delete the layout."));
    }
    scheduleLoad();
}

void LayoutStore::duplicateLayout(const QString& layoutId)
{
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("duplicateLayout"), {layoutId});
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        QString newId = reply.arguments().first().toString();
        if (!newId.isEmpty()) {
            m_list.pendingSelectId = newId;
        } else {
            // A refusal carried in a ReplyMessage minted nothing; a stale
            // create's id must not stay armed (same reasoning as the error
            // branch below).
            m_list.pendingSelectId.clear();
            qCWarning(lcCore) << "duplicateLayout: daemon refused" << layoutId;
            Q_EMIT operationFailed(PlacementI18n::tr("Could not duplicate the layout."));
        }
    } else if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "duplicateLayout failed:" << reply.errorMessage();
        Q_EMIT operationFailed(PlacementI18n::tr("Could not duplicate layout: %1").arg(reply.errorMessage()));
        // Clear so a stale create's reply doesn't accidentally land
        // a layoutAdded() for an id this failed duplicate never
        // produced. The user has no other context for the emit.
        m_list.pendingSelectId.clear();
    }
    scheduleLoad();
}

void LayoutStore::onTemplatesChanged()
{
    m_templates.loadTemplates();
    scheduleLoad();
}

void LayoutStore::importTemplate(const QString& filePath)
{
    // Any exit below without a fresh mint must not leave an earlier create's
    // reveal id armed (duplicateLayout's shape), so drop it up front.
    m_list.pendingSelectId.clear();
    const QString safe = Utils::sanitizeIOPath(filePath);
    if (safe.isEmpty()) {
        qCWarning(lcCore) << "importTemplate: refusing unsafe path" << filePath;
        Q_EMIT operationFailed(PlacementI18n::tr("That file path is not allowed."));
        return;
    }
    // A fifo or device node reports size 0, so the byte bound below would
    // pass and readAll() would block or grow unboundedly on the UI thread;
    // only regular files are templates.
    if (!QFileInfo(safe).isFile()) {
        qCWarning(lcCore) << "importTemplate: not a regular file" << safe;
        Q_EMIT operationFailed(PlacementI18n::tr("That file is not a scrolling template this app can read."));
        return;
    }
    QFile file(safe);
    if (!file.open(QIODevice::ReadOnly)) {
        Q_EMIT operationFailed(PlacementI18n::tr("Could not read the template file."));
        return;
    }
    // Bound the read before readAll() pulls the whole file into memory: this
    // path takes an arbitrary user-picked file, and a template is a small JSON
    // document (the same 64 KiB bound the settings adaptor puts on a profile
    // tree). Anything larger is not a template, so it fails as a bad file.
    if (file.size() > kMaxTemplateFileBytes) {
        qCWarning(lcCore) << "importTemplate: refusing oversized file" << safe << file.size();
        Q_EMIT operationFailed(PlacementI18n::tr("That file is not a scrolling template this app can read."));
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        Q_EMIT operationFailed(PlacementI18n::tr("That file is not a scrolling template this app can read."));
        return;
    }
    QVariantMap data = doc.object().toVariantMap();
    // Imports always mint a fresh id: keeping a file's id would silently
    // OVERWRITE an existing template that happens to share it (or shadow a
    // bundled one), which is never what "import" means.
    data.remove(PhosphorZones::TemplateJsonKeys::Id);
    // Route through the daemon-first save so the authoritative store
    // persists it; validation failures toast through the shared path.
    // Stash the minted id so the refresh that follows selects the import in
    // the list, the way importLayout and duplicateLayout do.
    const QString newId = saveTemplate(data);
    if (!newId.isEmpty()) {
        m_list.pendingSelectId = newId;
    }
}

void LayoutStore::exportTemplate(const QString& templateId, const QString& filePath)
{
    // An empty id is a caller bug and stays a bare return.
    if (templateId.isEmpty()) {
        return;
    }
    const QString safe = Utils::sanitizeIOPath(filePath);
    if (safe.isEmpty()) {
        qCWarning(lcCore) << "exportTemplate: refusing unsafe path" << filePath;
        Q_EMIT operationFailed(PlacementI18n::tr("That export path is not allowed."));
        return;
    }
    const PhosphorZones::ScrollingTemplate templ = m_templates.templateById(QUuid::fromString(templateId));
    if (!templ.isValid()) {
        Q_EMIT operationFailed(PlacementI18n::tr("That template no longer exists."));
        return;
    }
    // Written locally from the read view (the export payload is exactly the
    // persisted schema); no daemon round-trip needed for a read.
    QSaveFile out(safe);
    if (!out.open(QIODevice::WriteOnly)) {
        Q_EMIT operationFailed(PlacementI18n::tr("Could not write the export. Check that the folder is writable."));
        return;
    }
    out.write(QJsonDocument(templ.toJson()).toJson(QJsonDocument::Indented));
    if (!out.commit()) {
        Q_EMIT operationFailed(PlacementI18n::tr("Could not write the export. Check that the folder is writable."));
    }
}

void LayoutStore::openTemplatesFolder()
{
    const QString path = m_templates.userTemplateDirectory();
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void LayoutStore::openTemplateFile(const QString& templateId)
{
    const PhosphorZones::ScrollingTemplate templ = m_templates.templateById(QUuid::fromString(templateId));
    if (!templ.isValid() || templ.sourcePath.isEmpty()) {
        // Both misses are silent no-ops in the UI, so log them: an unknown id
        // means the local read view is behind the daemon's store, and an empty
        // sourcePath means the entry was never loaded from a file.
        qCWarning(lcCore) << "openTemplateFile: no file for" << templateId << "(valid:" << templ.isValid()
                          << "path:" << templ.sourcePath << ")";
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(templ.sourcePath));
}

QString LayoutStore::saveTemplate(const QVariantMap& templateData)
{
    // Daemon-first like every layout mutation; the local store refreshes on
    // the scrollingTemplatesChanged subscription.
    const QString payload =
        QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(templateData)).toJson(QJsonDocument::Compact));
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("saveScrollingTemplate"), {payload});
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()
        || reply.arguments().first().toString().isEmpty()) {
        const QString error = reply.type() == QDBusMessage::ErrorMessage
            ? reply.errorMessage()
            : PlacementI18n::tr("The daemon refused the template. Check that it has a name.");
        qCWarning(lcCore) << "saveTemplate failed:" << error;
        Q_EMIT operationFailed(PlacementI18n::tr("Could not save the template: %1").arg(error));
        return {};
    }
    const QString savedId = reply.arguments().first().toString();
    scheduleLoad();
    return savedId;
}

void LayoutStore::deleteTemplate(const QString& templateId)
{
    // Template ids ride the same pending-select slot as layouts, so mirror
    // deleteLayout: deleting a just-imported/just-duplicated template must
    // not leave its reveal armed.
    if (m_list.pendingSelectId == templateId) {
        m_list.pendingSelectId.clear();
    }
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("deleteScrollingTemplate"), {templateId});
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "deleteTemplate failed:" << reply.errorMessage();
        Q_EMIT operationFailed(PlacementI18n::tr("Could not delete the template: %1").arg(reply.errorMessage()));
    } else if (reply.arguments().isEmpty() || !reply.arguments().first().toBool()) {
        // The daemon answers false for a refusal it can name (a bundled
        // template, an unwritable user directory). That is a ReplyMessage, not
        // an ErrorMessage, so it needs its own branch or it reads as success.
        // This is the same shape exportLayout uses below.
        qCWarning(lcCore) << "deleteTemplate: daemon refused" << templateId;
        Q_EMIT operationFailed(PlacementI18n::tr("Could not delete the template."));
    }
    scheduleLoad();
}

void LayoutStore::duplicateTemplate(const QString& templateId)
{
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("duplicateScrollingTemplate"), {templateId});
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "duplicateTemplate failed:" << reply.errorMessage();
        Q_EMIT operationFailed(PlacementI18n::tr("Could not duplicate the template: %1").arg(reply.errorMessage()));
        // Clear so a stale create's reply cannot land a layoutAdded() for an
        // id this failed duplicate never produced, matching duplicateLayout.
        m_list.pendingSelectId.clear();
    } else if (reply.arguments().isEmpty() || reply.arguments().first().toString().isEmpty()) {
        // An empty id is how the daemon reports a refusal it can name (an id
        // that no longer resolves, an unwritable user directory). This is the same
        // ReplyMessage-carrying-a-rejection shape saveTemplate checks
        // for above.
        qCWarning(lcCore) << "duplicateTemplate: daemon refused" << templateId;
        Q_EMIT operationFailed(PlacementI18n::tr("Could not duplicate the template."));
        // Same stale-reveal reasoning as the ErrorMessage branch above: a
        // refused duplicate minted nothing, so nothing may stay armed.
        m_list.pendingSelectId.clear();
    } else {
        // Select the copy once the refresh lands, the way duplicateLayout does.
        m_list.pendingSelectId = reply.arguments().first().toString();
    }
    scheduleLoad();
}

// The three editor launchers used to be one-way calls, which made every
// failure invisible: a stopped daemon silently discards the message, and a
// missing or broken editor binary died inside the daemon with only a journal
// line. The launch verbs now answer whether the process was spawned, so the
// launchers read the reply and toast the one failure the user can act on.
void LayoutStore::launchEditor(const QString& method, const QVariantList& args)
{
    const QDBusMessage reply =
        DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry), method, args);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        Q_EMIT operationFailed(PlacementI18n::tr("Could not open the editor. The daemon may not be running."));
        return;
    }
    if (!reply.arguments().value(0).toBool()) {
        // The daemon answered and refused: the editor binary could not be
        // started, or the id failed the daemon-side validation.
        Q_EMIT operationFailed(PlacementI18n::tr("Could not open the editor."));
    }
}

void LayoutStore::editLayout(const QString& layoutId)
{
    launchEditor(QStringLiteral("openEditorForLayoutOnScreen"), {layoutId, QString()});
}

void LayoutStore::editLayoutOnScreen(const QString& layoutId, const QString& screenId)
{
    if (layoutId.isEmpty() || screenId.isEmpty()) {
        return;
    }
    launchEditor(QStringLiteral("openEditorForLayoutOnScreen"), {layoutId, screenId});
}

void LayoutStore::editTemplate(const QString& templateId)
{
    launchEditor(QStringLiteral("openEditorForScrollingTemplate"), {templateId});
}

void LayoutStore::openLayoutsFolder()
{
    const QString path = ConfigDefaults::layoutsDirPath();
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void LayoutStore::importLayout(const QString& filePath)
{
    const QString safe = Utils::sanitizeIOPath(filePath);
    if (safe.isEmpty()) {
        qCWarning(lcCore) << "importLayout: refusing unsafe path" << filePath;
        Q_EMIT operationFailed(PlacementI18n::tr("That file path is not allowed."));
        return;
    }
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                QStringLiteral("importLayout"), {safe});
    if (reply.type() == QDBusMessage::ErrorMessage) {
        // The transport itself failed: the daemon is not running, or the method
        // is missing. The daemon's own rejections do NOT arrive here (its
        // importLayout sends no error reply). They come back as an empty id
        // below.
        qCWarning(lcCore) << "importLayout failed:" << reply.errorMessage();
        Q_EMIT operationFailed(PlacementI18n::tr("Failed to import layout: %1").arg(reply.errorMessage()));
    } else if (reply.arguments().isEmpty() || reply.arguments().first().toString().isEmpty()) {
        // An empty id is how the daemon reports every rejection it can name: a
        // file that is not there, not readable, not JSON, or not a layout. It is
        // a ReplyMessage, so without this branch the page just refreshes and the
        // user is left to work out that nothing was imported.
        qCWarning(lcCore) << "importLayout: daemon rejected" << safe;
        Q_EMIT operationFailed(PlacementI18n::tr("That file is not a layout this app can read."));
    } else {
        m_list.pendingSelectId = reply.arguments().first().toString();
    }
    scheduleLoad();
}

void LayoutStore::exportLayout(const QString& layoutId, const QString& filePath)
{
    if (layoutId.isEmpty())
        return;
    const QString safe = Utils::sanitizeIOPath(filePath);
    if (safe.isEmpty()) {
        qCWarning(lcCore) << "exportLayout: refusing unsafe path" << filePath;
        Q_EMIT operationFailed(PlacementI18n::tr("That export path is not allowed."));
        return;
    }
    // A replying call, not sendOneWay. The write happens in the daemon, so a
    // one-way send has nowhere to put "the folder is not writable" and the file
    // picker just closed on a user who is owed an answer. Sent async through a
    // QDBusPendingCallWatcher (same idiom as loadLayoutsAsync above) so the UI
    // thread never stalls on the round-trip; the watcher lambda evaluates the
    // reply and surfaces the same failure toasts a blocking call would.
    auto* watcher = new QDBusPendingCallWatcher(
        PhosphorProtocol::ClientHelpers::asyncCall(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                   QStringLiteral("exportLayout"), {layoutId, safe}),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, safe](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        // Evaluate the raw QDBusMessage rather than a typed QDBusPendingReply<bool>
        // so the branch structure matches the daemon's actual reply shapes:
        // transport/daemon errors arrive as an ErrorMessage; a rejection the
        // daemon can name arrives as a ReplyMessage carrying false.
        const QDBusMessage reply = w->reply();
        if (reply.type() == QDBusMessage::ErrorMessage) {
            qCWarning(lcCore) << "exportLayout failed:" << reply.errorMessage();
            Q_EMIT operationFailed(PlacementI18n::tr("Failed to export layout: %1").arg(reply.errorMessage()));
            return;
        }
        // The daemon answers false for a destination it could not open, write or
        // commit. That is a ReplyMessage, not an ErrorMessage, so it needs its own
        // branch or it reads as success.
        if (reply.arguments().isEmpty() || !reply.arguments().first().toBool()) {
            qCWarning(lcCore) << "exportLayout: daemon could not write" << safe;
            Q_EMIT operationFailed(PlacementI18n::tr("Could not write the export. Check that the folder is writable."));
        }
    });
}

void LayoutStore::changeLayout(const LayoutChange& change, const std::function<bool()>& save)
{
    const auto fail = [this, change](const QString& reason) {
        qCWarning(lcCore) << change.method << "failed for" << change.layoutId << reason;
        Q_EMIT operationFailed(change.failureText);
    };
    QDBusConnectionInterface* const bus = QDBusConnection::sessionBus().interface();
    if (!bus || !bus->isServiceRegistered(QString(PhosphorProtocol::Service::Name))) {
        const bool saved = save();
        Q_EMIT filesWritten();
        if (!saved) {
            fail(QStringLiteral("- not saved"));
            return;
        }
        showLayoutChange(change);
        return;
    }
    // Shown before the answer, because the next click sends the opposite of the value in the row.
    showLayoutChange(change);
    // The reads under way have the old value.
    m_list.staleDaemonReads = m_list.pendingDaemonReads;
    auto* const watcher = new QDBusPendingCallWatcher(
        PhosphorProtocol::ClientHelpers::asyncCall(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                   change.method, {change.layoutId, change.argument}),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, fail](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        // An engine of an older version answers with no value.
        const bool isSaved = reply.type() != QDBusMessage::ErrorMessage
            && (reply.arguments().isEmpty() || reply.arguments().constFirst().toBool());
        if (!isSaved) {
            // The page does not save the change itself: the engine can still make it after an error.
            fail(reply.errorMessage());
            loadAsync();
        }
    });
}

void LayoutStore::showLayoutChange(const LayoutChange& change)
{
    // The list can still have the old value, for example while a read of the
    // daemon withholds the local list.
    for (QVariant& item : m_list.layouts) {
        QVariantMap map = item.toMap();
        if (map.value(QStringLiteral("id")).toString() != change.layoutId) {
            continue;
        }
        if (map.value(change.rowKey) != change.rowValue) {
            map.insert(change.rowKey, change.rowValue);
            item = map;
            Q_EMIT layoutsChanged();
        }
        return;
    }
}

void LayoutStore::setLayoutHidden(const QString& layoutId, bool hidden)
{
    if (layoutId.isEmpty()) {
        return;
    }
    changeLayout({.layoutId = layoutId,
                  .method = QStringLiteral("setLayoutHidden"),
                  .argument = hidden,
                  .rowKey = PhosphorZones::ZoneJsonKeys::HiddenFromSelector,
                  .rowValue = hidden,
                  .failureText = PlacementI18n::tr("Failed to update layout visibility.")},
                 [this, layoutId, hidden] {
                     if (!PhosphorLayout::LayoutId::isAutotile(layoutId)) {
                         return m_registry.setLayoutHidden(QUuid::fromString(layoutId), hidden);
                     }
                     const QString algoId = PhosphorLayout::LayoutId::extractAlgorithmId(layoutId);
                     if (algoId.isEmpty()) {
                         return false;
                     }
                     m_registry.rereadLayoutSettingsAfterFailure();
                     QJsonObject overrides = m_registry.loadAutotileOverrides(algoId);
                     if (hidden) {
                         overrides.insert(PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true);
                     } else {
                         overrides.remove(PhosphorZones::ZoneJsonKeys::HiddenFromSelector);
                     }
                     return m_registry.saveAutotileOverrides(algoId, overrides);
                 });
}

void LayoutStore::setLayoutAutoAssign(const QString& layoutId, bool enabled)
{
    if (layoutId.isEmpty()) {
        return;
    }
    changeLayout({.layoutId = layoutId,
                  .method = QStringLiteral("setLayoutAutoAssign"),
                  .argument = enabled,
                  .rowKey = PhosphorZones::ZoneJsonKeys::AutoAssign,
                  .rowValue = enabled,
                  .failureText = PlacementI18n::tr("Failed to update auto-assign.")},
                 [this, layoutId, enabled] {
                     return m_registry.setLayoutAutoAssign(QUuid::fromString(layoutId), enabled);
                 });
}

void LayoutStore::setLayoutAspectRatio(const QString& layoutId, int aspectRatioClass)
{
    if (layoutId.isEmpty()) {
        return;
    }
    const PhosphorLayout::AspectRatioClass cls =
        PhosphorLayout::ScreenClassification::fromJsonValue(QJsonValue(aspectRatioClass));
    changeLayout({.layoutId = layoutId,
                  .method = QStringLiteral("setLayoutAspectRatioClass"),
                  .argument = aspectRatioClass,
                  .rowKey = PhosphorZones::ZoneJsonKeys::AspectRatioClassKey,
                  .rowValue = PhosphorLayout::ScreenClassification::toString(cls),
                  .failureText = PlacementI18n::tr("Failed to update aspect ratio.")},
                 [this, layoutId, aspectRatioClass] {
                     return m_registry.setLayoutAspectRatioClass(QUuid::fromString(layoutId), aspectRatioClass);
                 });
}

QString LayoutStore::layoutFilePath(const QString& layoutId) const
{
    // Layout::sourcePath() is the path the registry loaded the file from. It
    // is right for bundled layouts too, which ship under readable file names
    // (fibonacci.json, grid-3x2.json), not under their UUID.
    const QUuid uuid(layoutId);
    if (uuid.isNull()) {
        return {};
    }
    PhosphorZones::Layout* layout = m_registry.layoutById(uuid);
    if (!layout) {
        return {};
    }
    const QString path = layout->sourcePath();
    return !path.isEmpty() && QFile::exists(path) ? path : QString();
}

bool LayoutStore::hasTemplate(const QString& templateId) const
{
    return m_templates.contains(QUuid::fromString(templateId));
}

// ── Layout import sources of the host ──────────────────────────────────────

namespace {
const LayoutImportSource* findLayoutImportSource(const QString& sourceId)
{
    for (const LayoutImportSource& source : placementSettingsHost().layoutImportSources) {
        if (source.id == sourceId) {
            return &source;
        }
    }
    return nullptr;
}
} // namespace

QVariantList LayoutStore::layoutImportSources() const
{
    QVariantList list;
    for (const LayoutImportSource& source : placementSettingsHost().layoutImportSources) {
        list.append(QVariantMap{
            {QStringLiteral("id"), source.id},
            {QStringLiteral("importLabel"), source.importConfig ? source.importLabel : QString()},
            {QStringLiteral("fileLabel"), source.importFile ? source.fileLabel : QString()},
            {QStringLiteral("fileDialogTitle"), source.fileDialogTitle},
            {QStringLiteral("fileNameFilters"), source.fileNameFilters},
        });
    }
    return list;
}

bool LayoutStore::layoutImportConfigAvailable(const QString& sourceId) const
{
    const LayoutImportSource* source = findLayoutImportSource(sourceId);
    return source && source->importConfig && (!source->configAvailable || source->configAvailable());
}

int LayoutStore::importLayoutsFromConfig(const QString& sourceId)
{
    const LayoutImportSource* source = findLayoutImportSource(sourceId);
    if (!source || !source->importConfig) {
        qCWarning(lcCore) << "importLayoutsFromConfig: no config import for source" << sourceId;
        Q_EMIT layoutImportFinished(0, PlacementI18n::tr("This import is not available."));
        return 0;
    }
    return finishLayoutImport(source->importConfig());
}

int LayoutStore::importLayoutsFromFile(const QString& sourceId, const QString& filePath)
{
    const LayoutImportSource* source = findLayoutImportSource(sourceId);
    if (!source || !source->importFile) {
        qCWarning(lcCore) << "importLayoutsFromFile: no file import for source" << sourceId;
        Q_EMIT layoutImportFinished(0, PlacementI18n::tr("This import is not available."));
        return 0;
    }
    // Defense-in-depth: same sanitizer, and same QFileDialog entry point, as
    // the layout and algorithm imports.
    const QString safe = Utils::sanitizeIOPath(filePath);
    if (safe.isEmpty()) {
        qCWarning(lcCore) << "importLayoutsFromFile: refusing unsafe path" << filePath;
        Q_EMIT layoutImportFinished(0, PlacementI18n::tr("That file path is not allowed."));
        return 0;
    }
    // A fifo or a device node reports size 0, so only a regular file passes,
    // and the size bound keeps a huge file out of the source's read.
    const QFileInfo info(safe);
    if (!info.isFile() || info.size() > kMaxLayoutImportFileBytes) {
        qCWarning(lcCore) << "importLayoutsFromFile: not a regular file of at most 1 MiB" << safe;
        Q_EMIT layoutImportFinished(0, PlacementI18n::tr("That file is not a layout file that can be imported."));
        return 0;
    }
    return finishLayoutImport(source->importFile(safe));
}

int LayoutStore::finishLayoutImport(const LayoutImportResult& result)
{
    if (result.imported > 0) {
        m_list.pendingSelectId = result.firstLayoutId;
        scheduleLoad();
        // A source of the host can write the files of the layouts itself.
        Q_EMIT filesWritten();
    }
    Q_EMIT layoutImportFinished(result.imported, result.message);
    return result.imported;
}

} // namespace PhosphorPlacementSettings
