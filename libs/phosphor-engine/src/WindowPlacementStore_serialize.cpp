// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The store's on-disk shape: enumeration, serialize, deserialize, the format
// migrations and size.
// Split out of WindowPlacementStore.cpp, which crossed the file-size ceiling
// when record() gained the per-desktop zone merge. Pure I/O over the record
// list, sharing nothing with the claim and release machinery there but the
// members.

#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorIdentity/WindowId.h>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1Char>
#include <QLoggingCategory>
#include <QPair>

#include <algorithm>
#include <limits>
#include <utility>

namespace PhosphorEngine {

namespace {
Q_LOGGING_CATEGORY(lcPlacementFormat, "org.phosphor.engine.placementstore")

QLatin1String versionKey()
{
    return QLatin1String("_version");
}

int shiftFreeGeometry(QJsonObject& root, const WindowPlacementStore::OutputOrigin& originFor, int sign,
                      bool dropUnknown)
{
    int dropped = 0;
    for (auto bucket = root.begin(); bucket != root.end(); ++bucket) {
        if (!bucket.value().isArray()) {
            continue;
        }
        QJsonArray records = bucket.value().toArray();
        for (qsizetype i = 0; i < records.size(); ++i) {
            QJsonObject record = records.at(i).toObject();
            QJsonObject freeGeo = record.value(QLatin1String("freeGeo")).toObject();
            if (freeGeo.isEmpty()) {
                continue;
            }
            const QStringList screenIds = freeGeo.keys();
            for (const QString& screenId : screenIds) {
                const std::optional<QPoint> origin = originFor ? originFor(screenId) : std::optional<QPoint>{};
                if (!origin && dropUnknown) {
                    freeGeo.remove(screenId);
                    ++dropped;
                    continue;
                }
                const QPoint by = origin.value_or(QPoint()) * sign;
                QJsonObject rect = freeGeo.value(screenId).toObject();
                rect[QLatin1String("x")] = rect.value(QLatin1String("x")).toInt() + by.x();
                rect[QLatin1String("y")] = rect.value(QLatin1String("y")).toInt() + by.y();
                freeGeo[screenId] = rect;
            }
            if (freeGeo.isEmpty()) {
                record.remove(QLatin1String("freeGeo"));
            } else {
                record[QLatin1String("freeGeo")] = freeGeo;
            }
            records[i] = record;
        }
        bucket.value() = records;
    }
    return dropped;
}

void migrateV1ToV2(QJsonObject& root, const WindowPlacementStore::OutputOrigin& originFor)
{
    const int dropped = shiftFreeGeometry(root, originFor, -1, /*dropUnknown=*/true);
    if (dropped > 0) {
        qCInfo(lcPlacementFormat) << "migrateV1ToV2: dropped" << dropped
                                  << "remembered floating position(s) on monitors not connected now";
    }
    root[versionKey()] = 2;
}

struct FormatMigration
{
    int from;
    void (*apply)(QJsonObject& root, const WindowPlacementStore::OutputOrigin& originFor);
};
constexpr FormatMigration kFormatMigrations[] = {{1, &migrateV1ToV2}};

std::optional<QPoint> originAtZero(const QString&)
{
    return QPoint();
}
} // namespace

QList<WindowPlacement> WindowPlacementStore::records() const
{
    QList<WindowPlacement> out;
    out.reserve(static_cast<qsizetype>(m_records.size()));
    for (const WindowPlacement& p : m_records) {
        out.append(p);
    }
    return out;
}

QJsonObject WindowPlacementStore::serialize(const std::function<bool(const WindowPlacement&)>& keep) const
{
    return serialize(keep, &originAtZero);
}

void WindowPlacementStore::deserialize(const QJsonObject& obj)
{
    deserialize(obj, &originAtZero);
}

QJsonObject WindowPlacementStore::serialize(const std::function<bool(const WindowPlacement&)>& keep,
                                            const OutputOrigin& originFor) const
{
    QJsonObject root;
    for (std::size_t b = 0; b < m_appBucketKeys.size(); ++b) {
        const QString& appKey = m_appBucketKeys[b];
        if (appKey.isEmpty() || appKey.contains(QLatin1Char('|'))) {
            continue;
        }
        QJsonArray arr;
        for (const uint32_t slot : m_appBucketSlots[b]) {
            const WindowPlacement& p = m_records[static_cast<std::size_t>(m_slotToDense[slot])];
            if (keep && !keep(p)) {
                continue;
            }
            arr.append(p.toJson());
        }
        if (!arr.isEmpty()) {
            root[appKey] = arr;
        }
    }
    if (!root.isEmpty()) {
        shiftFreeGeometry(root, originFor, -1, /*dropUnknown=*/false);
        root[versionKey()] = FormatVersion;
    }
    return root;
}

int WindowPlacementStore::formatVersionOf(const QJsonObject& stored)
{
    return stored.value(versionKey()).toInt(1);
}

void WindowPlacementStore::deserialize(const QJsonObject& stored, const OutputOrigin& originFor)
{
    QJsonObject obj = stored;
    const int version = formatVersionOf(stored);
    for (const FormatMigration& step : kFormatMigrations) {
        if (step.from >= version && step.from < FormatVersion) {
            step.apply(obj, originFor);
        }
    }
    if (version > FormatVersion) {
        qCWarning(lcPlacementFormat) << "deserialize: placements format" << version << "is newer than" << FormatVersion
                                     << "- reading it as" << FormatVersion;
    }
    obj.remove(versionKey());
    shiftFreeGeometry(obj, originFor, 1, /*dropUnknown=*/false);

    clearAllStorage();
    QList<WindowPlacement> loaded;
    QHash<QPair<QString, QString>, int> firstPersistedPos;
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (it.key().isEmpty() || it.key().contains(QLatin1Char('|'))) {
            continue;
        }
        int posInBucket = 0;
        const QJsonArray arr = it->toArray();
        for (const QJsonValue& v : arr) {
            WindowPlacement p = WindowPlacement::fromJson(it.key(), v.toObject());
            if (!p.isValid()) {
                continue;
            }
            if (!p.windowId.contains(QLatin1Char('|'))) {
                continue;
            }
            const QPair<QString, QString> posKey{it.key(), PhosphorIdentity::WindowId::extractInstanceId(p.windowId)};
            if (!firstPersistedPos.contains(posKey)) {
                firstPersistedPos.insert(posKey, posInBucket);
            }
            ++posInBucket;
            loaded.append(p);
        }
    }

