// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QStringList>

namespace PhosphorPlacementSettings {

/// The font database queries of FontPickerDialog: the styles of a family, and
/// the weight and the slant of a style. A page with a font setting gives it
/// to the dialog as its `fonts` part (ConfigPage::parts).
class FontStyles : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE QStringList fontStylesForFamily(const QString& family) const;
    Q_INVOKABLE int fontStyleWeight(const QString& family, const QString& style) const;
    Q_INVOKABLE bool fontStyleItalic(const QString& family, const QString& style) const;
};

} // namespace PhosphorPlacementSettings
