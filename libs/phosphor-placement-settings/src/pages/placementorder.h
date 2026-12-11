// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

/// The priority order of the layouts of one placement mode: the snapping
/// layouts, the tiling algorithms or the scrolling templates. A Priority page
/// gives it to OrderingPage as its `order` part (ConfigPage::parts), and the
/// library page of the same mode reads it too.
///
/// It owns the order that the user staged until Save. The saved order is the
/// Settings key of the mode. The page registry reads isDirty() for the dirty
/// mark, Discard calls discard(), and Save calls beginSave() before the config
/// file is written and endSave() after.
class PlacementOrder : public QObject
{
    Q_OBJECT

public:
    enum class Mode {
        Snapping,
        Tiling,
        Scrolling,
    };

    /// The items that the order sorts: for snapping and scrolling the whole
    /// layout list (the order keeps the rows of its mode), for tiling the
    /// algorithm rows. @p withPreviews asks for the preview zones of each
    /// tiling row, which cost a layout run each.
    using Candidates = std::function<QVariantList(bool withPreviews)>;

    PlacementOrder(Settings& settings, Mode mode, Candidates candidates, QObject* parent = nullptr);

    /// The items in their effective order, each a map with an "id".
    Q_INVOKABLE QVariantList items() const;
    /// Stages a move of the item at @p fromIndex to @p toIndex.
    Q_INVOKABLE void move(int fromIndex, int toIndex);
    /// Stages the default order (no custom order). Does nothing when the
    /// effective order is already the default.
    Q_INVOKABLE void reset();
    /// Whether the effective order is a custom order.
    Q_INVOKABLE bool hasCustomOrder() const;
    /// The ids in the order that placement uses: the staged order, or the
    /// saved order when none is staged.
    Q_INVOKABLE QStringList effectiveOrder() const;

    Mode mode() const;
    /// True when a staged order differs from the saved order.
    bool isDirty() const;
    /// Drops the staged order.
    void discard();
    /// Writes the staged order into Settings, before the config file is
    /// written. The order stays staged until endSave().
    void beginSave();
    /// After the config file write. @p written: drops the staged order. Not
    /// written: puts the order that Settings had back, and keeps the staged
    /// order, so the page stays dirty.
    void endSave(bool written);

Q_SIGNALS:
    /// The set of items changed: a layout, algorithm or template was added,
    /// removed or changed.
    void itemsChanged();
    /// The effective order changed: a move, a reset, a discard, a save, or
    /// a new saved order while none is staged.
    void orderChanged();
    /// The user moved an item or reset the order. The page registry
    /// reconciles the dirty mark of the Priority page.
    void edited();

private:
    QStringList savedOrder() const;
    void writeSavedOrder(const QStringList& order);
    QVariantList resolved(bool withPreviews) const;

    Settings& m_settings;
    Mode m_mode;
    Candidates m_candidates;
    std::optional<QStringList> m_staged;
    /// The order that Settings had before beginSave() wrote the staged one.
    std::optional<QStringList> m_beforeSave;
};

/// @p items keyed by id, in @p customOrder first (ids with no item are
/// skipped), then the rest by label (displayName, or name), case-insensitive,
/// with the id as the tie-break.
QVariantList applyCustomOrder(const QStringList& customOrder, const QHash<QString, QVariantMap>& items);

/// The items of @p candidates that @p mode orders, keyed by id: snapping
/// keeps the manual layouts (no autotile row, no scrolling template), and
/// scrolling keeps the scrolling templates. Tiling keeps every row.
QHash<QString, QVariantMap> orderItems(PlacementOrder::Mode mode, const QVariantList& candidates);

} // namespace PhosphorPlacementSettings
