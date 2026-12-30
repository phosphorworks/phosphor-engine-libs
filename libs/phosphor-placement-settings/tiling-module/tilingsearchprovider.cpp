// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "tilingsearchprovider.h"

#include "tilingalgorithmscontroller.h"
#include "tilingmodulelogging.h"

#include <QVariantMap>

namespace PhosphorPlacementTiling {

TilingSearchProvider::TilingSearchProvider(const TilingAlgorithmsController* algorithms, QObject* parent)
    : QObject(parent)
    , m_algorithms(algorithms)
{
}

QVector<PhosphorControl::SearchEntry> TilingSearchProvider::searchEntries() const
{
    QVector<PhosphorControl::SearchEntry> out;
    if (m_algorithms == nullptr) {
        return out;
    }

    const QVariantList rows = m_algorithms->algorithms();
    out.reserve(rows.size());
    for (const QVariant& item : rows) {
        const QVariantMap map = item.toMap();
        const QString name = map.value(QStringLiteral("name")).toString();
        if (name.isEmpty()) {
            continue;
        }
        PhosphorControl::SearchEntry entry;
        entry.kind = PhosphorControl::SearchEntry::Kind::Entity;
        entry.pageId = scopedTilingPageId(QStringLiteral("tiling-algorithms"));
        entry.title = name;
        const QString id = map.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            entry.anchor = QStringLiteral("algorithm:") + id;
        }
        entry.icon = QStringLiteral("tiling");
        out.push_back(entry);
    }
    return out;
}

} // namespace PhosphorPlacementTiling
