// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>

#include <algorithm>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1String>
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>

#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorEngine {

/// Upper sanity bound for a virtual desktop number read back from disk. Not a
/// compositor limit — KWin's real desktop count is only knowable at runtime, and
/// the effect re-checks the target against the live list before moving anything.
/// This exists so a corrupt or foreign session.json cannot put an arbitrary
/// integer into a placement record.
inline constexpr int MAX_PLAUSIBLE_VIRTUAL_DESKTOP = 1024;

/// A desktop in an activity. The screen is that of the record.
struct DesktopContext
{
    int desktop = 1;
    QString activity;

    bool operator==(const DesktopContext& other) const = default;
};

inline size_t qHash(const DesktopContext& context, size_t seed = 0)
{
    return qHashMulti(seed, context.desktop, context.activity);
}

/// What a window has on one desktop: a float, a tile, a column or a zone.
struct DesktopPlace
{
    bool isFloat = false;
    /// Snapping only: the zones of the window, or the ones that it had before
    /// the float. Empty when they are not valid any more.
    QStringList zoneIds;
    /// Snapping only, and only with isFloat: no command of the user made the
    /// float. The window opened without a zone, the user dragged it out of one,
    /// or a rule floats it. For a tiling engine it is no float.
    bool isUnchosen = false;

    DesktopPlace() = default;
    /// Implicit: the tiling engines tell only whether the window floats.
    DesktopPlace(bool floats, const QStringList& zones = {}, bool unchosen = false)
        : isFloat(floats)
        , zoneIds(zones)
        , isUnchosen(floats && unchosen)
    {
    }
    bool isFloatOfUser() const
    {
        return isFloat && !isUnchosen;
    }
    bool operator==(const DesktopPlace& other) const = default;
};

/// A place of a window on a monitor that is away.
struct WaitingPlace
{
    /// That monitor, or one of its virtual screens.
    QString screenId;
    DesktopContext context;
    DesktopPlace place;
    /// Autotile only: the position among the windows there, or -1.
    int order = -1;

    bool operator==(const WaitingPlace& other) const = default;
};

/// What a window has on a monitor that is away. It waits there until the
/// monitor comes back with the window on it, or until the user moves the
/// window. The places on a desktop that the window leaves end before that.
struct WaitingPlaces
{
    /// The state of the window in the compositor when the monitor went away.
    /// A window that comes back with another one was moved by the user.
    struct WindowState
    {
        int moveResizeCount = 0;
        int maximizeMode = 0;
        int quickTileMode = 0;
        bool isFullscreen = false;

        bool operator==(const WindowState& other) const = default;
    };

    QString physicalId;
    /// The id of the monitor in the compositor, when it is known.
    QString outputUuid;
    std::optional<WindowState> windowState;
    bool floatsInSnapping = false;
    bool isFloatOfUser = false;
    /// By the id of the engine.
    QHash<QString, QList<WaitingPlace>> places;

    bool operator==(const WaitingPlaces& other) const = default;

    QJsonObject toJson() const
    {
        QJsonObject engines;
        for (auto it = places.constBegin(); it != places.constEnd(); ++it) {
            QJsonArray list;
            for (const WaitingPlace& waiting : it.value()) {
                QJsonObject place{{QLatin1String("screen"), waiting.screenId},
                                  {QLatin1String("desktop"), waiting.context.desktop},
                                  {QLatin1String("floats"), waiting.place.isFloat}};
                if (!waiting.context.activity.isEmpty()) {
                    place[QLatin1String("activity")] = waiting.context.activity;
                }
                if (waiting.place.isUnchosen) {
                    place[QLatin1String("unchosen")] = true;
                }
                if (!waiting.place.zoneIds.isEmpty()) {
                    place[QLatin1String("zones")] = QJsonArray::fromStringList(waiting.place.zoneIds);
                }
                if (waiting.order >= 0) {
                    place[QLatin1String("order")] = waiting.order;
                }
                list.append(place);
            }
            engines[it.key()] = list;
        }
        QJsonObject obj{{QLatin1String("monitor"), physicalId}, {QLatin1String("engines"), engines}};
        if (!outputUuid.isEmpty()) {
            obj[QLatin1String("uuid")] = outputUuid;
        }
        if (windowState) {
            obj[QLatin1String("windowState")] = QJsonObject{
                {QLatin1String("moveResizeCount"), windowState->moveResizeCount},
                {QLatin1String("maximizeMode"), windowState->maximizeMode},
                {QLatin1String("quickTileMode"), windowState->quickTileMode},
                {QLatin1String("fullscreen"), windowState->isFullscreen},
            };
        }
        if (floatsInSnapping) {
            obj[QLatin1String("floatsInSnapping")] = true;
        }
        if (isFloatOfUser) {
            obj[QLatin1String("userFloat")] = true;
        }
        return obj;
    }

    /// Nothing when @p obj has no valid place. A wrong place counts as none.
    static std::optional<WaitingPlaces> fromJson(const QJsonObject& obj)
    {
        WaitingPlaces waiting;
        waiting.physicalId = obj.value(QLatin1String("monitor")).toString();
        if (waiting.physicalId.isEmpty() || PhosphorIdentity::VirtualScreenId::isVirtual(waiting.physicalId)) {
            return std::nullopt;
        }
        waiting.outputUuid = obj.value(QLatin1String("uuid")).toString();
        if (const QJsonValue value = obj.value(QLatin1String("windowState")); value.isObject()) {
            const QJsonObject state = value.toObject();
            waiting.windowState = WindowState{state.value(QLatin1String("moveResizeCount")).toInt(),
                                              state.value(QLatin1String("maximizeMode")).toInt(),
                                              state.value(QLatin1String("quickTileMode")).toInt(),
                                              state.value(QLatin1String("fullscreen")).toBool()};
        }
        waiting.floatsInSnapping = obj.value(QLatin1String("floatsInSnapping")).toBool();
        waiting.isFloatOfUser = obj.value(QLatin1String("userFloat")).toBool();
        const QJsonObject engines = obj.value(QLatin1String("engines")).toObject();
        for (auto it = engines.constBegin(); it != engines.constEnd(); ++it) {
            QList<WaitingPlace> list;
            for (const QJsonValue& v : it.value().toArray()) {
                const QJsonObject o = v.toObject();
                WaitingPlace place;
                place.screenId = o.value(QLatin1String("screen")).toString();
                place.context = {o.value(QLatin1String("desktop")).toInt(),
                                 o.value(QLatin1String("activity")).toString()};
                QStringList zones;
                for (const QJsonValue& zone : o.value(QLatin1String("zones")).toArray()) {
                    if (const QString id = zone.toString(); !id.isEmpty()) {
                        zones.append(id);
                    }
                }
                place.place = {o.value(QLatin1String("floats")).toBool(), zones,
                               o.value(QLatin1String("unchosen")).toBool()};
                place.order = std::max(-1, o.value(QLatin1String("order")).toInt(-1));
                const bool isKnown = std::ranges::any_of(list, [&place](const WaitingPlace& other) {
                    return other.screenId == place.screenId && other.context == place.context;
                });
                if (!isKnown && place.context.desktop >= 1 && place.context.desktop <= MAX_PLAUSIBLE_VIRTUAL_DESKTOP
                    && PhosphorIdentity::VirtualScreenId::samePhysical(place.screenId, waiting.physicalId)) {
                    list.append(place);
                }
            }
            if (!it.key().isEmpty() && !list.isEmpty()) {
                waiting.places.insert(it.key(), list);
            }
        }
        return waiting.places.isEmpty() ? std::nullopt : std::optional(waiting);
    }
};

