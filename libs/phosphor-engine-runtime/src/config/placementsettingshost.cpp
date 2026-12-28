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
bool s_hostInstalled = false;
} // namespace

IMoveLattice::~IMoveLattice() = default;

void setPlacementSettingsHost(const PlacementSettingsHost& host)
{
    if (s_hostRead) {
        qCWarning(lcPlacementSettingsHost) << "The placement settings host was installed after the module read it. The "
                                              "page tree keeps the first host.";
    }
    s_hostInstalled = true;
    installedPlacementSettingsHost() = host;
}

bool hasPlacementSettingsHost()
{
    return s_hostInstalled;
}

const PlacementSettingsHost& placementSettingsHost()
{
    s_hostRead = true;
    return installedPlacementSettingsHost();
}

} // namespace PhosphorEngineRuntime
