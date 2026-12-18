// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The two UNCACHED per-engine context parameter resolvers for LayoutRegistry:
// resolveContextTilingParams (autotile) and resolveContextScrollingParams
// (the scrolling strip, its tab / drop indicators and its behavior toggles).
// Split out of layoutregistry_contextresolve.cpp on the natural seam: that file
// answers the CACHED, mode-agnostic cascade questions (assignment, gaps, lock,
// default assignment, OSD, overlay), while these two answer a single engine's
// parameter block. They run off screen / layout changes rather than the
// per-cursor hot path, which is why they can stamp the active layout onto their
// query without folding it into any cache key.
//
// The rule-shape guards are shared with the cascade resolvers: see
// layoutregistry_contextresolve.cpp for the polarity rationale behind the
// structural field exclusions and the slot-carrying admit gate, and
// layoutregistry_assignments.cpp for the resolution-model overview.

#include <PhosphorZones/LayoutRegistry.h>

#include "layoutregistry_rulehelpers_p.h"

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/WindowQuery.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionSlots.h>

#include <QJsonValue>
#include <QSet>

#include <optional>

namespace PhosphorZones {

namespace PWR = PhosphorRules;

using namespace RuleHelpers;

namespace {

/// True if @p s is one of the three hex shapes PhosphorRules' `hasHexColor`
/// admits: `#RGB`, `#RRGGBB` or `#AARRGGBB`. Kept as a local shape test rather
/// than `QColor::isValidColorName`, which is wider (SVG keywords, and the
/// longer `#RRRGGGBBB` forms) and would let "transparent" through to a QML
/// `color` property as an invisible indicator.
bool isHexColorString(const QString& s)
{
    if ((s.size() != 4 && s.size() != 7 && s.size() != 9) || s.at(0) != QLatin1Char('#')) {
        return false;
    }
    for (int i = 1; i < s.size(); ++i) {
        const QChar c = s.at(i);
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
            || (c >= QLatin1Char('a') && c <= QLatin1Char('f')) || (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
        if (!hex) {
            return false;
        }
    }
    return true;
}

} // namespace

ContextTilingParams LayoutRegistry::resolveContextTilingParams(const QString& screenId, int virtualDesktop,
                                                               const QString& activity) const
{
    // Per-slot read (mirrors resolveContextGaps), but NOT cached: this runs on
    // screen / layout changes via the daemon's updateEngineScreens, not the hot
    // per-cursor path. Being uncached lets us stamp the active layout AND the
    // screen shape onto the query without folding either into a cache key
    // (no cached entry to go stale). Safe from recursion: rulesVisibleActiveLayoutId
    // routes through resolveAssignmentEntry, which never calls this resolver.
    // Mode IS stamped (same rationale as resolveContextScrollingParams): the
    // resolver only runs for autotile screens, and a user rule pinning
    // `Mode Equals "tiling"` alongside a tiling-param action would silently
    // never fire against an unstamped query.
    // The shape is read once and serves both the query stamp and the active
    // layout's own resolve, so the two cannot describe different readings.
    const ScreenShape shape = screenShape(screenId);
    PWR::WindowQuery query =
        makeContextQuery(screenId, virtualDesktop, activity, QString(PhosphorEngineRules::ModeToken::Tiling));
    applyScreenShape(query, shape);
    stampColorScheme(query);
    query.registeredValues.insert(PhosphorEngineRules::MatchField::ActiveLayout,
                                  rulesVisibleActiveLayoutId(screenId, virtualDesktop, activity, shape,
                                                             tiledWindowCount(screenId, virtualDesktop, activity)));
    // Filtered resolve, but with NO managed catch-all exclusion (unlike
    // resolveContextGaps'): the baseline rule carries only gap/default slots,
    // never tiling params, so there is no catch-all to exclude here. The
    // slot-carrying gate below is resolveContextGaps' though, and load-bearing
    // for the same reason: the walk STOPS at the first admitted rule carrying
    // an in-scope terminal action (Exclude), so admitting a rule that fills
    // none of these slots lets a higher-priority context Exclude drop every
    // tiling-param override below it.
    static const QSet<QString> tilingSlots = {
        QString(PhosphorEngineRules::ActionSlot::MaxWindows),
        QString(PhosphorEngineRules::ActionSlot::SplitRatio),
        QString(PhosphorEngineRules::ActionSlot::MasterCount),
        QString(PhosphorEngineRules::ActionSlot::InsertPosition),
        QString(PhosphorEngineRules::ActionSlot::OverflowBehavior),
        QString(PhosphorEngineRules::ActionSlot::DragBehavior),
        QString(PhosphorEngineRules::ActionSlot::AlgorithmParams),
    };
    const PWR::ActionRegistry& registry = PWR::ActionRegistry::instance();
    // Read off the query the shape was stamped onto above, so the guard and the
    // evaluation see the one reading.
    const QSet<PWR::Field> unknownShape = unknownScreenShapeFields(query);
    const PWR::ResolvedActions resolved =
        m_evaluator->resolveFiltered(query, [&registry, &unknownShape](const PWR::Rule& r) {
            // TiledWindowCount is not stamped here either, and an absent field
            // makes a leaf false, so a negated leaf on it would match every
            // context. Mode IS stamped above, so it stays admitted. Window-sourced
            // fields and unknown screen-shape fields carry the negation-scoped
            // guard (positive leaves stay inert by design; a `none{}` leaf
            // inverts on absence).
            if (r.match.referencesAnyField({PhosphorEngineRules::MatchField::TiledWindowCount})
                || r.match.negatesAnyField(PWR::windowSourcedFields())
                || negatesUnknownScreenShape(r.match, unknownShape)) {
                return false;
            }
            for (const PWR::RuleAction& a : r.actions) {
                if (tilingSlots.contains(registry.slotFor(a))) {
                    return true;
                }
            }
            return false;
        });

    ContextTilingParams params;
    // No defense-in-depth clamps here, unlike the scrolling resolver's
    // width bound: the tile engine re-clamps every one of these on
    // consumption (maxWindows/masterCount floors, split-ratio bounds), so a
    // second clamp would only duplicate its policy. The scrolling width is
    // clamped at THIS layer because the strip consumes it raw.
    // Type-gated reads, the REJECT AND FALL THROUGH policy the scrolling twin's
    // readFraction applies: a hand-edited rules.json carrying a string (or no)
    // Value would read back 0 and APPLY an override the user never wrote (a
    // maxWindows of 0, a split ratio of 0.0), which is the opposite of falling
    // through to the configured value. And qRound(toDouble()) for the ints, not
    // toInt(): QJsonValue::toInt() returns its default for a non-whole number,
    // so a `"value": 3.5` would resolve 0 rather than 3 (the same trap the gap
    // resolver's readInt documents).
    // Reject-and-fall-through on both the type AND the integrality, matching
    // what the descriptors themselves enforce: SetMaxWindows and SetMasterCount
    // both refuse a non-integral payload rather than truncating it, so a
    // resolver that rounded here would resolve a count the validator would
    // never have admitted. QJsonValue::toInt()'s zero default is the thing
    // being avoided — an unset slot must read as "config wins", never as 0.
    const auto readParamInt = [&resolved](QLatin1StringView slot, std::optional<int>& out) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        if (!v.isDouble()) {
            return;
        }
        const double d = v.toDouble();
        if (static_cast<double>(static_cast<int>(d)) != d) {
            return;
        }
        out = static_cast<int>(d);
    };
    readParamInt(PhosphorEngineRules::ActionSlot::MaxWindows, params.maxWindows);
    readParamInt(PhosphorEngineRules::ActionSlot::MasterCount, params.masterCount);
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::SplitRatio))) {
        if (const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value); v.isDouble()) {
            params.splitRatio = v.toDouble();
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::InsertPosition))) {
        // Wire token → AutotileInsertPosition int (End 0 / AfterFocused 1 / AsMaster 2),
        // the same value the per-screen config store holds.
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::InsertPositionToken::End) {
            params.insertPosition = 0;
        } else if (token == PhosphorEngineRules::InsertPositionToken::AfterFocused) {
            params.insertPosition = 1;
        } else if (token == PhosphorEngineRules::InsertPositionToken::AsMaster) {
            params.insertPosition = 2;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::OverflowBehavior))) {
        // Wire token → AutotileOverflowBehavior int (Float 0 / Unlimited 1 /
        // NextScreen 2 / NextDesktop 3 / NextScreenThenDesktop 4).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::OverflowBehaviorToken::Float) {
            params.overflowBehavior = 0;
        } else if (token == PhosphorEngineRules::OverflowBehaviorToken::Unlimited) {
            params.overflowBehavior = 1;
        } else if (token == PhosphorEngineRules::OverflowBehaviorToken::NextScreen) {
            params.overflowBehavior = 2;
        } else if (token == PhosphorEngineRules::OverflowBehaviorToken::NextDesktop) {
            params.overflowBehavior = 3;
        } else if (token == PhosphorEngineRules::OverflowBehaviorToken::NextScreenThenDesktop) {
            params.overflowBehavior = 4;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::DragBehavior))) {
        // Wire token → AutotileDragBehavior int (Float 0 / Reorder 1).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::DragBehaviorToken::Float) {
            params.dragBehavior = 0;
        } else if (token == PhosphorEngineRules::DragBehaviorToken::Reorder) {
            params.dragBehavior = 1;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::AlgorithmParams))) {
        // Target algorithm token + free-form custom-param blob (mirrors the
        // overlay shader-uniform override). The daemon applies the params only
        // when the target matches the screen's effective algorithm.
        params.algorithmParamTarget = action->params.value(PhosphorEngineRules::ActionParam::Algorithm).toString();
        params.algorithmParams =
            action->params.value(PhosphorEngineRules::ActionParam::Params).toObject().toVariantMap();
    }
    return params;
}

