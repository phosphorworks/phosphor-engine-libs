// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappingsearchprovider.h"

#include "snappinglayoutscontroller.h"
#include "snappingmodulelogging.h"

#include <QVariantMap>

namespace PhosphorPlacementSnapping {

SnappingSearchProvider::SnappingSearchProvider(const SnappingLayoutsController* layouts, QObject* parent)
    : QObject(parent)
    , m_layouts(layouts)
{
}

QVector<PhosphorControl::SearchEntry> SnappingSearchProvider::searchEntries() const
{
    QVector<PhosphorControl::SearchEntry> out;
    if (m_layouts == nullptr) {
        return out;
    }

    const QVariantList rows = m_layouts->layouts();
    out.reserve(rows.size());
    for (const QVariant& item : rows) {
        const QVariantMap map = item.toMap();
        const QString name = map.value(QStringLiteral("name")).toString();
        if (name.isEmpty()) {
            continue;
        }
        PhosphorControl::SearchEntry entry;
        entry.kind = PhosphorControl::SearchEntry::Kind::Entity;
        entry.pageId = scopedSnappingPageId(QStringLiteral("snapping-layouts"));
        entry.title = name;
        const QString id = map.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            entry.anchor = QStringLiteral("layout:") + id;
        }
        entry.icon = QStringLiteral("zones");
        out.push_back(entry);
    }
    return out;
}

} // namespace PhosphorPlacementSnapping
