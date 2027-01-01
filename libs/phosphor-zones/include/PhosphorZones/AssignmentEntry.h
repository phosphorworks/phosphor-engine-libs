// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorLayoutApi/LayoutId.h>

#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QUuid>
#include <QVariantMap>
#include <QtGlobal>

#include <optional>

namespace PhosphorZones {

/**
 * @brief Key for layout assignment (screen + desktop + activity)
 *
 * RETAINED PUBLIC API with no in-tree consumer. The daemon now stores
 * assignments as context RULES (ContextRuleBridge), and the v3 group format
 * @c fromGroupName parses is drained by a host's config migration with its
 * own parser — so nothing in this repo constructs one. It stays exported because
 * this is an installed LGPL library header whose whole point is third-party
 * linkage: the (screen, desktop, activity) tuple is still the assignment
 * identity, and removing an exported type is an ABI break for consumers we do
 * not control. Deliberately kept, not overlooked.
 */
struct LayoutAssignmentKey
{
    QString screenId; // Stable EDID-based identifier (or connector name fallback)
    int virtualDesktop = 0; // 0 = all desktops
    QString activity; // Empty = all activities

    bool operator==(const LayoutAssignmentKey& other) const
    {
        return screenId == other.screenId && virtualDesktop == other.virtualDesktop && activity == other.activity;
    }