/// One engine's view of a window: which managed slot it occupies (or that it is
/// floating / unmanaged) in THAT engine's mode. State is PER ENGINE — a window
/// can be `snapped` in the snap engine AND `floating` in the autotile engine at
/// the same time, each engine remembering the window's state in its OWN mode.
///
/// The slot is an IDENTIFIER, never a rectangle: `zoneIds` for the snap engine,
/// `order` for the autotile engine. A managed rect (the zone or tile geometry) is
/// NEVER stored here — that is what keeps the shared free/float geometry from
/// being poisoned by a zone/tile rect (the per-mode geometry leak this model
/// fixes). The window's actual free/float position lives once, shared, in
/// WindowPlacement::freeGeometryByScreen.
struct EngineSlot
{
    QString state; ///< engine-defined token: snap "snapped"/"floating"; autotile "tiled"/"floating"
    QStringList zoneIds; ///< snap slot — zone UUIDs (first is primary); empty for autotile
    int order = -1; ///< autotile slot — tile index within the screen; -1 for snap
    /// Snap slot — the zones this window occupies on EACH desktop it is
    /// present on, keyed by x11 desktop number. A window on one desktop
    /// leaves this empty and is described by `zoneIds` alone; a window on
    /// several (sticky, or a {1,2} span) can be snapped somewhere different
    /// on each, and one zone list cannot say that.
    ///
    /// Held INSIDE the engine slot rather than as sibling records, because
    /// the store keeps at most one record per live instance and the restore
    /// paths depend on that uniqueness. Per-desktop zones are the snap
    /// engine's business, and the slot is exactly where per-engine business
    /// belongs. The tiling engines keep no per-desktop analogue: a tile
    /// order restores into one desktop and the membership pass places the
    /// window afresh on the others, which is a graceful degradation rather
    /// than a wrong placement, since a tile order is only meaningful against
    /// the layout it was captured in.
    ///
    /// `zoneIds` stays populated with the current context's zones, so every
    /// reader that predates this field keeps working unchanged.
    QHash<int, QStringList> zonesByDesktop;
    /// autotile slot — the window is maximized to the edges
    /// (AutotileEngine::toggleMaximizeToEdges), so a daemon restart gives it
    /// its maximize back with its tile. False for every other engine, which
    /// keeps its own (scrolling saves the column's flag with its strip).
    bool maximizedToEdges = false;
    /// scrolling and autotile slots — the engine set this floating state by
    /// its own verdict (a window that no column can hold, a float rule), not
    /// by the user's word. The close of a window outside its tiling engine
    /// (evicted, excluded, or never adopted) sets it too. The record still
    /// floats its own window. A reopen gives it to no other window of the app
    /// but one that a float rule matches. False for the snap engine and every
    /// other state.
    bool engineDecided = false;
    /// scrolling and autotile slots — the engine held this window as floating,
    /// and not by its own verdict. Such a float says enough without a
    /// position: another window of the app floats on it, where the host puts
    /// it. A float that a close writes for a window outside its engine has no
    /// such mark, and needs a position to mean anything.
    bool userFloat = false;
    /// What the window has on each desktop where the engine holds or held it.
    /// Each engine keeps its own float for each desktop and activity.
    /// `state` and `zoneIds` tell of one desktop only. A desktop without an
    /// entry is one that the window has not been on in this mode. For snapping,
    /// a window without a zone that the user did not float has no entry. The tiling engines read their own entries
    /// back. The entries end when the window leaves the desktop or the screen.
    QHash<DesktopContext, DesktopPlace> placeByContext;
    /// Snapping only: whether the float in `state` is not of the user. It has a
    /// value when places ended, and tells nothing while the state has a place.
    std::optional<bool> isUnchosen;
    /// The writer gives all entries, also when there are none. Not saved, and
    /// no part of the comparison.
    bool hasAllUserFloats = false;
    /// Mode-private per-window slot payload so future placement modes persist
    /// custom state without modifying core structs. Omitted from JSON when empty.
    QJsonObject data;
    /// Mode-agnostic managed flag for modes whose managed slot state is not one
    /// of the legacy "snapped"/"tiled" tokens. Omitted from JSON when false.
    bool managed = false;

    /// The place in @p context. A place that was saved while no activity was
    /// known counts for each activity that has none of its own on the desktop.
    std::optional<DesktopPlace> placeIn(const DesktopContext& context) const
    {
        auto it = placeByContext.constFind(context);
        if (it == placeByContext.constEnd()) {
            it = placeByContext.constFind({context.desktop, QString()});
        }
        return it == placeByContext.constEnd() ? std::nullopt : std::optional(*it);
    }

    /// The zones of the window in @p context, for a window on several desktops.
    /// `zonesByDesktop` has no activity, so it tells only of a slot that has no
    /// places: that of an older program.
    QStringList zonesIn(const DesktopContext& context) const
    {
        if (placeByContext.isEmpty()) {
            return zonesByDesktop.value(context.desktop);
        }
        const DesktopPlace place = placeIn(context).value_or(DesktopPlace{});
        return place.isFloat ? QStringList{} : place.zoneIds;
    }

