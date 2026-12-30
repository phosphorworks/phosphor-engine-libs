// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/SearchEntry.h>

#include <QObject>
#include <QVector>

namespace PhosphorPlacementTiling {

class TilingAlgorithmsController;

/// Dynamic search provider emitting one entity result per tiling algorithm,
/// targeting `placement-tiling:tiling-algorithms` with anchor `algorithm:<id>`.
class TilingSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit TilingSearchProvider(const TilingAlgorithmsController* algorithms, QObject* parent = nullptr);

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    const TilingAlgorithmsController* m_algorithms = nullptr;
};

} // namespace PhosphorPlacementTiling
