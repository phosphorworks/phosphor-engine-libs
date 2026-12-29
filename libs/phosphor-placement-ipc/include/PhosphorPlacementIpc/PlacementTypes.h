// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipc_export.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

// The objects of the placement targets as plain data, with one codec for the
// host and its clients. fromJson() ignores a member that it does not know,
// and gives nothing for an object without its key member.

namespace PhosphorPlacementIpc {

/// A part of a monitor that the user split.
struct ScreenPart
{
    QString screen; ///< The ID that every `screen` argument takes
    int index = 0; ///< The number in the ID, and the position in the list
    QString name;
    QRectF region; ///< The share of the monitor, from 0 to 1
    QRect geometry;
    QRect availableGeometry;
    bool primary = false;
    QSize pixelSize; ///< Device pixels when known or estimated. Empty when unknown.
    bool pixelSizeKnown = false; ///< True when from an accepted report or seed.
    /// Configured strip axis (StripAxis::Horizontal or StripAxis::Vertical) from scrolling settings and geometry.
    /// Excludes per-desktop and per-activity rules, and stays empty when unknown.
    QString stripAxis = {};

    bool operator==(const ScreenPart&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ScreenPart> fromJson(const QJsonObject& object);
};

/// A monitor, or one of its parts. Windows go on the parts of a monitor when it
/// has any, else on the monitor.
struct ScreenInfo
{
    QString screen; ///< The ID that every `screen` argument takes
    QString output; ///< The name of the connector, such as DP-1
    QString name;
    QRect geometry;
    QRect availableGeometry; ///< Without the panels
    bool primary = false;
    QSize pixelSize; ///< Device pixels when known or estimated. Empty when unknown.
    bool pixelSizeKnown = false; ///< True when from an accepted report or seed.
    /// Configured strip axis (StripAxis::Horizontal or StripAxis::Vertical) from scrolling settings and geometry.
    /// Excludes per-desktop and per-activity rules, and stays empty when unknown.
    QString stripAxis = {};
    QList<ScreenPart> parts;
    // Only for a part
    QString monitor; ///< The ID of its monitor, and empty for a monitor
    int index = 0;
    QRectF region;

    bool operator==(const ScreenInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ScreenInfo> fromJson(const QJsonObject& object);
};

struct DesktopInfo
{
    int number = 0; ///< From 1
    QString id; ///< Empty when the desktops have no ID
    QString name;
    QStringList current; ///< The screens that show it

    bool operator==(const DesktopInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<DesktopInfo> fromJson(const QJsonObject& object);
};

struct ActivityInfo
{
    QString id;
    QString name;
    QString icon;

    bool operator==(const ActivityInfo&) const = default;
};

struct ActivityList
{
    bool available = false;
    QString current;
    QList<ActivityInfo> activities;

    bool operator==(const ActivityList&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ActivityList> fromJson(const QJsonObject& object);
};

/// A window that the engine places, or that is on a desktop with zones.
struct WindowInfo
{
    QString windowId; ///< The ID that every `windowId` argument takes
    QString appId;
    QString desktopFile;
    QString title; ///< Empty while the session is locked
    QString screen; ///< With the state `waiting`, a monitor that is off, which `screens.list` does not have
    int desktop = 0; ///< From 1, and 0 for a window on every desktop
    QList<int> desktops; ///< Only for a window on some of the desktops: all of their numbers
    QString state; ///< One of WindowState
    QStringList zones;
    QRect geometry; ///< The last one that the compositor reported
    bool floating = false;
    bool urgent = false;

    bool operator==(const WindowInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<WindowInfo> fromJson(const QJsonObject& object);
};

struct ZoneInfo
{
    QString id;
    int number = 0; ///< From 1
    QRect geometry;
    QStringList windows; ///< The windows of the zone on the desktop that the screen shows

    bool operator==(const ZoneInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ZoneInfo> fromJson(const QJsonObject& object);
};

/// A window of a screen that tiles or scrolls.
struct TileInfo
{
    QString windowId;
    QRect geometry; ///< Empty for a floating window
    bool floating = false;
    bool monocle = false;
    bool maximized = false; ///< To the edges of the screen
    bool focused = false; ///< The one with the focus on its screen

    bool operator==(const TileInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<TileInfo> fromJson(const QJsonObject& object);
};

/// An action that a key can start. The list is in the order for the user.
struct ShortcutInfo
{
    QString id;
    QString group; ///< The name of its group, for the user
    QString label;
    QString description;
    QString templateDescription; ///< The description on a screen that scrolls with a template
    QString mode; ///< One of Mode, `all`, `layouts` or `managed`
    QStringList sequences; ///< Each one that starts it, as QKeySequence::PortableText