    /// Drops the zones without activities of the desktops that the window left.
    void forgetZonesOfLeftDesktops()
    {
        if (placeByContext.isEmpty()) {
            return;
        }
        QSet<int> desktops;
        for (const auto& [context, place] : placeByContext.asKeyValueRange()) {
            if (!place.isFloat && !place.zoneIds.isEmpty()) {
                desktops.insert(context.desktop);
            }
        }
        zonesByDesktop.removeIf([&desktops](const auto& entry) {
            return !desktops.contains(entry.key());
        });
    }

    /// Whether the user floated the window in @p context of snapping, by key,
    /// menu or command. A record from before the places tells it only by the
    /// zone that it kept: there, the user can float only a window with a zone.
    bool isSnapFloatOfUser(const DesktopContext& context) const
    {
        if (placeByContext.isEmpty()) {
            return state == QLatin1String("floating") && !zoneIds.isEmpty() && !isUnchosen.value_or(false);
        }
        return placeIn(context).value_or(DesktopPlace{}).isFloatOfUser();
    }

    /// Call it before places end. The float in `state` stays, for the next
    /// window of the app too, and so must the one who made it. The state is that
    /// of @p context, the desktop and activity of the record. When its place
    /// ended before, the choice stays. Without any, the floats of all desktops
    /// tell.
    void keepChoiceOfPlaces(const DesktopContext& context)
    {
        if (const auto place = placeIn(context)) {
            isUnchosen = !place->isFloatOfUser();
        } else if (!isUnchosen && !placeByContext.isEmpty()) {
            isUnchosen = std::ranges::none_of(placeByContext, &DesktopPlace::isFloatOfUser);
        }
    }

    /// Whether a released slot still keeps a zone or a float of any desktop
    /// (WindowPlacementStore::releaseSlotKeepingPlaces()).
    bool isReleasedWithPlaces() const
    {
        return state == QLatin1String("released")
            && (!zonesByDesktop.isEmpty() || std::ranges::any_of(placeByContext, [](const DesktopPlace& place) {
                   return place.isFloat || !place.zoneIds.isEmpty();
               }));
    }

    bool isUserFloat() const
    {
        return userFloat && !engineDecided && state == QLatin1String("floating");
    }

    bool operator==(const EngineSlot& o) const
    {
        return state == o.state && zoneIds == o.zoneIds && order == o.order && zonesByDesktop == o.zonesByDesktop
            && maximizedToEdges == o.maximizedToEdges && engineDecided == o.engineDecided && userFloat == o.userFloat
            && placeByContext == o.placeByContext && isUnchosen == o.isUnchosen && data == o.data
            && managed == o.managed;
    }
    bool operator!=(const EngineSlot& o) const
    {
        return !(*this == o);
    }
    bool isEmpty() const
    {
        return state.isEmpty() && data.isEmpty() && !managed;
    }
};

/// One window's single, authoritative placement record — the unit of the unified,
/// engine-agnostic restore model. The WindowPlacementStore holds at most ONE
/// record per window (NOT one per engine). The record carries:
///
///  - per-engine STATE in `engines` (keyed by IPlacementEngine::engineId()): each
///    engine's own slot + state, independent of the others (per-mode float
///    independence — floating in snap does not float in autotile);
///  - ONE SHARED free/float GEOMETRY in `freeGeometryByScreen`: the position the
///    window occupies when it is NOT engine-managed, shared across snap/autotile
///    but keyed PER SCREEN so a window remembers a distinct free spot per monitor.
///    Written ONLY from a genuine free/floating frame; FROZEN while the window is
///    snapped or tiled. A zone/tile rect never enters this map.
///
/// Extensibility: a new engine needs no change here — it keys its own slot under
/// its engineId() and reads/writes the shared geometry. Core code never
/// interprets an EngineSlot::state beyond equality.
struct WindowPlacement
{
    // ── Identity (the two store keys) ──
    QString windowId; ///< full `appId|uuid`; exact key for daemon-restart (uuid stable)
    QString appId; ///< window class; FIFO key for close/reopen (uuid changes)

    // ── Context (the universal restore + disabled-context gate) ──
    QString screenId; ///< last managed-context screen
    /// 0 = all-desktops / sticky / unknown. The three meanings are
    /// deliberately conflated in one sentinel: LayoutRegistry::modeForScreen
    /// treats 0 as its supported desktop-agnostic input, which is the right
    /// answer for a genuinely sticky window and an approximation for a
    /// window whose desktop was simply never captured (a plain setFloating
    /// records none). Under per-desktop mode splits the approximation can
    /// resolve a mode the window's real desktop does not have; splitting the
    /// sentinel into sticky-vs-unknown is a persisted-data-model change and
    /// has not been taken.
    int virtualDesktop = 0;
    QString activity; ///< empty = all-activities / unknown

    // ── Per-engine managed state, keyed by engineId() ──
    QHash<QString, EngineSlot> engines;

    // ── Shared free/float geometry, keyed by screenId ──
    QHash<QString, QRect> freeGeometryByScreen;

    // ── Places on monitors that are away, one entry for each monitor. An
    //    older program does not know them, and loses only them. ──
    QList<WaitingPlaces> waiting;

    // ── Recency (most-recent-wins ordering; stamped by the store) ──
    quint64 sequence = 0;

    bool isValid() const
    {
        return !windowId.isEmpty() && !appId.isEmpty();
    }

    /// The slot for @p engineId, or a default (empty) slot if this engine has no
    /// recorded state for the window.
    EngineSlot slotFor(const QString& engineId) const
    {
        return engines.value(engineId);
    }

    /// The snapping slot for @p context. The state and `zoneIds` of the slot are
    /// those of the desktop of the last capture, and an older record tells only
    /// that. The state is empty where the window is free: it had no place there.
    EngineSlot snapSlotIn(const DesktopContext& context) const
    {
        EngineSlot slot = slotFor(snapEngineId());
        if (slot.placeByContext.isEmpty()) {
            return slot;
        }
        const DesktopPlace place = slot.placeIn(context).value_or(DesktopPlace{});
        slot.zoneIds = place.zoneIds;
        slot.state = place.isFloat    ? QString(stateFloating())
            : place.zoneIds.isEmpty() ? QString()
                                      : QString(stateSnapped());
        return slot;
    }

