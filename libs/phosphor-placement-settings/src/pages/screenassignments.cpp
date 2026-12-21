// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "screenassignments.h"

#include "pages/settingscatalog.h"
#include "rules/rulelookups.h"
#include "services/stagingservice.h"
#include "utils/dbusutils.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/ZoneJsonKeys.h>
#include <PhosphorProtocol/ScrollAxisEnum.h>
#include <PhosphorScreens/ScreenIdentity.h>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QScreen>

#include <utility>

namespace PhosphorPlacementSettings {

namespace {

// The most tabs a strip preview will draw pills for. The daemon is a
// same-user peer rather than a hostile one, so this is version-skew and
// daemon-bug insurance, not a security boundary. But it is the only bound on
// the path, because the count is forwarded into a Repeater `model`, so it is a live
// QQuickItem instantiation count on the GUI thread, once per tile, on every
// strip read. A column holding more windows than this is already past the
// point where individual pills are distinguishable in a thumbnail.
//
// Only this producer caps. The daemon's in-process twin (stripzones.h) takes
// the same field straight off the engine's own value type rather than off a
// wire it has to distrust, so there is nothing there for a cap to defend
// against. The two therefore disagree above this count by design.
constexpr int MaxPreviewTabs = 64;

/// The getScreenStates reply as one map per screen. Shared by the blocking
/// query and the cached asynchronous one so both read the reply the same way.
QVariantList screenStatesFromReply(const QDBusMessage& reply)
{
    const QJsonArray arr = DaemonDBus::replyJsonArray(reply, QLatin1String("getScreenStates"));
    QVariantList result;
    result.reserve(arr.size());
    for (const QJsonValue& value : arr) {
        if (value.isObject())
            result.append(value.toObject().toVariantMap());
    }
    return result;
}

} // namespace

bool stripVerticalForScreen(const Settings& settings, const QString& screenName)
{
    // The SETTINGS ladder the engine's seed walks (per-screen override, then
    // the global value, then the Auto rule). Two documented approximations
    // keep this a preview rather than the engine's own answer: the Auto arm
    // measures the screen rect rather than the gap-adjusted work area (the
    // settings app does not resolve per-screen gaps, and the two disagree
    // only when reserved panels are deep enough to flip the longer side),
    // and the SetScrollStripAxis RULE tier is not consulted at all: this
    // process has no rule-resolution seam, so a rule-flipped axis previews
    // the settings answer. EditorController's template preview shares both
    // limits.
    //
    // ONE store read: getPerScreenScrollingSettings itself resolves every
    // config spelling (id and connector, any /vs:N suffix preserved) through
    // perScreenKeyVariants. The virtual→physical retry mirrors the daemon's
    // seed (EngineRuntime::updateScrollingScreens): a virtual sub-screen with
    // NO map of its own inherits its physical parent's wholesale.
    QVariantMap overrides = settings.getPerScreenScrollingSettings(screenName);
    if (overrides.isEmpty() && PhosphorIdentity::VirtualScreenId::isVirtual(screenName)) {
        overrides =
            settings.getPerScreenScrollingSettings(PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenName));
    }
    const QVariant axisOverride = overrides.value(QLatin1String(PerScreenScrollingKey::StripAxis));
    const int configured = axisOverride.isValid() ? axisOverride.toInt() : settings.scrollingStripAxis();

    if (configured == ConfigDefaults::scrollingStripAxisVertical())
        return true;
    if (configured == ConfigDefaults::scrollingStripAxisHorizontal())
        return false;

    // Auto, and any out-of-range value a hand-edited config could carry.
    QScreen* screen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenName);
    if (!screen)
        return false;
    const QSize size = screen->geometry().size();
    return PhosphorProtocol::autoScrollAxisFor(size.width(), size.height()) == PhosphorProtocol::ScrollAxis::Vertical;
}

QString inUseKey(const QString& layoutId)
{
    QString key = layoutId;
    if (key.startsWith(QLatin1Char('{')) && key.endsWith(QLatin1Char('}'))) {
        key = key.mid(1, key.size() - 2);
    }
    return key.toLower();
}

QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode, const QVariantList& screens,
                         const std::function<bool(const QVariantMap& state)>& stateDisabled)
{
    QHash<QString, QStringList> labels;
    for (const QVariant& value : screenStates) {
        const QVariantMap state = value.toMap();
        if (state.value(QStringLiteral("mode")).toInt() != viewMode) {
            continue;
        }
        if (stateDisabled && stateDisabled(state)) {
            continue;
        }
        const QString screenId = state.value(QStringLiteral("screenId")).toString();
        QString running;
        if (viewMode == 0) {
            running = state.value(QStringLiteral("layoutId")).toString();
        } else if (viewMode == 1) {
            const QString algorithm = state.value(QStringLiteral("algorithmId")).toString();
            if (!algorithm.isEmpty() && algorithm != PhosphorZones::NoTilingAlgorithm) {
                running = QStringLiteral("autotile:") + algorithm;
            }
        } else if (viewMode == 2) {
            running = state.value(QStringLiteral("activeScrollingTemplateId")).toString();
        }
        if (!running.isEmpty()) {
            labels[inUseKey(running)].append(RuleLookups::screenLabel(screens, screenId));
        }
    }
    QVariantMap inUse;
    const QLocale locale;
    for (auto it = labels.constBegin(); it != labels.constEnd(); ++it) {
        inUse.insert(it.key(), locale.createSeparatedList(it.value()));
    }
    return inUse;
}

