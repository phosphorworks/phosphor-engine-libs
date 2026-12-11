// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/PlacementSettingsHost.h>

#include <QLoggingCategory>

namespace PhosphorEngineRuntime {

Q_STATIC_LOGGING_CATEGORY(lcPlacementSettingsHost, "phosphor.engineruntime.placementsettingshost")

namespace {
PlacementSettingsHost& installedPlacementSettingsHost()
{
    static PlacementSettingsHost host;
    return host;
}

bool s_hostRead = false;
} // namespace

IMoveLattice::~IMoveLattice() = default;

void setPlacementSettingsHost(const PlacementSettingsHost& host)
{
    if (s_hostRead) {
        qCWarning(lcPlacementSettingsHost) << "The placement settings host was installed after the module read it. The "
                                              "page tree keeps the first host.";
    }
    installedPlacementSettingsHost() = host;
}

const PlacementSettingsHost& placementSettingsHost()
{
    s_hostRead = true;
    return installedPlacementSettingsHost();
}

} // namespace PhosphorEngineRuntime
