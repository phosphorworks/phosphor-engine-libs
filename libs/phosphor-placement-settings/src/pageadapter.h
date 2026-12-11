// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/PageController.h>
#include <QObject>

namespace PhosphorPlacementSettings {

/// Thin PhosphorControl::PageController wrapper that lets the composition root
/// register virtual / parent pages with the framework's PageRegistry without
/// providing a concrete controller.
///
/// The adapter is the framework-facing identity (id + lifecycle hooks) of a
/// page that has no controller of its own. A page that does have one (the
/// General and Editor pages, for example) registers that controller
/// directly instead, and PageHost hands it to the page as `controller`.
///
/// Per-page apply/discard semantics are deliberately no-ops here. Dirty
/// tracking is centralized in SettingsSession and orchestrated through
/// the single SettingsStagingDomain registered alongside these adapters.
class PageAdapter : public PhosphorControl::PageController
{
    Q_OBJECT

public:
    explicit PageAdapter(QString id, QObject* parent = nullptr);
    ~PageAdapter() override;

    bool isDirty() const override;
    void apply() override;
    void discard() override;
};

} // namespace PhosphorPlacementSettings