    /**
     * @brief Parse a "<prefix><screenId>[:Desktop:N][:Activity:uuid]" group name.
     *
     * Expects suffixes in canonical order: :Desktop:N before :Activity:uuid.
     * Group names are always constructed internally in this order.
     *
     * @param groupName Full group name from the config backend.
     * @param prefix    Schema-defined prefix the caller supplies (the lib's own
     *                  wire format uses @c "Assignment:"). Passing it explicitly
     *                  keeps this header free of
     *                  any cpp-side constant dependency.
     * @return Key with populated fields; screenId is empty on parse failure.
     */
    static LayoutAssignmentKey fromGroupName(const QString& groupName, const QString& prefix)
    {
        LayoutAssignmentKey result;
        if (!groupName.startsWith(prefix))
            return result;
        QString remainder = groupName.mid(prefix.size());
        if (remainder.isEmpty())
            return result;

        constexpr QLatin1String kActivityTag(":Activity:");
        constexpr QLatin1String kDesktopTag(":Desktop:");
        int actIdx = remainder.indexOf(kActivityTag);
        if (actIdx >= 0) {
            const QString activity = remainder.mid(actIdx + kActivityTag.size());
            if (!activity.isEmpty())
                result.activity = activity;
            remainder = remainder.left(actIdx);
        }
        int deskIdx = remainder.indexOf(kDesktopTag);
        if (deskIdx >= 0) {
            bool ok = false;
            int desktop = remainder.mid(deskIdx + kDesktopTag.size()).toInt(&ok);
            if (ok && desktop > 0)
                result.virtualDesktop = desktop;
            remainder = remainder.left(deskIdx);
        }
        result.screenId = remainder;
        return result;
    }
};

inline size_t qHash(const LayoutAssignmentKey& key, size_t seed = 0)
{
    seed = ::qHash(key.screenId, seed);
    seed = ::qHash(key.virtualDesktop, seed);
    seed = ::qHash(key.activity, seed);
    return seed;
}

/// Reserved value of @ref AssignmentEntry::scrollingTemplateLayout meaning
/// "this context explicitly uses NO scrolling template", as opposed to an
/// empty field, which means "not chosen here" and inherits the configured
/// default template. See that field for why the third state exists.
///
/// A deliberately non-UUID word. Every consumer that RESOLVES the field to a
/// template parses it with QUuid::fromString, so a resolver that has not been
/// taught about the token degrades to a null UUID, which is the no-template
/// answer anyway. That safety argument covers behavior and NOT presentation:
/// a reader that displays the field without parsing shows the word itself, so
/// any new display surface has to translate it (see the ones that already do,
/// below).
///
/// Only two places may TRANSLATE it, both in LayoutRegistry: the resolver
/// (scrollingTemplateForContext), because it is the one that would otherwise
/// substitute the default, and the write choke point
/// (assignScrollingTemplate), because its UUID normalization would flatten
/// the token back to empty on the way in. Everywhere else passes it through.
///
/// The pass-through sites are not few, so treat this as the list to check
/// when the spelling changes rather than as a claim that nothing else knows
/// it: the D-Bus setter skips its UUID validation for it (a refusal, not a
/// rewrite), the purge writes it when a Scrolling context's template is
/// deleted, assignScrollingTemplate writes it for an id that does not resolve,
/// scrollingTemplateExplicitlyNone and scrollingDisplayIdForContext
/// test it, the unified layout list builds the picker's None row around it
/// and sorts on it, the daemon's UnifiedLayoutController carries it through
/// its apply and current-selection answers, the picker's apply path compares
/// against it, the daemon's scrolling signal path and the rules label
/// renderer each translate it for display, and the QML files listed on
/// @ref NoSnappingLayout hardcode the literal against this declaration —
/// the three sentinels share one spelling, so they share one QML risk list.
///
/// Only that last group is at RISK from a respelling. Every C++ site above
/// reaches the token through this constant, so they follow a change here for
/// free; they are listed because the doc is a map of who reasons about the
/// third state, not only of who would break.
inline constexpr QLatin1String NoScrollingTemplate{"none"};

/// Reserved value of @ref AssignmentEntry::snappingLayout meaning "this
/// context explicitly uses NO snapping layout", as opposed to an empty field,
/// which means "not chosen here" and falls back to the registry-wide default
/// layout. The same third state @ref NoScrollingTemplate carved out for
/// templates, for the same reason: with only empty and a UUID, a context
/// could never opt out of the default layout every cascade miss resolves to.
///
/// The same deliberately non-UUID word, with the same safety argument: every
/// consumer that RESOLVES the field parses it with QUuid::fromString, so an
/// untaught resolver degrades it to a null id — the no-layout answer anyway.
/// Only two places TRANSLATE it: the resolver (LayoutRegistry::layoutForScreen,
/// which short-circuits to nullptr BEFORE its defaultLayout() fallback) and
/// the classification choke point (@ref fromLayoutId below, whose non-UUID
/// arm passes the word through untouched — deliberate, and load-bearing:
/// normalizing it would flatten "explicitly none" back to "inherit").
/// Pass-through sites to check on a respelling: the D-Bus setAssignmentEntry
/// validator and canonicalizer skip it, the purge writes it when a Snapping
/// context's layout is deleted, the unified layout list builds the picker's
/// None row around the word and sorts on it, UnifiedLayoutController's apply
/// and display-id paths carry it, and the rules label/pill renderers translate
/// it for display.
///
/// The QML sites are the ones actually AT RISK from a respelling, because they
/// spell the literal rather than reaching this constant. All of them, for all
/// three sentinels:
///   - LayoutPickerContent          (the overlay picker's None card)
///   - MonitorStatePage             (per-screen selectors and staging)
///   - MonitorModePreviews          (the per-mode preview captions)
///   - ActionParamEditors           (the rule action's own None row)
///   - ActionListView               (that action's read-only pill)
///   - LayoutComboBox               (the shared selector's None wording)
///   - LayoutContextMenu            (Clear Default — these WRITE the word)
///   - ProfilesPage                 (the profile-diff cell)
///   - TilingAlgorithmPage          (the cleared-default guard and caption)
///   - TilingSimplePage             (the same guard on the simple page)
///   - AlgorithmPreviewCard         (the cleared-default combo caption)
/// Keep this list current: it is the only safety net for those sites, and the
/// two LayoutContextMenu occurrences are the highest-stakes of them because
/// they author the stored value rather than merely reading it.
inline constexpr QLatin1String NoSnappingLayout{"none"};

/// Reserved value of @ref AssignmentEntry::tilingAlgorithm meaning "this
/// context explicitly uses NO tiling algorithm": the context stays in
/// Autotile mode but nothing tiles there, and no engine holds a window
/// floating there either (windows keep their frames). An empty field
/// still means "not chosen here", which inherits the configured default
/// algorithm. The wire id for the state is @c "autotile:none"
/// (makeAutotileId over this word), so it rides every existing string path.
///
/// Unlike the two UUID fields there is no parse-degrade safety net — bare
/// algorithm ids are words already — so the consumers that resolve an
/// algorithm gate on the token explicitly: the daemon's updateEngineScreens
/// skips the screen (the tile engine itself never sees the word; its
/// setAlgorithm coerces unknown ids to the registry default, which is the
/// exact opposite of what the opt-out means). The D-Bus setAssignmentEntry
/// validator exempts it from the registry existence check, and the same
/// display surfaces listed on @ref NoSnappingLayout translate it.
inline constexpr QLatin1String NoTilingAlgorithm{"none"};

/**
 * @brief Explicit per-context assignment entry storing every mode's payload
 *
 * Each screen/desktop/activity context stores an explicit Mode plus all three
 * per-mode payloads: SnappingLayout (UUID), PhosphorTiles::TilingAlgorithm,
 * and ScrollingTemplateLayout (UUID). Toggling between modes only flips the
 * mode field — the other fields are preserved, eliminating the need for
 * shadow assignments.
 */
struct AssignmentEntry
{
    /// Per-context engine selection. The v4 rule store persists the WIRE
    /// STRINGS produced by `modeToWireString` ("snapping", "autotile",
    /// "scrolling") — `ContextRuleBridge::makeDisableRule` writes them
    /// and `disableRuleMode` reads them back. A consumer's legacy v3→v4
    /// config migration does still read the int side from the assignments
    /// group (`Assignment:<screen>…`, key `Mode` — NOT the `Display.*`
    /// per-mode disable-list group), so NEVER renumber existing values — a
    /// renumber would silently swap engines for v3 disable lists that
    /// haven't been migrated yet. Append new modes at the end.
    enum Mode {
        Snapping = 0,
        Autotile = 1,
        /// The niri-style scrolling engine (PhosphorEngine::ScrollEngineBase): windows
        /// form columns on an endless strip per context (horizontal or
        /// vertical, resolved per screen).
        /// `ScreenModeRouter::engineFor` hands Scrolling screens to the
        /// live ScrollEngineBase; the (Mode, Family) settings table here still
        /// drives all downstream config routing. Scrolling consumes no manual
        /// layout at all: its sizing comes from a native ScrollingTemplate
        /// (scrollingTemplateLayout below), its activeLayoutId() stays the
        /// bare "scrolling:" sentinel, and the mode lookup is the
        /// discriminator.
        Scrolling = 2
    };
    Mode mode = Snapping;
    QString snappingLayout; // UUID string of manual layout
    QString tilingAlgorithm; // e.g. "dwindle", "wide", "tall"
    /// Id of the native scrolling template (ScrollingTemplate) a Scrolling
    /// context uses for its seed blueprint, default column width and preset
    /// vocabularies. Its own UUID namespace, disjoint from manual layout ids.
    /// Deliberately its own field, never a reuse of
    /// snappingLayout: the lossless mode-toggle contract preserves the
    /// snapping choice across mode flips, and the "scrolling:" sentinel in
    /// activeLayoutId() stays payload-free (rules match on the bare
    /// sentinel). Three states, not two. A UUID names a template. EMPTY
    /// means "not chosen here", which INHERITS the configured default
    /// template. @ref NoScrollingTemplate means "explicitly none", which
    /// takes no template at all and leaves the engine on its built-in
    /// vocabularies even while a default exists.
    ///
    /// The third state is why the token exists: with only empty and a UUID,
    /// a screen could never opt out of a default someone else had set. It is
    /// a reserved word rather than a flag so it rides every existing string
    /// path (assignment JSON, the D-Bus slot setter, the rule action) with no
    /// schema change, and it is ADDITIVE: no config this project writes can
    /// contain it, so nothing needs migrating. (rules.json is hand-editable
    /// and the SetScrollingTemplate descriptor accepts any non-empty string,
    /// so a hand-written "none" was loadable before and meant the opposite —
    /// not a case for migration code, just not a claim worth overstating.)
    QString scrollingTemplateLayout;
    /// Canonical string ModeId (e.g. "snapping", "autotile", "scrolling", or a
    /// dynamically loaded mode such as "monocle"). Empty means "derive from
    /// legacy `mode`". Use @ref effectiveModeId() to read and @ref setModeId()
    /// to write so legacy `mode` stays synchronized for built-in modes.
    QString modeId = {};
    /// Per-mode payloads keyed by canonical ModeId so lossless mode switching
    /// works for any number of modes. Use @ref payloadFor() / @ref setPayload()
    /// / @ref effectivePayloads() so the legacy built-in fields stay
    /// synchronized.
    QHash<QString, QString> payloadByMode = {};

