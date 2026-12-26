// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include "config/configmistakes_p.h"

#include <PhosphorConfig/JsonBackend.h>

#include <algorithm>

namespace PhosphorEngineRuntime {

// All Store-backed groups (Shaders, Appearance, Ordering, Animations,
// Rendering, Performance, ZoneGeometry, Shortcuts, Editor, Exclusions,
// Display, ZoneSelector, Activation, Behavior, Autotiling) load on-demand
// through Settings getters and persist via setters. The only groups that
// still need explicit load/save logic are the per-physical-screen Virtual
// Screen configs (below), whose QHash<QString, PhosphorScreens::VirtualScreenConfig> shape
// doesn't fit the Store's scalar-key-per-setting model.
//
// BACKEND NOTE: the per-screen-index key compositions below use '/' as an
// intra-key separator (e.g. "0/Name"). This is backend-specific:
//   - JsonBackend: '/' has no special meaning in key names, so the keys
//     land as literal scalar entries under the group object.
//   - QSettingsBackend: '/' is the native group separator, so the same
//     writes create nested sub-groups on disk.
// Production uses only JsonBackend (see configbackends.cpp),
// so the literal-key shape is the authoritative wire format. If a future
// QSettingsBackend consumer wants to read/write virtual-screen configs,
// it must migrate the key format (e.g. replace '/' with '_') first.

// ── Virtual screen config load/save ──────────────────────────────────────────

namespace {
/// Reads the splits of the screens. @p wrongGroups gets the name of each group that has a part or a split that is not
/// valid.
QHash<QString, PhosphorScreens::VirtualScreenConfig> readVirtualScreens(PhosphorConfig::IBackend* backend,
                                                                        QStringList* wrongGroups)
{
    QHash<QString, PhosphorScreens::VirtualScreenConfig> configs;
    const QStringList allGroups = backend->groupList();
    const QString prefix = ConfigDefaults::virtualScreenGroupPrefix();

    // A part has a default for each value, so a value of another type is no longer visible after the read.
    const auto isTyped = [](const PhosphorConfig::IGroup& group, const QString& key, QMetaType::Type type) {
        return !group.hasKey(key) || ConfigMistakeDetail::typedValue(type, group.readJson(key)).has_value();
    };

    for (const QString& groupName : allGroups) {
        if (!groupName.startsWith(prefix))
            continue;

        const QString physId = groupName.mid(prefix.size());
        if (physId.isEmpty())
            continue;

        auto group = backend->group(groupName);
        // The name of a screen can have a period, and the backend then nests the group in another one.
        if (group->keyList().isEmpty()) {
            continue;
        }
        // Until the split is read as a whole.
        wrongGroups->append(groupName);
        const int written = group->readInt(ConfigDefaults::virtualScreenCountKey(), 0);
        const int count = qBound(0, written, ConfigDefaults::maxVirtualScreensPerPhysical());
        if (count <= 0) {
            qCWarning(lcConfig) << "VirtualScreen config for" << physId << "has invalid count:" << count;
            continue;
        }

        PhosphorScreens::VirtualScreenConfig config;
        config.physicalScreenId = physId;
        bool isEachTyped = isTyped(*group, ConfigDefaults::virtualScreenCountKey(), QMetaType::Int);

        for (int i = 0; i < count; ++i) {
            const QString p = QString::number(i) + QLatin1Char('/');
            PhosphorScreens::VirtualScreenDef vs;
            vs.physicalScreenId = physId;
            vs.index = i;
            vs.id = PhosphorIdentity::VirtualScreenId::make(physId, i);
            vs.displayName = group->readString(p + ConfigDefaults::virtualScreenNameKey(),
                                               ConfigDefaults::defaultVirtualScreenName(i));
            const QRectF defaultRegion = ConfigDefaults::defaultVirtualScreenRegion();
            qreal x = group->readDouble(p + ConfigDefaults::virtualScreenXKey(), defaultRegion.x());
            qreal y = group->readDouble(p + ConfigDefaults::virtualScreenYKey(), defaultRegion.y());
            qreal w = group->readDouble(p + ConfigDefaults::virtualScreenWidthKey(), defaultRegion.width());
            qreal h = group->readDouble(p + ConfigDefaults::virtualScreenHeightKey(), defaultRegion.height());
            vs.region = QRectF(x, y, w, h);
            config.screens.append(vs);
            isEachTyped =
                isEachTyped && isTyped(*group, p + ConfigDefaults::virtualScreenNameKey(), QMetaType::QString);
            for (const QString& key :
                 {ConfigDefaults::virtualScreenXKey(), ConfigDefaults::virtualScreenYKey(),
                  ConfigDefaults::virtualScreenWidthKey(), ConfigDefaults::virtualScreenHeightKey()}) {
                isEachTyped = isEachTyped && isTyped(*group, p + key, QMetaType::Double);
            }
        }

        // Drop individually-invalid entries (surviving entries keep contiguous
        // indices so save round-trips don't cause ID drift). The final
        // pairwise-overlap + total-coverage check is delegated to
        // VirtualScreenConfig::isValid so there's one authoritative predicate
        // shared with the D-Bus admission path and the swap/rotate validator.
        QVector<PhosphorScreens::VirtualScreenDef> validScreens;
        for (const auto& vs : config.screens) {
            if (!vs.isValid()) {
                qCWarning(lcConfig) << "Skipping VirtualScreen" << vs.id << "with invalid region:" << vs.region;
                continue;
            }
            validScreens.append(vs);
        }
        for (int i = 0; i < validScreens.size(); ++i) {
            validScreens[i].index = i;
            validScreens[i].id = PhosphorIdentity::VirtualScreenId::make(physId, i);
        }
        config.screens = validScreens;

        if (config.screens.size() < ConfigDefaults::minVirtualScreensPerPhysical())
            continue;

        QString error;
        if (!PhosphorScreens::VirtualScreenConfig::isValid(config, physId,
                                                           ConfigDefaults::maxVirtualScreensPerPhysical(), &error)) {
            qCWarning(lcConfig) << "loadVirtualScreenConfigs: rejecting config for" << physId << "—" << error;
            continue;
        }

        configs.insert(physId, config);
        if (config.screens.size() == written && isEachTyped) {
            wrongGroups->removeOne(groupName);
        }
    }
    return configs;
}
} // namespace

void Settings::loadVirtualScreenConfigs(PhosphorConfig::IBackend* backend)
{
    QStringList wrongGroups;
    m_virtualScreenConfigs = readVirtualScreens(backend, &wrongGroups);
    const auto* const json = dynamic_cast<const PhosphorConfig::JsonBackend*>(backend);
    m_virtualScreenMistakes =
        json ? virtualScreenMistakes(json->jsonRootSnapshot(), splitScreens()) : QList<ScreenMistake>();
    keepVirtualScreens();
}

QList<Settings::ScreenMistake> Settings::virtualScreenMistakes(const QJsonObject& root, const QStringList& splitScreens)
{
    PhosphorConfig::JsonBackend document{QString()};
    document.replaceRoot(root);
    document.clearDirty();
    QStringList wrongGroups;
    readVirtualScreens(&document, &wrongGroups);

    const QString prefix = ConfigDefaults::virtualScreenGroupPrefix();
    QList<ScreenMistake> mistakes;
    const auto look = [&](const auto& self, const QStringList& path, const QJsonValue& entry) -> void {
        const QString name = path.join(QLatin1Char('.'));
        if (!entry.isObject()) {
            mistakes.append({path, entry, ConfigMistakeDetail::mustBeObject(name), true});
            return;
        }
        if (isFlatScreenName(path)) {
            mistakes.append({path, entry, ConfigMistakeDetail::mustBeNested(name), true});
            return;
        }
        const QJsonObject values = entry.toObject();
        // The object holds a split, or the objects of the screens whose names start with it and a period.
        const QStringList valueNames{ConfigDefaults::virtualScreenNameKey(), ConfigDefaults::virtualScreenXKey(),
                                     ConfigDefaults::virtualScreenYKey(), ConfigDefaults::virtualScreenWidthKey(),
                                     ConfigDefaults::virtualScreenHeightKey()};
        const auto isValueOfSplit = [&valueNames](const QString& key) {
            // The name of a screen can have a period and end in "0/DP-1".
            bool isNumber = false;
            key.section(QLatin1Char('/'), 0, 0).toInt(&isNumber);
            return key == ConfigDefaults::virtualScreenCountKey()
                || (isNumber && valueNames.contains(key.section(QLatin1Char('/'), 1)));
        };
        const auto isPart = [&](const QString& key) {
            // The user wrote a part as an object, in place of "0/x". The split of another screen can have a stray "x".
            const QJsonObject part = values.value(key).toObject();
            return !key.startsWith(QLatin1Char(':')) && std::ranges::none_of(part.keys(), isValueOfSplit)
                && std::ranges::any_of(valueNames, [&part](const QString& name) {
                       return part.contains(name) && !part.value(name).isObject();
                   });
        };
        const auto isOfSplit = [&](const QString& key) {
            return isValueOfSplit(key) || isPart(key);
        };
        const auto isScreen = [&](const QString& key) {
            return !isOfSplit(key)
                && (values.value(key).isObject() || key.startsWith(QLatin1Char(':'))
                    || !screensOfSplitMistake({QStringList(path) << key, values.value(key), {}, true}, splitScreens)
                            .isEmpty());
        };
        const QStringList keys = values.keys();
        const bool isSplit = std::ranges::any_of(keys, isOfSplit) || std::ranges::none_of(keys, isScreen);
        if (isSplit && (wrongGroups.contains(name) || std::ranges::any_of(keys, isPart))) {
            QJsonObject split = values;
            for (const QString& key : keys) {
                if (isScreen(key)) {
                    split.remove(key);
                }
            }
            mistakes.append({path, split, ConfigMistakeDetail::wrongScreenSplit(name), true});
        }
        for (const QString& key : keys) {
            if (isScreen(key) || !isSplit) {
                self(self, QStringList(path) << key, values.value(key));
            }
        }
    };
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (it.key().startsWith(prefix) && it.key().size() > prefix.size()) {
            look(look, {it.key()}, it.value());
        }
    }
    return mistakes;
}

