// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorWorkspaces/WorkspaceMap.h>

#include <algorithm>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSet>
#include <QVarLengthArray>

Q_LOGGING_CATEGORY(lcWorkspaceMap, "org.phosphor.workspaces.map", QtInfoMsg)

namespace PhosphorWorkspaces {

namespace {
constexpr int WireVersion = 1;
}

int32_t WorkspaceMap::findScreenIndex(QStringView screenId) const noexcept
{
    for (size_t i = 0; i < m_screens.size(); ++i) {
        if (m_screens[i].screenId == screenId) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void WorkspaceMap::reindexSlice(int32_t screenIndex, int32_t fromSliceIndex)
{
    const auto& entries = m_screens[static_cast<size_t>(screenIndex)].entries;
    for (int32_t i = fromSliceIndex; i < static_cast<int32_t>(entries.size()); ++i) {
        m_index.insert(entries.at(i).desktopId, DesktopLocation{screenIndex, i});
    }
}

void WorkspaceMap::reindexAllScreens()
{
    m_index.clear();
    qsizetype total = 0;
    for (const auto& s : m_screens) {
        total += s.entries.size();
    }
    m_index.reserve(total);
    for (size_t s = 0; s < m_screens.size(); ++s) {
        const auto& entries = m_screens[s].entries;
        for (qsizetype i = 0; i < entries.size(); ++i) {
            m_index.insert(entries.at(i).desktopId, DesktopLocation{static_cast<int32_t>(s), static_cast<int32_t>(i)});
        }
    }
}

QStringList WorkspaceMap::screenOrder() const
{
    QStringList order;
    order.reserve(static_cast<qsizetype>(m_screens.size()));
    for (const auto& s : m_screens) {
        order.append(s.screenId);
    }
    return order;
}

void WorkspaceMap::setScreenOrder(const QStringList& order)
{
    // De-duplicate as we build: the order is the slice-concatenation order, so
    // a screen listed twice would have its slice counted and serialized twice
    // (allDesktopIds, toJson, globalPositionForInsert all walk it).
    std::vector<ScreenSlice> next;
    next.reserve(static_cast<size_t>(order.size()) + m_screens.size());
    QVarLengthArray<uint8_t, 16> moved(static_cast<qsizetype>(m_screens.size()), 0);

    auto alreadyAdded = [&next](const QString& screenId) {
        for (const auto& s : next) {
            if (s.screenId == screenId) {
                return true;
            }
        }
        return false;
    };

    for (const QString& screenId : order) {
        if (screenId.isEmpty() || alreadyAdded(screenId)) {
            continue;
        }
        int32_t oldIdx = -1;
        for (size_t i = 0; i < m_screens.size(); ++i) {
            if (moved[static_cast<qsizetype>(i)] == 0 && m_screens[i].screenId == screenId) {
                oldIdx = static_cast<int32_t>(i);
                break;
            }
        }
        if (oldIdx >= 0) {
            moved[oldIdx] = 1;
            next.push_back(std::move(m_screens[static_cast<size_t>(oldIdx)]));
        } else {
            next.push_back(ScreenSlice{screenId, {}});
        }
    }
    // Keep slices reachable: any slice-holding screen missing from the new
    // order is appended in its previous relative position.
    for (size_t i = 0; i < m_screens.size(); ++i) {
        if (moved[static_cast<qsizetype>(i)] == 0 && !m_screens[i].entries.isEmpty()) {
            moved[static_cast<qsizetype>(i)] = 1;
            next.push_back(std::move(m_screens[i]));
        }
    }
    m_screens = std::move(next);
    // Update each entry's screenIndex in place without rehashing.
    for (size_t s = 0; s < m_screens.size(); ++s) {
        const int32_t screenIdx = static_cast<int32_t>(s);
        const auto& entries = m_screens[s].entries;
        for (qsizetype i = 0; i < entries.size(); ++i) {
            if (auto it = m_index.find(entries.at(i).desktopId); it != m_index.end()) {
                it.value().screenIndex = screenIdx;
            }
        }
    }
}

bool WorkspaceMap::hasScreen(const QString& screenId) const
{
    const int32_t idx = findScreenIndex(screenId);
    return idx >= 0 && !m_screens[static_cast<size_t>(idx)].entries.isEmpty();
}

bool WorkspaceMap::knowsScreen(const QString& screenId) const
{
    return findScreenIndex(screenId) >= 0;
}

QList<WorkspaceEntry> WorkspaceMap::slice(const QString& screenId) const
{
    const int32_t idx = findScreenIndex(screenId);
    return idx >= 0 ? m_screens[static_cast<size_t>(idx)].entries : QList<WorkspaceEntry>{};
}

int WorkspaceMap::sliceSize(const QString& screenId) const
{
    const int32_t idx = findScreenIndex(screenId);
    return idx >= 0 ? static_cast<int>(m_screens[static_cast<size_t>(idx)].entries.size()) : 0;
}

QString WorkspaceMap::ownerOf(const QString& desktopId) const
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return {};
    }
    return m_screens[static_cast<size_t>(it.value().screenIndex)].screenId;
}

int WorkspaceMap::sliceIndexOf(const QString& desktopId) const
{
    const auto it = m_index.constFind(desktopId);
    return it == m_index.constEnd() ? -1 : it.value().sliceIndex;
}

QStringList WorkspaceMap::allDesktopIds() const
{
    QStringList ids;
    ids.reserve(m_index.size());
    for (const auto& s : m_screens) {
        for (const auto& entry : s.entries) {
            ids.append(entry.desktopId);
        }
    }
    return ids;
}

WorkspaceEntry WorkspaceMap::entryFor(const QString& desktopId) const
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return {};
    }
    const DesktopLocation loc = it.value();
    return m_screens[static_cast<size_t>(loc.screenIndex)].entries.at(loc.sliceIndex);
}