    static QString wireStringForMode(Mode m)
    {
        switch (m) {
        case Snapping:
            return QString(PhosphorLayout::ModeId::Snapping);
        case Autotile:
            return QString(PhosphorLayout::ModeId::Autotile);
        case Scrolling:
            return QString(PhosphorLayout::ModeId::Scrolling);
        }
        Q_UNREACHABLE_RETURN(QStringLiteral("invalid"));
    }

    static std::optional<Mode> modeForWireString(QStringView wire)
    {
        if (wire == PhosphorLayout::ModeId::Snapping) {
            return Snapping;
        }
        if (wire == PhosphorLayout::ModeId::Autotile) {
            return Autotile;
        }
        if (wire == PhosphorLayout::ModeId::Scrolling) {
            return Scrolling;
        }
        return std::nullopt;
    }

    /// Canonical active ModeId, honoring direct legacy mutations to @ref mode.
    QString effectiveModeId() const
    {
        if (!PhosphorLayout::ModeId::isValid(modeId)) {
            return wireStringForMode(mode);
        }
        if (const auto known = modeForWireString(modeId)) {
            if (*known != mode) {
                return wireStringForMode(mode);
            }
            return modeId;
        }
        if (mode != Snapping) {
            return wireStringForMode(mode);
        }
        return modeId;
    }

    /// Set the active mode by canonical ModeId, keeping legacy @ref mode in
    /// sync for built-in modes (custom modes leave @ref mode at Snapping).
    void setModeId(const QString& id)
    {
        if (id.isEmpty()) {
            mode = Snapping;
            modeId = QString(PhosphorLayout::ModeId::Snapping);
            return;
        }
        if (!PhosphorLayout::ModeId::isValid(id)) {
            return;
        }
        modeId = id;
        if (const auto known = modeForWireString(id)) {
            mode = *known;
        } else {
            mode = Snapping;
        }
    }

    /// Read the stored payload for @p targetModeId (empty when unset).
    QString payloadFor(const QString& targetModeId) const
    {
        if (targetModeId == PhosphorLayout::ModeId::Snapping) {
            return snappingLayout;
        }
        if (targetModeId == PhosphorLayout::ModeId::Autotile) {
            return tilingAlgorithm;
        }
        if (targetModeId == PhosphorLayout::ModeId::Scrolling) {
            return scrollingTemplateLayout;
        }
        return payloadByMode.value(targetModeId);
    }

    /// Write the payload for @p targetModeId, keeping legacy built-in fields
    /// and @ref payloadByMode synchronized.
    void setPayload(const QString& targetModeId, const QString& payload)
    {
        if (!PhosphorLayout::ModeId::isValid(targetModeId)) {
            return;
        }
        if (targetModeId == PhosphorLayout::ModeId::Snapping) {
            snappingLayout = payload;
        } else if (targetModeId == PhosphorLayout::ModeId::Autotile) {
            tilingAlgorithm = payload;
        } else if (targetModeId == PhosphorLayout::ModeId::Scrolling) {
            scrollingTemplateLayout = payload;
        }
        if (payload.isEmpty()) {
            payloadByMode.remove(targetModeId);
        } else {
            payloadByMode.insert(targetModeId, payload);
        }
    }

