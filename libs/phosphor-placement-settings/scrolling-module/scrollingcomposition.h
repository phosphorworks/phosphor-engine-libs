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

namespace PhosphorPlacementScrolling {

class ScrollingColumnsController;
class ScrollingGeneralController;
class ScrollingSearchProvider;
class ScrollingTabsController;
class ScrollingTemplatesController;
class ScrollingValueSource;

/// Composition root of the `placement-scrolling` control module for one
/// application instance. Shares PlacementControlSession and Settings with
/// sibling placement modules when loaded in the same host.
class ScrollingComposition : public QObject
{
    Q_OBJECT

public:
    ScrollingComposition(PhosphorControl::ModuleContext& context,
                         PhosphorPlacementControlCore::ResolvedPlacementHost host, QObject* parent = nullptr);
    ~ScrollingComposition() override;

    bool isBound() const;
    void detachFrom(QObject* application);

    ScrollingGeneralController* generalController() const
    {
        return m_generalController.get();
    }

    ScrollingColumnsController* columnsController() const
    {
        return m_columnsController.get();
    }

    ScrollingTemplatesController* templatesController() const
    {
        return m_templatesController.get();
    }

    ScrollingTabsController* tabsController() const
    {
        return m_tabsController.get();
    }

private:
    void refreshToggle();
    void onToggleRequested(bool checked);

    QPointer<PhosphorControl::ApplicationController> m_app;

    // Lifetime order: each member outlives the ones declared below it.
    std::shared_ptr<PhosphorPlacementControlCore::PlacementControlSession> m_controlSession;
    PhosphorEngineRuntime::Settings* m_settings = nullptr;
    std::unique_ptr<ScrollingValueSource> m_valueSource;
    std::unique_ptr<ScrollingGeneralController> m_generalController;
    std::unique_ptr<ScrollingColumnsController> m_columnsController;
    std::unique_ptr<ScrollingTemplatesController> m_templatesController;
    std::unique_ptr<ScrollingTabsController> m_tabsController;
    std::unique_ptr<ScrollingSearchProvider> m_searchProvider;
    std::unique_ptr<PhosphorControl::PageToggle> m_scrollingToggle;
    std::unique_ptr<QObject> m_partsOwner;
};

} // namespace PhosphorPlacementScrolling