    std::stable_sort(loaded.begin(), loaded.end(), [](const WindowPlacement& lhs, const WindowPlacement& rhs) {
        return lhs.sequence < rhs.sequence;
    });
    for (WindowPlacement& placement : loaded) {
        record(std::move(placement));
    }
    for (uint8_t& fl : m_flags) {
        fl &= static_cast<uint8_t>(~FlagTouchedThisSession);
    }

    for (std::size_t b = 0; b < m_appBucketKeys.size(); ++b) {
        const QString& bucketKey = m_appBucketKeys[b];
        auto& slots = m_appBucketSlots[b];
        std::stable_sort(slots.begin(), slots.end(), [this, &firstPersistedPos, &bucketKey](uint32_t sa, uint32_t sb) {
            const std::size_t da = static_cast<std::size_t>(m_slotToDense[sa]);
            const std::size_t db = static_cast<std::size_t>(m_slotToDense[sb]);
            const int pa =
                firstPersistedPos.value({bucketKey, PhosphorIdentity::WindowId::extractInstanceId(m_windowIds[da])},
                                        std::numeric_limits<int>::max());
            const int pb =
                firstPersistedPos.value({bucketKey, PhosphorIdentity::WindowId::extractInstanceId(m_windowIds[db])},
                                        std::numeric_limits<int>::max());
            return pa < pb;
        });
    }
}

int WindowPlacementStore::size() const
{
    return static_cast<int>(m_records.size());
}

} // namespace PhosphorEngine
