// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>

namespace PhosphorPlacementSettings {

/// What the slices read and call on the settings session: the value truth of
/// a page, Reset and Discard, the factory reset and the health of the config
/// file. SettingsSession implements it. A test gives a fake.
class ISettingsSession
{
public:
    virtual ~ISettingsSession() = default;

    virtual bool isPageDirty(const QString& page) const = 0;
    virtual bool pageSupportsReset(const QString& page) const = 0;
    virtual bool pageSupportsDiscard(const QString& page) const = 0;
    virtual void resetPage(const QString& page) = 0;
    virtual void discardPage(const QString& page) = 0;
    virtual void defaults() = 0;
    virtual QString configFilePath() const = 0;
    virtual bool configUnreadable() const = 0;
};

} // namespace PhosphorPlacementSettings
