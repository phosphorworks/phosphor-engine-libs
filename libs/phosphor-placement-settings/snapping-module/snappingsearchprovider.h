// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/SearchEntry.h>

#include <QObject>
#include <QVector>

namespace PhosphorPlacementSnapping {

class SnappingLayoutsController;

/// Dynamic search provider emitting one entity result per snapping layout,
/// targeting `placement-snapping:snapping-layouts` with anchor `layout:<id>`.
class SnappingSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit SnappingSearchProvider(const SnappingLayoutsController* layouts, QObject* parent = nullptr);

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    const SnappingLayoutsController* m_layouts = nullptr;
};

} // namespace PhosphorPlacementSnapping
