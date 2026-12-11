// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ControlModule.h>

#include <QObject>

#include <cstddef>
#include <memory>
#include <vector>

namespace PhosphorPlacementSettings {

class PlacementComposition;

/// The `placement` control module: the plugin that a ModuleHost loads from
/// the `control` seam. Each registerInto() builds a PlacementComposition for
/// the application of the context and registers it.
///
/// The plugin object is the root object of the library, which lives until
/// the process ends, and it owns each composition. A composition lives as
/// long as its application: it goes when its application is destroyed,
/// since the config backend that its Settings reads goes with the
/// application. A composition whose registration the host refused goes on
/// the next turn of the event loop, or at the next registerInto(), since no
/// host reads it. A bound composition stays, because the host asks its
/// search providers for as long as the host lives.
///
/// The QML of the pages reads one Settings for the process
/// (PlacementContext). The newest composition installs its own. When it
/// goes, the newest bound composition that is left installs its own again.
/// So in a process with two applications at once, the pages of both read
/// the Settings of the newer one.
class PlacementSettingsModule : public QObject, public PhosphorControl::IControlModule
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PhosphorControlModule_iid FILE "module_metadata.json")
    Q_INTERFACES(PhosphorControl::IControlModule)

public:
    explicit PlacementSettingsModule(QObject* parent = nullptr);
    ~PlacementSettingsModule() override;

    void registerInto(PhosphorControl::ModuleContext& context) override;

private:
    struct Entry
    {
        std::unique_ptr<PlacementComposition> composition;
        /// The connection to the destroyed() of its application.
        QMetaObject::Connection applicationGone;
    };

    /// Remove each composition whose registration the host refused.
    void dropRefused();
    /// Remove @p composition, whose @p application is being destroyed.
    void dropApplication(const PlacementComposition* composition, QObject* application);
    /// Remove the entry at @p index and give its composition to the caller.
    /// The caller destroys it after installNewestBound(), so that the pages
    /// of the other applications never see a null Settings in between.
    std::unique_ptr<PlacementComposition> take(std::size_t index);
    /// Install the Settings of the newest bound composition, if there is one.
    void installNewestBound();

    std::vector<Entry> m_compositions;
};

} // namespace PhosphorPlacementSettings
