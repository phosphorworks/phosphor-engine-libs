// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtTypes>

#include <functional>

#include "placementsettingsnamespace.h"
#include "pages/screenstatescache.h"

class QJsonArray;

namespace PhosphorEngineRuntime {
class Settings;
}
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
}

namespace PhosphorPlacementSettings {

/// Whether the scrolling strip of @p screenName runs vertically, from the
/// settings: the per-screen override, then the global value, then the Auto
/// rule, which compares the sides of the screen.
bool stripVerticalForScreen(const Settings& settings, const QString& screenName);

struct DesktopState;
class SettingsCatalog;
class StagingService;

/// The strip preview of @p screenId from the visible strip rects array,
/// as the zone maps that LayoutThumbnail renders. A malformed element is
/// skipped, and the tab fields are bounded.
QVariantList stripPreviewFromRects(const QString& screenId, const QJsonArray& rects);
/// The key of library card @p layoutId in a layoutsInUse map: the id with no
/// braces, in lowercase, so a braced and a bare id of one card agree.
QString inUseKey(const QString& layoutId);
/// The cards of library page @p viewMode (0 snapping layouts, 1 tiling
/// algorithms as "autotile:<id>", 2 scrolling templates) that a screen of
/// @p screenStates runs.
QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode, const QVariantList& screens,
                         const std::function<bool(const QVariantMap& state)>& stateDisabled = {});
/// Whether @p virtualDesktop can be staged: not negative, and not above the
/// count when the count came from the host. 0 means every desktop.
bool stageableDesktop(int virtualDesktop, const DesktopState& desktops);

/// The state and the staged assignment of each monitor, for the Overview
/// page: what the placement host runs on each screen (mode, layout, the live
/// scrolling strip) and the mode and layout edits that are staged until
/// Apply. It is the `assignments` part of the page, and the Rules page reads
/// the screen states from it too.
///
/// Every IPC read is asynchronous over the shared PlacementIpcClient.
class ScreenAssignments : public QObject
{
    Q_OBJECT

    /// True while the placement host runs.
    Q_PROPERTY(bool daemonRunning READ daemonRunning NOTIFY daemonRunningChanged)
    /// The last screen states assembled from IPC, without blocking.
    Q_PROPERTY(QVariantList screenStates READ screenStates NOTIFY screenStatesChanged)
    /// Goes up each time a list of the monitors, desktops or activities where
    /// placement is off changes.
    Q_PROPERTY(int disableListsRevision READ disableListsRevision NOTIFY disableListsChanged)

public:
    /// The wait that folds a burst of refresh requests into one read.
    static constexpr int CoalesceMs = 50;

    /// @p daemonRunning tells whether the placement host is reachable.
    ScreenAssignments(const Settings& settings, StagingService& staging, const SettingsCatalog& catalog,
                      std::function<bool()> daemonRunning, QObject* parent = nullptr,
                      PlacementIpcClient* ipc = nullptr);
    ~ScreenAssignments() override;

    [[nodiscard]] bool daemonRunning() const;
    [[nodiscard]] QVariantList screenStates() const;
    [[nodiscard]] int disableListsRevision() const;

    /// Subscribes to assignments, desktops, tiles, and strip events on the
    /// shared IPC client.
    void subscribeToDaemon();

    /// Schedules an asynchronous refresh and returns the cached screen states
    /// immediately without blocking.
    Q_INVOKABLE QVariantList readScreenStates();
    /// Returns the cached live scrolling strip of @p screenId as zone maps and
    /// refreshes it asynchronously when stale. Never blocks.
    Q_INVOKABLE QVariantList stripPreview(const QString& screenId);
    /// Returns the cached blueprint progress of @p screenId as
    /// {"total", "used"} and refreshes it asynchronously when stale. Never
    /// blocks.
    Q_INVOKABLE QVariantMap blueprintProgress(const QString& screenId);
    /// True when the scrolling strip of @p screenName runs vertically.
    Q_INVOKABLE bool stripVertical(const QString& screenName) const;
    /// The cards of page @p viewMode in use on a screen.
    Q_INVOKABLE QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode,
                                         const QVariantList& screens) const;
    /// The key of card @p layoutId in a layoutsInUse map (the free inUseKey).
    Q_INVOKABLE QString inUseKey(const QString& layoutId) const;
    /// The staged assignment of a context, with only the staged fields.
    Q_INVOKABLE QVariantMap stagedAssignment(const QString& screenName, int virtualDesktop,
                                             const QString& activityId) const;
    /// Stages the mode and the layout slots of a context until Apply.
    Q_INVOKABLE void stageEntry(const QString& screenName, int virtualDesktop, const QString& activityId, int mode,
                                const QString& snappingLayoutId, const QString& tilingAlgorithmId);
    /// Stages the scrolling template slot of a context until Apply.
    Q_INVOKABLE void stageTemplate(const QString& screenName, int virtualDesktop, const QString& activityId,
                                   const QString& templateId);

public Q_SLOTS:
    /// Asks the host for the screen states soon, without blocking. A burst of
    /// calls makes one request. screenStatesChanged() follows when they change.
    void scheduleRefresh();

Q_SIGNALS:
    void daemonRunningChanged();
    void screenStatesChanged();
    void disableListsChanged();
    /// The host changed the layout or assignment of a screen.
    void screenLayoutChanged();
    /// The live strip of @p screenId updated in the async cache.
    void scrollingStripChanged(const QString& screenId);
    /// A per-monitor override changed, which can change the strip axis.
    void stripAxisChanged();
    /// The staged state can have changed: an edit, an Apply, a Discard or a
    /// Reset. The page reads its state again.
    void stagingChanged();
    /// stageEntry or stageTemplate staged an edit.
    void edited();

private Q_SLOTS:
    void refresh();

private:
    struct StripCacheEntry
    {
        QVariantList preview;
        QVariantMap blueprint;
        quint64 generation = 0;
        bool loaded = false;
        bool inFlight = false;
        QElapsedTimer lastFetched;
    };

    void requestStripRefresh(const QString& screenId, bool force);

    const Settings& m_settings;
    StagingService& m_staging;
    const SettingsCatalog& m_catalog;
    std::function<bool()> m_daemonRunning;
    QPointer<PlacementIpcClient> m_ipc;
    int m_assignmentsSub = 0;
    int m_desktopsSub = 0;
    int m_activitiesSub = 0;
    int m_tilesSub = 0;
    int m_stripSub = 0;
    bool m_subscribed = false;
    quint64 m_latestRefreshGen = 0;
    ScreenStatesCache m_states{CoalesceMs};
    QHash<QString, StripCacheEntry> m_stripCache;
    int m_disableListsRevision = 0;
};

} // namespace PhosphorPlacementSettings