QVariantList stripPreviewFromRects(const QString& screenId, const QJsonArray& arr)
{
    // Shape the rects into the zone maps LayoutThumbnail/LayoutCard render,
    // mirroring the daemon's OSD strip preview (numbers ascending in strip
    // order; no custom colors).
    QVariantList zones;
    zones.reserve(arr.size());
    // Counts the tiles actually EMITTED, which is what the fallback numbering
    // and the synthetic ids below are keyed on. The raw array index leaves a
    // hole wherever an element is skipped: a four-element payload whose second
    // element is malformed numbered its three tiles 1, 3, 4, so the thumbnail
    // labeled slots the Snap-to-Zone digits do not address.
    int emitted = 0;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) {
            // A non-object element reads back as an all-default rect and renders
            // as a zero-size zone at the origin. Skip the phantom tile.
            continue;
        }
        ++emitted;
        const QJsonObject rect = arr.at(i).toObject();
        QVariantMap relGeo;
        relGeo[PhosphorZones::ZoneJsonKeys::X] = rect.value(PhosphorZones::ZoneJsonKeys::X).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Y] = rect.value(PhosphorZones::ZoneJsonKeys::Y).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Width] = rect.value(PhosphorZones::ZoneJsonKeys::Width).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Height] = rect.value(PhosphorZones::ZoneJsonKeys::Height).toDouble();
        QVariantMap zone;
        // The wire's zoneNumber is the tile's 1-based visible slot in strip
        // order: the same sequential space the Snap-to-Zone digits target,
        // so the thumbnail labels exactly what the digits do. The fallback is
        // for a payload from an older daemon that carries no zoneNumber, and it
        // counts EMITTED tiles so a skipped malformed element does not leave a
        // hole in the numbering.
        const int zoneNumber = rect.value(PhosphorZones::ZoneJsonKeys::ZoneNumber).toInt(emitted);
        zone[PhosphorZones::ZoneJsonKeys::ZoneNumber] = zoneNumber;
        zone[PhosphorZones::ZoneJsonKeys::RelativeGeometry] = relGeo;
        // Namespaced, never a bare index. These are render-only synthetic
        // zones with no persisted identity, and nothing on THIS side resolves
        // them (ZonePreview does match ids against highlightedZoneIds, which
        // the daemon's OSD populates). But a bare "0"/"1"/"2" is
        // indistinguishable from a real zone id, and any consumer that starts
        // keying on zone.id (a delegate reuse key, selection state) would
        // collide across screens. CLAUDE.md: zone IDs everywhere, never
        // indices.
        //
        // Keyed on the SAME number the zone carries, not on the emit counter:
        // the daemon's in-process twin (StripZones::zoneMapsForTiles) builds
        // its ids from the tile's zoneNumber, and the two id spaces only match
        // entry-for-entry while both read the same field. The trade is that
        // uniqueness now depends on the walk numbering densely rather than on
        // a local counter that could not repeat; the engine stamps it densely
        // over one walk, and matching the twin is what the ids are for.
        zone[PhosphorZones::ZoneJsonKeys::Id] = QStringLiteral("strip:%1:%2").arg(screenId).arg(zoneNumber);
        // Nothing reads these two. They keep a synthetic strip zone the same
        // shape as a real one, so the thumbnail delegate takes one path.
        zone[PhosphorZones::ZoneJsonKeys::Name] = QString();
        zone[PhosphorZones::ZoneJsonKeys::UseCustomColors] = false;
        // The tab indicator the tile's column draws, carried through to the
        // thumbnail so a tabbed column reads as tabbed rather than as a plain
        // window. Copied only when the daemon sent a count: an absent key and
        // a zero both mean "this column draws no indicator" (a daemon from
        // before this payload sends neither), and forwarding the absence keeps
        // the renderer's one gate rather than inventing a zeroed triple here.
        const int rawTabCount = rect.value(PhosphorProtocol::Service::StripPreviewKey::TabCount).toInt();
        // Capped, and loudly. Every other boundary read in this file refuses a
        // value it does not believe and says so; this one is the same wire and
        // deserves the same treatment, because the count is the one field the
        // renderer cannot bound for itself.
        const int tabCount = qMin(rawTabCount, MaxPreviewTabs);
        if (rawTabCount > MaxPreviewTabs) {
            qCWarning(lcCore) << "getScrollingStripPreview: capping tab count" << rawTabCount << "at" << MaxPreviewTabs
                              << "for screen" << screenId;
        }
        if (tabCount > 0) {
            zone[PhosphorProtocol::Service::StripPreviewKey::TabCount] = tabCount;
            // Clamped into the pill row rather than merely defaulted: the count
            // says an indicator is drawn, so some tab of it is this tile's, and
            // an index outside the row would leave the band with nothing lit,
            // which reads as "no tab is current" on a column that always has
            // one. toInt's default only catches an absent or non-numeric value.
            const int rawActiveTab = rect.value(PhosphorProtocol::Service::StripPreviewKey::ActiveTab).toInt(0);
            const int activeTab = qBound(0, rawActiveTab, tabCount - 1);
            if (rawActiveTab != activeTab) {
                qCWarning(lcCore) << "getScrollingStripPreview: active tab" << rawActiveTab << "outside 0.."
                                  << (tabCount - 1) << "for screen" << screenId;
            }
            zone[PhosphorProtocol::Service::StripPreviewKey::ActiveTab] = activeTab;
            // Clamped to the four TabIndicatorPosition values. An unknown one
            // would fall through the renderer's edge test and draw on the
            // bottom edge, which is a wrong answer that looks like a right one.
            const int rawTabPosition = rect.value(PhosphorProtocol::Service::StripPreviewKey::TabPosition).toInt(0);
            const int tabPosition = qBound(0, rawTabPosition, 3);
            if (rawTabPosition != tabPosition) {
                qCWarning(lcCore) << "getScrollingStripPreview: tab position" << rawTabPosition
                                  << "outside 0..3 for screen" << screenId;
            }
            zone[PhosphorProtocol::Service::StripPreviewKey::TabPosition] = tabPosition;
            // Full length is the safe read for a missing or malformed value:
            // the renderer clamps it into 0..1, and an indicator drawn too
            // long still says "this column is tabbed", where a zero would
            // silently drop it for a column that draws one.
            zone[PhosphorProtocol::Service::StripPreviewKey::TabLength] =
                rect.value(PhosphorProtocol::Service::StripPreviewKey::TabLength).toDouble(1.0);
        }
        zones.append(zone);
    }
    return zones;
}

bool stageableDesktop(int virtualDesktop, const DesktopState& desktops)
{
    // A negative desktop is malformed on any reading. The UPPER bound is only
    // enforced against a count the daemon actually answered with. The
    // catalog's count falls back to 1 when the read fails, and that fallback
    // is a DISPLAY value, the same contract the disabled-desktop pruner
    // honors. Enforcing the bound against it would refuse every legitimate
    // stage onto desktop 2 and up for as long as the daemon was unreachable,
    // and the refusal is silent (void, no QML feedback), so the user would see
    // their pick simply not take.
    if (virtualDesktop < 0) {
        return false;
    }
    return !(desktops.countFromDaemon && virtualDesktop > desktops.count);
}

