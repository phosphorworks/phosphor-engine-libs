// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "librarysets.h"

#include "utils/animationfileutils.h"

#include <QCollator>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocale>
#include <QUuid>
#include <QVariantMap>

#include <algorithm>
#include <optional>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

/// The format of a file with parts. Increase it also when the format of a part
/// increases, so that an earlier version refuses the file.
constexpr int kLibrarySetFormatVersion = 1;

constexpr QLatin1String kAnimationsPart{"animations"};
constexpr QLatin1String kDecorationsPart{"decorations"};
constexpr QLatin1String kOverlaysPart{"overlays"};
/// The first part of the row id of a set that this object saved.
constexpr QLatin1String kCombinedSource{"sets"};

constexpr QLatin1String kPartEntriesKey{"overrides"};
constexpr QLatin1String kPartPathKey{"path"};
constexpr QLatin1String kPartProfileKey{"profile"};
/// A key that no part takes. The part `validate` of each store refuses it too.
constexpr QLatin1String kPartBaselineKey{"baseline"};

/// "animations.window.appearance" as { "animations", "window.appearance" }.
/// The second text is empty for a path with no part.
std::pair<QString, QString> splitPartPath(const QString& path)
{
    const qsizetype dot = path.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        return {path, QString()};
    }
    return {path.left(dot), path.mid(dot + 1)};
}

/// The entries of @p root by part, each in the form of the store of its part.
/// Nothing when an entry has no part or no path. The store of a part checks
/// the rest.
std::optional<QHash<QString, QJsonArray>> entriesByPart(const QJsonObject& root)
{
    const QJsonValue entries = root.value(kPartEntriesKey);
    if (!entries.isArray()) {
        return std::nullopt;
    }
    QHash<QString, QJsonArray> parts;
    const QJsonArray array = entries.toArray();
    for (const QJsonValue& value : array) {
        QJsonObject entry = value.toObject();
        const auto [part, path] = splitPartPath(entry.value(kPartPathKey).toString());
        if (part.isEmpty() || path.isEmpty()) {
            return std::nullopt;
        }
        entry.insert(kPartPathKey, path);
        parts[part].append(entry);
    }
    return parts;
}

QJsonObject partRoot(const QJsonArray& entries)
{
    return QJsonObject{{kPartEntriesKey, entries}};
}

} // namespace

LibrarySets::LibrarySets(const Parts& parts, std::function<QString()> setsDir, QObject* parent)
    : QObject(parent)
    , m_parts{{kAnimationsPart, parts.animations},
              {kDecorationsPart, parts.decorations},
              {kOverlaysPart, parts.overlays}}
{
    Q_ASSERT(parts.animations && parts.decorations && parts.overlays);
    m_combined = new ShaderSetStore(combinedConfig(std::move(setsDir)), this);
    connect(m_combined, &ShaderSetStore::setsChanged, this, &LibrarySets::setsChanged);
    connect(m_combined, &ShaderSetStore::toastRequested, this, &LibrarySets::toastRequested);
    for (const Part& part : std::as_const(m_parts)) {
        // A change of a part changes the mark "Active" of the sets with parts
        // too. The combined store joins the signals of one turn.
        connect(part.store, &ShaderSetStore::setsChanged, m_combined, &ShaderSetStore::notifyLiveStateChanged);
        connect(part.store, &ShaderSetStore::toastRequested, this, &LibrarySets::toastRequested);
    }
}

ShaderSetStore::Config LibrarySets::combinedConfig(std::function<QString()> setsDir) const
{
    const QList<Part> parts = m_parts;
    const auto partConfig = [parts](const QString& key) -> const ShaderSetStore::Config* {
        const auto it = std::ranges::find(parts, key, &Part::key);
        return it == parts.cend() ? nullptr : &it->store->config();
    };

    ShaderSetStore::Config config;
    config.formatVersion = kLibrarySetFormatVersion;
    config.setsDir = std::move(setsDir);

    config.snapshot = [parts]() {
        QJsonArray all;
        for (const Part& part : parts) {
            const QJsonArray entries = part.store->config().snapshot().value(kPartEntriesKey).toArray();
            for (const QJsonValue& value : entries) {
                QJsonObject entry = value.toObject();
                const QString path = part.key + QLatin1Char('.') + entry.value(kPartPathKey).toString();
                entry.insert(kPartPathKey, path);
                all.append(entry);
            }
        }
        return partRoot(all);
    };

    config.validate = [partConfig](const QJsonObject& root) {
        const auto entries = entriesByPart(root);
        if (!entries || entries->isEmpty() || root.contains(kPartBaselineKey)) {
            return false;
        }
        for (auto it = entries->cbegin(); it != entries->cend(); ++it) {
            const ShaderSetStore::Config* const part = partConfig(it.key());
            if (part == nullptr || !part->validate(partRoot(it.value()))) {
                return false;
            }
        }
        return true;
    };

    // The store calls this only for a set that `validate` accepted, so no part
    // refuses its entries after another part has taken its own.
    config.apply = [parts](const QJsonObject& root) {
        const auto entries = entriesByPart(root);
        if (!entries) {
            return false;
        }
        for (const Part& part : parts) {
            const auto it = entries->constFind(part.key);
            if (it != entries->cend() && !part.store->config().apply(partRoot(it.value()))) {
                return false;
            }
        }
        return true;
    };

    config.entrySatisfied = [partConfig](const QString& path, const QJsonObject& setProfile, const QJsonObject& live) {
        const auto [key, partPath] = splitPartPath(path);
        const ShaderSetStore::Config* const part = partConfig(key);
        if (part != nullptr && part->entrySatisfied) {
            return part->entrySatisfied(partPath, setProfile, live);
        }
        return setProfile == live;
    };

    config.entryApplicable = [partConfig](const QString& path) {
        const auto [key, partPath] = splitPartPath(path);
        const ShaderSetStore::Config* const part = partConfig(key);
        return part == nullptr || !part->entryApplicable || part->entryApplicable(partPath);
    };
    return config;
}