void WorkspaceMap::insert(const QString& screenId, int sliceIndex, const WorkspaceEntry& entry)
{
    if (entry.desktopId.isEmpty() || screenId.isEmpty()) {
        return;
    }
    if (m_index.contains(entry.desktopId)) {
        qCWarning(lcWorkspaceMap) << "insert of already-owned desktop" << entry.desktopId << "— repairing by removal";
        remove(entry.desktopId);
    }
    int32_t screenIdx = findScreenIndex(screenId);
    if (screenIdx < 0) {
        screenIdx = static_cast<int32_t>(m_screens.size());
        m_screens.push_back(ScreenSlice{screenId, {}});
    }
    auto& entries = m_screens[static_cast<size_t>(screenIdx)].entries;
    const int32_t idx = qBound(0, sliceIndex, static_cast<int>(entries.size()));
    entries.insert(idx, entry);
    reindexSlice(screenIdx, idx);
}

bool WorkspaceMap::remove(const QString& desktopId)
{
    const auto it = m_index.find(desktopId);
    if (it == m_index.end()) {
        return false;
    }
    const DesktopLocation loc = it.value();
    m_index.erase(it);
    if (loc.screenIndex < 0 || static_cast<size_t>(loc.screenIndex) >= m_screens.size()) {
        qCWarning(lcWorkspaceMap) << "index named out-of-range screen" << loc.screenIndex << "for desktop" << desktopId
                                  << "- dropping the stale row";
        return false;
    }
    auto& entries = m_screens[static_cast<size_t>(loc.screenIndex)].entries;
    if (loc.sliceIndex < 0 || loc.sliceIndex >= entries.size() || entries.at(loc.sliceIndex).desktopId != desktopId) {
        qCWarning(lcWorkspaceMap) << "index named stale slot" << loc.sliceIndex << "for desktop" << desktopId
                                  << "- dropping the stale row";
        return false;
    }
    entries.removeAt(loc.sliceIndex);
    reindexSlice(loc.screenIndex, loc.sliceIndex);
    return true;
}

bool WorkspaceMap::reorderWithinSlice(const QString& desktopId, int newSliceIndex)
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return false;
    }
    const DesktopLocation loc = it.value();
    auto& entries = m_screens[static_cast<size_t>(loc.screenIndex)].entries;
    const WorkspaceEntry entry = entries.takeAt(loc.sliceIndex);
    const int32_t targetIdx = qBound(0, newSliceIndex, static_cast<int>(entries.size()));
    entries.insert(targetIdx, entry);
    const int32_t firstChanged = std::min(loc.sliceIndex, targetIdx);
    const int32_t lastChanged = std::max(loc.sliceIndex, targetIdx);
    for (int32_t i = firstChanged; i <= lastChanged; ++i) {
        m_index.insert(entries.at(i).desktopId, DesktopLocation{loc.screenIndex, i});
    }
    return true;
}

