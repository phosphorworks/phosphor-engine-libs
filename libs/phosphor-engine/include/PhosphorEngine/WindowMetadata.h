// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorProtocol/WindowTypeEnum.h>

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace PhosphorEngine {

struct WindowMetadata
{
    QString appId;
    QString desktopFile;
    QString title;
    QString windowRole{}; ///< X11 WM_WINDOW_ROLE; empty for Wayland-native windows
    int pid = 0; ///< process id; 0 = unknown
    /// 1-based x11 desktop number; 0 = all desktops / unknown. KWin renumbers on a mid-list change, and the
    /// registry follows (WindowRegistry::remapDesktops) for every record the effect has not re-pushed.
    int virtualDesktop = 0;
    /// Full desktop list when the window spans SEVERAL (but not all) desktops;
    /// empty for the common single-desktop / sticky / unknown cases. When
    /// non-empty, virtualDesktop equals the first entry.
    QList<int> virtualDesktops{};
    QString activity{}; ///< activity UUID; empty = all activities / unknown
    PhosphorProtocol::WindowType windowType = PhosphorProtocol::WindowType::Unknown;

    // ── Extended window properties. The kwin-effect snapshots these at metadata-push
    // time so the daemon's window-rule resolvers (shouldFloatByRule /
    // shouldRestoreFloatedPosition) can match the same KWin-property / geometry
    // fields the effect path resolves live. std::optional so an absent value (the
    // compositor could not report it — e.g. no underlying KWin::Window) leaves the
    // corresponding WindowQuery field disengaged, keeping a predicate over it inert,
    // mirroring window_query.cpp's engage-only-when-known contract. ──
    std::optional<bool> isMinimized{}; ///< Kept current as of the LAST DELIVERED push, unlike isFocused:
                                       ///< the effect re-pushes full metadata on every minimizedChanged
                                       ///< edge, so mode-swap seed/restore decisions can rely on it —
                                       ///< with the one-edge propagation delay that implies, and
                                       ///< disengaged when the compositor never reported the field
                                       ///< (consumers treat that as "cannot vouch", not "visible").
    std::optional<bool> isDemandingAttention{}; ///< Urgency (KWin's demandsAttention). Kept current the same way
                                                ///< isMinimized is — the effect re-pushes full metadata on every
                                                ///< demandsAttentionChanged edge — because urgency is only useful
                                                ///< while it is live. Disengaged when the compositor never
                                                ///< reported it, which consumers read as "not urgent" (an unknown
                                                ///< urgency must not light a window up).
    std::optional<bool> isFullscreen{};
    std::optional<bool> isSticky{}; ///< on all virtual desktops
    std::optional<bool> isMaximized{}; ///< MaximizeFull (both axes)
    std::optional<bool> isFocused{}; ///< focused at metadata-push time (point-in-time, NOT
                                     ///< refreshed on focus change) — the open-path Float /
                                     ///< RestorePosition resolvers read it at window-open, where
                                     ///< it is fresh; the effect path reads live isFocused for
                                     ///< continuously-evaluated border / opacity rules.
    std::optional<bool> isTransient{}; ///< dialog/utility/popup/menu/tooltip/splash family or has a transient parent
    std::optional<bool> isNotification{}; ///< notification / critical-notification / on-screen-display
    std::optional<bool> keepAbove{};
    std::optional<bool> keepBelow{};
    std::optional<bool> skipTaskbar{};
    std::optional<bool> skipPager{};
    std::optional<bool> skipSwitcher{};
    std::optional<bool> isModal{};
    std::optional<bool> hasDecoration{}; ///< server-side title-bar / border
    std::optional<bool> isResizable{};
    std::optional<bool> isMovable{}; ///< window can be moved
    std::optional<bool> isMaximizable{}; ///< window can be maximized
    std::optional<int> width{}; ///< frame width in px
    std::optional<int> height{}; ///< frame height in px
    std::optional<int> positionX{}; ///< frame left edge X in px
    std::optional<int> positionY{}; ///< frame top edge Y in px
    std::optional<QString> captionNormal{}; ///< title without the WM-added app-name suffix
    /// Full activity list when the window is on SEVERAL (but not all)
    /// activities; empty otherwise. When non-empty, activity equals the first
    /// entry. Appended last (installed struct).
    QStringList activities{};
    /// Maximized on ONE axis (vertical or horizontal). Separate from isMaximized,
    /// which rules match on and which stays full-maximize only (F65). Appended last.
    std::optional<bool> isAxisMaximized{};
    /// The tag the app gives the toplevel (xdg-toplevel-tag-v1). Empty when
    /// the app gives none, absent when the compositor reports no tags.
    /// Appended last.
    std::optional<QString> windowTag{};

    bool operator==(const WindowMetadata& other) const
    {
        return appId == other.appId && desktopFile == other.desktopFile && title == other.title
            && windowRole == other.windowRole && pid == other.pid && virtualDesktop == other.virtualDesktop
            && virtualDesktops == other.virtualDesktops && activity == other.activity && windowType == other.windowType
            && isMinimized == other.isMinimized && isDemandingAttention == other.isDemandingAttention
            && isFullscreen == other.isFullscreen && isSticky == other.isSticky && isMaximized == other.isMaximized
            && isFocused == other.isFocused && isTransient == other.isTransient
            && isNotification == other.isNotification && keepAbove == other.keepAbove && keepBelow == other.keepBelow
            && skipTaskbar == other.skipTaskbar && skipPager == other.skipPager && skipSwitcher == other.skipSwitcher
            && isModal == other.isModal && hasDecoration == other.hasDecoration && isResizable == other.isResizable
            && isMovable == other.isMovable && isMaximizable == other.isMaximizable && width == other.width
            && height == other.height && positionX == other.positionX && positionY == other.positionY
            && captionNormal == other.captionNormal && activities == other.activities
            && isAxisMaximized == other.isAxisMaximized && windowTag == other.windowTag;
    }
    bool operator!=(const WindowMetadata& other) const
    {
        return !(*this == other);
    }
};

} // namespace PhosphorEngine
