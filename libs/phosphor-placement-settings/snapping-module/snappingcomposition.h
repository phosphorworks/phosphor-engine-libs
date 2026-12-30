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
class Notice;
class PageToggle;
} // namespace PhosphorControl

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSnapping {

class SnappingGeneralController;
class SnappingLayoutsController;
class SnappingSearchProvider;
class SnappingValueSource;

/// Composition root of the `placement-snapping` control module for one
/// application instance. Shares PlacementControlSession and Settings with
/// `placement.so` when both modules are installed in the same host.
class SnappingComposition : public QObject
{
    Q_OBJECT

public:
    SnappingComposition(PhosphorControl::ModuleContext& context,
                        PhosphorPlacementControlCore::ResolvedPlacementHost host, QObject* parent = nullptr);
    ~SnappingComposition() override;

    bool isBound() const;
    void detachFrom(QObject* application);

    SnappingGeneralController* generalController() const
    {
        return m_generalController.get();
    }

    SnappingLayoutsController* layoutsController() const
    {
        return m_layoutsController.get();
    }

private:
    void refreshToggle();
    void onToggleRequested(bool checked);

    QPointer<PhosphorControl::ApplicationController> m_app;

    // Lifetime order: each member outlives the ones declared below it.
    std::shared_ptr<PhosphorPlacementControlCore::PlacementControlSession> m_controlSession;
    PhosphorEngineRuntime::Settings* m_settings = nullptr;
    std::unique_ptr<SnappingValueSource> m_valueSource;
    std::unique_ptr<SnappingGeneralController> m_generalController;
    std::unique_ptr<SnappingLayoutsController> m_layoutsController;
    std::unique_ptr<SnappingSearchProvider> m_searchProvider;
    std::unique_ptr<PhosphorControl::PageToggle> m_snappingToggle;
    std::unique_ptr<QObject> m_partsOwner;
};

} // namespace PhosphorPlacementSnapping