bool WorkspaceMap::reorderSlice(const QString& screenId, const QStringList& orderedIds)
{
    const int32_t screenIdx = findScreenIndex(screenId);
    if (screenIdx < 0) {
        return false;
    }
    auto& entries = m_screens[static_cast<size_t>(screenIdx)].entries;
    if (entries.isEmpty() || orderedIds.size() != entries.size()) {
        return false;
    }
    const int32_t count = static_cast<int32_t>(entries.size());
    QVarLengthArray<uint8_t, 32> seen(count, 0);
    QList<WorkspaceEntry> next;
    next.reserve(count);
    for (const QString& desktopId : orderedIds) {
        const auto it = m_index.constFind(desktopId);
        if (it == m_index.constEnd() || it.value().screenIndex != screenIdx) {
            return false;
        }
        const int32_t oldIdx = it.value().sliceIndex;
        if (seen[oldIdx] != 0) {
            return false;
        }
        seen[oldIdx] = 1;
        next.append(entries.at(oldIdx));
    }
    if (next == entries) {
        return false;
    }
    entries = std::move(next);
    reindexSlice(screenIdx, 0);
    return true;
}

bool WorkspaceMap::transfer(const QString& desktopId, const QString& toScreenId, int sliceIndex)
{
    if (toScreenId.isEmpty()) {
        return false;
    }
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return false;
    }
    const DesktopLocation loc = it.value();
    const WorkspaceEntry entry = m_screens[static_cast<size_t>(loc.screenIndex)].entries.at(loc.sliceIndex);
    remove(desktopId);
    insert(toScreenId, sliceIndex, entry);
    return true;
}

void WorkspaceMap::setName(const QString& desktopId, const QString& name)
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return;
    }
    const DesktopLocation loc = it.value();
    m_screens[static_cast<size_t>(loc.screenIndex)].entries[loc.sliceIndex].name = name;
}

void WorkspaceMap::setNamedId(const QString& desktopId, const QString& namedId)
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return;
    }
    const DesktopLocation loc = it.value();
    m_screens[static_cast<size_t>(loc.screenIndex)].entries[loc.sliceIndex].namedId = namedId;
}

bool WorkspaceMap::renameScreen(const QString& fromScreenId, const QString& toScreenId)
{
    if (fromScreenId.isEmpty() || toScreenId.isEmpty() || fromScreenId == toScreenId) {
        return false;
    }
    int32_t fromIdx = findScreenIndex(fromScreenId);
    if (fromIdx < 0) {
        return false;
    }
    const int32_t toIdx = findScreenIndex(toScreenId);
    if (toIdx >= 0 && !m_screens[static_cast<size_t>(toIdx)].entries.isEmpty()) {
        return false;
    }
    // The order slot is kept, so a rename never moves the slice in the
    // concatenation. A stale empty order row already naming the new id goes
    // first, or the screen would be listed twice.
    if (toIdx >= 0) {
        m_screens.erase(m_screens.begin() + toIdx);
        if (toIdx < fromIdx) {
            --fromIdx;
        }
        reindexAllScreens();
    }
    m_screens[static_cast<size_t>(fromIdx)].screenId = toScreenId;
    for (auto& s : m_screens) {
        for (WorkspaceEntry& entry : s.entries) {
            if (entry.homeScreenId == fromScreenId) {
                entry.homeScreenId = toScreenId;
            }
        }
    }
    return true;
}

void WorkspaceMap::setHomeScreen(const QString& desktopId, const QString& homeScreenId)
{
    const auto it = m_index.constFind(desktopId);
    if (it == m_index.constEnd()) {
        return;
    }
    const DesktopLocation loc = it.value();
    m_screens[static_cast<size_t>(loc.screenIndex)].entries[loc.sliceIndex].homeScreenId = homeScreenId;
}