    /// Unified non-empty payload map combining @ref payloadByMode with the
    /// authoritative legacy fields for the three built-in modes.
    QHash<QString, QString> effectivePayloads() const
    {
        QHash<QString, QString> merged;
        for (auto it = payloadByMode.constBegin(); it != payloadByMode.constEnd(); ++it) {
            if (PhosphorLayout::ModeId::isValid(it.key()) && !it.value().isEmpty()) {
                merged.insert(it.key(), it.value());
            }
        }
        const auto syncBuiltIn = [&merged](QLatin1String key, const QString& value) {
            if (value.isEmpty()) {
                merged.remove(QString(key));
            } else {
                merged.insert(QString(key), value);
            }
        };
        syncBuiltIn(PhosphorLayout::ModeId::Snapping, snappingLayout);
        syncBuiltIn(PhosphorLayout::ModeId::Autotile, tilingAlgorithm);
        syncBuiltIn(PhosphorLayout::ModeId::Scrolling, scrollingTemplateLayout);
        return merged;
    }

    QString activeLayoutId() const
    {
        const QString activeMode = effectiveModeId();
        if (activeMode == PhosphorLayout::ModeId::Scrolling) {
            // Scrolling has no layout entity, so the id is the bare sentinel
            // "scrolling:". This is LOAD-BEARING for cascade visitors.
            return QString(PhosphorLayout::LayoutId::ScrollingId);
        }
        if (activeMode == PhosphorLayout::ModeId::Autotile) {
            return PhosphorLayout::LayoutId::makeAutotileId(tilingAlgorithm);
        }
        if (activeMode == PhosphorLayout::ModeId::Snapping) {
            return snappingLayout;
        }
        return PhosphorLayout::LayoutId::makePrefixed(activeMode, payloadFor(activeMode));
    }
    /// True when the entry carries a layout/algorithm PAYLOAD — including
    /// the reserved opt-out word, which is a stored choice, not an absence
    /// (an entry whose only content is "none" answers true here).
    /// This is NOT the cascade's visibility predicate — that is
    /// activeLayoutId() non-empty, which a payload-less Scrolling entry
    /// satisfies through the "scrolling:" sentinel while isValid() stays
    /// false. scrollingTemplateLayout is deliberately EXCLUDED: a template
    /// never feeds activeLayoutId(), so counting it would make an entry
    /// "valid" that still resolves to nothing on a Snapping/Autotile
    /// context. Kept for tests/tooling; no production caller branches on it.
    bool isValid() const
    {
        if (!snappingLayout.isEmpty() || !tilingAlgorithm.isEmpty()) {
            return true;
        }
        for (auto it = payloadByMode.constBegin(); it != payloadByMode.constEnd(); ++it) {
            if (PhosphorLayout::ModeId::isValid(it.key()) && it.key() != PhosphorLayout::ModeId::Snapping
                && it.key() != PhosphorLayout::ModeId::Autotile && it.key() != PhosphorLayout::ModeId::Scrolling
                && !it.value().isEmpty()) {
                return true;
            }
        }
        return false;
    }
    bool operator==(const AssignmentEntry& other) const
    {
        return effectiveModeId() == other.effectiveModeId() && effectivePayloads() == other.effectivePayloads();
    }

    QJsonObject toJson() const
    {
        QJsonObject obj;
        const QString activeMode = effectiveModeId();
        if (const auto builtIn = modeForWireString(activeMode)) {
            obj.insert(QLatin1String("mode"), static_cast<int>(*builtIn));
        } else {
            obj.insert(QLatin1String("modeId"), activeMode);
        }
        const QHash<QString, QString> payloads = effectivePayloads();
        bool hasCustomPayload = false;
        for (auto it = payloads.constBegin(); it != payloads.constEnd(); ++it) {
            if (!it.value().isEmpty() && !modeForWireString(it.key())) {
                hasCustomPayload = true;
                break;
            }
        }
        if (hasCustomPayload) {
            QJsonObject byMode;
            for (auto it = payloads.constBegin(); it != payloads.constEnd(); ++it) {
                if (!it.value().isEmpty()) {
                    byMode.insert(it.key(), it.value());
                }
            }
            if (!byMode.isEmpty()) {
                obj.insert(QLatin1String("payloadByMode"), byMode);
            }
        }
        if (!snappingLayout.isEmpty()) {
            obj.insert(QLatin1String("snappingLayout"), snappingLayout);
        }
        if (!tilingAlgorithm.isEmpty()) {
            obj.insert(QLatin1String("tilingAlgorithm"), tilingAlgorithm);
        }
        if (!scrollingTemplateLayout.isEmpty()) {
            obj.insert(QLatin1String("scrollingTemplateLayout"), scrollingTemplateLayout);
        }
        return obj;
    }

