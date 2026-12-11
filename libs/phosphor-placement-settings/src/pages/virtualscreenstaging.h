// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorScreens {
struct VirtualScreenConfig;
}

namespace PhosphorPlacementSettings {

/// The virtual screen splits of the Virtual Screens page: the configuration
/// that the daemon has, and the edits that are staged until Apply. It owns the
/// staged edits, one list of screen maps for each physical screen id, where an
/// empty list is a staged removal. It is the `virtualScreens` part of the page.
///
/// Save writes the staged edits into Settings (flushToSettings) before the
/// config file is written, and sends them to the daemon (flushToDaemon) after.
/// The page registry reads hasStaged() for the dirty mark, and Reset and
/// Discard call stageUnsplitAll() and clear().
class VirtualScreenStaging : public QObject
{
    Q_OBJECT

public:
    explicit VirtualScreenStaging(QObject* parent = nullptr);

    /// The configuration of the daemon for @p physicalScreenId, read over
    /// D-Bus. Empty when the screen is not split or the daemon does not
    /// answer.
    Q_INVOKABLE QVariantList savedConfig(const QString& physicalScreenId) const;
    /// The staged configuration for @p physicalScreenId.
    Q_INVOKABLE QVariantList stagedConfig(const QString& physicalScreenId) const;
    /// True when an edit or a removal is staged for @p physicalScreenId.
    Q_INVOKABLE bool hasStagedConfig(const QString& physicalScreenId) const;
    /// Stages @p screens for @p physicalScreenId until Apply.
    Q_INVOKABLE void stage(const QString& physicalScreenId, const QVariantList& screens);
    /// Stages the removal of the virtual screens of @p physicalScreenId.
    Q_INVOKABLE void stageRemoval(const QString& physicalScreenId);

    /// True when an edit is staged for any physical screen.
    bool hasStaged() const;
    /// Drops every staged edit.
    void clear();
    /// Drops every staged edit, then stages a removal for each screen of
    /// @p saved that is split. Reset to defaults uses it.
    void stageUnsplitAll(const QHash<QString, PhosphorScreens::VirtualScreenConfig>& saved);

    /// Writes the staged edits into @p settings. A def that is not valid is
    /// skipped. False when a staged split has no valid def: that split is not
    /// written, because an empty list on disk means "no split". The staged
    /// edits stay either way.
    [[nodiscard]] bool flushToSettings(Settings& settings) const;
    /// Sends the staged edits to the daemon. False when a call fails or a
    /// staged split has no valid def. The staged edits are dropped only when
    /// every call succeeds, so the next Save sends them again.
    [[nodiscard]] bool flushToDaemon();

Q_SIGNALS:
    /// The page reads its configuration again: an edit, an Apply, a Discard
    /// or a Reset changed what it shows.
    void stagingChanged();
    /// The user staged an edit. The page registry marks the page dirty.
    void edited();

private:
    QHash<QString, QVariantList> m_staged;
};

/// The screen maps (displayName, x, y, width, height, index) of the
/// getVirtualScreenConfig answer @p json of the daemon. Empty for a JSON
/// document that is not an object.
QVariantList virtualScreenConfigFromJson(const QString& json);

} // namespace PhosphorPlacementSettings