QList<WorkspaceEntry> WorkspaceMap::takeSlice(const QString& screenId)
{
    const int32_t idx = findScreenIndex(screenId);
    if (idx < 0) {
        return {};
    }
    QList<WorkspaceEntry> entries = std::move(m_screens[static_cast<size_t>(idx)].entries);
    for (const auto& entry : std::as_const(entries)) {
        m_index.remove(entry.desktopId);
    }
    m_screens.erase(m_screens.begin() + idx);
    // Decrement screenIndex for slices that shifted down by one.
    for (size_t s = static_cast<size_t>(idx); s < m_screens.size(); ++s) {
        const int32_t newScreenIdx = static_cast<int32_t>(s);
        for (const auto& entry : std::as_const(m_screens[s].entries)) {
            if (auto it = m_index.find(entry.desktopId); it != m_index.end()) {
                it.value().screenIndex = newScreenIdx;
            }
        }
    }
    return entries;
}

void WorkspaceMap::clear()
{
    m_screens.clear();
    m_index.clear();
}

uint WorkspaceMap::globalPositionForInsert(const QString& screenId, int sliceIndex) const
{
    uint position = 0;
    for (const auto& s : m_screens) {
        if (s.screenId == screenId) {
            position += static_cast<uint>(qBound(0, sliceIndex, static_cast<int>(s.entries.size())));
            return position;
        }
        position += static_cast<uint>(s.entries.size());
    }
    return position;
}

bool WorkspaceMap::consistentWith(const QStringList& kwinIds) const
{
    if (m_index.size() != kwinIds.size()) {
        return false;
    }
    for (const QString& id : kwinIds) {
        if (!m_index.contains(id)) {
            return false;
        }
    }
    // Index must be the exact inverse of the slices.
    qsizetype total = 0;
    for (size_t s = 0; s < m_screens.size(); ++s) {
        const auto& entries = m_screens[s].entries;
        total += entries.size();
        for (qsizetype i = 0; i < entries.size(); ++i) {
            const auto it = m_index.constFind(entries.at(i).desktopId);
            if (it == m_index.constEnd() || it.value().screenIndex != static_cast<int32_t>(s)
                || it.value().sliceIndex != static_cast<int32_t>(i)) {
                return false;
            }
        }
    }
    return total == m_index.size();
}

QStringList WorkspaceMap::repairAgainst(const QStringList& kwinIds)
{
    // Drop entries whose desktop vanished while keeping the screen in screenOrder.
    const QSet<QString> live(kwinIds.cbegin(), kwinIds.cend());
    for (size_t s = 0; s < m_screens.size(); ++s) {
        auto& entries = m_screens[s].entries;
        int32_t firstRemoved = -1;
        for (int32_t i = static_cast<int32_t>(entries.size()) - 1; i >= 0; --i) {
            if (!live.contains(entries.at(i).desktopId)) {
                m_index.remove(entries.at(i).desktopId);
                entries.removeAt(i);
                firstRemoved = i;
            }
        }
        if (firstRemoved >= 0) {
            reindexSlice(static_cast<int32_t>(s), firstRemoved);
        }
    }
    // Report ids no slice owns, in KWin order, for adoption by the caller.
    QStringList unowned;
    for (const QString& id : kwinIds) {
        if (!m_index.contains(id)) {
            unowned.append(id);
        }
    }
    return unowned;
}

