// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "jsongrouppath.h"

#include <QList>

namespace PhosphorPlacementSettings {

namespace {

/// The objects from @p root down to the parent of the last segment, and the
/// object at the last segment, in that order. QJsonObject is a value type,
/// and value() returns copies, so a change goes back up the chain.
QList<QJsonObject> chainAt(const QJsonObject& root, const QStringList& segments)
{
    QList<QJsonObject> chain;
    chain.reserve(segments.size());
    QJsonObject node = root;
    for (int i = 0; i < segments.size() - 1; ++i) {
        chain.append(node);
        node = node.value(segments.at(i)).toObject();
    }
    chain.append(node);
    return chain;
}

} // namespace

QJsonObject groupObjectAtPath(const QJsonObject& root, const QString& dotPath)
{
    QJsonObject obj = root;
    for (const QString& segment : dotPath.split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
        obj = obj.value(segment).toObject();
    }
    return obj;
}

void setGroupAtSegments(QJsonObject& root, const QStringList& segments, const QJsonObject& value)
{
    // The chain below needs at least one segment: last() of an empty list
    // reads out of bounds in a release build. The segments come from group
    // names that a user can edit, so the guard is not an assert.
    if (segments.isEmpty()) {
        return;
    }
    QList<QJsonObject> chain = chainAt(root, segments);
    // Put the value at the leaf, then fold each level back into its parent.
    chain.last()[segments.last()] = value;
    for (int i = segments.size() - 2; i >= 0; --i) {
        chain[i][segments.at(i)] = chain.at(i + 1);
    }
    root = chain.first();
}

void removeGroupAtSegments(QJsonObject& root, const QStringList& segments)
{
    // The same guard as setGroupAtSegments, for the same reason.
    if (segments.isEmpty()) {
        return;
    }
    QList<QJsonObject> chain = chainAt(root, segments);
    chain.last().remove(segments.last());
    for (int i = segments.size() - 2; i >= 0; --i) {
        if (chain.at(i + 1).isEmpty()) {
            chain[i].remove(segments.at(i));
        } else {
            chain[i][segments.at(i)] = chain.at(i + 1);
        }
    }
    root = chain.first();
}

} // namespace PhosphorPlacementSettings
