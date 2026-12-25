// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipcbridge_export.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QString>
#include <QVariant>
#include <QVariantList>

#include <expected>
#include <optional>

// How the arguments, the results and the events of the target `bridge` are in
// JSON. A value comes out with the type that went in. Only a float comes out as a
// double, and an integer of another size as an int or a 64-bit one, which the engine
// takes too.
//
//   - true, a number without a fraction and a text are a bool, an int and a
//     QString. null is a QVariant without a value.
//   - Everything else is {"t": <type>, "v": <value>}. The types are `double`,
//     `uint`, `int64`, `uint64`, `bytes`, `strings`, `list`, `map`, `rect`, and the
//     names of the types that PhosphorProtocol::registerWireTypes() registers. A
//     64-bit number is a text, because a JSON number is exact only to 2^53.
//   - A struct leaves out each field that has its default value.

namespace PhosphorPlacementIpc {

/// Nothing for a type that the bridge does not carry. It takes a QDBusVariant as
/// the value in it.
[[nodiscard]] PHOSPHORPLACEMENTIPCBRIDGE_EXPORT std::optional<QJsonValue> bridgeValueToJson(const QVariant& value);
/// Nothing for a wrong value. It ignores a field of a struct that it does not know.
[[nodiscard]] PHOSPHORPLACEMENTIPCBRIDGE_EXPORT std::optional<QVariant> bridgeValueFromJson(const QJsonValue& json);

/// The whole list, or the position of the first value that cannot go.
[[nodiscard]] PHOSPHORPLACEMENTIPCBRIDGE_EXPORT std::expected<QJsonArray, int>
bridgeValuesToJson(const QVariantList& values);
[[nodiscard]] PHOSPHORPLACEMENTIPCBRIDGE_EXPORT std::expected<QVariantList, int>
bridgeValuesFromJson(const QJsonArray& json);

/// A file descriptor in the arguments of a call, {"t": "fd", "v": {"token", "index"}}.
/// All descriptors of a call are one message of PhosphorIpc::IpcDescriptorClient.
struct PHOSPHORPLACEMENTIPCBRIDGE_EXPORT BridgeDescriptor
{
    QString token;
    int index = 0;

    [[nodiscard]] QJsonValue toJson() const;
    static std::optional<BridgeDescriptor> fromJson(const QJsonValue& json);
};

} // namespace PhosphorPlacementIpc