QString WorkspaceMap::toJson(quint64 generation, const QHash<QString, int>& currentByScreen,
                             const std::function<int(const QString&)>& indexOf, bool includeState) const
{
    QJsonObject root;
    root[QLatin1String("v")] = WireVersion;
    root[QLatin1String("generation")] = static_cast<qint64>(generation);

    QJsonArray orderArray;
    QJsonObject slices;
    for (const auto& s : m_screens) {
        orderArray.append(s.screenId);
        QJsonArray sliceArray;
        const int currentIndex = currentByScreen.value(s.screenId, 0);
        for (const auto& entry : s.entries) {
            QJsonObject obj;
            obj[QLatin1String("id")] = entry.desktopId;
            const int index = indexOf ? indexOf(entry.desktopId) : 0;
            if (index > 0) {
                obj[QLatin1String("index")] = index;
                if (index == currentIndex) {
                    obj[QLatin1String("current")] = true;
                }
            }
            if (!entry.name.isEmpty()) {
                obj[QLatin1String("name")] = entry.name;
            }
            if (!entry.namedId.isEmpty()) {
                obj[QLatin1String("namedId")] = entry.namedId;
            }
            if (includeState && !entry.homeScreenId.isEmpty()) {
                obj[QLatin1String("homeScreen")] = entry.homeScreenId;
            }
            sliceArray.append(obj);
        }
        slices[s.screenId] = sliceArray;
    }
    root[QLatin1String("screenOrder")] = orderArray;
    root[QLatin1String("slices")] = slices;

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

bool WorkspaceMap::fromJson(const QString& json)
{
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QLatin1String("v")).toInt() != WireVersion) {
        return false;
    }
    const QJsonArray orderArray = root.value(QLatin1String("screenOrder")).toArray();
    const QJsonObject slices = root.value(QLatin1String("slices")).toObject();

    // screenOrder drives the walk, so anything it omits would be silently
    // dropped and anything it repeats would be walked twice. Build the ordered
    // screen list from the union of both halves, de-duplicated: the order
    // decides sequence, the slices object decides membership.
    QStringList screens;
    for (const QJsonValue& value : orderArray) {
        const QString screenId = value.toString();
        if (!screenId.isEmpty() && !screens.contains(screenId)) {
            screens.append(screenId);
        }
    }
    const QStringList sliceKeys = slices.keys();
    for (const QString& screenId : sliceKeys) {
        if (!screenId.isEmpty() && !screens.contains(screenId)) {
            qCWarning(lcWorkspaceMap) << "restoring slice for" << screenId << "which the stored screen order omits";
            screens.append(screenId);
        }
    }

    // Built in a scratch map and swapped in only once the parse is through,
    // so a caller holding a good map never loses it to a bad file.
    WorkspaceMap parsed;
    parsed.m_screens.reserve(static_cast<size_t>(screens.size()));
    for (const QString& screenId : std::as_const(screens)) {
        const int32_t screenIdx = static_cast<int32_t>(parsed.m_screens.size());
        const QJsonArray sliceArray = slices.value(screenId).toArray();
        QList<WorkspaceEntry> entries;
        entries.reserve(sliceArray.size());
        for (const QJsonValue& entryValue : sliceArray) {
            const QJsonObject obj = entryValue.toObject();
            WorkspaceEntry entry;
            entry.desktopId = obj.value(QLatin1String("id")).toString();
            // A name is user text from the config, so a stored one can be all
            // whitespace. Trimmed to empty here, because a name that renders as
            // nothing would still make the desktop destroy-exempt and the user
            // would have no way to see why the workspace never goes away.
            entry.name = obj.value(QLatin1String("name")).toString().trimmed();
            entry.namedId = entry.name.isEmpty() ? QString() : obj.value(QLatin1String("namedId")).toString();
            entry.homeScreenId = obj.value(QLatin1String("homeScreen")).toString();
            // The state file is a boundary, but a desktop id is opaque: KWin
            // mints unbraced UUIDs and keeps whatever a kwinrc it loaded
            // carried, so only the empty and the absurd are refused here.
            // Whether a well-formed id still EXISTS is decided later by
            // repairAgainst against KWin's live list, the only authority.
            if (entry.desktopId.isEmpty() || entry.desktopId.size() > MaxDesktopIdLength) {
                qCWarning(lcWorkspaceMap) << "ignoring a stored workspace entry with an unusable desktop id of length"
                                          << entry.desktopId.size();
                continue;
            }
            if (parsed.m_index.contains(entry.desktopId)) {
                continue;
            }
            const int32_t sliceIdx = static_cast<int32_t>(entries.size());
            parsed.m_index.insert(entry.desktopId, DesktopLocation{screenIdx, sliceIdx});
            entries.append(std::move(entry));
        }
        parsed.m_screens.push_back(ScreenSlice{screenId, std::move(entries)});
    }
    *this = std::move(parsed);
    return true;
}

} // namespace PhosphorWorkspaces
