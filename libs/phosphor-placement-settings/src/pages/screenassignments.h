// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

#include "placementsettingsnamespace.h"
#include "pages/screenstatescache.h"

class QJsonArray;

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

/// Whether the scrolling strip of @p screenName runs vertically, from the
/// settings: the per-screen override, then the global value, then the Auto
/// rule, which compares the sides of the screen. A virtual screen with no
/// override of its own takes the override of its physical screen. The axis
/// rule of a window rule is not read, so a rule that flips the axis shows the
/// answer of the settings.
bool stripVerticalForScreen(const Settings& settings, const QString& screenName);

struct DesktopState;
class SettingsCatalog;
class StagingService;

/// The strip preview of @p screenId from the zone rects of a
/// visibleStripJson reply, as the zone maps that LayoutThumbnail renders.
/// A malformed element is skipped, and the tab fields are bounded.
QVariantList stripPreviewFromRects(const QString& screenId, const QJsonArray& rects);
/// The key of library card @p layoutId in a layoutsInUse map: the id with no
/// braces, in lowercase, so a braced and a bare id of one card agree.
QString inUseKey(const QString& layoutId);
/// The cards of library page @p viewMode (0 snapping layouts, 1 tiling
/// algorithms as "autotile:<id>", 2 scrolling templates) that a screen of
/// @p screenStates (a getScreenStates answer) runs. A screen runs a card when
/// its mode is the page's and the layout, algorithm or template it runs
/// (resolved by the daemon) is the card. Each key is an inUseKey, and each
/// value is the display labels of those screens (RuleLookups::screenLabel
/// over @p screens), joined as a list of the current locale. A screen whose
/// state makes @p stateDisabled true runs no card: placement is off there in
/// the page's mode, on its monitor, its current desktop or its current
/// activity.
QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode, const QVariantList& screens,
                         const std::function<bool(const QVariantMap& state)>& stateDisabled = {});
/// Whether @p virtualDesktop can be staged: not negative, and not above the
/// count when the count came from the daemon. 0 means every desktop.
bool stageableDesktop(int virtualDesktop, const DesktopState& desktops);

/// The state and the staged assignment of each monitor, for the Overview
/// page: what the daemon runs on each screen (mode, layout, the live
/// scrolling strip) and the mode and layout edits that are staged until
/// Apply. It is the `assignments` part of the page, and the Rules page reads
/// the screen states from it too.
///
/// It owns the last screen states that the daemon sent and keeps them
/// current through the daemon's signals. A staged edit goes to
/// StagingService and is announced with edited().
class ScreenAssignments : public QObject
{
    Q_OBJECT

    /// True while the daemon runs.
    Q_PROPERTY(bool daemonRunning READ daemonRunning NOTIFY daemonRunningChanged)
    /// The last screen states that the daemon sent, without a blocking call.
    Q_PROPERTY(QVariantList screenStates READ screenStates NOTIFY screenStatesChanged)
    /// Goes up each time a list of the monitors, desktops or activities where
    /// placement is off changes. A binding over layoutsInUse reads it, so the
    /// cards follow those lists.
    Q_PROPERTY(int disableListsRevision READ disableListsRevision NOTIFY disableListsChanged)

public:
    /// The wait that folds a burst of refresh requests into one read.
    static constexpr int CoalesceMs = 50;

    /// @p daemonRunning tells whether the daemon is on the bus. A refresh
    /// while it is not makes no call, so no trigger D-Bus-activates it.
    ScreenAssignments(const Settings& settings, StagingService& staging, const SettingsCatalog& catalog,
                      std::function<bool()> daemonRunning, QObject* parent = nullptr);

    bool daemonRunning() const;
    QVariantList screenStates() const;
    int disableListsRevision() const;

    /// Stores the answer of one blocking read as the screen states, with no
    /// signal. For the first read at startup.
    void seed();
    /// Connects the daemon's screen state, screen layout and strip signals.
    /// A failed connect is appended to @p failed.
    void subscribeToDaemon(QStringList& failed);

    /// Asks the daemon for the state of each screen. A blocking call.
    Q_INVOKABLE QVariantList readScreenStates() const;
    /// The live scrolling strip of @p screenId, as zone maps. Empty when the
    /// screen has no strip or the daemon does not run.
    Q_INVOKABLE QVariantList stripPreview(const QString& screenId) const;
    /// How far @p screenId is through the seed blueprint of its scrolling
    /// template, as {"total", "used"}. Empty when there is nothing to show.
    Q_INVOKABLE QVariantMap blueprintProgress(const QString& screenId) const;
    /// True when the scrolling strip of @p screenName runs vertically.
    Q_INVOKABLE bool stripVertical(const QString& screenName) const;
    /// The cards of page @p viewMode in use on a screen, with the labels of
    /// those screens (the free layoutsInUse). A screen where placement is
    /// off in that mode, on its monitor, its current desktop or its current
    /// activity, runs no card. The disable lists are the ones of this app,
    /// with the edits that wait for Apply, so the cards show what the screens
    /// will run after Apply. The states and the screens are arguments so a QML
    /// binding follows both. The binding reads disableListsRevision too.
    Q_INVOKABLE QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode,
                                         const QVariantList& screens) const;
    /// The key of card @p layoutId in a layoutsInUse map (the free inUseKey).
    Q_INVOKABLE QString inUseKey(const QString& layoutId) const;
    /// The staged assignment of a context, with only the staged fields: an
    /// absent key is a field that is not staged. "layoutId", "algorithmId"
    /// (with no "autotile:" prefix), "scrollingTemplateId" (an empty string
    /// is "inherit the default") and "mode" (absent for a template-only
    /// stage).
    Q_INVOKABLE QVariantMap stagedAssignment(const QString& screenName, int virtualDesktop,
                                             const QString& activityId) const;
    /// Stages the mode and the layout slots of a context until Apply. An
    /// unknown mode or a desktop that stageableDesktop refuses stages
    /// nothing.
    Q_INVOKABLE void stageEntry(const QString& screenName, int virtualDesktop, const QString& activityId, int mode,
                                const QString& snappingLayoutId, const QString& tilingAlgorithmId);
    /// Stages the scrolling template slot of a context until Apply. A desktop
    /// that stageableDesktop refuses stages nothing.
    Q_INVOKABLE void stageTemplate(const QString& screenName, int virtualDesktop, const QString& activityId,
                                   const QString& templateId);

public Q_SLOTS:
    /// Asks the daemon for the screen states soon, without blocking. A burst
    /// of calls makes one request. screenStatesChanged() follows when they
    /// change.
    void scheduleRefresh();

Q_SIGNALS:
    void daemonRunningChanged();
    void screenStatesChanged();
    void disableListsChanged();
    /// The daemon changed the layout of a screen.
    void screenLayoutChanged();
    /// The live strip of @p screenId moved. A wake-up, not a difference: it
    /// fires per step of a drag and can fire with no visible tile moved, so
    /// a receiver coalesces and compares.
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
    void onDaemonScreenLayoutChanged(const QString& screenId, const QString& layoutId, int virtualDesktop);

private:
    const Settings& m_settings;
    StagingService& m_staging;
    const SettingsCatalog& m_catalog;
    std::function<bool()> m_daemonRunning;
    ScreenStatesCache m_states{CoalesceMs};
    int m_disableListsRevision = 0;
};

} // namespace PhosphorPlacementSettings
