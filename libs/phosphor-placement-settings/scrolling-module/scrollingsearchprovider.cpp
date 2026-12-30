// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingsearchprovider.h"

#include "scrollingmodulelogging.h"
#include "scrollingtemplatescontroller.h"

#include <QVariantMap>

namespace PhosphorPlacementScrolling {

ScrollingSearchProvider::ScrollingSearchProvider(const ScrollingTemplatesController* templates, QObject* parent)
    : QObject(parent)
    , m_templates(templates)
{
}

QVector<PhosphorControl::SearchEntry> ScrollingSearchProvider::searchEntries() const
{
    QVector<PhosphorControl::SearchEntry> out;
    if (m_templates == nullptr) {
        return out;
    }

    const QVariantList rows = m_templates->templates();
    out.reserve(rows.size());
    for (const QVariant& item : rows) {
        const QVariantMap map = item.toMap();
        const QString name = map.value(QStringLiteral("name")).toString();
        if (name.isEmpty()) {
            continue;
        }
        PhosphorControl::SearchEntry entry;
        entry.kind = PhosphorControl::SearchEntry::Kind::Entity;
        entry.pageId = scopedScrollingPageId(QStringLiteral("scrolling-templates"));
        entry.title = name;
        const QString id = map.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            entry.anchor = QStringLiteral("template:") + id;
        }
        entry.icon = QStringLiteral("scrolling");
        out.push_back(entry);
    }
    return out;
}

} // namespace PhosphorPlacementScrolling
