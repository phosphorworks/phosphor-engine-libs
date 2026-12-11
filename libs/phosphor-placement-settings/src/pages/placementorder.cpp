// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementorder.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <QPair>
#include <QSet>
#include <QVector>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementSettings {

QVariantList applyCustomOrder(const QStringList& customOrder, const QHash<QString, QVariantMap>& items)
{
    QVariantList result;
    QSet<QString> added;

    // First: items in custom order (skip stale IDs)
    for (const QString& id : customOrder) {
        if (items.contains(id)) {
            result.append(items.value(id));
            added.insert(id);
        }
    }

    // Then: remaining items in default order (name-alphabetical). The label
    // key differs per family (layout/template rows from toVariantMap stamp
    // "displayName", algorithm rows from AlgorithmService stamp "name"), so
    // read whichever is present.
    const auto labelOf = [](const QVariantMap& map) {
        const QString displayName = map.value(QStringLiteral("displayName")).toString();
        return displayName.isEmpty() ? map.value(QStringLiteral("name")).toString() : displayName;
    };
    QVector<QPair<QString, QVariantMap>> remaining;
    for (auto it = items.cbegin(); it != items.cend(); ++it) {
        if (!added.contains(it.key())) {
            remaining.append({it.key(), it.value()});
        }
    }
    std::sort(remaining.begin(), remaining.end(), [&labelOf](const auto& a, const auto& b) {
        // Tie-break equal labels on the id (the map key): the vector is built
        // from QHash iteration, whose order is randomized per process, and
        // std::sort is unstable. Without the tie-break two items sharing a
        // display name would swap positions between launches.
        const int cmp = labelOf(a.second).compare(labelOf(b.second), Qt::CaseInsensitive);
        if (cmp != 0)
            return cmp < 0;
        return a.first < b.first;
    });
    for (const auto& pair : remaining) {
        result.append(pair.second);
    }

    return result;
}

QHash<QString, QVariantMap> orderItems(PlacementOrder::Mode mode, const QVariantList& candidates)
{
    QHash<QString, QVariantMap> items;
    for (const QVariant& v : candidates) {
        const QVariantMap map = v.toMap();
        const QString id = map.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        const bool isTemplate = map.value(QStringLiteral("isScrollingTemplate"), false).toBool();
        switch (mode) {
        case PlacementOrder::Mode::Snapping:
            // Template rows share the layout list with the manual layouts and
            // are not autotile, so they must be excluded explicitly or they
            // leak into the snapping priority list (they have their own
            // scrolling order).
            if (map.value(QStringLiteral("isAutotile"), false).toBool() || isTemplate) {
                continue;
            }
            break;
        case PlacementOrder::Mode::Scrolling:
            if (!isTemplate) {
                continue;
            }
            break;
        case PlacementOrder::Mode::Tiling:
            break;
        }
        items.insert(id, map);
    }
    return items;
}

