// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorControl/PageController.h>

#include "stores/profilestore.h"

#include <QObject>
#include <QString>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

class RuleController;

/// Staging controller of the "Profiles" settings page (id "profiles-staging").
/// The page object is a ConfigPage; this controller is a headless staging
/// domain attached to that page.
///
/// Owns the ProfileStore (handed to QML as the `bridge` property: the Profiles
/// page reads it as the `profiles` part of its ConfigPage, and the window
/// chrome reads the `bridge` of its `profiles` property for the toasts and the
/// footer message) and bridges the profile feature into the Save-footer
/// lifecycle.
///
/// The store writes profile FILES immediately (create / rename / delete /
/// duplicate / import / export / reparent). Only two things follow the footer:
///   * the applied config — activation stages it via
///     Settings::applyConfigOverlayStaged, so the owning config pages badge
///     dirty (value-based) and the global Save commits it through Settings;
///   * the active-profile pointer — this controller holds the STAGED active id
///     and reports itself dirty while it differs from the committed pointer in
///     index.json. apply() writes index.json; discard() reverts to it (the
///     config itself reverts through the global Settings reload).
class ProfilePageController : public PhosphorControl::PageController
{
    Q_OBJECT
    Q_PROPERTY(PhosphorPlacementSettings::ProfileStore* bridge READ bridge CONSTANT)

public:
    /// @p settings and @p rules are required for every config/rule diff/apply
    /// the store performs, so they are taken by reference (a compile-time
    /// non-null guarantee).
    ProfilePageController(Settings& settings, RuleController& rules, QObject* parent = nullptr);

    ProfileStore* bridge() const
    {
        return m_store;
    }

    // ── StagingDomain contract (the active-profile pointer) ──────────────────
    bool isDirty() const override
    {
        return m_stagedActiveId != m_committedActiveId;
    }
    void apply() override;
    void discard() override;

private:
    /// Set the staged active id, refresh the list badge, and recompute dirty.
    void updateStagedActive(const QString& id);

    Settings& m_settings;
    RuleController& m_rules;
    ProfileStore* m_store = nullptr;
    QString m_committedActiveId;
    QString m_stagedActiveId;
};

} // namespace PhosphorPlacementSettings
