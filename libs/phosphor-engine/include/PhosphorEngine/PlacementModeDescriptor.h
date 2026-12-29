// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorLayoutApi/ModeId.h>

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace PhosphorEngine {

/// How a placement mode relates to user-selectable layouts or templates.
enum class LayoutSupport {
    /// No layout or template selection surface.
    None,
    /// User-selectable placement layouts or tiling algorithms.
    Placement,
    /// User-selectable sizing templates.
    Templates,
};

/// How interactive window drags behave on a screen owned by a placement mode.
enum class PlacementModeDragModel {
    /// Show the snap zone overlay and commit drops into zones.
    ZoneOverlay,
    /// Bypass the snap overlay and float dragged managed windows.
    EngineBypass,
    /// Bypass the snap overlay and support live drag-to-insert previews.
    DragInsert,
    /// Pass drags through to the compositor with no engine interception.
    Passthrough,
};

/// Mode-defined action surfaced in host overview or shell menus.
struct PlacementModeOverviewAction
{
    QString id;
    QString icon;
    QString label;

    bool operator==(const PlacementModeOverviewAction&) const = default;
};

/// Mode-defined preset or layout entry exposed by an engine.
struct PlacementModePreset
{
    QString id;
    QString name;
    QString description;
    QString icon;
    bool isNone = false;
    QVariantMap metadata{};

    bool operator==(const PlacementModePreset&) const = default;
};

/// Context snapshot evaluated by an engine to decide whether it claims a screen context.
struct ContextClaimQuery
{
    QString screenId;
    int desktop = 1;
    QString activity;
    QString assignedModeId;
    QString assignedPayload;
    bool contextDisabled = false;
    bool defaultSuppressed = false;
};

/// Lightweight shortcut descriptor contributed by a placement mode plugin.
struct PlacementModeShortcutSpec
{
    QString id;
    QString label;
    QString category;
    QString modeScope;
    QString description;
    QString defaultSequence;
    QString actionId;

    bool operator==(const PlacementModeShortcutSpec&) const = default;
};

/// Collector passed to IPlacementModePlugin::registerShortcuts().
class PHOSPHORENGINE_EXPORT ShortcutCatalogBuilder
{
public:
    void addShortcut(PlacementModeShortcutSpec spec)
    {
        if (spec.id.isEmpty()) {
            return;
        }
        m_shortcuts.append(std::move(spec));
    }

    [[nodiscard]] const QList<PlacementModeShortcutSpec>& shortcuts() const noexcept
    {
        return m_shortcuts;
    }

private:
    QList<PlacementModeShortcutSpec> m_shortcuts;
};

/// Static metadata describing a loadable or built-in placement mode plugin.
struct PlacementModeDescriptor
{
    static constexpr int CurrentApiVersion = 1;

    QString id;
    int apiVersion = CurrentApiVersion;
    QString name;
    QString description;
    QString icon;
    int order = 0;
    QString layoutIdPrefix;
    bool supportsLayouts = false;
    LayoutSupport layoutSupport = LayoutSupport::None;
    PlacementModeDragModel dragModel = PlacementModeDragModel::Passthrough;
    QStringList requiresHostCapabilities{};
    QStringList optionalHostCapabilities{};
    QString settingsModuleId;
    bool defaultEnabled = true;
    bool fallbackEligible = false;
    QString shortcutScope;
    QList<PlacementModeOverviewAction> overviewActions{};

    [[nodiscard]] bool isValid() const noexcept
    {
        return PhosphorLayout::ModeId::isValid(id) && apiVersion == CurrentApiVersion && !name.isEmpty();
    }

    bool operator==(const PlacementModeDescriptor&) const = default;
};

} // namespace PhosphorEngine