    static AssignmentEntry fromJson(const QJsonObject& obj)
    {
        AssignmentEntry entry;
        if (const QJsonValue modeVal = obj.value(QLatin1String("mode")); modeVal.isDouble()) {
            const int raw = modeVal.toInt(static_cast<int>(Snapping));
            if (raw == static_cast<int>(Autotile)) {
                entry.setModeId(QString(PhosphorLayout::ModeId::Autotile));
            } else if (raw == static_cast<int>(Scrolling)) {
                entry.setModeId(QString(PhosphorLayout::ModeId::Scrolling));
            } else {
                entry.setModeId(QString(PhosphorLayout::ModeId::Snapping));
            }
        } else if (modeVal.isString()) {
            const QString modeStr = modeVal.toString();
            if (PhosphorLayout::ModeId::isValid(modeStr)) {
                entry.setModeId(modeStr);
            }
        }
        if (const QJsonValue modeIdVal = obj.value(QLatin1String("modeId")); modeIdVal.isString()) {
            const QString id = modeIdVal.toString();
            if (PhosphorLayout::ModeId::isValid(id)) {
                entry.setModeId(id);
            }
        }
        if (const QJsonValue v = obj.value(QLatin1String("snappingLayout")); v.isString() && !v.toString().isEmpty()) {
            entry.setPayload(QString(PhosphorLayout::ModeId::Snapping), v.toString());
        }
        if (const QJsonValue v = obj.value(QLatin1String("tilingAlgorithm")); v.isString() && !v.toString().isEmpty()) {
            entry.setPayload(QString(PhosphorLayout::ModeId::Autotile), v.toString());
        }
        if (const QJsonValue v = obj.value(QLatin1String("scrollingTemplateLayout"));
            v.isString() && !v.toString().isEmpty()) {
            entry.setPayload(QString(PhosphorLayout::ModeId::Scrolling), v.toString());
        }
        if (const QJsonValue byModeVal = obj.value(QLatin1String("payloadByMode")); byModeVal.isObject()) {
            const QJsonObject byMode = byModeVal.toObject();
            for (auto it = byMode.constBegin(); it != byMode.constEnd(); ++it) {
                if (PhosphorLayout::ModeId::isValid(it.key()) && it.value().isString()) {
                    entry.setPayload(it.key(), it.value().toString());
                }
            }
        }
        return entry;
    }

    /** @brief Update an existing AssignmentEntry from a layoutId, preserving all other modes' payloads.
     *  Mode IS set from the layoutId type. Batch operations from settings
     *  send a single layout ID per context, and that ID determines the active mode.
     *  All non-matching mode payloads are preserved for lossless mode toggling.
     */
    static AssignmentEntry fromLayoutId(const QString& layoutId, const AssignmentEntry& existing)
    {
        AssignmentEntry entry = existing;
        if (PhosphorLayout::LayoutId::isAutotile(layoutId)) {
            entry.setModeId(QString(PhosphorLayout::ModeId::Autotile));
            entry.setPayload(QString(PhosphorLayout::ModeId::Autotile),
                             PhosphorLayout::LayoutId::extractAlgorithmId(layoutId));
        } else if (PhosphorLayout::LayoutId::isScrolling(layoutId)) {
            // The "scrolling:" sentinel carries no layout entity. Flip the
            // mode and preserve all payloads (the lossless-toggle contract).
            entry.setModeId(QString(PhosphorLayout::ModeId::Scrolling));
        } else if (PhosphorLayout::LayoutId::hasModePrefix(layoutId)
                   && !PhosphorLayout::LayoutId::isScrollingFamily(layoutId)) {
            const QString prefix = PhosphorLayout::LayoutId::prefixOf(layoutId);
            const QString payload = PhosphorLayout::LayoutId::payloadOf(layoutId);
            if (prefix == PhosphorLayout::ModeId::Snapping) {
                entry.setModeId(QString(PhosphorLayout::ModeId::Snapping));
                const QUuid parsed = QUuid::fromString(payload);
                entry.setPayload(QString(PhosphorLayout::ModeId::Snapping),
                                 parsed.isNull() ? payload : parsed.toString());
            } else {
                entry.setModeId(prefix);
                entry.setPayload(prefix, payload);
            }
        } else {
            entry.setModeId(QString(PhosphorLayout::ModeId::Snapping));
            // Normalize a UUID-shaped id to its canonical braced spelling at
            // this ONE classification choke point. Anything that is not a UUID
            // passes through untouched (including NoSnappingLayout and
            // non-sentinel "scrolling:..." impostors).
            const QUuid parsed = QUuid::fromString(layoutId);
            entry.setPayload(QString(PhosphorLayout::ModeId::Snapping), parsed.isNull() ? layoutId : parsed.toString());
        }
        return entry;
    }
    /** @brief Create a fresh AssignmentEntry from a layoutId string.
     *  Exactly the two-arg overload applied to a default-constructed entry —
     *  one classification cascade, so a new mode cannot be added to one
     *  overload and forgotten in the other. */
    static AssignmentEntry fromLayoutId(const QString& layoutId)
    {
        return fromLayoutId(layoutId, AssignmentEntry{});
    }
};

/**
 * @brief Per-context gap override resolved from rules.
 *
 * Unlike @ref AssignmentEntry (which is engine-mode/layout centric and gated
 * on a SetEngineMode action), gap overrides are independent per-property
 * window-rule actions resolved per slot. Each field is set only when a
 * matching context rule fills the corresponding gap slot, so an unset field
 * falls through to the next precedence layer (per-screen → layout → global).
 * The daemon maps a populated override into a PerScreenKeys-shaped map
 * for @c GeometryUtils::getEffectiveOuterGaps / getEffectiveInnerGap.
 */
struct ContextGapOverride
{
    std::optional<int> innerGap;
    std::optional<int> outerGap;
    std::optional<bool> usePerSideOuterGap;
    std::optional<int> outerGapTop;
    std::optional<int> outerGapBottom;
    std::optional<int> outerGapLeft;
    std::optional<int> outerGapRight;

