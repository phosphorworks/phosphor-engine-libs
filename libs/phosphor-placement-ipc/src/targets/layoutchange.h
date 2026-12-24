// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QJsonObject>
#include <QString>

#include <expected>
#include <optional>

// The layouts that a client gives to layouts.save(). The loader of the layouts
// repairs or drops a wrong value, so that a file stays usable. Here each one is an
// error, because the client would lose it.

namespace PhosphorPlacementIpc {

/// What is wrong in a layout.
struct LayoutFault
{
    QString message;
    /// The place, for example `zones[1].relativeGeometry.width`
    QString path;
    /// Whether the value can never change
    bool isReadOnly = false;
};

/// The checks of a whole layout with zones and of a template. An `id` must only be a
/// text.
std::expected<void, LayoutFault> checkZoneLayout(const QJsonObject& layout);
std::expected<void, LayoutFault> checkTemplate(const QJsonObject& layout);
/// Only the settings of an algorithm can change. Each other member must be missing or
/// the same as in @p current.
std::expected<void, LayoutFault> checkAlgorithm(const QJsonObject& layout, const QJsonObject& current);

/// The switches of a layout, with the ones to change.
struct LayoutFlags
{
    std::optional<bool> hidden;
    std::optional<bool> autoAssign;
    /// The number of a PhosphorLayout::AspectRatioClass
    std::optional<int> aspectRatio;
};

/// @p kind is one of LayoutKind. An algorithm can only be hidden, and a template has
/// no switch.
std::expected<LayoutFlags, LayoutFault> readFlags(const QJsonObject& flags, const QString& kind);

} // namespace PhosphorPlacementIpc
