// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// A settings host for the tests of the placement settings module. Every test
// executable links TestHost.cpp, which installs this host before main, as a
// host program does at the top of its own main(): an app directory name, the
// decoration surfaces of the engine, the rule vocabulary, and a settings
// extension with keys of the shapes that a real host adds. The module must
// keep the keys of a host that it does not know, so the tests check it
// against these.

#include <QString>
#include <QStringList>

namespace PhosphorPlacementSettings::TestHost {

/// The app directory name of the test host.
QString appDirectoryName();

/// A group of the host's own: a machine-scoped free string (a GPU choice).
QString renderingGroup();
QString gpuKey();
QString defaultGpuDevice();

/// Two keys that the host adds to the engine's Workspaces.Behavior group: a
/// machine-scoped consent, and a plain preference.
QString consentKey();
QString rebindShortcutsKey();

/// A token-valued key that the host adds to the engine's Animations group,
/// with labels from the host (HostSettingsExtension::enumLabels).
QString focusedModeKey();
QString defaultFocusedMode();
QStringList focusedModeOptions();

} // namespace PhosphorPlacementSettings::TestHost
