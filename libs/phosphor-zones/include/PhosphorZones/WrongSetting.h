// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorzones_export.h"

#include <QJsonObject>
#include <QList>
#include <QStringList>

namespace PhosphorZones {

/// A value in layout-settings.json or quicklayouts.json that its reader cannot use. The reader keeps the value from
/// before, or has the default when there was none. The entry stays in the file until the user corrects it or the
/// program changes the same setting. An unknown name is no mistake.
struct PHOSPHORZONES_EXPORT WrongSetting
{
    /// What the value must be
    enum class Expected {
        Object,
        List,
        Bool,
        WholeNumber,
        Number,
        Text,
        /// The type is good, and the value is not.
        ValidValue,
    };

    /// The names from the root to the value
    QStringList path;
    Expected expected = Expected::Object;

    bool operator==(const WrongSetting&) const = default;

    /// The wrong values in the content of layout-settings.json
    [[nodiscard]] static QList<WrongSetting> inLayoutSettings(const QJsonObject& root);
    /// The wrong values in the content of quicklayouts.json
    [[nodiscard]] static QList<WrongSetting> inQuickLayouts(const QJsonObject& root);
    /// @p root with the value of @p before in place of each wrong one, or without the entry when @p before has none.
    [[nodiscard]] static QJsonObject corrected(QJsonObject root, const QList<WrongSetting>& wrong,
                                               const QJsonObject& before);
    /// @p settings of the layout @p layoutId for a save. A layout writes its defaults too, and they must not go over a
    /// wrong value. So where one of @p wrong has no change since @p unchanged, it has the value of @p stored again.
    [[nodiscard]] static QJsonObject withoutUnchanged(QJsonObject settings, const QList<WrongSetting>& wrong,
                                                      const QString& layoutId, const QJsonObject& unchanged,
                                                      const QJsonObject& stored);
};

} // namespace PhosphorZones