    /// Whether the window floats in a tiling engine, and not by the verdict of that engine. A record of an older
    /// program has no mark for a float of the user.
    bool isUserFloatInTiling() const
    {
        return std::ranges::any_of(engines.asKeyValueRange(), [](const auto& entry) {
            return entry.first != snapEngineId() && entry.second.state == stateFloating()
                && !entry.second.engineDecided;
        });
    }

    /// Whether the window never had a zone in @p context of snapping, and the user did not float it there or in a
    /// tiling engine. A float that snapping made by itself does not count as a place. A window with a place on
    /// a monitor that is away waits for that monitor, so it is not new.
    bool isNewToSnapping(const DesktopContext& context) const
    {
        const EngineSlot slot = slotFor(snapEngineId());
        const EngineSlot here = snapSlotIn(context);
        const bool keepsUserFloat =
            slot.placeByContext.isEmpty() && slot.state == stateFloating() && slot.isUnchosen == false;
        return waiting.isEmpty() && here.state != stateSnapped() && here.zoneIds.isEmpty() && !keepsUserFloat
            && !slot.isSnapFloatOfUser(context) && !isUserFloatInTiling();
    }

    /// Whether the close of the window on @p closeScreen tells @p tilingEngine
    /// nothing. The engine never had the window, for example because the desktop
    /// did not show since the start, and the user did not float it in snapping.
    /// A float that such a close saves would go to the next window of the app.
    bool closesUnknownTo(const QString& tilingEngine, const QString& closeScreen) const
    {
        const EngineSlot snapping = slotFor(snapEngineId());
        bool isFloatOfUser = false;
        if (snapping.placeByContext.isEmpty()) {
            // A float that nobody marked counts as one of the user.
            isFloatOfUser = snapping.state == stateFloating() && !snapping.isUnchosen.value_or(false);
        } else if (const auto place = snapping.placeIn({virtualDesktop, activity})) {
            isFloatOfUser = place->isFloatOfUser();
        } else {
            // The window can have left the desktop of the record. Its other desktops tell then.
            isFloatOfUser = std::ranges::any_of(snapping.placeByContext, &DesktopPlace::isFloatOfUser);
        }
        return tilingEngine != snapEngineId() && screenId == closeScreen && !engines.isEmpty()
            && !engines.contains(tilingEngine) && !isFloatOfUser;
    }

    /// Drops what the user floats on each desktop, in the slots of all engines.
    void forgetUserFloats()
    {
        for (EngineSlot& slot : engines) {
            slot.keepChoiceOfPlaces({virtualDesktop, activity});
            slot.placeByContext.clear();
        }
    }

    /// Makes this the record of the next window of the app, which is on @p span and opens in a tiling engine. It gets
    /// the zones that the closed window had where it is itself, and no float of snapping. A snapping slot without
    /// places is that of an older program, or of a window without a zone. It names no activity, and keeps its zones.
    void passToNextWindow(const DesktopSpan& span)
    {
        const EngineSlot closed = slotFor(snapEngineId());
        forgetUserFloats();
        waiting.clear();
        if (closed.placeByContext.isEmpty()) {
            if (closed.state == stateFloating()) {
                engines.remove(snapEngineId());
            }
            return;
        }
        engines.remove(snapEngineId());
        EngineSlot next;
        next.state = stateSnapped();
        for (const auto& [context, place] : closed.placeByContext.asKeyValueRange()) {
            // A place without an activity counts where the desktop has no other one. A float that ends must not show
            // it.
            const bool isBesideFloat = context.activity.isEmpty()
                && std::ranges::any_of(closed.placeByContext.asKeyValueRange(), [&context](const auto& other) {
                                           return other.first.desktop == context.desktop && other.second.isFloat;
                                       });
            if (!place.isFloat && !place.zoneIds.isEmpty() && !isBesideFloat
                && span.coversKey({screenId, context.desktop, context.activity})) {
                next.placeByContext.insert(context, place);
            }
        }
        if (next.placeByContext.isEmpty()) {
            return;
        }
        // An older program reads only these two. They tell of the activity of the record first, then of the first one.
        QList<DesktopContext> contexts = next.placeByContext.keys();
        std::ranges::sort(contexts, {}, [this](const DesktopContext& context) {
            return std::tuple(context.activity != activity, context.desktop != virtualDesktop, context.desktop,
                              context.activity);
        });
        next.zoneIds = next.placeByContext.value(contexts.first()).zoneIds;
        for (const DesktopContext& context : std::as_const(contexts)) {
            if (!next.zonesByDesktop.contains(context.desktop)) {
                next.zonesByDesktop.insert(context.desktop, next.placeByContext.value(context).zoneIds);
            }
        }
        engines.insert(snapEngineId(), next);
    }

    /// Puts the record on @p screen. The floats and zones of each desktop are
    /// places on the screen that the window leaves, and do not go along.
    void moveToScreen(const QString& screen)
    {
        if (screenId == screen) {
            return;
        }
        screenId = screen;
        forgetPlaces();
    }

    /// Drops the floats and zones of each desktop, in the slots of all engines.
    void forgetPlaces()
    {
        forgetUserFloats();
        for (EngineSlot& slot : engines) {
            slot.zonesByDesktop.clear();
        }
    }

    /// The shared free/float geometry for @p screenId, or an invalid rect if none
    /// has been captured on that screen yet.
    ///
    /// The exact key wins, so a genuinely per-virtual-screen capture keeps its
    /// own remembered spot. On a miss the search widens to keys on the SAME
    /// PHYSICAL OUTPUT — and no further. That is not a cross-screen fallback
    /// (which was removed on purpose, because answering from another monitor
    /// teleports the window); virtual screens subdivide one output and share
    /// its coordinate space, so a rect filed under a sibling subdivision is
    /// already in the right coordinates.
    ///
    /// The widening is load-bearing, not defensive. VirtualScreenMigration
    /// rewrites these keys to the new virtual screen by the window's zones,
    /// or for a record with no zones (a floating window has none by
    /// definition) by the virtual screen the rect's center falls in. A rect
    /// that no virtual screen holds, one left partly off the output for
    /// instance, keeps its PHYSICAL key while every reader asks with a
    /// virtual id, and an exact-only lookup would miss it.
    QRect freeGeometryFor(const QString& screenId) const
    {
        const auto exact = freeGeometryByScreen.constFind(screenId);
        if (exact != freeGeometryByScreen.constEnd() && exact.value().isValid()) {
            return exact.value();
        }
        if (screenId.isEmpty()) {
            return {};
        }
        // Deterministic among siblings: QHash iteration order is unspecified,
        // so without a total order the answer would differ run to run. Same
        // lexicographic-smallest rule anyFreeGeometryScreenId uses.
        QString bestKey;
        QRect best;
        for (auto it = freeGeometryByScreen.constBegin(); it != freeGeometryByScreen.constEnd(); ++it) {
            if (!it.value().isValid() || !PhosphorIdentity::VirtualScreenId::samePhysical(it.key(), screenId)) {
                continue;
            }
            if (bestKey.isEmpty() || it.key() < bestKey) {
                bestKey = it.key();
                best = it.value();
            }
        }
        return best;
    }

