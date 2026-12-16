// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "jsongrouppath.h"

#include <QStringView>
#include <QVarLengthArray>

namespace PhosphorPlacementSettings {

namespace {

/// Collects objects from @p root down to the parent of the last segment.
/// Buffers up to 8 levels on the stack and spills to heap storage past 8.
void collectChain(const QJsonObject& root, const QStringList& segments, QVarLengthArray<QJsonObject, 8>& chain)
{
    chain.reserve(segments.size());
    QJsonObject node = root;
    for (int i = 0; i < segments.size() - 1; ++i) {
        chain.append(node);
        node = node.value(segments.at(i)).toObject();
    }
    chain.append(node);
}

} // namespace

QJsonObject groupObjectAtPath(const QJsonObject& root, const QString& dotPath)
{
    QJsonObject obj = root;
    for (const QStringView segment : QStringView(dotPath).tokenize(QLatin1Char('.'), Qt::SkipEmptyParts)) {
        obj = obj.value(segment).toObject();
    }
    return obj;
}

void setGroupAtSegments(QJsonObject& root, const QStringList& segments, const QJsonObject& value)
{
    // The chain below needs at least one segment. Empty input returns early.
    if (segments.isEmpty()) {
        return;
    }
    QVarLengthArray<QJsonObject, 8> chain;
    collectChain(root, segments, chain);
    chain.last()[segments.last()] = value;
    for (int i = segments.size() - 2; i >= 0; --i) {
        chain[i][segments.at(i)] = chain.at(i + 1);
    }
    root = chain.first();
}

void removeGroupAtSegments(QJsonObject& root, const QStringList& segments)
{
    if (segments.isEmpty()) {
        return;
    }
    QVarLengthArray<QJsonObject, 8> chain;
    collectChain(root, segments, chain);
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
