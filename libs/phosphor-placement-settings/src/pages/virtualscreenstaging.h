// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>

#include <functional>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorScreens {
struct VirtualScreenConfig;
}

namespace PhosphorPlacementSettings {

/// The virtual screen splits of the Virtual Screens page: the saved
/// configuration in Settings, and the edits that are staged until Apply. It
/// owns the staged edits, one list of screen maps for each physical screen id,
/// where an empty list is a staged removal. It is the `virtualScreens` part of
/// the page.
///
/// The saved configuration is read directly from Settings (kept live by the
/// config file watcher and updated synchronously by Apply), so it stays
/// available while the placement host is offline and never lags after Apply.
class VirtualScreenStaging : public QObject
{
    Q_OBJECT

public:
    explicit VirtualScreenStaging(const Settings* settings = nullptr, QObject* parent = nullptr,
                                  std::function<QString(const QString&)> screenIdResolver = {});

    /// The saved configuration in Settings for @p physicalScreenId. Empty when
    /// the screen is not split or no settings instance is attached.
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

Q_SIGNALS:
    /// The page reads its configuration again: an edit, an Apply, a Discard,
    /// a Reset, or a settings reload changed what it shows.
    void stagingChanged();
    /// The user staged an edit. The page registry marks the page dirty.
    void edited();

private:
    QPointer<const Settings> m_settings;
    std::function<QString(const QString&)> m_screenIdResolver;
    QHash<QString, QVariantList> m_staged;
};

/// The screen maps (displayName, x, y, width, height, index) of a saved
/// VirtualScreenConfig. Empty when @p config has no subdivisions.
[[nodiscard]] QVariantList virtualScreenConfigFromModel(const PhosphorScreens::VirtualScreenConfig& config);

/// The screen maps (displayName, x, y, width, height, index) of a virtual
/// screen JSON document with a `screens` array. Empty for a JSON document that
/// is not an object.
[[nodiscard]] QVariantList virtualScreenConfigFromJson(const QString& json);

} // namespace PhosphorPlacementSettings
