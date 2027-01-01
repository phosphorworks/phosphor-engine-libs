// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Page lists of the module plugin, read from its metadata source
// (module/placement-module.json). A test that loads the plugin cannot link
// the library, so it reads these lists from the file, and
// test_placement_module_metadata checks them against the tables of the
// library.

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

#ifndef P_MODULE_METADATA
#error "P_MODULE_METADATA must be defined by tests/CMakeLists.txt"
#endif

namespace PhosphorPlacementSettings::TestHelpers {

/// The pages of the metadata source, in their order.
inline QJsonArray modulePagesFromSource()
{
    QFile file(QStringLiteral(P_MODULE_METADATA));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("Pages")).toArray();
}

/// The ids of the pages whose parent is @p parent.
inline QStringList moduleChildrenOf(const QString& parent)
{
    QStringList ids;
    for (const QJsonValue& page : modulePagesFromSource()) {
        const QJsonObject object = page.toObject();
        if (object.value(QLatin1String("Parent")).toString() == parent) {
            ids.append(object.value(QLatin1String("Id")).toString());
        }
    }
    return ids;
}

/// The ids of the pages whose `Group` is @p group: the groups of the
/// metadata, or every other page.
inline QStringList modulePagesWhereGroupIs(bool group)
{
    QStringList ids;
    for (const QJsonValue& page : modulePagesFromSource()) {
        const QJsonObject object = page.toObject();
        if (object.value(QLatin1String("Group")).toBool() == group) {
            ids.append(object.value(QLatin1String("Id")).toString());
        }
    }
    return ids;
}

/// The pages under @p parent at any depth that are not groups.
inline QStringList moduleLeavesUnder(const QString& parent)
{
    const QStringList groups = modulePagesWhereGroupIs(true);
    QStringList leaves;
    for (const QString& child : moduleChildrenOf(parent)) {
        if (groups.contains(child)) {
            leaves += moduleLeavesUnder(child);
        } else {
            leaves.append(child);
        }
    }
    return leaves;
}

/// The pages that show the animations controller: the consolidated Transitions
/// and Motion tabbed pages, and the presets of the library.
inline QStringList moduleAnimationControllerPages()
{
    QStringList ids;
    const QStringList nonGroups = modulePagesWhereGroupIs(false);
    for (const QString& id : {QStringLiteral("animations-transitions"), QStringLiteral("animations-motion"),
                              QStringLiteral("animations-presets")}) {
        if (nonGroups.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

/// The pages of the decoration surfaces.
inline QStringList moduleDecorationSurfacePages()
{
    return moduleChildrenOf(QStringLiteral("decorations-surfaces"));
}

} // namespace PhosphorPlacementSettings::TestHelpers
