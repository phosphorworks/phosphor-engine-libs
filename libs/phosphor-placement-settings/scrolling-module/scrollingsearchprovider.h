// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/SearchEntry.h>

#include <QObject>
#include <QVector>

namespace PhosphorPlacementScrolling {

class ScrollingTemplatesController;

/// Dynamic search provider emitting one entity result per scrolling template,
/// targeting `placement-scrolling:scrolling-templates` with anchor `template:<id>`.
class ScrollingSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit ScrollingSearchProvider(const ScrollingTemplatesController* templates, QObject* parent = nullptr);

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    const ScrollingTemplatesController* m_templates = nullptr;
};

} // namespace PhosphorPlacementScrolling