ScreenAssignments::ScreenAssignments(const Settings& settings, StagingService& staging, const SettingsCatalog& catalog,
                                     std::function<bool()> daemonRunning, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_staging(staging)
    , m_catalog(catalog)
    , m_daemonRunning(std::move(daemonRunning))
{
    connect(&m_states, &ScreenStatesCache::refreshDue, this, &ScreenAssignments::refresh);
    connect(&m_states, &ScreenStatesCache::statesChanged, this, &ScreenAssignments::screenStatesChanged);
    const auto disableListChanged = [this] {
        ++m_disableListsRevision;
        Q_EMIT disableListsChanged();
    };
    connect(&m_settings, &ISettings::disabledMonitorsChanged, this, disableListChanged);
    connect(&m_settings, &ISettings::disabledDesktopsChanged, this, disableListChanged);
    connect(&m_settings, &ISettings::disabledActivitiesChanged, this, disableListChanged);
    // An edit staged for a desktop stays with that desktop when the desktops
    // are renumbered before Apply, so Apply never writes it to the desktop
    // that has its old number now. The edit of a removed desktop goes, also
    // when the daemon keeps the saved setting of that number
    // (DesktopRemap::settingTarget). The staging cannot see the saved
    // settings, so a kept edit could later land on a desktop that moves to
    // that number and overwrite its saved assignment on Apply.
    connect(&m_catalog, &SettingsCatalog::desktopsRenumbered, this, [this](const PhosphorEngine::DesktopRemap& remap) {
        if (m_staging.renumberDesktops([&remap](int desktop) {
                return remap.map(desktop);
            })) {
            Q_EMIT stagingChanged();
        }
    });
}

int ScreenAssignments::disableListsRevision() const
{
    return m_disableListsRevision;
}

bool ScreenAssignments::daemonRunning() const
{
    return m_daemonRunning && m_daemonRunning();
}

QVariantList ScreenAssignments::screenStates() const
{
    return m_states.states();
}

void ScreenAssignments::seed()
{
    m_states.seed(readScreenStates());
}

void ScreenAssignments::subscribeToDaemon(QStringList& failed)
{
    const QString layoutIface = QString(PhosphorProtocol::Service::Interface::LayoutRegistry);
    // screenLayoutChanged(QString,QString,int) fires when assignments change
    // (hotkeys, scripts, toggle).
    DaemonDBus::subscribe(layoutIface, QStringLiteral("screenLayoutChanged"), this,
                          SLOT(onDaemonScreenLayoutChanged(QString, QString, int)), failed);
    // activeLayoutForScreenChanged reports a change to a screen's resolved
    // layout, whether a desktop switch, a rule edit or an assignment edit
    // moved it, where screenLayoutChanged reports only assignment edits.
    // screenStatesChanged reports a change to any field getScreenStates
    // answers except the display names, so a desktop or activity switch that
    // keeps the layout and a change in a screen's tiled-window count arrive
    // too. All three re-read the cached screen states the Rules page's monitor
    // tiles evaluate against.
    DaemonDBus::subscribe(layoutIface, QStringLiteral("activeLayoutForScreenChanged"), this, SLOT(scheduleRefresh()),
                          failed);
    DaemonDBus::subscribe(layoutIface, QStringLiteral("screenStatesChanged"), this, SLOT(scheduleRefresh()), failed);
    // Strip wake-ups for the Monitors page's live thumbnail, relayed straight
    // to the signal: this side adds no state, and the page that draws the
    // strip owns both the coalescing and the decision to re-read. The page's
    // periodic poll stays as the backstop for what the wake-ups miss (a
    // settings or template push that reshapes the strip without one, and an
    // emission while the daemon was down).
    DaemonDBus::subscribe(QString(PhosphorProtocol::Service::Interface::Scrolling), QStringLiteral("stripChanged"),
                          this, SIGNAL(scrollingStripChanged(QString)), failed);
}

QVariantList ScreenAssignments::readScreenStates() const
{
    return screenStatesFromReply(DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                                        QStringLiteral("getScreenStates")));
}