    /// The screenId of the deterministic cross-screen fallback pick: the
    /// lexicographically-smallest screenId holding a valid rect. There is no
    /// per-screen recency to pick a "newest", and QHash iteration order is
    /// unspecified — without a total order the fallback float-back screen
    /// would differ run to run. Empty when no screen has a valid rect.
    QString anyFreeGeometryScreenId() const
    {
        QString best;
        for (auto it = freeGeometryByScreen.constBegin(); it != freeGeometryByScreen.constEnd(); ++it) {
            if (it.value().isValid() && (best.isEmpty() || it.key() < best)) {
                best = it.key();
            }
        }
        return best;
    }

    /// Any captured free/float geometry (the deterministic pick of
    /// anyFreeGeometryScreenId()), used as a cross-screen fallback when the
    /// exact screen has none. Returns an invalid rect when the window has no
    /// free geometry on record at all.
    QRect anyFreeGeometry() const
    {
        return freeGeometryByScreen.value(anyFreeGeometryScreenId());
    }

    /// Whether the floating slot of @p engineId says enough to float another
    /// window of the app: it has a position, or the user made the float.
    bool floatsAnotherWindow(const QString& engineId) const
    {
        const EngineSlot s = slotFor(engineId);
        return s.state == stateFloating() && (s.isUserFloat() || anyFreeGeometry().isValid());
    }

    /// Whether this record places a window by itself. True when the window
    /// has a captured free/float geometry, OR a MANAGED slot (`snapped`/`tiled`,
    /// which restore by zone/tile reference), OR a slot that still references a zone
    /// (`zoneIds` — a floated-from-snap window's pre-float zones, or a zone on
    /// another desktop in `zonesByDesktop`) or the tile order of a slot that does
    /// not float. The order of a float is only where its tile was.
    ///
    /// A bare slot with no geometry, no zone reference, and no tile order — whether
    /// `floating` (a never-snapped floated window captured frame-less) or the retired
    /// `free` token — has NOTHING to restore. Snapping now defaults every unmanaged
    /// window to `floating`, so this geometry-less floated residue is exactly the
    /// case that must be rejected: it must NOT be persisted, and the snap restore's
    /// accept predicate must never CONSUME it from the per-app FIFO. At MaxPerApp
    /// entries per app, such residue would otherwise starve and even evict the
    /// window's real placement (evictForCapacity prefers a contentless victim
    /// but falls back to the FIFO head), silently breaking geometry restore.
    bool hasPlacedContent() const
    {
        if (anyFreeGeometry().isValid()) {
            return true;
        }
        for (auto it = engines.constBegin(); it != engines.constEnd(); ++it) {
            const EngineSlot& s = it.value();
            if (s.managed || s.state == stateSnapped() || s.state == stateTiled()) {
                return true;
            }
            if (!s.zoneIds.isEmpty() || !s.zonesByDesktop.isEmpty() || (s.order >= 0 && s.state != stateFloating())
                || std::any_of(s.placeByContext.cbegin(), s.placeByContext.cend(), [](const DesktopPlace& place) {
                       return !place.zoneIds.isEmpty();
                   })) {
                return true;
            }
        }
        return false;
    }

    /// Whether the store keeps this record: it places a window
    /// (hasPlacedContent), or a tiling engine holds the window as a float, of
    /// the user (EngineSlot::userFloat) or with a tile order. The snap engine
    /// asks hasPlacedContent() for the record of another window, because the
    /// float of a tiling engine alone says nothing about a window that opens
    /// on a snapping screen.
    bool hasRestorableContent() const
    {
        return hasPlacedContent() || std::any_of(engines.cbegin(), engines.cend(), [](const EngineSlot& s) {
                   return s.isUserFloat() || s.order >= 0;
               });
    }

    /// Content equality IGNORING `sequence` (the store stamps a fresh sequence on
    /// every record(), so it must not count as a change). Lets the merge in
    /// record() short-circuit a re-capture that produced an identical placement —
    /// the save-time refreshOpenWindowPlacements() re-captures every open window
    /// each tick, and without this an unchanged window would re-mark dirty and
    /// reschedule the save timer forever (a self-perpetuating save/capture loop).
    bool sameContentAs(const WindowPlacement& o) const
    {
        return windowId == o.windowId && appId == o.appId && screenId == o.screenId
            && virtualDesktop == o.virtualDesktop && activity == o.activity && engines == o.engines
            && freeGeometryByScreen == o.freeGeometryByScreen && waiting == o.waiting;
    }

    /// Built-in engine-slot ids. Cross-engine readers (such as the resnap and
    /// the teardown capture) key slotFor() on these instead
    /// of spelling the id inline — same drift-prevention rationale as the
    /// state-token accessors below. Each engine's own engineId() override
    /// returns the same spelling.
    static QLatin1String snapEngineId()
    {
        return QLatin1String("snap");
    }
    static QLatin1String autotileEngineId()
    {
        return QLatin1String("autotile");
    }
    static QLatin1String scrollingEngineId()
    {
        return QLatin1String("scrolling");
    }

    /// Common state-token vocabulary. Engines may define more; these cover the
    /// built-in snap/autotile states.
    static QLatin1String stateFloating()
    {
        return QLatin1String("floating");
    }
    static QLatin1String stateSnapped()
    {
        return QLatin1String("snapped");
    }
    static QLatin1String stateTiled()
    {
        return QLatin1String("tiled");
    }
    /// An engine that KNOWINGLY GAVE THE WINDOW UP (a cross-mode handoff)
    /// leaves this instead of its managed slot. It is deliberately not an
    /// absent slot: `takeForReopen`'s exact-final gate treats "a record for
    /// this instance carrying ANY engine slot that the reopen predicate
    /// rejects" as a FINAL verdict with no FIFO fallback, and a released window
    /// must keep that verdict — dropping its only slot outright made it
    /// indistinguishable from a fresh open, which then consumed a
    /// SIBLING instance's floating record and restored at the sibling's
    /// position. It is equally not a managed state: the reopen claim keys on
    /// snapped/tiled, so a released slot can no longer advertise a
    /// home the engine has given up.
    static QLatin1String stateReleased()
    {
        return QLatin1String("released");
    }

