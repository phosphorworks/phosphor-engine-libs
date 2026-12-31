// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingconstants.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

namespace PhosphorPlacementSettings {

// The scrolling kind vocabularies and value bounds, read straight from
// ConfigDefaults. The C++ side is the single home for these numbers. The
// scrolling pages bind this map instead of re-spelling the literals in QML,
// which would otherwise duplicate the kind ints, the slider and spin ranges,
// and the preset ceiling across the C++/QML boundary.
//
// Template-authoring caps are NOT here: template editing lives in the
// editor process, whose EditorTemplateModel::scrollingConstants() carries
// its own copy of the ceilings the store enforces.
//
// The map covers both dimensions, not just widths: width kinds and their
// value bounds, the height kinds and their fixed-pixel range, the editing
// steps for each, the preset-index ceiling, and the tab indicator's numeric
// ranges and its fully-rounded corner-radius sentinel. Only the height kinds
// the QML actually keys rows off are exported. Auto and ClientDecides have no rows of their own (they are the
// fall-through when neither Fixed nor Preset matches), so exporting them would
// be unread entries.
QVariantMap scrollingConstants()
{
    return {
        {QStringLiteral("kindProportion"), ConfigDefaults::scrollingWidthKindProportion()},
        {QStringLiteral("kindFixed"), ConfigDefaults::scrollingWidthKindFixed()},
        {QStringLiteral("kindClientDecides"), ConfigDefaults::scrollingWidthKindClientDecides()},
        {QStringLiteral("proportionMin"), ConfigDefaults::scrollingDefaultColumnWidthProportionMin()},
        {QStringLiteral("proportionMax"), ConfigDefaults::scrollingDefaultColumnWidthProportionMax()},
        {QStringLiteral("fixedMin"), ConfigDefaults::scrollingDefaultColumnWidthFixedMin()},
        {QStringLiteral("fixedMax"), ConfigDefaults::scrollingDefaultColumnWidthFixedMax()},
        {QStringLiteral("fixedDefault"), ConfigDefaults::scrollingDefaultColumnWidthFixedPx()},
        {QStringLiteral("proportionStep"), ConfigDefaults::scrollingDefaultColumnWidthProportionStep()},
        {QStringLiteral("fixedStep"), ConfigDefaults::scrollingDefaultColumnWidthFixedStep()},
        // Preset kind + the schema's stored-index ceiling. The QML spins take
        // the smaller of this and the live list length, so a shrunk list can
        // never leave the spin offering an index the schema would clamp.
        {QStringLiteral("kindPreset"), ConfigDefaults::scrollingWidthKindPreset()},
        {QStringLiteral("presetIndexMax"), ConfigDefaults::scrollingPresetIndexMax()},
        {QStringLiteral("heightKindFixed"), ConfigDefaults::scrollingHeightKindFixed()},
        {QStringLiteral("heightKindPreset"), ConfigDefaults::scrollingHeightKindPreset()},
        {QStringLiteral("heightFixedMin"), ConfigDefaults::scrollingDefaultWindowHeightMin()},
        {QStringLiteral("heightFixedMax"), ConfigDefaults::scrollingDefaultWindowHeightMax()},
        {QStringLiteral("heightFixedStep"), ConfigDefaults::scrollingDefaultWindowHeightStep()},
        // Tab indicator (Scrolling.TabIndicator). Bounds and steps only. The
        // style and position VOCABULARIES are deliberately absent, because
        // both combos build their model from the options of their ConfigPage,
        // with valueRole "value", so they never read a wire value from here.
        // Exporting them would be the unread entry this function's own policy
        // note above forbids.
        //
        // The gap floor is NEGATIVE on purpose (it draws the indicator over
        // the window) and the corner-radius floor IS the "fully rounded"
        // sentinel. The page spells that one as a toggle, not as -1 in a spin
        // box, so it needs the sentinel value as well as the range.
        {QStringLiteral("tabGapMin"), ConfigDefaults::scrollingTabIndicatorGapMin()},
        {QStringLiteral("tabGapMax"), ConfigDefaults::scrollingTabIndicatorGapMax()},
        {QStringLiteral("tabWidthMin"), ConfigDefaults::scrollingTabIndicatorWidthMin()},
        {QStringLiteral("tabWidthMax"), ConfigDefaults::scrollingTabIndicatorWidthMax()},
        {QStringLiteral("tabLengthMin"), ConfigDefaults::scrollingTabIndicatorLengthProportionMin()},
        {QStringLiteral("tabLengthMax"), ConfigDefaults::scrollingTabIndicatorLengthProportionMax()},
        {QStringLiteral("tabLengthStep"), ConfigDefaults::scrollingTabIndicatorLengthProportionStep()},
        {QStringLiteral("tabGapsBetweenMin"), ConfigDefaults::scrollingTabIndicatorGapsBetweenTabsMin()},
        {QStringLiteral("tabGapsBetweenMax"), ConfigDefaults::scrollingTabIndicatorGapsBetweenTabsMax()},
        {QStringLiteral("tabCornerRadiusPill"), ConfigDefaults::scrollingTabIndicatorCornerRadiusPill()},
        {QStringLiteral("tabCornerRadiusMax"), ConfigDefaults::scrollingTabIndicatorCornerRadiusMax()},
        // The value that a page writes for "the radius of the style". The page
        // then reads the number of the style.
        {QStringLiteral("tabCornerRadiusOfStyle"), ConfigDefaults::scrollingTabIndicatorCornerRadiusOfStyle()},
    };
}

} // namespace PhosphorPlacementSettings