void ScreenAssignments::scheduleRefresh()
{
    m_states.schedule();
}

void ScreenAssignments::refresh()
{
    // A focus change or the Rules page coming into view is no reason to
    // start a stopped daemon, so the call is not made while it is down. The
    // runningChanged handler schedules a re-read once the daemon is up.
    // Checked here rather than per trigger so a burst folded by the cache
    // costs one check.
    if (!daemonRunning()) {
        return;
    }
    // The daemon can still leave the bus between that check and delivery, so
    // the message itself also refuses to start it. ClientHelpers::asyncCall
    // leaves D-Bus's auto-start flag set, hence the message is built here.
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString(PhosphorProtocol::Service::Name), QString(PhosphorProtocol::Service::ObjectPath),
        QString(PhosphorProtocol::Service::Interface::LayoutRegistry), QStringLiteral("getScreenStates"));
    message.setAutoStartService(false);
    // Numbered before the call so a reply to an older request, still in
    // flight, is dropped rather than overwriting a newer answer.
    const quint64 request = m_states.beginRequest();
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, request](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        const bool ok = reply.type() == QDBusMessage::ReplyMessage;
        m_states.finishRequest(request, ok, ok ? screenStatesFromReply(reply) : QVariantList());
    });
}

void ScreenAssignments::onDaemonScreenLayoutChanged(const QString& screenId, const QString& layoutId,
                                                    int virtualDesktop)
{
    Q_UNUSED(screenId)
    Q_UNUSED(layoutId)
    Q_UNUSED(virtualDesktop)
    // External assignment change (hotkey, script, toggle). Refresh the overview.
    // The daemon-side broadcast carries (screenId, layoutId, virtualDesktop)
    // but every current QML consumer reacts by re-querying full state, so
    // the no-arg signal is sufficient and keeps the public Q_SIGNAL surface
    // small. If a future consumer needs per-screen targeting, widen the
    // signal in lockstep with the QML side (single-signal source of truth).
    Q_EMIT screenLayoutChanged();
    scheduleRefresh();
}

QVariantMap ScreenAssignments::blueprintProgress(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return {};
    }
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Scrolling),
                                                QStringLiteral("blueprintProgressJson"), {screenId});
    const QJsonObject obj = DaemonDBus::replyJsonObject(reply, QLatin1String("getScrollingBlueprintProgress"));
    // A screen the daemon gated out answers "{}", which parses to an empty
    // object and reaches QML as an empty map. Passed through as-is rather
    // than defaulted to zeroes: the caller distinguishes "no blueprint to
    // describe" from "a blueprint with nothing spent", and zeroes would
    // collapse the two.
    if (obj.isEmpty()) {
        return {};
    }
    return obj.toVariantMap();
}

QVariantMap ScreenAssignments::layoutsInUse(const QVariantList& screenStates, int viewMode,
                                            const QVariantList& screens) const
{
    if (viewMode < PhosphorZones::AssignmentEntry::Snapping || viewMode > PhosphorZones::AssignmentEntry::Scrolling) {
        return {};
    }
    const auto mode = static_cast<PhosphorZones::AssignmentEntry::Mode>(viewMode);
    return PhosphorPlacementSettings::layoutsInUse(
        screenStates, viewMode, screens, [this, mode](const QVariantMap& state) {
            return PhosphorEngineRuntime::isContextDisabled(&m_settings, mode,
                                                            state.value(QStringLiteral("screenId")).toString(),
                                                            state.value(QStringLiteral("virtualDesktop")).toInt(),
                                                            state.value(QStringLiteral("activity")).toString());
        });
}

QString ScreenAssignments::inUseKey(const QString& layoutId) const
{
    return PhosphorPlacementSettings::inUseKey(layoutId);
}

QVariantList ScreenAssignments::stripPreview(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return {};
    }
    QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Scrolling),
                                                QStringLiteral("visibleStripJson"), {screenId});
    return stripPreviewFromRects(screenId,
                                 DaemonDBus::replyJsonArray(reply, QLatin1String("getScrollingStripPreview")));
}