    QJsonObject toJson() const
    {
        QJsonObject obj;
        obj[QLatin1String("windowId")] = windowId;
        obj[QLatin1String("screen")] = screenId;
        obj[QLatin1String("desktop")] = virtualDesktop;
        if (!activity.isEmpty()) {
            obj[QLatin1String("activity")] = activity;
        }

        QJsonObject eng;
        for (auto it = engines.constBegin(); it != engines.constEnd(); ++it) {
            const EngineSlot& s = it.value();
            if (s.isEmpty()) {
                continue;
            }
            QJsonObject so;
            if (!s.state.isEmpty()) {
                so[QLatin1String("state")] = s.state;
            }
            if (s.managed) {
                so[QLatin1String("managed")] = true;
            }
            if (!s.data.isEmpty()) {
                so[QLatin1String("data")] = s.data;
            }
            if (!s.zoneIds.isEmpty()) {
                QJsonArray z;
                for (const QString& id : s.zoneIds) {
                    z.append(id);
                }
                so[QLatin1String("zoneIds")] = z;
            }
            if (s.order >= 0) {
                so[QLatin1String("order")] = s.order;
            }
            if (s.maximizedToEdges) {
                so[QLatin1String("maximizedToEdges")] = true;
            }
            if (s.engineDecided) {
                so[QLatin1String("engineDecided")] = true;
            }
            if (s.isUnchosen && it.key() == snapEngineId() && s.state == stateFloating()) {
                so[QLatin1String("unchosen")] = *s.isUnchosen;
            }
            if (s.userFloat) {
                so[QLatin1String("userFloat")] = true;
            }
            if (!s.zonesByDesktop.isEmpty()) {
                // Desktop number as the key, stringified because JSON objects
                // take no integer keys. Only written when the window actually
                // spans desktops, so an ordinary record is byte-identical to
                // what it was before this field existed.
                QJsonObject byDesktop;
                for (auto d = s.zonesByDesktop.constBegin(); d != s.zonesByDesktop.constEnd(); ++d) {
                    if (d.value().isEmpty()) {
                        continue;
                    }
                    QJsonArray dz;
                    for (const QString& id : d.value()) {
                        dz.append(id);
                    }
                    byDesktop[QString::number(d.key())] = dz;
                }
                if (!byDesktop.isEmpty()) {
                    so[QLatin1String("zonesByDesktop")] = byDesktop;
                }
            }
            if (!s.placeByContext.isEmpty()) {
                // A reader that does not know the key takes the record as one
                // state for all desktops.
                QList<DesktopContext> order = s.placeByContext.keys();
                std::ranges::sort(order, {}, [](const DesktopContext& c) {
                    return std::pair(c.desktop, c.activity);
                });
                QJsonArray contexts;
                for (const DesktopContext& c : std::as_const(order)) {
                    QJsonObject context{{QLatin1String("desktop"), c.desktop},
                                        {QLatin1String("floats"), s.placeByContext.value(c).isFloat}};
                    if (const QStringList zones = s.placeByContext.value(c).zoneIds; !zones.isEmpty()) {
                        context[QLatin1String("zones")] = QJsonArray::fromStringList(zones);
                    }
                    if (!c.activity.isEmpty()) {
                        context[QLatin1String("activity")] = c.activity;
                    }
                    // A float without the key and without zones is one of an
                    // older program, see the reader.
                    if (const DesktopPlace place = s.placeByContext.value(c);
                        place.isUnchosen || (place.isFloat && place.zoneIds.isEmpty() && it.key() == snapEngineId())) {
                        context[QLatin1String("unchosen")] = place.isUnchosen;
                    }
                    contexts.append(context);
                }
                so[QLatin1String("placeByDesktop")] = contexts;
            }
            eng[it.key()] = so;
        }
        if (!eng.isEmpty()) {
            obj[QLatin1String("engines")] = eng;
        }

        QJsonObject fg;
        for (auto it = freeGeometryByScreen.constBegin(); it != freeGeometryByScreen.constEnd(); ++it) {
            const QRect& g = it.value();
            if (!g.isValid()) {
                continue;
            }
            QJsonObject go;
            go[QLatin1String("x")] = g.x();
            go[QLatin1String("y")] = g.y();
            go[QLatin1String("w")] = g.width();
            go[QLatin1String("h")] = g.height();
            fg[it.key()] = go;
        }
        if (!fg.isEmpty()) {
            obj[QLatin1String("freeGeo")] = fg;
        }

        if (!waiting.isEmpty()) {
            QJsonArray monitors;
            for (const WaitingPlaces& places : waiting) {
                monitors.append(places.toJson());
            }
            obj[QLatin1String("waiting")] = monitors;
        }

        obj[QLatin1String("seq")] = static_cast<double>(sequence);
        return obj;
    }

