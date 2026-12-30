// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementHostResolver.h>

#include <QObject>
#include <QPointer>

#include <memory>

namespace PhosphorControl {
class ApplicationController;
class ModuleContext;
class PageToggle;
} // namespace PhosphorControl

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorTiles {
class AlgorithmRegistry;
class ScriptedAlgorithmLoader;
} // namespace PhosphorTiles

namespace PhosphorPlacementTiling {

class TilingAlgorithmsController;
class TilingGeneralController;
class TilingSearchProvider;
class TilingValueSource;

/// Composition root of the `placement-tiling` control module for one
/// application instance. Shares PlacementControlSession and Settings with
/// `placement.so` and `placement-snapping.so` when installed in the same host.
class TilingComposition : public QObject
{
    Q_OBJECT

public:
    TilingComposition(PhosphorControl::ModuleContext& context, PhosphorPlacementControlCore::ResolvedPlacementHost host,
                      QObject* parent = nullptr);
    ~TilingComposition() override;

    bool isBound() const;
    void detachFrom(QObject* application);

    TilingGeneralController* generalController() const
    {
        return m_generalController.get();
    }

    TilingAlgorithmsController* algorithmsController() const
    {
        return m_algorithmsController.get();
    }

private:
    void refreshToggle();
    void onToggleRequested(bool checked);

    QPointer<PhosphorControl::ApplicationController> m_app;

    // Lifetime order: each member outlives the ones declared below it.
    std::shared_ptr<PhosphorPlacementControlCore::PlacementControlSession> m_controlSession;
    PhosphorEngineRuntime::Settings* m_settings = nullptr;
    std::unique_ptr<PhosphorTiles::AlgorithmRegistry> m_algorithmRegistry;
    std::unique_ptr<PhosphorTiles::ScriptedAlgorithmLoader> m_scriptLoader;
    std::unique_ptr<TilingValueSource> m_valueSource;
    std::unique_ptr<TilingGeneralController> m_generalController;
    std::unique_ptr<TilingAlgorithmsController> m_algorithmsController;
    std::unique_ptr<TilingSearchProvider> m_searchProvider;
    std::unique_ptr<PhosphorControl::PageToggle> m_tilingToggle;
    std::unique_ptr<QObject> m_partsOwner;
};

} // namespace PhosphorPlacementTiling
