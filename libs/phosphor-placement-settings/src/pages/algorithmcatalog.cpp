// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "algorithmcatalog.h"

#include "services/algorithmservice.h"

namespace PhosphorPlacementSettings {

AlgorithmCatalog::AlgorithmCatalog(AlgorithmService& service, QObject* parent)
    : QObject(parent)
    , m_service(service)
{
    connect(&m_service, &AlgorithmService::availableAlgorithmsChanged, this,
            &AlgorithmCatalog::availableAlgorithmsChanged);
}

QVariantList AlgorithmCatalog::availableAlgorithms() const
{
    return m_service.availableAlgorithms();
}

QVariantList AlgorithmCatalog::generateAlgorithmPreview(const QString& algorithmId, int windowCount, double splitRatio,
                                                        int masterCount, const QVariantMap& customParams) const
{
    return m_service.generateAlgorithmPreview(algorithmId, windowCount, splitRatio, masterCount, customParams);
}

} // namespace PhosphorPlacementSettings