    static WindowPlacement fromJson(const QString& appId, const QJsonObject& obj)
    {
        WindowPlacement p;
        p.appId = appId;
        p.windowId = obj.value(QLatin1String("windowId")).toString();
        p.screenId = obj.value(QLatin1String("screen")).toString();
        // session.json is on-disk input this process does not control, so the
        // desktop number is range-checked here rather than trusted all the way
        // to the compositor. Anything outside a plausible desktop count is
        // treated as unknown (0), which reads as "no remembered desktop" and
        // leaves the window wherever it opens — the same outcome as a record
        // that never carried one.
        const int rawDesktop = obj.value(QLatin1String("desktop")).toInt();
        p.virtualDesktop = (rawDesktop > 0 && rawDesktop <= MAX_PLAUSIBLE_VIRTUAL_DESKTOP) ? rawDesktop : 0;
        p.activity = obj.value(QLatin1String("activity")).toString();

        const QJsonObject eng = obj.value(QLatin1String("engines")).toObject();
        for (auto it = eng.constBegin(); it != eng.constEnd(); ++it) {
            const QJsonObject so = it.value().toObject();
            EngineSlot s;
            s.state = so.value(QLatin1String("state")).toString();
            s.managed = so.value(QLatin1String("managed")).toBool(false);
            if (const QJsonValue dataVal = so.value(QLatin1String("data")); dataVal.isObject()) {
                s.data = dataVal.toObject();
            }
            for (const QJsonValue& v : so.value(QLatin1String("zoneIds")).toArray()) {
                const QString z = v.toString();
                if (!z.isEmpty()) {
                    s.zoneIds.append(z);
                }
            }
            s.order = so.value(QLatin1String("order")).toInt(-1);
            s.maximizedToEdges = so.value(QLatin1String("maximizedToEdges")).toBool(false);
            s.engineDecided = so.value(QLatin1String("engineDecided")).toBool(false);
            s.userFloat = so.value(QLatin1String("userFloat")).toBool(false);
            if (const QJsonValue unchosen = so.value(QLatin1String("unchosen")); unchosen.isBool()) {
                s.isUnchosen = unchosen.toBool();
            }
            const QJsonObject byDesktop = so.value(QLatin1String("zonesByDesktop")).toObject();
            for (auto d = byDesktop.constBegin(); d != byDesktop.constEnd(); ++d) {
                bool ok = false;
                const int desktop = d.key().toInt(&ok);
                // Desktop numbers are 1-based and bounded the same way the
                // record-level desktop above is; a key outside that range is a
                // corrupt or hand-edited file and is dropped rather than
                // resurrected as desktop 0, which no context resolves to, or
                // as a number that would mint a per-desktop store nothing
                // else ever prunes.
                if (!ok || desktop < 1 || desktop > MAX_PLAUSIBLE_VIRTUAL_DESKTOP) {
                    continue;
                }
                QStringList zones;
                for (const QJsonValue& v : d.value().toArray()) {
                    const QString z = v.toString();
                    if (!z.isEmpty()) {
                        zones.append(z);
                    }
                }
                if (!zones.isEmpty()) {
                    s.zonesByDesktop.insert(desktop, zones);
                }
            }
            for (const QJsonValue& v : so.value(QLatin1String("placeByDesktop")).toArray()) {
                const QJsonObject context = v.toObject();
                const int desktop = context.value(QLatin1String("desktop")).toInt();
                // The same bounds as for the zones above.
                if (desktop >= 1 && desktop <= MAX_PLAUSIBLE_VIRTUAL_DESKTOP) {
                    QStringList zones;
                    for (const QJsonValue& zone : context.value(QLatin1String("zones")).toArray()) {
                        if (const QString id = zone.toString(); !id.isEmpty()) {
                            zones.append(id);
                        }
                    }
                    // An older program does not tell who made a float of
                    // snapping. The user can float only a window with a zone.
                    const bool isUnchosen =
                        context.value(QLatin1String("unchosen")).toBool(it.key() == snapEngineId() && zones.isEmpty());
                    s.placeByContext.insert({desktop, context.value(QLatin1String("activity")).toString()},
                                            {context.value(QLatin1String("floats")).toBool(), zones, isUnchosen});
                }
            }
            if (!s.isEmpty()) {
                p.engines.insert(it.key(), s);
            }
        }

        const QJsonObject fg = obj.value(QLatin1String("freeGeo")).toObject();
        for (auto it = fg.constBegin(); it != fg.constEnd(); ++it) {
            const QJsonObject go = it.value().toObject();
            const QRect g(go.value(QLatin1String("x")).toInt(), go.value(QLatin1String("y")).toInt(),
                          go.value(QLatin1String("w")).toInt(), go.value(QLatin1String("h")).toInt());
            if (g.isValid()) {
                p.freeGeometryByScreen.insert(it.key(), g);
            }
        }

        for (const QJsonValue& v : obj.value(QLatin1String("waiting")).toArray()) {
            const auto places = WaitingPlaces::fromJson(v.toObject());
            const bool isKnown = places && std::ranges::any_of(p.waiting, [&places](const WaitingPlaces& other) {
                                     return other.physicalId == places->physicalId;
                                 });
            if (places && !isKnown) {
                p.waiting.append(*places);
            }
        }

        p.sequence = static_cast<quint64>(obj.value(QLatin1String("seq")).toDouble());
        return p;
    }
};

/// The REOPEN CONTRACT, which the predicates below implement: a window is
/// restored only on the KWin output it opens on. Each engine restores from
/// the window's record only when the record's screen is the opening screen,
/// or another virtual screen of the same output in that engine's mode, and
/// never pulls a window onto another output. A window whose OWN record names
/// another screen has left it: it is not restored there, and its engine
/// slots are released (WindowPlacementStore::releaseEngineSlot) so they
/// cannot read as a home later. A placement rule fires on that window only
/// for a genuine open.
///
/// pendingCrossScreenManagedRestore, the 5-argument form, answers the bare
/// question underneath: does this record carry @p engineId's slot in its
/// MANAGED state (@p managedState, snap "snapped", autotile/scrolling
/// "tiled") with a RECORDED screen other than the opening one, itself in
/// that engine's mode in the RECORD'S OWN (desktop, activity) context? A
/// same-screen record (or one with no screen) is never "cross-screen". It
/// predates the contract and no longer gates anything on its own; the
/// 6-argument form adds the contract's output and instance rules, and every
/// caller uses that one. Callers must pass a MANAGED token: float restore
/// is screen-local, so a FLOATING state never earns a pull.
///
/// A matched slot is NOT proof of current ownership. Engine slots are only
/// ever merged, never cleared on ordinary close (a window that closed tiled
/// keeps its slot, which is what login restore reads), and the record-level
/// screenId is only as fresh as the last owning engine's capture. Claimants
/// validate the verdict against LIVE state (live screen set, membership
/// after adoption) rather than trusting the record alone.
///
/// @p isEngineMode is invoked as (screenId, virtualDesktop, activity) → bool
/// and must answer whether that context resolves to @p engineId's mode;
/// callers wrap their layout-manager mode lookup (and any null-manager
/// permissiveness) in it, keeping this library free of the zones-layer mode
/// type. (The function this whole block documents is
/// pendingCrossScreenManagedRestore, declared below the two helpers that
/// follow — it needs their definitions first.)