    bool isEmpty() const
    {
        return !innerGap && !outerGap && !usePerSideOuterGap && !outerGapTop && !outerGapBottom && !outerGapLeft
            && !outerGapRight;
    }
};

/**
 * @brief Per-context overlay-property overrides resolved from window-rule actions.
 *
 * Each field is set only when a matching context rule fills the corresponding
 * overlay slot; an unset field falls through to the active layout's own value
 * (shader / style) or the global config value (appearance). Consumed daemon-side
 * by the overlay service — see @c LayoutRegistry::resolveContextOverlay.
 *
 * @c style is the @c OverlayDisplayMode int (0 = ZoneRectangles, 1 =
 * LayoutPreview); the resolver maps the wire token ("rectangles" / "preview")
 * to the int so consumers compare against the same enum the layout exposes.
 * @c shaderParams holds the overridden shader's uniform values (translated by
 * the overlay service); it is only meaningful when @c shaderId is set and is
 * empty when the rule overrides only the shader id (shader defaults apply).
 *
 * The appearance fields (colors / opacities / border dimensions / zone-number
 * visibility) layer over the global @c Snapping.Zones.* config: each is filled
 * only by its @c SetOverlay* context action, and an unset field means "use the
 * global config value" — config stays authoritative, the rule only overrides.
 * Colors are concrete (no accent sentinel). Opacities are [0, 1].
 */
struct ContextOverlayOverride
{
    std::optional<QString> shaderId;
    QVariantMap shaderParams;
    /// The named preset `shaderParams` are deltas against, resolved against
    /// `shaderId`. Empty means the params are the whole tuning. A preset
    /// belonging to another pack resolves to nothing, so the override falls
    /// back to its own params rather than rendering something unrelated.
    QString shaderPresetId;
    std::optional<int> style;
    std::optional<QColor> highlightColor;
    std::optional<QColor> inactiveColor;
    std::optional<QColor> borderColor;
    std::optional<double> activeOpacity;
    std::optional<double> inactiveOpacity;
    std::optional<int> borderWidth;
    std::optional<int> borderRadius;
    std::optional<bool> showZoneNumbers;

    bool isEmpty() const
    {
        // shaderParams is only ever populated alongside shaderId, but check it too so
        // isEmpty() stays honest if a future writer sets the map without the gate.
        return !shaderId && shaderParams.isEmpty() && shaderPresetId.isEmpty() && !style && !highlightColor
            && !inactiveColor && !borderColor && !activeOpacity && !inactiveOpacity && !borderWidth && !borderRadius
            && !showZoneNumbers;
    }
};

/**
 * @brief Per-context autotile parameter overrides resolved from context rules.
 *
 * Each field is set only when a matching context rule fills the corresponding
 * slot (SetMaxWindows / SetSplitRatio / SetMasterCount / SetInsertPosition /
 * SetOverflowBehavior / SetDragBehavior / SetAlgorithmParam); an unset field
 * means "use the config value". Consumed daemon-side: the values are layered onto
 * the per-screen autotile override map (config stays the base, the rule wins where
 * present). @c dragBehavior is consumed by the drag adaptor rather than the
 * override map. Resolved by @c LayoutRegistry::resolveContextTilingParams.
 */
struct ContextTilingParams
{
    std::optional<int> maxWindows;
    std::optional<double> splitRatio;
    std::optional<int> masterCount;
    /// The AutotileInsertPosition int (0 = End, 1 = AfterFocused, 2 = AsMaster);
    /// the resolver maps the wire token to this int so the daemon stores the same
    /// value the per-screen config store uses.
    std::optional<int> insertPosition;
    /// The AutotileOverflowBehavior int (0 = Float, 1 = Unlimited, 2 = NextScreen,
    /// 3 = NextDesktop, 4 = NextScreenThenDesktop).
    std::optional<int> overflowBehavior;
    /// The AutotileDragBehavior int (0 = Float, 1 = Reorder). Consumed by the drag
    /// adaptor (not the tile-engine override map) unlike the other params.
    std::optional<int> dragBehavior;
    /// A SetAlgorithmParam override: the target algorithm id and the custom-param
    /// values to layer over that algorithm's config. Empty target = no override.
    /// The daemon applies @c algorithmParams only when @c algorithmParamTarget is
    /// the screen's effective algorithm.
    QString algorithmParamTarget;
    QVariantMap algorithmParams;