QVariantList LibrarySets::availableSets() const
{
    QVariantList rows;
    const auto append = [&rows](const QString& source, const QVariantList& sets) {
        for (const QVariant& value : sets) {
            const QVariantMap set = value.toMap();
            QVariantMap counts = set.value(QStringLiteral("sectionCounts")).toMap();
            if (source != kCombinedSource) {
                // The paths of a file of one part do not name the part.
                counts = {{source, set.value(QStringLiteral("coverageCount"))}};
            }
            const QString id = source + QLatin1Char('/') + set.value(QStringLiteral("slug")).toString();
            rows.append(QVariantMap{
                {QStringLiteral("id"), id},
                {QStringLiteral("name"), set.value(QStringLiteral("name"))},
                {QStringLiteral("active"), set.value(QStringLiteral("active"))},
                {QStringLiteral("animations"), counts.value(kAnimationsPart).toInt() > 0},
                {QStringLiteral("surfaces"), counts.value(kDecorationsPart).toInt()},
                {QStringLiteral("overlays"), counts.value(kOverlaysPart).toInt()},
            });
        }
    };
    append(kCombinedSource, m_combined->availableSets());
    for (const Part& part : m_parts) {
        append(part.key, part.store->availableSets());
    }

    QCollator order;
    if (order.locale().language() == QLocale::C) {
        // The collator of the locale C does not know numbers.
        order.setLocale(QLocale(QLocale::English));
    }
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    const auto name = [](const QVariant& row) {
        return row.toMap().value(QStringLiteral("name")).toString();
    };
    std::ranges::stable_sort(rows, [&order, &name](const QVariant& a, const QVariant& b) {
        return order.compare(name(a), name(b)) < 0;
    });
    return rows;
}

LibrarySets::Entry LibrarySets::find(const QString& id) const
{
    const qsizetype slash = id.indexOf(QLatin1Char('/'));
    if (slash < 0) {
        return {};
    }
    const QString source = id.left(slash);
    ShaderSetStore* store = source == kCombinedSource ? m_combined : nullptr;
    for (const Part& part : m_parts) {
        if (part.key == source) {
            store = part.store;
        }
    }
    if (store == nullptr) {
        return {};
    }
    const auto label = store->label(id.mid(slash + 1));
    if (!label || label->name.isEmpty()) {
        return {};
    }
    return {store, label->name, label->description};
}

bool LibrarySets::applySet(const QString& id)
{
    const Entry set = find(id);
    return set.store != nullptr && set.store->applySet(set.name);
}

QString LibrarySets::existingSetName(const QString& name) const
{
    return m_combined->existingSetName(name.trimmed());
}

bool LibrarySets::saveCurrentAsSet(const QString& name, bool overwrite)
{
    // The page has no field for the description, so a replaced file keeps its own.
    const auto replaced = m_combined->label(animfileutil::slugify(name.trimmed()));
    const QString description = replaced ? replaced->description : QString();
    return m_combined->saveCurrentAsSet(name, description, overwrite);
}

bool LibrarySets::removeSet(const QString& id)
{
    const Entry set = find(id);
    return set.store != nullptr && set.store->removeSet(set.name);
}

bool LibrarySets::canRenameSet(const QString& id, const QString& newName) const
{
    const Entry set = find(id);
    return set.store != nullptr && set.store->canUseSetName(newName, set.name);
}

bool LibrarySets::renameSet(const QString& id, const QString& newName)
{
    const Entry set = find(id);
    return set.store != nullptr && set.store->updateSet(set.name, newName, set.description);
}

bool LibrarySets::exportSet(const QString& id, const QString& destLocalPath)
{
    const Entry set = find(id);
    return set.store != nullptr && set.store->exportSet(set.name, destLocalPath);
}

bool LibrarySets::importSet(const QString& sourcePathOrUrl)
{
    const auto root = ShaderSetStore::readSource(sourcePathOrUrl);
    return (root ? storeFor(*root) : m_combined)->importSet(sourcePathOrUrl);
}

ShaderSetStore* LibrarySets::storeFor(const QJsonObject& root) const
{
    for (const Part& part : m_parts) {
        if (part.store->config().validate(root)) {
            return part.store;
        }
    }
    const QJsonArray entries = root.value(kPartEntriesKey).toArray();
    const auto storeOf = [this](const QString& key) -> ShaderSetStore* {
        const auto it = std::ranges::find(m_parts, key, &Part::key);
        return it == m_parts.cend() ? nullptr : it->store;
    };
    if (entries.isEmpty()) {
        // Each store tells that the set is empty. This one knows the highest
        // format version, so it does not call the file newer.
        return storeOf(kAnimationsPart);
    }
    const QJsonObject entry = entries.first().toObject();
    const QString path = entry.value(kPartPathKey).toString();
    if (storeOf(splitPartPath(path).first) != nullptr) {
        return m_combined;
    }
    if (path.startsWith(QLatin1String("overlay:")) || !QUuid::fromString(path).isNull()) {
        return storeOf(kOverlaysPart);
    }
    // Animations and decorations have paths in common, for example "osd". Only
    // a decoration has a chain.
    const bool decoration = entry.value(kPartProfileKey).toObject().contains(QLatin1String("chain"));
    return storeOf(decoration ? kDecorationsPart : kAnimationsPart);
}

} // namespace PhosphorPlacementSettings
