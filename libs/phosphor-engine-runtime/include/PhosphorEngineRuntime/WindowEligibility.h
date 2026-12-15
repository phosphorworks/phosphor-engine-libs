// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <QSize>

namespace PhosphorEngineRuntime::WindowEligibility {

/// True when reported window type or flags mark a surface as unmanageable.
/// Rejects dialogs, utilities, toolbars, splashes, menus, tooltips, notifications,
/// docks, desktops, OSDs, popups, applet popups, modal windows and skip-switcher
/// windows.
///
/// When @p exemptFullscreen is true, fullscreen and the bare transient flag
/// pass. Explicit non-normal window types stay rejected.
[[nodiscard]] inline bool isStructurallyUnmanageableWindow(const PhosphorEngine::WindowMetadata& meta,
                                                           bool exemptFullscreen = false)
{
    using PhosphorProtocol::WindowType;
    switch (meta.windowType) {
    case WindowType::Unknown:
    case WindowType::Normal:
        break;
    case WindowType::Dialog:
    case WindowType::Utility:
    case WindowType::Toolbar:
    case WindowType::Splash:
    case WindowType::Menu:
    case WindowType::Tooltip:
    case WindowType::Notification:
    case WindowType::Dock:
    case WindowType::Desktop:
    case WindowType::OnScreenDisplay:
    case WindowType::Popup:
    case WindowType::AppletPopup:
        return true;
    }

    if (meta.skipSwitcher.value_or(false) || meta.isNotification.value_or(false) || meta.isModal.value_or(false)) {
        return true;
    }
    if (!exemptFullscreen && (meta.isFullscreen.value_or(false) || meta.isTransient.value_or(false))) {
        return true;
    }
    return false;
}

/// True when the window's structural facts allow it to enter a tiling layout.
/// Rejects every structurally unmanageable window and keep-above overlays
/// unless @p exemptKeepAbove is true.
[[nodiscard]] inline bool isStructurallyTileableWindow(const PhosphorEngine::WindowMetadata& meta,
                                                       bool exemptFullscreen = false, bool exemptKeepAbove = false)
{
    if (isStructurallyUnmanageableWindow(meta, exemptFullscreen)) {
        return false;
    }
    if (!exemptKeepAbove && meta.keepAbove.value_or(false)) {
        return false;
    }
    return true;
}

/// True when @p frameSize meets the configured minimum window dimensions.
/// An empty or invalid size (not yet reported, including QRect().size() which
/// is 0x0 and valid in Qt) passes. A non-positive threshold disables that axis.
[[nodiscard]] inline bool meetsMinimumWindowSize(const QSize& frameSize, int minWidth, int minHeight)
{
    if (frameSize.isEmpty()) {
        return true;
    }
    if (minWidth > 0 && frameSize.width() < minWidth) {
        return false;
    }
    if (minHeight > 0 && frameSize.height() < minHeight) {
        return false;
    }
    return true;
}

} // namespace PhosphorEngineRuntime::WindowEligibility
