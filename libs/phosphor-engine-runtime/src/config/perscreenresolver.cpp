// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/PerScreenResolver.h>

#include <PhosphorEngineRuntime/ConfigKeys.h>

#include <QJsonObject>
#include <QLatin1StringView>

#include <array>
#include <cstddef>

namespace PhosphorEngineRuntime {

namespace {
struct PerScreenMapping
{
    QLatin1StringView prefix;
    QLatin1StringView category;
};

constexpr std::array<PerScreenMapping, 5> kPerScreenMappings = {{
    {QLatin1StringView(P_PER_SCREEN_PREFIX_ZONE_SELECTOR), QLatin1StringView("ZoneSelector")},
    {QLatin1StringView(P_PER_SCREEN_PREFIX_AUTOTILE), QLatin1StringView("Autotile")},
    {QLatin1StringView(P_PER_SCREEN_PREFIX_SNAPPING), QLatin1StringView("Snapping")},
    {QLatin1StringView(P_PER_SCREEN_PREFIX_SCROLLING), QLatin1StringView("Scrolling")},
    {QLatin1StringView(P_PER_SCREEN_PREFIX_SCROLLING_ZONE_SELECTOR), QLatin1StringView("ScrollingZoneSelector")},
}};

const std::array<QString, 5>& cachedPrefixes()
{
    static const std::array<QString, 5> table = {{
        QString::fromLatin1(kPerScreenMappings[0].prefix),
        QString::fromLatin1(kPerScreenMappings[1].prefix),
        QString::fromLatin1(kPerScreenMappings[2].prefix),
        QString::fromLatin1(kPerScreenMappings[3].prefix),
        QString::fromLatin1(kPerScreenMappings[4].prefix),
    }};
    return table;
}

const std::array<QString, 5>& cachedCategories()
{
    static const std::array<QString, 5> table = {{
        QString::fromLatin1(kPerScreenMappings[0].category),
        QString::fromLatin1(kPerScreenMappings[1].category),
        QString::fromLatin1(kPerScreenMappings[2].category),
        QString::fromLatin1(kPerScreenMappings[3].category),
        QString::fromLatin1(kPerScreenMappings[4].category),
    }};
    return table;
}

int findPrefixIndex(const QString& groupName, qsizetype& colonIndexOut) noexcept
{
    for (std::size_t i = 0; i < kPerScreenMappings.size(); ++i) {
        const auto prefix = kPerScreenMappings[i].prefix;
        const qsizetype prefixLen = prefix.size();
        if (groupName.size() >= prefixLen + 1 && groupName.at(prefixLen) == QLatin1Char(':')
            && groupName.startsWith(prefix)) {
            colonIndexOut = prefixLen;
            return static_cast<int>(i);
        }
    }
    return -1;
}
} // namespace

const QString& PerScreenPathResolver::perScreenKey()
{
    static const QString s = QStringLiteral("PerScreen");
    return s;
}

bool PerScreenPathResolver::isPerScreenPrefix(const QString& groupName)
{
    qsizetype colonIdx = 0;
    const int idx = findPrefixIndex(groupName, colonIdx);
    return idx >= 0 && groupName.size() > colonIdx + 1;
}

bool PerScreenPathResolver::isMalformedPerScreen(const QString& groupName)
{
    qsizetype colonIdx = 0;
    const int idx = findPrefixIndex(groupName, colonIdx);
    return idx >= 0 && groupName.size() == colonIdx + 1;
}

QString PerScreenPathResolver::prefixToCategory(const QString& prefix)
{
    const auto& categories = cachedCategories();
    for (std::size_t i = 0; i < kPerScreenMappings.size(); ++i) {
        if (prefix == kPerScreenMappings[i].prefix) {
            return categories[i];
        }
    }
    return prefix;
}

QString PerScreenPathResolver::categoryToPrefix(const QString& category)
{
    const auto& prefixes = cachedPrefixes();
    for (std::size_t i = 0; i < kPerScreenMappings.size(); ++i) {
        if (category == kPerScreenMappings[i].category) {
            return prefixes[i];
        }
    }
    return category;
}

PerScreenPathResolver::PerScreenPathResolver() = default;
PerScreenPathResolver::~PerScreenPathResolver() = default;

std::optional<QStringList> PerScreenPathResolver::toJsonPath(const QString& groupName) const
{
    qsizetype colonIdx = 0;
    const int idx = findPrefixIndex(groupName, colonIdx);
    if (idx < 0) {
        return std::nullopt;
    }
    if (groupName.size() == colonIdx + 1) {
        return QStringList{};
    }
    return QStringList{perScreenKey(), cachedCategories()[static_cast<std::size_t>(idx)], groupName.mid(colonIdx + 1)};
}

QStringList PerScreenPathResolver::reservedRootKeys() const
{
    return {perScreenKey()};
}

QStringList PerScreenPathResolver::enumerate(const QJsonObject& root) const
{
    QStringList out;
    const QJsonObject perScreen = root.value(perScreenKey()).toObject();
    for (auto catIt = perScreen.constBegin(); catIt != perScreen.constEnd(); ++catIt) {
        const QJsonObject category = catIt.value().toObject();
        const QString prefix = categoryToPrefix(catIt.key());
        for (auto screenIt = category.constBegin(); screenIt != category.constEnd(); ++screenIt) {
            out.append(prefix + QLatin1Char(':') + screenIt.key());
        }
    }
    return out;
}

} // namespace PhosphorEngineRuntime