    bool operator==(const ShortcutInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ShortcutInfo> fromJson(const QJsonObject& object);
};

/// What places the windows of a screen.
struct AssignmentInfo
{
    QString screen;
    int desktop = 0; ///< From 1, and 0 for each desktop
    QString activity; ///< Empty for each activity
    QString mode; ///< One of Mode
    QString layout; ///< The ID in the target `layouts`, `none`, or empty for the default one
    QString templateId; ///< As `layout`, for a screen that scrolls. The member is `template`.
    QString source; ///< One of AssignmentSource
    /// Not from `list`: false where nothing places windows because the user turned the placement off.
    std::optional<bool> enabled = {};

    bool operator==(const AssignmentInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<AssignmentInfo> fromJson(const QJsonObject& object);
};

/// The live assignment state of one effective screen on its active desktop.
struct ScreenStateInfo
{
    QString screen; ///< The ID of the screen
    int desktop = 0; ///< From 1, or 0 without a desktop manager
    QString activity; ///< Empty without activities
    QString mode; ///< One of Mode. It is Mode::Off where the user turned the placement off.
    QString assignedMode; ///< The mode of the assignment, which runs when the placement is on
    bool layoutsAvailable = false;
    QString layoutId; ///< Resolved snapping layout ID, or empty
    QString layoutName; ///< Display name of layoutId, or empty
    QString snappingLayoutId; ///< Raw cascade snapping layout ID (`none`, ID, or empty)
    bool layoutIdExplicit = false; ///< True when the saved exact context pins the snapping layout
    QString algorithmId; ///< Resolved tiling algorithm ID (`none`, ID, or empty)
    QString algorithmName; ///< Display name of algorithmId, or empty
    bool algorithmIdExplicit = false; ///< True when the saved exact context pins the algorithm
    QString scrollingTemplateId; ///< Raw cascade scrolling template ID (`none`, ID, or empty)
    QString scrollingTemplateName; ///< Display name of scrollingTemplateId, or empty
    bool scrollingTemplateExplicit = false; ///< True when the saved exact context pins the template
    QString activeScrollingTemplateId; ///< Resolved scrolling template ID in use, or empty
    QString activeAlgorithmId; ///< The algorithm that tiles, or empty when nothing tiles
    std::optional<int> tiledWindowCount; ///< Live tiled window count, absent when no tiling engine runs

    bool operator==(const ScreenStateInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ScreenStateInfo> fromJson(const QJsonObject& object);
};

/// A mode-defined action exposed in overview or shell menus.
struct ModeOverviewActionInfo
{
    QString id;
    QString icon;
    QString label;

    bool operator==(const ModeOverviewActionInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ModeOverviewActionInfo>
    fromJson(const QJsonObject& object);
};

/// Summary of one loaded placement mode in placement.status().
struct ModeSummaryInfo
{
    QString id; ///< Canonical ModeId string of the loaded placement mode
    QString name;
    QString icon;
    bool enabled = false;
    QStringList activeScreens;
    QString layoutSupport;
    QString dragModel;
    QString shortcutScope;
    QList<ModeOverviewActionInfo> overviewActions;

    bool operator==(const ModeSummaryInfo&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<ModeSummaryInfo> fromJson(const QJsonObject& object);
};

struct PlacementStatus
{
    bool running = false;
    bool locked = true;
    int apiMajor = 0;
    int apiMinor = 0;
    QString hostName;
    QString hostVersion;
    bool inProcess = false; ///< The host is the compositor
    QStringList capabilities;
    qint64 revision = 0; ///< The one of the last placement.windowsChanged
    bool tilingEnabled = false; ///< A screen tiles or scrolls now
    QStringList managedScreens; ///< The screens that tile or scroll
    bool scrollingEnabled = false; ///< The setting of the user
    QStringList scrollingScreens;
    QStringList screens; ///< The parts of a split monitor, else the monitor
    QString focusedWindow;
    QList<ModeSummaryInfo> modes = {}; ///< Loaded placement modes in descriptor order
    QMap<QString, QString> activeModeByScreen = {}; ///< Canonical ModeId per effective screen, empty when modeless

    bool operator==(const PlacementStatus&) const = default;

    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject toJson() const;
    [[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT static std::optional<PlacementStatus> fromJson(const QJsonObject& object);
};

/// `{x, y, width, height}`.
[[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject rectToJson(const QRect& rect);
[[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT QJsonObject rectToJson(const QRectF& rect);
/// Nothing when a member is missing or is no number.
[[nodiscard]] PHOSPHORPLACEMENTIPC_EXPORT std::optional<QRectF> rectFromJson(const QJsonValue& value);

template<typename T>
[[nodiscard]] QJsonArray listToJson(const QList<T>& list)
{
    QJsonArray array;
    for (const T& entry : list) {
        array.append(entry.toJson());
    }
    return array;
}

/// Leaves out an entry that is not valid.
template<typename T>
[[nodiscard]] QList<T> listFromJson(const QJsonArray& array)
{
    QList<T> list;
    list.reserve(array.size());
    for (const QJsonValue& value : array) {
        if (const std::optional<T> entry = T::fromJson(value.toObject())) {
            list.append(*entry);
        }
    }
    return list;
}

} // namespace PhosphorPlacementIpc