ContextScrollingParams LayoutRegistry::resolveContextScrollingParams(const QString& screenId, int virtualDesktop,
                                                                     const QString& activity) const
{
    // Per-slot read, uncached for the same reasons resolveContextTilingParams is:
    // it runs on screen / layout changes rather than the hot per-cursor path, which
    // lets the query carry the active layout and the screen shape without
    // folding either into a cache key.
    // PhosphorEngineRules::MatchField::Mode IS stamped: this resolver only runs for screens the
    // cascade already put in Scrolling mode, so the stamp costs nothing —
    // but a user rule that pins `Mode Equals "scrolling"` alongside a
    // scroll-param action (a redundant-but-legal spelling) would silently
    // never fire against an unstamped query.
    const ScreenShape shape = screenShape(screenId);
    PWR::WindowQuery query =
        makeContextQuery(screenId, virtualDesktop, activity, QString(PhosphorEngineRules::ModeToken::Scrolling));
    applyScreenShape(query, shape);
    stampColorScheme(query);
    query.registeredValues.insert(PhosphorEngineRules::MatchField::ActiveLayout,
                                  rulesVisibleActiveLayoutId(screenId, virtualDesktop, activity, shape,
                                                             tiledWindowCount(screenId, virtualDesktop, activity)));
    // Filtered resolve with no managed catch-all exclusion: same baseline-slot
    // rationale as the tiling-param resolver above. The slot-carrying gate is
    // the same one too, and load-bearing for the same reason: the walk STOPS at
    // the first admitted rule carrying an in-scope terminal action (Exclude),
    // so a rule filling none of these slots must never be admitted.
    static const QSet<QString> scrollingSlots = {
        QString(PhosphorEngineRules::ActionSlot::ScrollDefaultColumnWidth),
        QString(PhosphorEngineRules::ActionSlot::CenterFocusedColumn),
        QString(PhosphorEngineRules::ActionSlot::ScrollDefaultColumnDisplay),
        QString(PhosphorEngineRules::ActionSlot::ScrollInsertPosition),
        QString(PhosphorEngineRules::ActionSlot::ScrollDefaultWindowHeight),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorEnabled),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorHideWhenSingleTab),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorPlaceWithinColumn),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorGap),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorWidth),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorGapsBetweenTabs),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorCornerRadius),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorActiveColor),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorInactiveColor),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorUrgentColor),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorLength),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorStyle),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorPosition),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorFontFamily),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorFontWeight),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorFontItalic),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorFontUnderline),
        QString(PhosphorEngineRules::ActionSlot::TabIndicatorFontStrikeout),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorEnabled),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorColor),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorBorderColor),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorBorderWidth),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorBorderRadius),
        QString(PhosphorEngineRules::ActionSlot::DropIndicatorOpacity),
        QString(PhosphorEngineRules::ActionSlot::ScrollAlwaysCenterSingleColumn),
        QString(PhosphorEngineRules::ActionSlot::ScrollCenterShortColumns),
        QString(PhosphorEngineRules::ActionSlot::ScrollRespectMinimumSize),
        QString(PhosphorEngineRules::ActionSlot::ScrollCropStraddlers),
        QString(PhosphorEngineRules::ActionSlot::ScrollFocusNewWindows),
        QString(PhosphorEngineRules::ActionSlot::ScrollSmartGaps),
        QString(PhosphorEngineRules::ActionSlot::ScrollDropSideLinks),
        QString(PhosphorEngineRules::ActionSlot::ScrollFocusFollowsMouse),
        QString(PhosphorEngineRules::ActionSlot::ScrollFocusFollowsMouseMaxScroll),
        QString(PhosphorEngineRules::ActionSlot::ScrollStickyWindowHandling),
        QString(PhosphorEngineRules::ActionSlot::ScrollStripAxis),
    };
    const PWR::ActionRegistry& registry = PWR::ActionRegistry::instance();
    const QSet<PWR::Field> unknownShape = unknownScreenShapeFields(query);
    const PWR::ResolvedActions resolved =
        m_evaluator->resolveFiltered(query, [&registry, &unknownShape](const PWR::Rule& r) {
            // TiledWindowCount is not stamped here, and an absent field makes a
            // leaf false, so a negated leaf on it would match every context. Mode
            // IS stamped above, so it stays admitted. Window-sourced fields and
            // unknown screen-shape fields carry the negation-scoped guard, same as
            // the tiling-param twin.
            if (r.match.referencesAnyField({PhosphorEngineRules::MatchField::TiledWindowCount})
                || r.match.negatesAnyField(PWR::windowSourcedFields())
                || negatesUnknownScreenShape(r.match, unknownShape)) {
                return false;
            }
            for (const PWR::RuleAction& a : r.actions) {
                if (scrollingSlots.contains(registry.slotFor(a))) {
                    return true;
                }
            }
            return false;
        });

    ContextScrollingParams params;
    // Defense in depth for the two fraction slots (the descriptor validator
    // already rejects out-of-range payloads at load). The policy is REJECT AND
    // FALL THROUGH, not clamp, matching the open path in
    // WindowTrackingAdaptor::scrollOpenRuleParams: a hand-edited rules.json
    // carrying a non-numeric Value would toDouble() to 0.0 and CLAMP UP to the
    // 5% minimum, and a 50.0 would saturate to full width — both of them
    // applying an override the user never wrote. Left unset, the field falls
    // through to the configured default instead. The bounds are the installed
    // PhosphorRules constants, the same pair the descriptor validator checks —
    // which is why the bounds are per call rather than baked in: the tab
    // indicator's length and the drop indicator's opacity are read through this
    // same helper further down against their own descriptors' pairs. The two
    // column fractions share one pair: it is named for column WIDTH but bounds
    // the window HEIGHT fraction too (see the Min/MaxColumnWidthRatio doc).
    const auto readFraction = [&resolved](QLatin1StringView slot, std::optional<double>& out, double lo, double hi) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        const double fraction = v.toDouble();
        if (v.isDouble() && fraction >= lo && fraction <= hi) {
            out = fraction;
        }
    };
    readFraction(PhosphorEngineRules::ActionSlot::ScrollDefaultColumnWidth, params.defaultColumnWidth,
                 PhosphorEngineRules::MinColumnWidthRatio, PhosphorEngineRules::MaxColumnWidthRatio);
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::CenterFocusedColumn))) {
        // Wire token → the centering int (never 0 / always 1 / on overflow 2), the
        // same value the config store holds.
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::CenterFocusedColumnToken::Never) {
            params.centerFocusedColumn = 0;
        } else if (token == PhosphorEngineRules::CenterFocusedColumnToken::Always) {
            params.centerFocusedColumn = 1;
        } else if (token == PhosphorEngineRules::CenterFocusedColumnToken::OnOverflow) {
            params.centerFocusedColumn = 2;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::ScrollDefaultColumnDisplay))) {
        // Wire token → the column display int (normal 0 / tabbed 1).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::ColumnDisplayToken::Normal) {
            params.defaultColumnDisplay = 0;
        } else if (token == PhosphorEngineRules::ColumnDisplayToken::Tabbed) {
            params.defaultColumnDisplay = 1;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::ScrollInsertPosition))) {
        // Wire token → the ScrollInsertPosition int the engine consumes.
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::ScrollInsertPositionToken::RightOfActive) {
            params.insertPosition = 0;
        } else if (token == PhosphorEngineRules::ScrollInsertPositionToken::LeftOfActive) {
            params.insertPosition = 1;
        } else if (token == PhosphorEngineRules::ScrollInsertPositionToken::First) {
            params.insertPosition = 2;
        } else if (token == PhosphorEngineRules::ScrollInsertPositionToken::Last) {
            params.insertPosition = 3;
        } else if (token == PhosphorEngineRules::ScrollInsertPositionToken::IntoActiveColumn) {
            params.insertPosition = 4;
        }
    }
    readFraction(PhosphorEngineRules::ActionSlot::ScrollDefaultWindowHeight, params.defaultWindowHeight,
                 PhosphorEngineRules::MinColumnWidthRatio, PhosphorEngineRules::MaxColumnWidthRatio);

    // ── tab indicator (niri's `tab-indicator` layout block) ──
    // Same REJECT AND FALL THROUGH policy as readFraction above: a hand-edited
    // rules.json carrying the wrong JSON type must leave the field unset so it
    // falls through to the configured value, never coerce to 0 and apply an
    // override the user did not write. The descriptor validators already
    // reject these at load; this is the defense in depth for what bypasses
    // them.
    const auto readBool = [&resolved](QLatin1StringView slot, std::optional<bool>& out) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        if (v.isBool()) {
            out = v.toBool();
        }
    };
    // Bounds are the descriptors' own, so a value the validator accepts is a
    // value this resolver accepts.
    const auto readInt = [&resolved](QLatin1StringView slot, std::optional<int>& out, double lo, double hi) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        const double d = v.toDouble();
        if (v.isDouble() && d >= lo && d <= hi) {
            out = qRound(d);
        }
    };
    // Free-string slots. Stores an EMPTY string rather than treating it as
    // unset, matching the descriptor's hasStringAllowingEmpty: for the label's
    // font family, empty is the user asking for the system font, and is the
    // only way a rule walks one screen back to the default after a global
    // family was picked. Do not "tidy" this into an isEmpty() guard.
    const auto readString = [&resolved](QLatin1StringView slot, std::optional<QString>& out) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        if (v.isString()) {
            out = v.toString();
        }
    };
    const auto readColor = [&resolved](QLatin1StringView slot, std::optional<QString>& out) {
        const auto action = resolved.slot(QString(slot));
        if (!action) {
            return;
        }
        const QJsonValue v = action->params.value(PhosphorEngineRules::ActionParam::Value);
        // Hex shapes only, matching the descriptors' hasHexColor exactly.
        // This helper passes the string through verbatim to a QML `color`
        // property, so a store that bypassed the loader's validation must not
        // get its string through here either. Deliberately NOT
        // QColor::isValidColorName, which is WIDER than the descriptor: it
        // also admits SVG keywords, and "transparent" would reach the overlay
        // as a fully invisible indicator while every setting reported it on.
        if (v.isString() && isHexColorString(v.toString())) {
            out = v.toString();
        }
    };

    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorEnabled, params.tabIndicatorEnabled);
    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorHideWhenSingleTab, params.tabIndicatorHideWhenSingleTab);
    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorPlaceWithinColumn, params.tabIndicatorPlaceWithinColumn);
    readInt(PhosphorEngineRules::ActionSlot::TabIndicatorGap, params.tabIndicatorGap,
            PhosphorEngineRules::MinTabIndicatorGap, PhosphorEngineRules::MaxTabIndicatorGap);
    readInt(PhosphorEngineRules::ActionSlot::TabIndicatorWidth, params.tabIndicatorWidth,
            PhosphorEngineRules::MinTabIndicatorWidth, PhosphorEngineRules::MaxTabIndicatorWidth);
    readInt(PhosphorEngineRules::ActionSlot::TabIndicatorGapsBetweenTabs, params.tabIndicatorGapsBetweenTabs, 0,
            PhosphorEngineRules::MaxTabIndicatorGap);
    readInt(PhosphorEngineRules::ActionSlot::TabIndicatorCornerRadius, params.tabIndicatorCornerRadius,
            PhosphorEngineRules::TabIndicatorCornerRadiusPill, PhosphorEngineRules::MaxTabIndicatorCornerRadius);
    readColor(PhosphorEngineRules::ActionSlot::TabIndicatorActiveColor, params.tabIndicatorActiveColor);
    readColor(PhosphorEngineRules::ActionSlot::TabIndicatorInactiveColor, params.tabIndicatorInactiveColor);
    readColor(PhosphorEngineRules::ActionSlot::TabIndicatorUrgentColor, params.tabIndicatorUrgentColor);
    // The label font. No size slot to read: the painter fits the label to the
    // pill thickness, so there is nothing for a size to change.
    readString(PhosphorEngineRules::ActionSlot::TabIndicatorFontFamily, params.tabIndicatorFontFamily);
    readInt(PhosphorEngineRules::ActionSlot::TabIndicatorFontWeight, params.tabIndicatorFontWeight,
            PhosphorEngineRules::MinTabIndicatorFontWeight, PhosphorEngineRules::MaxTabIndicatorFontWeight);
    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorFontItalic, params.tabIndicatorFontItalic);
    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorFontUnderline, params.tabIndicatorFontUnderline);
    readBool(PhosphorEngineRules::ActionSlot::TabIndicatorFontStrikeout, params.tabIndicatorFontStrikeout);

    // Drop indicator. Same per-property cascade as the tab indicator above, so
    // a theme rule can set the colors while a separate rule turns it off.
    readBool(PhosphorEngineRules::ActionSlot::DropIndicatorEnabled, params.dropIndicatorEnabled);
    readColor(PhosphorEngineRules::ActionSlot::DropIndicatorColor, params.dropIndicatorColor);
    readColor(PhosphorEngineRules::ActionSlot::DropIndicatorBorderColor, params.dropIndicatorBorderColor);
    readInt(PhosphorEngineRules::ActionSlot::DropIndicatorBorderWidth, params.dropIndicatorBorderWidth,
            PhosphorEngineRules::MinDropIndicatorBorderWidth, PhosphorEngineRules::MaxDropIndicatorBorderWidth);
    readInt(PhosphorEngineRules::ActionSlot::DropIndicatorBorderRadius, params.dropIndicatorBorderRadius,
            PhosphorEngineRules::MinDropIndicatorBorderRadius, PhosphorEngineRules::MaxDropIndicatorBorderRadius);
    // Fractions, not ints, so they go through readFraction with their own
    // descriptors' bounds — the same pair the validator checks, so a
    // hand-edited rule cannot smuggle an out-of-range value past the authoring
    // UI.
    readFraction(PhosphorEngineRules::ActionSlot::DropIndicatorOpacity, params.dropIndicatorOpacity,
                 PhosphorEngineRules::MinDropIndicatorOpacity, PhosphorEngineRules::MaxDropIndicatorOpacity);
    readFraction(PhosphorEngineRules::ActionSlot::TabIndicatorLength, params.tabIndicatorLength,
                 PhosphorEngineRules::MinTabIndicatorLengthRatio, PhosphorEngineRules::MaxTabIndicatorLengthRatio);
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::TabIndicatorStyle))) {
        // Wire token → the style int (chips 0 / bar 1).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::TabIndicatorStyleToken::Chips) {
            params.tabIndicatorStyle = 0;
        } else if (token == PhosphorEngineRules::TabIndicatorStyleToken::Bar) {
            params.tabIndicatorStyle = 1;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::TabIndicatorPosition))) {
        // Wire token → TabIndicatorPosition (left 0 / right 1 / top 2 / bottom 3).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::TabIndicatorPositionToken::Left) {
            params.tabIndicatorPosition = 0;
        } else if (token == PhosphorEngineRules::TabIndicatorPositionToken::Right) {
            params.tabIndicatorPosition = 1;
        } else if (token == PhosphorEngineRules::TabIndicatorPositionToken::Top) {
            params.tabIndicatorPosition = 2;
        } else if (token == PhosphorEngineRules::TabIndicatorPositionToken::Bottom) {
            params.tabIndicatorPosition = 3;
        }
    }

    // ── scrolling behavior toggles ──
    // Read last so they share readBool's reject-and-fall-through policy: a
    // hand-edited non-bool leaves the field unset and the engine keeps its
    // configured value, rather than coercing to false and silently disabling
    // a behavior the user never turned off.
    readBool(PhosphorEngineRules::ActionSlot::ScrollAlwaysCenterSingleColumn, params.alwaysCenterSingleColumn);
    readBool(PhosphorEngineRules::ActionSlot::ScrollCenterShortColumns, params.centerShortColumns);
    readBool(PhosphorEngineRules::ActionSlot::ScrollRespectMinimumSize, params.respectMinimumSize);
    readBool(PhosphorEngineRules::ActionSlot::ScrollCropStraddlers, params.cropStraddlers);
    readBool(PhosphorEngineRules::ActionSlot::ScrollFocusNewWindows, params.focusNewWindows);
    readBool(PhosphorEngineRules::ActionSlot::ScrollSmartGaps, params.smartGaps);
    readBool(PhosphorEngineRules::ActionSlot::ScrollDropSideLinks, params.dropSideLinks);
    readBool(PhosphorEngineRules::ActionSlot::ScrollFocusFollowsMouse, params.focusFollowsMouse);
    readFraction(PhosphorEngineRules::ActionSlot::ScrollFocusFollowsMouseMaxScroll, params.focusFollowsMouseMaxScroll,
                 PhosphorEngineRules::MinFocusFollowsMouseMaxScrollRatio,
                 PhosphorEngineRules::MaxFocusFollowsMouseMaxScrollRatio);
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::ScrollStickyWindowHandling))) {
        // Wire token → the StickyWindowHandling int the config store holds
        // (treatAsNormal 0 / restoreOnly 1 / ignoreAll 2).
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::StickyWindowHandlingToken::TreatAsNormal) {
            params.stickyWindowHandling = 0;
        } else if (token == PhosphorEngineRules::StickyWindowHandlingToken::RestoreOnly) {
            params.stickyWindowHandling = 1;
        } else if (token == PhosphorEngineRules::StickyWindowHandlingToken::IgnoreAll) {
            params.stickyWindowHandling = 2;
        }
    }
    if (const auto action = resolved.slot(QString(PhosphorEngineRules::ActionSlot::ScrollStripAxis))) {
        // Wire token → the Scrolling.StripAxis config int (auto 0 /
        // horizontal 1 / vertical 2). Same closed-vocabulary fall-through as
        // its neighbors: an unrecognized token leaves the field unset.
        const QString token = action->params.value(PhosphorEngineRules::ActionParam::Value).toString();
        if (token == PhosphorEngineRules::StripAxisToken::Auto) {
            params.stripAxis = 0;
        } else if (token == PhosphorEngineRules::StripAxisToken::Horizontal) {
            params.stripAxis = 1;
        } else if (token == PhosphorEngineRules::StripAxisToken::Vertical) {
            params.stripAxis = 2;
        }
    }
    return params;
}

} // namespace PhosphorZones
