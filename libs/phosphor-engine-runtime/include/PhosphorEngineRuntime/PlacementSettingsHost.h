// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// What the settings module of window placement gets from the host that it
// edits the settings of. The module is generic. Each part below is a feature
// whose behavior depends on the host: its compositor, its desktop or the
// formats of other programs that it reads. The host installs it once, at the
// start of main(), before the module loads. A part that the host leaves empty
// turns the feature off in the module.

#include "phosphorengineruntime_export.h"

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector2D>
#include <QVector>

#include <functional>
#include <memory>

QT_BEGIN_NAMESPACE
class QObject;
QT_END_NAMESPACE

namespace PhosphorEngineRuntime {

class Settings;

/// The soft-body lattice that the host's compositor runs under a window that
/// the user moves: 4 x 4 nodes, node (i, j) at index i + 4 * j, row 0 at the
/// top. The settings preview of a move animation steps one, so that the
/// preview moves as the compositor does.
class PHOSPHORENGINERUNTIME_EXPORT IMoveLattice
{
public:
    virtual ~IMoveLattice();

    /// Put every node at rest on @p frame, gripped at @p grip.
    virtual void reset(const QRectF& frame, const QPointF& grip) = 0;
    /// Advance the lattice by @p deltaMs on @p frame. Returns the offset of
    /// each node from its rest position, in logical pixels, y down.
    virtual QVector<QVector2D> step(const QRectF& frame, qreal deltaMs) = 0;
};

/// The result of one layout import.
struct LayoutImportResult
{
    /// The number of layouts that the import created.
    int imported = 0;
    /// The text to show to the user, translated.
    QString message;
    /// The id of the first layout that the import created, to select it.
    QString firstLayoutId;
};

/// A format of another program that the host imports layouts from. The
/// settings module shows one menu entry for each action that the source has.
struct LayoutImportSource
{
    /// A stable id, `[a-z0-9-]+`.
    QString id;
    /// The menu text of the import from the program's own config, translated.
    QString importLabel;
    /// The menu text of the import of a file, translated.
    QString fileLabel;
    /// The title of the file dialog, translated.
    QString fileDialogTitle;
    /// The name filters of the file dialog, as QFileDialog takes them.
    QStringList fileNameFilters;
    /// Whether the program's own config holds layouts to import now. Null:
    /// the config import is always offered.
    std::function<bool()> configAvailable;
    /// Import the layouts of the program's own config. Null: the source has
    /// no import from the program's config.
    std::function<LayoutImportResult()> importConfig;
    /// Import the layouts of the file @p path. The caller sanitized the path
    /// and checked that it is a regular file of at most 1 MiB. Null: the
    /// source has no file import.
    std::function<LayoutImportResult(const QString& path)> importFile;
};

struct PlacementSettingsHost
{
    /// Makes the lattice of the move preview. Null: the preview shows the
    /// lattice at rest.
    std::unique_ptr<IMoveLattice> (*createMoveLattice)() = nullptr;

    /// The host has dynamic workspaces. False: the module registers no
    /// workspaces page, and a rule cannot route a window to a workspace.
    bool supportsDynamicWorkspaces = false;
    /// Whether the compositor can show the named workspaces now, apart from
    /// the enable key of the feature (for example, a per-output desktops mode
    /// that is on, or the user's consent to turn it on). The module calls it
    /// on each change of a key of the host, so keep it cheap: read a cached
    /// state, not a file. Null: always true.
    bool (*workspacesPrerequisiteMet)(const Settings& settings) = nullptr;
    /// Call @p changed each time the answer of workspacesPrerequisiteMet can
    /// change outside the settings. Call it on the thread of @p context, and
    /// stop when @p context is destroyed, for example with a connection that
    /// has @p context as its receiver. Null: the answer changes only with the
    /// settings.
    void (*watchWorkspacesPrerequisite)(QObject* context, std::function<void()> changed) = nullptr;

    /// The host draws the borders, the title bars, the opacity, the tint and
    /// the focus fade of windows from the placement settings, and applies the
    /// window filter to them. False: the host has its own window decorations,
    /// the module hides the cards of these settings, and a new decoration
    /// pack takes no values from them. True by default.
    bool appliesWindowAppearance = true;

    /// The formats that the host imports layouts from.
    QList<LayoutImportSource> layoutImportSources;

    /// Called with each Settings that the module makes, once, right after the
    /// module makes it and before the pages read it. The host binds to it what
    /// follows the settings in its own process, for example its animation
    /// profiles (AnimationBootstrap::bindToSettings), so that a preview plays
    /// the timing of the user. The Settings goes when the module drops the
    /// application that it was made for, so bind with connections that end
    /// with it. Null: nothing follows the settings.
    std::function<void(Settings& settings)> settingsCreated;
};

/// Install the host's part of the placement settings. Call once at startup,
/// before the module reads it: the module keeps its page tree from the first
/// read, so an install after that read logs a warning.
PHOSPHORENGINERUNTIME_EXPORT void setPlacementSettingsHost(const PlacementSettingsHost& host);
/// Whether setPlacementSettingsHost() has been called in this process.
PHOSPHORENGINERUNTIME_EXPORT bool hasPlacementSettingsHost();
/// The installed host. Empty when the host installed none.
PHOSPHORENGINERUNTIME_EXPORT const PlacementSettingsHost& placementSettingsHost();

} // namespace PhosphorEngineRuntime
