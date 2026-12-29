// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <QString>

QT_BEGIN_NAMESPACE
class QObject;
QT_END_NAMESPACE

namespace PhosphorPlacementControlCore {

/// Abstract contract for the placement settings session: page dirty truth,
/// Reset and Discard, factory reset, and config file health.
class PHOSPHORPLACEMENTCONTROLCORE_EXPORT ISettingsSession
{
public:
    virtual ~ISettingsSession() = default;

    virtual bool isPageDirty(const QString& page) const = 0;
    virtual bool pageSupportsReset(const QString& page) const = 0;
    virtual bool pageSupportsDiscard(const QString& page) const = 0;
    virtual void resetPage(const QString& page) = 0;
    virtual void discardPage(const QString& page) = 0;
    virtual void refuseReset(const QString& page) = 0;
    virtual void defaults() = 0;
    virtual QString configFilePath() const = 0;
    virtual bool configUnreadable() const = 0;
    virtual bool configWaitsForConversion() const = 0;
    virtual const QObject* lifetimeObject() const = 0;
};

} // namespace PhosphorPlacementControlCore
