// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace PhosphorPlacementSettings {

/// The kinds of shader packs, as the rule actions tell them apart.
enum class PackFamily {
    Animation,
    Decoration,
    Overlay,
};

/// Where a pack of the user is.
struct PackPlace
{
    QString name;
    QString folder;
    QString userFolder;
    QStringList searchPaths; ///< the folder with the highest priority is last
    /// Only an overlay pack needs no id in its metadata, and does not load without its shader file.
    bool isOverlay = false;
};

/// One place that uses a pack.
struct PackUse
{
    QString label;
    /// The place also uses other packs, so it goes on without this one.
    bool hasOthers = false;
};

/// A page controller with packs that the user can delete.
///
/// @p type is the `type` of the row of the pack. Only the decorations have
/// one: a surface pack and a pointer pack can have the same id.
class IPackOwner
{
public:
    virtual ~IPackOwner() = default;

    /// The rule actions that can name the pack. Nothing when no action can.
    virtual std::optional<PackFamily> ruleFamily(const QString& type) const = 0;
    /// Nothing for a pack that the user did not add.
    virtual std::optional<PackPlace> ownPack(const QString& id, const QString& type) const = 0;
    /// Read the pack folders again, and tell whether a pack with this id is there.
    virtual bool rescanForPack(const QString& id, const QString& type) = 0;
    /// The staged settings that name the pack.
    virtual QList<PackUse> packUses(const QString& id, const QString& type) const = 0;
    /// Stage "None", or the rest of a chain, at each of these places.
    virtual void dropPack(const QString& id, const QString& type) = 0;
};

} // namespace PhosphorPlacementSettings