PlacementOrder::PlacementOrder(Settings& settings, Mode mode, Candidates candidates, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_mode(mode)
    , m_candidates(std::move(candidates))
{
    // When nothing is staged the effective order is the Settings value, so a
    // settings-layer-only change (factory reset, profile apply, external
    // config reload) must announce the order or the pages keep rendering the
    // stale one. Gated on nothing being staged: a staged order shadows the
    // settings value, and endSave() announces its own transition after it
    // drops the staged order. The Settings write of beginSave() lands while
    // the order is still staged, so this gate also stops it from firing
    // twice.
    const auto announceSaved = [this] {
        if (!m_staged.has_value()) {
            Q_EMIT orderChanged();
        }
    };
    switch (m_mode) {
    case Mode::Snapping:
        connect(&m_settings, &Settings::snappingLayoutOrderChanged, this, announceSaved);
        break;
    case Mode::Tiling:
        connect(&m_settings, &Settings::tilingAlgorithmOrderChanged, this, announceSaved);
        break;
    case Mode::Scrolling:
        connect(&m_settings, &Settings::scrollingTemplateOrderChanged, this, announceSaved);
        break;
    }
}

QStringList PlacementOrder::savedOrder() const
{
    switch (m_mode) {
    case Mode::Snapping:
        return m_settings.snappingLayoutOrder();
    case Mode::Tiling:
        return m_settings.tilingAlgorithmOrder();
    case Mode::Scrolling:
        return m_settings.scrollingTemplateOrder();
    }
    return {};
}

void PlacementOrder::writeSavedOrder(const QStringList& order)
{
    switch (m_mode) {
    case Mode::Snapping:
        m_settings.setSnappingLayoutOrder(order);
        break;
    case Mode::Tiling:
        m_settings.setTilingAlgorithmOrder(order);
        break;
    case Mode::Scrolling:
        m_settings.setScrollingTemplateOrder(order);
        break;
    }
}

QVariantList PlacementOrder::resolved(bool withPreviews) const
{
    const QVariantList candidates = m_candidates ? m_candidates(withPreviews) : QVariantList();
    return applyCustomOrder(effectiveOrder(), orderItems(m_mode, candidates));
}

QVariantList PlacementOrder::items() const
{
    return resolved(/*withPreviews=*/true);
}

void PlacementOrder::move(int fromIndex, int toIndex)
{
    // The id-only order: a tiling preview runs the algorithm, and a move must
    // not pay that per arrow press.
    const QVariantList current = resolved(/*withPreviews=*/false);
    if (fromIndex < 0 || fromIndex >= current.size() || toIndex < 0 || toIndex >= current.size()
        || fromIndex == toIndex) {
        return;
    }
    QStringList ids;
    ids.reserve(current.size());
    for (const QVariant& v : current) {
        const QString id = v.toMap().value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            // A resolved entry missing its "id" key indicates an upstream
            // wiring bug. Refuse the move rather than staging a list that
            // contains an empty-id slot. Persisting that would round-trip
            // back as a phantom entry on next load.
            qCWarning(lcCore) << "moveOrderedItem: resolved entry at index" << ids.size()
                              << "has empty id; refusing to stage reorder";
            return;
        }
        ids.append(id);
    }
    ids.move(fromIndex, toIndex);
    m_staged = ids;
    Q_EMIT orderChanged();
    Q_EMIT edited();
}

void PlacementOrder::reset()
{
    // Skip the staged-empty write, the NOTIFY and the dirty mark when the
    // effective order is ALREADY empty, because there's no observable change. Two
    // cases: (a) the staged order is engaged and empty, so a re-Reset is a
    // no-op; (b) nothing is staged AND the saved order is empty, where a
    // Reset would otherwise stamp nullopt→{} and surface an unsaved-changes
    // indicator with nothing actually unsaved.
    const bool stagedEmpty = m_staged.has_value() && m_staged->isEmpty();
    const bool savedEmpty = !m_staged.has_value() && savedOrder().isEmpty();
    if (stagedEmpty || savedEmpty) {
        return;
    }
    m_staged = QStringList{};
    Q_EMIT orderChanged();
    Q_EMIT edited();
}

bool PlacementOrder::hasCustomOrder() const
{
    return !effectiveOrder().isEmpty();
}

QStringList PlacementOrder::effectiveOrder() const
{
    return m_staged.value_or(savedOrder());
}

PlacementOrder::Mode PlacementOrder::mode() const
{
    return m_mode;
}

bool PlacementOrder::isDirty() const
{
    // A staged value equal to the saved order is not a change.
    return m_staged.has_value() && *m_staged != savedOrder();
}

void PlacementOrder::discard()
{
    // Emit only on a transition, so a discard with nothing staged does not
    // re-walk every binding of the pages.
    if (!m_staged.has_value()) {
        return;
    }
    m_staged.reset();
    Q_EMIT orderChanged();
}

void PlacementOrder::beginSave()
{
    // The write has to happen before Settings::save(), because save() is
    // what persists Settings. The staged order is NOT consumed here: the dirty
    // check is `staged != saved`, and this write makes the two EQUAL, so
    // clearing the staged order now would make a failed write read clean
    // with the reorder unpersisted. endSave() settles it on the verdict.
    m_beforeSave.reset();
    if (!m_staged.has_value()) {
        return;
    }
    m_beforeSave = savedOrder();
    writeSavedOrder(*m_staged);
}

void PlacementOrder::endSave(bool written)
{
    if (!m_beforeSave.has_value()) {
        return;
    }
    const QStringList before = *std::exchange(m_beforeSave, std::nullopt);
    if (written) {
        // The clean state the pages read as "nothing staged, Settings holds
        // it".
        m_staged.reset();
        Q_EMIT orderChanged();
        return;
    }
    // Not written: roll Settings back and KEEP the staged order, so the two
    // differ again and the reorder still reads as unsaved. No NOTIFY: the
    // effective order the pages read is the staged one, before and after.
    writeSavedOrder(before);
}

} // namespace PhosphorPlacementSettings