/// Whether @p windowId carries a stable, FIFO-matchable appId — the guard
/// every cross-engine gate and claim runs before consulting the placement
/// store. A bare id (no `appId|uuid` composite, so extractAppId returns the
/// id itself) or an empty appId has no bucket: no record can match it, and
/// treating it as matchable would let a degenerate id slip past the
/// same-screen bail (empty compares unequal to every screen). Spelled once
/// here because five call sites across three engines each carried the same
/// two-term test inline, and a sixth engine would get it wrong by omission.
inline bool hasStableAppIdFor(const QString& appId, const QString& windowId)
{
    return !appId.isEmpty() && appId != windowId;
}

/// Whether a record's own (desktop, activity) context is compatible with the
/// live context an engine would INSERT it into — the guard a cross-screen
/// claim needs because the claim VERDICT is granted on the record's context
/// while the adoption keys the window by the home screen's CURRENT context.
/// Without it, a window recorded on desktop 3 is claimed onto the strip or
/// layout of whatever desktop that screen happens to show, displacing that
/// desktop's windows while KWin still has the window on its own.
///
/// The sentinels are honored rather than compared: `virtualDesktop == 0`
/// means all-desktops / sticky / unknown and an empty activity means
/// all-activities / unknown (see WindowPlacement::virtualDesktop), so those
/// records are compatible with any live context — the same
/// desktop-agnostic reading LayoutRegistry::modeForScreen gives them, which
/// is what granted the verdict in the first place. Only a CONCRETE recorded
/// context that disagrees with a concrete live one refuses.
inline bool recordContextMatchesLive(const WindowPlacement& p, int liveDesktop, const QString& liveActivity)
{
    if (p.virtualDesktop != 0 && liveDesktop != 0 && p.virtualDesktop != liveDesktop) {
        return false;
    }
    return p.activity.isEmpty() || liveActivity.isEmpty() || p.activity == liveActivity;
}

template<typename IsEngineMode>
bool pendingCrossScreenManagedRestore(const WindowPlacement& p, QLatin1String engineId, QLatin1String managedState,
                                      const QString& openingScreenId, IsEngineMode&& isEngineMode)
{
    if (p.slotFor(engineId).state != managedState) {
        return false;
    }
    if (p.screenId.isEmpty() || p.screenId == openingScreenId) {
        return false; // same screen (or unscreened): the opening context's engine owns it
    }
    return isEngineMode(p.screenId, p.virtualDesktop, p.activity);
}

/// The reopen contract over pendingCrossScreenManagedRestore. Restores happen
/// only on the opening output: a record on ANOTHER KWin output is a leave,
/// whoever it belongs to. The window's OWN record (same instance) is compared
/// at the virtual-screen level, so its own record on another virtual screen,
/// even of the same output, is a leave too. Only a FIFO record (another
/// instance of the app) on another virtual screen of the SAME output, in the
/// same mode, is pending. Callers reach this only when the opening screen is
/// in @p engineId's mode, so "the recorded screen is in that mode" is the
/// same-mode test.
template<typename IsEngineMode>
bool pendingCrossScreenManagedRestore(const WindowPlacement& p, QLatin1String engineId, QLatin1String managedState,
                                      const QString& openingWindowId, const QString& openingScreenId,
                                      IsEngineMode&& isEngineMode)
{
    if (PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, openingWindowId)) {
        return false;
    }
    if (!PhosphorIdentity::VirtualScreenId::samePhysical(p.screenId, openingScreenId)) {
        return false;
    }
    return pendingCrossScreenManagedRestore(p, engineId, managedState, openingScreenId,
                                            std::forward<IsEngineMode>(isEngineMode));
}

/// The snap specialization of the reopen contract above.
template<typename IsSnappingMode>
bool pendingCrossScreenSnapRestore(const WindowPlacement& p, const QString& openingWindowId,
                                   const QString& openingScreenId, IsSnappingMode&& isSnappingMode)
{
    return pendingCrossScreenManagedRestore(p, WindowPlacement::snapEngineId(), WindowPlacement::stateSnapped(),
                                            openingWindowId, openingScreenId,
                                            std::forward<IsSnappingMode>(isSnappingMode));
}

/// The login exception to the reopen contract (#1381). Until the first window
/// of a session takes focus, KWin opens new windows on its fallback output
/// (KDE bug 500904). An autostarted app can thus open on a monitor where it
/// has no record while its snapped record is on another one. During the login
/// phase, a FIFO record (another instance of the app) snapped on ANOTHER KWin
/// output may restore there, when that output is connected (@p isConnected)
/// and the record's context still snaps (@p isSnappingMode). The window's own
/// record never qualifies: on another screen it is a leave
/// (ownRecordLeftScreen). Callers ask only for a genuine open in the login
/// phase.
template<typename IsConnected, typename IsSnappingMode>
bool loginCrossOutputSnapRestore(const WindowPlacement& p, const QString& openingWindowId,
                                 const QString& openingScreenId, IsConnected&& isConnected,
                                 IsSnappingMode&& isSnappingMode)
{
    if (p.slotFor(WindowPlacement::snapEngineId()).state != WindowPlacement::stateSnapped()) {
        return false;
    }
    if (p.screenId.isEmpty() || openingScreenId.isEmpty()
        || PhosphorIdentity::VirtualScreenId::samePhysical(p.screenId, openingScreenId)) {
        return false;
    }
    if (PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, openingWindowId)) {
        return false;
    }
    return isConnected(p.screenId) && isSnappingMode(p.screenId, p.virtualDesktop, p.activity);
}

/// Whether a window's OWN record names a different screen than the one it is
/// opening on while some engine still holds a live slot for it: the "left its
/// screen" test of the reopen contract. Exact (virtual-screen level) compare.
/// Such a window is not restored, and every engine slot of the record is
/// released rather than left to read as a home later. A released slot is
/// already a verdict. One that still keeps places counts when the window is on
/// another monitor. A split can change the part of the monitor in the record.
inline bool ownRecordLeftScreen(const WindowPlacement& own, const QString& openingScreenId)
{
    if (own.screenId.isEmpty() || openingScreenId.isEmpty() || own.screenId == openingScreenId) {
        return false;
    }
    const bool isOnOtherMonitor = !PhosphorIdentity::VirtualScreenId::samePhysical(own.screenId, openingScreenId);
    return std::ranges::any_of(own.engines, [isOnOtherMonitor](const EngineSlot& slot) {
        return (!slot.isEmpty() && slot.state != WindowPlacement::stateReleased())
            || (isOnOtherMonitor && slot.isReleasedWithPlaces());
    });
}

} // namespace PhosphorEngine
