// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <optional>

namespace PhosphorEngineRuntime::ConfigMistakeDetail {

/// The value of an entry in the type of its key, as the store reads it. Nothing when the entry has another type.
std::optional<QVariant> typedValue(QMetaType::Type type, const QJsonValue& raw);

/// The reasons that more than one judge gives.
QString mustBeObject(const QString& name);
QString mustBeBool(const QString& name);
QString mustBeText(const QString& name);
QString mustBeList(const QString& name);
QString mustBeWholeNumber(const QString& name);
QString mustBeWholeNumber(const QString& name, const QVariant& minimum, const QVariant& maximum);
QString mustBeNumber(const QString& name);
QString mustBeNumber(const QString& name, const QVariant& minimum, const QVariant& maximum);
QString notValid(const QString& name);
QString wrongScreenSplit(const QString& name);
QString mustBeNested(const QString& name);

/// The entry at the path. Undefined when there is none.
QJsonValue entryAt(const QJsonObject& root, const QStringList& path);

/// @p object with @p value at the path, or without the entry when the value is undefined.
QJsonObject withEntry(QJsonObject object, const QStringList& path, const QJsonValue& value);

/// Whether @p object has each entry of @p part.
bool hasEntries(const QJsonObject& object, const QJsonObject& part);

} // namespace PhosphorEngineRuntime::ConfigMistakeDetail
