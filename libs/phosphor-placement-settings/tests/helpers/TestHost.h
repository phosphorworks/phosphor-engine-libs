// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// A settings host for the tests of the placement settings module. Every test
// executable links TestHost.cpp, which installs this host before main, as a
// host program does at the top of its own main(): an app directory name, the
// decoration surfaces of the engine, the rule vocabulary, a settings
// extension with keys of the shapes that a real host adds, and the host's
// part of the placement settings. The module must keep the keys of a host
// that it does not know, so the tests check it against these.
//
// The host has dynamic workspaces, whose prerequisite is its consent key, and
// a layout import source. A test registered with NO_WORKSPACES
// (phosphor_placement_settings_add_test) links the same host built with
// PLACEMENT_TEST_HOST_NO_WORKSPACES, a host without dynamic workspaces that
// draws its own window decorations (appliesWindowAppearance is false).

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QPointF>
#include <QtGlobal>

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

/// The layout import source of the test host. Its config import reports
/// configImportCount() layouts, and its file import reports one layout per
/// call, with the id fileImportLayoutId().
QString layoutImportSourceId();
int configImportCount();
QString fileImportLayoutId();
/// The path that the last file import got.
QString lastImportedFile();
/// Whether the source finds layouts in the config of its program. Tests set
/// it.
void setLayoutImportConfigAvailable(bool available);

/// The move lattice of the test host: it counts its calls, and each step
/// returns the offset (i, -i) for node i.
struct MoveLatticeCalls
{
    int created = 0;
    int resets = 0;
    QPointF lastGrip;
    int steps = 0;
    qreal lastDeltaMs = 0.0;
};
MoveLatticeCalls moveLatticeCalls();
void clearMoveLatticeCalls();

/// The part of the workspaces prerequisite that is outside the settings,
/// true at the start. The prerequisite is met when the consent key is true
/// and this is true. Set it, then announce the change.
void setExternalWorkspacesPrerequisite(bool met);
/// The test host's watch of the workspaces prerequisite: call it to announce
/// a change outside the settings.
void announceWorkspacesPrerequisiteChange();

/// Each Settings that the module made (PlacementSettingsHost::
/// settingsCreated), in order. One that is gone reads null.
QList<QPointer<QObject>> createdSettings();
void clearCreatedSettings();

} // namespace PhosphorPlacementSettings::TestHost