bool Settings::isFlatScreenName(const QStringList& path)
{
    return std::ranges::any_of(path, [](const QString& name) {
        return name.contains(QLatin1Char('.'));
    });
}

QStringList Settings::splitScreens() const
{
    QStringList screens = m_memberBase.virtualScreens.keys() + m_virtualScreenConfigs.keys();
    screens.removeDuplicates();
    return screens;
}

QStringList Settings::screensOfSplitMistake(const ScreenMistake& mistake, const QStringList& splitScreens)
{
    const QString name = mistake.path.join(QLatin1Char('.')).sliced(ConfigDefaults::virtualScreenGroupPrefix().size());
    if (mistake.entry.isObject()) {
        return {name};
    }
    QStringList screens;
    std::ranges::copy_if(splitScreens, std::back_inserter(screens), [&name](const QString& screen) {
        return screen == name || screen.startsWith(name + QLatin1Char('.'));
    });
    return screens;
}

void Settings::keepVirtualScreens()
{
    for (const ScreenMistake& mistake : std::as_const(m_virtualScreenMistakes)) {
        for (const QString& screen : screensOfSplitMistake(mistake, splitScreens())) {
            if (isFlatScreenName(mistake.path) && m_virtualScreenConfigs.contains(screen)) {
                // The file has the split in the right place too.
                continue;
            }
            const auto before = m_memberBase.virtualScreens.constFind(screen);
            if (before == m_memberBase.virtualScreens.cend()) {
                m_virtualScreenConfigs.remove(screen);
            } else {
                m_virtualScreenConfigs.insert(screen, *before);
            }
        }
    }
}