    bool isEmpty() const
    {
        // algorithmParams is only ever populated alongside algorithmParamTarget, but
        // check it too so isEmpty() stays honest if a future writer sets it without the
        // target.
        return !maxWindows && !splitRatio && !masterCount && !insertPosition && !overflowBehavior && !dragBehavior
            && algorithmParamTarget.isEmpty() && algorithmParams.isEmpty();
    }
};

/**
 * @brief Per-context scrolling parameter overrides resolved from context rules.
 *
 * Each field is set only when a matching context rule fills the corresponding
 * slot (SetScrollDefaultColumnWidth / SetCenterFocusedColumn /
 * SetScrollDefaultColumnDisplay / SetScrollInsertPosition /
 * SetScrollDefaultWindowHeight / SetScrollStripAxis, the eight scrolling
 * behavior toggles and the focus-follows-mouse scroll cap beside them,
 * the eighteen SetTabIndicator* slots and the six
 * SetDropIndicator* slots, each documented in its own block below); an unset
 * field means "use the config value".
 * Consumed daemon-side: the values are layered onto the scrolling engine's
 * per-screen parameters (config stays the base, the rule wins where present),
 * the same way @ref ContextTilingParams is layered onto the autotile override
 * map. Resolved by @c LayoutRegistry::resolveContextScrollingParams.
 */
struct ContextScrollingParams
{
    /// Width a newly-opened column takes, as a fraction of the work area
    /// (0.05-1.0). The wire value is the fraction; the editor shows a percent.
    std::optional<double> defaultColumnWidth;
    /// When the viewport re-centers on the focused column (0 = never,
    /// 1 = always, 2 = on overflow); the resolver maps the wire token to this
    /// int so the daemon stores the same value the config store uses.
    std::optional<int> centerFocusedColumn;
    /// How a newly-opened column lays its windows out (0 = normal, 1 = tabbed).
    std::optional<int> defaultColumnDisplay;
    /// Where a fresh-opened window's column enters the strip
    /// (ScrollInsertPosition ints, right-of-active 0 … into-active-column 4).
    std::optional<int> insertPosition;
    /// Height a newly-opened window takes, as a fraction of the work-area
    /// height (0.05-1.0); the engine commits it as fixed pixels at relayout.
    std::optional<double> defaultWindowHeight;

    /// The scrolling BEHAVIOR toggles, filled by the SetScroll* actions of
    /// the same names. Most are layered onto the engine's per-screen override
    /// map exactly like the sizing fields above, where each `effective*` reader
    /// falls back to the global config value. Two are not purely engine-side:
    /// `cropStraddlers` is layered on the engine map AND pushed to the KWin
    /// effect, whose paint clip and direct-scanout gate need it, and
    /// `focusFollowsMouse` is effect-only (see its own note below).
    std::optional<bool> alwaysCenterSingleColumn;
    std::optional<bool> centerShortColumns;
    std::optional<bool> respectMinimumSize;
    std::optional<bool> cropStraddlers;
    std::optional<bool> focusNewWindows;
    std::optional<bool> smartGaps;
    std::optional<bool> dropSideLinks;
    /// EFFECT-consumed, unlike its neighbors: the daemon collects the
    /// resolved per-screen verdict into a set and pushes it to the KWin
    /// effect, which owns focus-follows-mouse entirely.
    std::optional<bool> focusFollowsMouse;
    /// The cap on the toggle above, as a FRACTION of the viewport's extent
    /// along the strip (niri's `max-scroll-amount`); 1.0 is no cap. Reaches
    /// the compositor by a channel of its own: the daemon hands the percent
    /// to the engine, which names the windows too far from the current view,
    /// and that window set is what the effect receives.
    std::optional<double> focusFollowsMouseMaxScroll;
    /// StickyWindowHandling ints (treatAsNormal 0 / restoreOnly 1 /
    /// ignoreAll 2); the resolver maps the wire token to the int the config
    /// store uses, matching centerFocusedColumn's treatment.
    std::optional<int> stickyWindowHandling;
    /// Which way the strip runs, in the Scrolling.StripAxis config INTENT
    /// space (auto 0 / horizontal 1 / vertical 2 — auto resolves from the
    /// work-area shape at relayout). Layered onto the engine's per-screen
    /// override map over the settings-channel seed, so the collapse is
    /// rule > per-screen setting > global. Not a behavior toggle: it is a
    /// geometry intent, so it sits beside the sizing fields rather than in
    /// hasBehaviourOverrides.
    std::optional<int> stripAxis;

    /// The tab indicator's overrides, niri's `tab-indicator` layout block.
    /// Split the way IScrollSettings splits the family: the GEOMETRY fields
    /// are layered onto the scrolling engine's per-screen override map, while
    /// the PAINT fields never reach that library. The daemon pushes those to
    /// the KWin effect through TilingAdaptor::setScrollTabPaintOverrides and
    /// the effect draws the indicator from them. Each is independently
    /// optional so a context rule that sets one property leaves the other
    /// seventeen alone.
    std::optional<bool> tabIndicatorEnabled;
    std::optional<bool> tabIndicatorHideWhenSingleTab;
    std::optional<bool> tabIndicatorPlaceWithinColumn;
    std::optional<int> tabIndicatorGap; ///< px; NEGATIVE draws the indicator over the window
    std::optional<int> tabIndicatorWidth; ///< px thickness
    std::optional<double> tabIndicatorLength; ///< fraction of the column extent
    std::optional<int> tabIndicatorPosition; ///< TabIndicatorPosition ints, left 0 … bottom 3
    std::optional<int> tabIndicatorStyle; ///< 0 = title chips, 1 = segment bar
    std::optional<int> tabIndicatorGapsBetweenTabs; ///< px
    std::optional<int> tabIndicatorCornerRadius; ///< px; -1 is the "fully rounded" sentinel
    std::optional<QString> tabIndicatorActiveColor;
    std::optional<QString> tabIndicatorInactiveColor;
    std::optional<QString> tabIndicatorUrgentColor;
    /// The label font, all PAINT. Empty FAMILY is a set value meaning "the
    /// system font", not an unset one, which is why the resolver stores the
    /// empty string here instead of leaving the optional disengaged. There is
    /// no size field to go with these: the painter fits the label to the pill
    /// thickness, so a stored size would never survive a paint.
    std::optional<QString> tabIndicatorFontFamily;
    std::optional<int> tabIndicatorFontWeight; ///< CSS scale, 100..900; 400 regular, 600 strong
    std::optional<bool> tabIndicatorFontItalic;
    std::optional<bool> tabIndicatorFontUnderline;
    std::optional<bool> tabIndicatorFontStrikeout;

