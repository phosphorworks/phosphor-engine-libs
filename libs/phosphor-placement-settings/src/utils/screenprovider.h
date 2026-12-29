// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorScreens/ScreenInfo.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QJsonArray>
#include <QList>
#include <QString>

#include <functional>

class QObject;

namespace PhosphorEngineRuntime {
class ISettings;
} // namespace PhosphorEngineRuntime
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

/// Fallback screen list built from QGuiApplication::screens() when the
/// placement host is unavailable or returns no screens.
[[nodiscard]] QList<PhosphorScreens::ScreenInfo> qtFallbackScreens();

/// Converts a screens.list() IPC JSON array (monitors with optional virtual
/// parts) into effective PhosphorScreens::ScreenInfo entries.
[[nodiscard]] QList<PhosphorScreens::ScreenInfo> screensFromIpc(const QJsonArray& array);

/// Fetches the connected screens asynchronously via screens.list() on @p ipc,
/// falling back to qtFallbackScreens() with daemonUnavailable == true on error
/// or empty result. Skips @p callback if @p context is non-null and destroyed
/// before the reply arrives.
void fetchScreensAsync(
    PlacementIpcClient* ipc, const QObject* context,
    std::function<void(QList<PhosphorScreens::ScreenInfo> screens, bool daemonUnavailable)> callback);

/**
 * @brief Check whether a given monitor is disabled in settings for the given mode
 * @param settings The ISettings instance to query
 * @param mode The mode whose disable list to check
 * @param screenName The connector name of the screen
 */
bool isMonitorDisabledFor(const ISettings* settings, PhosphorZones::AssignmentEntry::Mode mode,
                          const QString& screenName);

/**
 * @brief Enable or disable a monitor in settings for the given mode
 * @param settings The ISettings instance to modify
 * @param mode The mode whose disable list to modify
 * @param screenName The connector name of the screen
 * @param disabled Whether to disable (true) or enable (false)
 * @param onChanged Callback invoked when the disabled list actually changes
 * @return true on success, false if the screen name could not be resolved
 *         (settings is null, screenName is empty, or the connector name
 *         couldn't be canonicalized to a screen id). QML toggle handlers
 *         can use this to revert visual state when the underlying write
 *         couldn't be performed.
 */
bool setMonitorDisabledFor(ISettings* settings, PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName,
                           bool disabled, const std::function<void()>& onChanged);

} // namespace PhosphorPlacementSettings
