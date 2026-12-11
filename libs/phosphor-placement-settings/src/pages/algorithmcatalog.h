// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorPlacementSettings {

class AlgorithmService;

/// The tiling algorithms that the registry knows, and the zone preview of
/// each. It is the `algorithms` part of the library pages. AlgorithmPreview
/// reads it under the names `availableAlgorithms` and
/// `generateAlgorithmPreview`.
///
/// It reads AlgorithmService, which owns the list, and forwards its change
/// signal.
class AlgorithmCatalog : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList availableAlgorithms READ availableAlgorithms NOTIFY availableAlgorithmsChanged)

public:
    explicit AlgorithmCatalog(AlgorithmService& service, QObject* parent = nullptr);

    QVariantList availableAlgorithms() const;
    /// The zones of @p algorithmId for @p windowCount windows, as maps.
    Q_INVOKABLE QVariantList generateAlgorithmPreview(const QString& algorithmId, int windowCount, double splitRatio,
                                                      int masterCount, const QVariantMap& customParams) const;

Q_SIGNALS:
    void availableAlgorithmsChanged();

private:
    AlgorithmService& m_service;
};

} // namespace PhosphorPlacementSettings
