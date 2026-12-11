// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/WindowTags.h>

#include <PhosphorEngine/WindowRegistry.h>

#include <QGlobalStatic>
#include <QHash>
#include <QObject>

namespace PhosphorEngineRuntime {

namespace {

/// The tags of each registry. Kept here, not in WindowMetadata, so that the
/// layout of the metadata does not change on this release branch.
using TagsByRegistry = QHash<const PhosphorEngine::WindowRegistry*, QHash<QString, QString>>;
Q_GLOBAL_STATIC(TagsByRegistry, tagsByRegistry)

} // namespace

bool setWindowTag(PhosphorEngine::WindowRegistry* registry, const QString& instanceId,
                  const std::optional<QString>& tag)
{
    if (!registry || tagsByRegistry.isDestroyed()) {
        return false;
    }
    TagsByRegistry& all = *tagsByRegistry;
    if (!tag) {
        const auto it = all.find(registry);
        return it != all.end() && it->remove(instanceId) > 0;
    }
    if (!all.contains(registry)) {
        const PhosphorEngine::WindowRegistry* const key = registry;
        QObject::connect(registry, &PhosphorEngine::WindowRegistry::windowDisappeared, registry,
                         [key](const QString& gone) {
                             if (tagsByRegistry.isDestroyed()) {
                                 return;
                             }
                             const auto it = tagsByRegistry->find(key);
                             if (it != tagsByRegistry->end()) {
                                 it->remove(gone);
                             }
                         });
        QObject::connect(registry, &QObject::destroyed, [key]() {
            if (!tagsByRegistry.isDestroyed()) {
                tagsByRegistry->remove(key);
            }
        });
    }
    QHash<QString, QString>& tags = all[registry];
    const auto it = tags.constFind(instanceId);
    if (it != tags.constEnd() && *it == *tag) {
        return false;
    }
    tags.insert(instanceId, *tag);
    return true;
}

std::optional<QString> windowTag(const PhosphorEngine::WindowRegistry* registry, const QString& instanceId)
{
    if (tagsByRegistry.isDestroyed()) {
        return std::nullopt;
    }
    const TagsByRegistry& all = *tagsByRegistry;
    const auto it = all.constFind(registry);
    if (it == all.constEnd()) {
        return std::nullopt;
    }
    const auto tag = it->constFind(instanceId);
    if (tag == it->constEnd()) {
        return std::nullopt;
    }
    return *tag;
}

} // namespace PhosphorEngineRuntime