void Settings::saveVirtualScreenConfigs(PhosphorConfig::IBackend* backend)
{
    // Remove old VirtualScreen: groups that are no longer in the config
    const QStringList allGroups = backend->groupList();
    const QString prefix = ConfigDefaults::virtualScreenGroupPrefix();
    for (const QString& groupName : allGroups) {
        if (groupName.startsWith(prefix)) {
            backend->deleteGroup(groupName);
        }
    }

    // Write current configs — normalize indices to be contiguous (0..N-1) so that
    // the load path (which reconstructs index and id from the loop counter) produces
    // identical IDs to what was saved.
    for (auto it = m_virtualScreenConfigs.constBegin(); it != m_virtualScreenConfigs.constEnd(); ++it) {
        const QString& physId = it.key();
        const PhosphorScreens::VirtualScreenConfig& config = it.value();
        if (config.screens.isEmpty())
            continue;

        auto group = backend->group(prefix + physId);
        group->writeInt(ConfigDefaults::virtualScreenCountKey(), config.screens.size());

        for (int i = 0; i < config.screens.size(); ++i) {
            PhosphorScreens::VirtualScreenDef vs = config.screens[i];
            // Normalize index and id to match the save position so round-trip is stable
            vs.index = i;
            vs.id = PhosphorIdentity::VirtualScreenId::make(physId, i);
            const QString p = QString::number(i) + QLatin1Char('/');
            group->writeString(p + ConfigDefaults::virtualScreenNameKey(), vs.displayName);
            group->writeDouble(p + ConfigDefaults::virtualScreenXKey(), vs.region.x());
            group->writeDouble(p + ConfigDefaults::virtualScreenYKey(), vs.region.y());
            group->writeDouble(p + ConfigDefaults::virtualScreenWidthKey(), vs.region.width());
            group->writeDouble(p + ConfigDefaults::virtualScreenHeightKey(), vs.region.height());
        }
    }
}

} // namespace PhosphorEngineRuntime