bool ScreenAssignments::stripVertical(const QString& screenName) const
{
    return stripVerticalForScreen(m_settings, screenName);
}

QVariantMap ScreenAssignments::stagedAssignment(const QString& screenName, int virtualDesktop,
                                                const QString& activityId) const
{
    auto* s = m_staging.stagedAssignmentFor(screenName, virtualDesktop, activityId);
    if (!s)
        return {};
    QVariantMap map;
    if (s->snappingLayoutId.has_value())
        map[QStringLiteral("layoutId")] = *s->snappingLayoutId;
    if (s->tilingAlgorithmId.has_value()) {
        const QString& val = *s->tilingAlgorithmId;
        map[QStringLiteral("algorithmId")] =
            PhosphorLayout::LayoutId::isAutotile(val) ? PhosphorLayout::LayoutId::extractAlgorithmId(val) : val;
    }
    // Key PRESENCE is the staged/not-staged answer here, as it is for the two
    // slots above: the staged value is legitimately an empty string when the
    // user picked "inherit the default", so a value test would read that back
    // as untouched and the dropdown would snap away from the user's pick on
    // the next page visit.
    if (s->scrollingTemplateId.has_value())
        map[QStringLiteral("scrollingTemplateId")] = *s->scrollingTemplateId;
    // Only two writers reach the staging map and they decide this between
    // them: stageAssignmentEntry always sets the mode, and stageScrollingTemplate
    // touches nothing but the template slot. So an entry with no staged mode
    // is a template-only stage, and the map it produces deliberately carries
    // no "mode" key. There is nothing to report, and inventing one would
    // claim an engine switch the user never made.
    //
    // A mode-inference fallback used to stand here for the per-field stagers
    // (stageSnapping / stageTiling / stageTilingClear). Those were retired
    // with the per-family assignment pages, which left the branch unreachable:
    // with no staged mode, both the snapping and tiling slots are necessarily
    // unset, so every arm of the inference tested false anyway.
    if (s->stagedMode.has_value()) {
        map[QStringLiteral("mode")] = *s->stagedMode;
    }
    return map;
}

void ScreenAssignments::stageEntry(const QString& screenName, int virtualDesktop, const QString& activityId, int mode,
                                   const QString& snappingLayoutId, const QString& tilingAlgorithmId)
{
    // QML hands both of these across as bare ints and they reach the wire
    // unchanged, so validate here. A malformed mode is REFUSED, never clamped.
    if (mode < static_cast<int>(PhosphorZones::AssignmentEntry::Snapping)
        || mode > static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling)) {
        qCWarning(lcCore) << "stageAssignmentEntry: refusing unknown mode" << mode << "for screen" << screenName;
        return;
    }
    const DesktopState desktops = m_catalog.desktops();
    if (!stageableDesktop(virtualDesktop, desktops)) {
        qCWarning(lcCore) << "stageAssignmentEntry: refusing virtual desktop" << virtualDesktop << "outside 0.."
                          << desktops.count << "for screen" << screenName;
        return;
    }
    m_staging.stageAssignmentEntry(screenName, virtualDesktop, activityId, mode, snappingLayoutId, tilingAlgorithmId);
    Q_EMIT edited();
}

void ScreenAssignments::stageTemplate(const QString& screenName, int virtualDesktop, const QString& activityId,
                                      const QString& templateId)
{
    // Same desktop validation as stageEntry, for the same reason: QML hands
    // the number across as a bare int and it reaches the wire unchanged.
    // There is no mode argument to validate here. The flush decides whether
    // to issue this slot's call from the STAGED mode, so a template staged
    // against a context that ends up non-scrolling is simply never written.
    const DesktopState desktops = m_catalog.desktops();
    if (!stageableDesktop(virtualDesktop, desktops)) {
        qCWarning(lcCore) << "stageScrollingTemplate: refusing virtual desktop" << virtualDesktop << "outside 0.."
                          << desktops.count << "for screen" << screenName;
        return;
    }
    m_staging.stageScrollingTemplate(screenName, virtualDesktop, activityId, templateId);
    Q_EMIT edited();
}

} // namespace PhosphorPlacementSettings