    /// The drop indicator's overrides. ALL PAINT — unlike the tab indicator
    /// there is no geometry half, because the indicator's rect comes from the
    /// engine's own layout math and cannot be positioned independently of
    /// where the drop lands. So none of these reaches the scrolling engine's
    /// per-screen override map; they go straight to the overlay.
    std::optional<bool> dropIndicatorEnabled;
    std::optional<QString> dropIndicatorColor;
    std::optional<QString> dropIndicatorBorderColor;
    std::optional<double> dropIndicatorOpacity; ///< fill only; the border is always opaque
    std::optional<int> dropIndicatorBorderWidth; ///< px; 0 is a fill with no edge
    std::optional<int> dropIndicatorBorderRadius; ///< px; 0 is square, no sentinel

    // The three block-level aggregates below exist for isEmpty() — their
    // ONLY caller. Earlier docs claimed the daemon consulted them to skip
    // whole override blocks; it never did (it tests each optional it
    // consumes directly), so do not add such a gate on the strength of a
    // predicate existing here.

    /// True when at least one drop-indicator slot resolved.
    bool hasDropIndicatorOverrides() const
    {
        return dropIndicatorEnabled || dropIndicatorColor || dropIndicatorBorderColor || dropIndicatorOpacity
            || dropIndicatorBorderWidth || dropIndicatorBorderRadius;
    }

    /// True when at least one of the eighteen tab-indicator slots resolved.
    bool hasTabIndicatorOverrides() const
    {
        return tabIndicatorEnabled || tabIndicatorHideWhenSingleTab || tabIndicatorPlaceWithinColumn || tabIndicatorGap
            || tabIndicatorWidth || tabIndicatorLength || tabIndicatorPosition || tabIndicatorStyle
            || tabIndicatorGapsBetweenTabs || tabIndicatorCornerRadius || tabIndicatorActiveColor
            || tabIndicatorInactiveColor || tabIndicatorUrgentColor || tabIndicatorFontFamily || tabIndicatorFontWeight
            || tabIndicatorFontItalic || tabIndicatorFontUnderline || tabIndicatorFontStrikeout;
    }

    /// True when at least one of the eight behavior toggles resolved, or the
    /// scroll cap did. The cap is a percent rather than a toggle, but it is a
    /// behavior override like the rest and isEmpty() has to see it.
    bool hasBehaviourOverrides() const
    {
        return alwaysCenterSingleColumn || centerShortColumns || respectMinimumSize || cropStraddlers || focusNewWindows
            || smartGaps || dropSideLinks || stickyWindowHandling || focusFollowsMouse || focusFollowsMouseMaxScroll;
    }

    bool isEmpty() const
    {
        return !defaultColumnWidth && !centerFocusedColumn && !defaultColumnDisplay && !insertPosition
            && !defaultWindowHeight && !stripAxis && !hasTabIndicatorOverrides() && !hasDropIndicatorOverrides()
            && !hasBehaviourOverrides();
    }
};

/**
 * @brief Canonical wire-string for an @ref AssignmentEntry::Mode.
 *
 * The wire vocabulary lives next to the enum so every persister/consumer
 * (rule store via `ContextRuleBridge::makeDisableRule`, KCM debugging,
 * D-Bus enums) reads from one source of truth. Adding a new mode means
 * extending this switch and `modeFromWireString` together. NEVER rename
 * an existing token — the rule store records them verbatim and a rename
 * would orphan every persisted disable rule.
 */
inline QString modeToWireString(AssignmentEntry::Mode mode)
{
    return AssignmentEntry::wireStringForMode(mode);
}

/**
 * @brief Inverse of @ref modeToWireString.
 *
 * Returns @c std::nullopt for an unrecognized token — callers must treat
 * that as a load failure (drop the rule / use the default). NEVER coerce
 * an unknown token to a default mode: a typo would silently re-route a
 * disable rule from "this engine only" to "all engines off".
 */
inline std::optional<AssignmentEntry::Mode> modeFromWireString(const QString& wire)
{
    return AssignmentEntry::modeForWireString(wire);
}

/**
 * @brief Iteration order for every @ref AssignmentEntry::Mode value.
 *
 * The order doubles as the UI tab order (Snapping first, Autotile second,
 * Scrolling last). Returns a `QList<Mode>` so range-for over modes is a
 * one-liner — a consumer's bulk save/reset paths and its settings-page
 * builders loop over this instead of hand-coding the {Snapping, Autotile, ...}
 * pair literally. Adding a Mode in the enum and extending this list is all that
 * is required to fan out every (Mode, Family)-keyed routine.
 */
inline QList<AssignmentEntry::Mode> allModes()
{
    return {AssignmentEntry::Snapping, AssignmentEntry::Autotile, AssignmentEntry::Scrolling};
}

} // namespace PhosphorZones
