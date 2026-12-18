// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingsvaluelabels.h"
#include "placementsettingsnamespace.h"

#include "placementi18n.h"
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigKeys.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <QHash>
#include <QVariantMap>

namespace PhosphorPlacementSettings {
namespace SettingsValueLabels {

namespace {

using CD = ConfigDefaults;

/// (group, key) joined for hash lookup. The separator is a character no group
/// or key contains, so a joined pair cannot collide with a differently-split
/// one ("A.B" + "C" must not equal "A" + "B.C").
QString pairKey(const QString& group, const QString& key)
{
    return group + QLatin1Char('\x1f') + key;
}

/// Labels for every declared choice, keyed (group, key) then token.
///
/// Built once. The strings go through PlacementI18n::tr at build time rather
/// than being stored untranslated, which is why this is a function-local static
/// rather than a namespace-scope table: it must not run before the translator
/// is installed.
const QHash<QString, QHash<QString, QString>>& enumLabelTable()
{
    static const QHash<QString, QHash<QString, QString>> table = [] {
        QHash<QString, QHash<QString, QString>> t;

        // ── Audio: token-valued keys ─────────────────────────────────────────
        // (The host labels its own token keys: see the extension's enumLabels
        // at the end.)
        t.insert(pairKey(CD::shadersAudioGroup(), CD::channelModeKey()),
                 {
                     {QStringLiteral("stereo"), PlacementI18n::tr("Stereo")},
                     {QStringLiteral("mono-average"), PlacementI18n::tr("Mono (average)")},
                     {QStringLiteral("mono-left"), PlacementI18n::tr("Mono (left)")},
                     {QStringLiteral("mono-right"), PlacementI18n::tr("Mono (right)")},
                 });
        // Ten legal tokens, of which the picker offers three. The rest are
        // reachable only by hand-editing the config, so naming them here is the
        // only way a reader ever sees what they mean.
        t.insert(pairKey(CD::shadersAudioGroup(), CD::inputMethodKey()),
                 {
                     {QStringLiteral("auto"), PlacementI18n::tr("Automatic")},
                     {QStringLiteral("pipewire"), PlacementI18n::tr("PipeWire")},
                     {QStringLiteral("pulse"), PlacementI18n::tr("PulseAudio")},
                     {QStringLiteral("alsa"), PlacementI18n::tr("ALSA")},
                     {QStringLiteral("jack"), PlacementI18n::tr("JACK")},
                     {QStringLiteral("sndio"), PlacementI18n::tr("sndio")},
                     {QStringLiteral("oss"), PlacementI18n::tr("OSS")},
                     {QStringLiteral("portaudio"), PlacementI18n::tr("PortAudio")},
                     {QStringLiteral("fifo"), PlacementI18n::tr("FIFO")},
                     {QStringLiteral("shmem"), PlacementI18n::tr("Shared memory")},
                 });

        // ── Window appearance: the three scopes share one token set ──────────
        const QHash<QString, QString> scopeLabels{
            {QStringLiteral("tiled"), PlacementI18n::tr("Tiled and snapped windows")},
            {QStringLiteral("normal"), PlacementI18n::tr("All normal windows")},
            {QStringLiteral("all"), PlacementI18n::tr("All windows")},
        };
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::borderScopeKey()), scopeLabels);
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::titleBarScopeKey()), scopeLabels);
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::opacityTintScopeKey()), scopeLabels);

        // ── Snapping overlay ────────────────────────────────────────────────
        t.insert(
            pairKey(CD::snappingEffectsGroup(), CD::osdStyleKey()),
            {
                {QStringLiteral("none"), PlacementI18n::tr("None", "@item:inlistbox OSD style, show no OSD at all")},
                {QStringLiteral("text"), PlacementI18n::tr("Text only")},
                {QStringLiteral("preview"), PlacementI18n::tr("Visual preview")},
            });
        t.insert(pairKey(CD::snappingEffectsGroup(), CD::overlayDisplayModeKey()),
                 {
                     {QStringLiteral("zoneRectangles"), PlacementI18n::tr("Full zone highlight")},
                     {QStringLiteral("layoutPreview"), PlacementI18n::tr("Compact preview")},
                 });

        // ── Zone selector ───────────────────────────────────────────────────
        // Named locals for the vocabularies both selector families share
        // (the scopeLabels / stickyLabels pattern): a t.value() copy keyed on
        // insertion order would degrade SILENTLY to blanks if the snapping
        // block ever moved below the strip one.
        const QHash<QString, QString> selectorPositionLabels{
            {QStringLiteral("topLeft"), PlacementI18n::tr("Top-Left")},
            {QStringLiteral("top"), PlacementI18n::tr("Top")},
            {QStringLiteral("topRight"), PlacementI18n::tr("Top-Right")},
            {QStringLiteral("left"), PlacementI18n::tr("Left")},
            {QStringLiteral("center"), PlacementI18n::tr("Center")},
            {QStringLiteral("right"), PlacementI18n::tr("Right")},
            {QStringLiteral("bottomLeft"), PlacementI18n::tr("Bottom-Left")},
            {QStringLiteral("bottom"), PlacementI18n::tr("Bottom")},
            {QStringLiteral("bottomRight"), PlacementI18n::tr("Bottom-Right")},
        };
        // Only two values, though the picker shows five buttons: four of them
        // write Manual and differ by the sibling PreviewWidth. Naming the
        // stored value honestly beats guessing at which button was pressed.
        const QHash<QString, QString> selectorSizeModeLabels{
            {QStringLiteral("auto"), PlacementI18n::tr("Auto")},
            {QStringLiteral("manual"), PlacementI18n::tr("Manual")},
        };
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::positionKey()), selectorPositionLabels);
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::layoutModeKey()),
                 {
                     {QStringLiteral("grid"), PlacementI18n::tr("Grid")},
                     {QStringLiteral("horizontal"), PlacementI18n::tr("Horizontal")},
                     {QStringLiteral("vertical"), PlacementI18n::tr("Vertical")},
                 });
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::sizeModeKey()), selectorSizeModeLabels);
        // The strip selector twin reuses the same vocabularies (no
        // LayoutMode: the strip popup is a single card row along the strip).
        t.insert(pairKey(CD::scrollingZoneSelectorGroup(), CD::positionKey()), selectorPositionLabels);
        t.insert(pairKey(CD::scrollingZoneSelectorGroup(), CD::sizeModeKey()), selectorSizeModeLabels);

        // ── Sticky window handling, declared on three independent groups ────
        const QHash<QString, QString> stickyLabels{
            {QStringLiteral("treatAsNormal"), PlacementI18n::tr("Treat as normal")},
            {QStringLiteral("restoreOnly"), PlacementI18n::tr("Restore only")},
            {QStringLiteral("ignoreAll"), PlacementI18n::tr("Ignore all")},
        };
        t.insert(pairKey(CD::snappingBehaviorWindowHandlingGroup(), CD::stickyWindowHandlingKey()), stickyLabels);
        t.insert(pairKey(CD::tilingBehaviorGroup(), CD::stickyWindowHandlingKey()), stickyLabels);
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::stickyWindowHandlingKey()), stickyLabels);

        // ── Tiling. "float" appears under two keys meaning different things,
        //    which is why this table is keyed by (group, key) and not token. ──
        t.insert(pairKey(CD::tilingBehaviorGroup(), CD::insertPositionKey()),
                 {
                     {QStringLiteral("end"), PlacementI18n::tr("After existing")},
                     {QStringLiteral("afterFocused"), PlacementI18n::tr("After focused")},
                     {QStringLiteral("asMaster"), PlacementI18n::tr("As main window")},
                 });
        t.insert(pairKey(CD::tilingAlgorithmGroup(), CD::singleWindowAspectKey()),
                 {
                     {QStringLiteral("fill"), PlacementI18n::tr("Fill the screen")},
                     {QStringLiteral("widescreen"), PlacementI18n::tr("At most 16:9")},
                     {QStringLiteral("ultrawide"), PlacementI18n::tr("At most 21:9")},
                 });
        t.insert(pairKey(CD::tilingBehaviorGroup(), CD::dragBehaviorKey()),
                 {
                     {QStringLiteral("float"), PlacementI18n::tr("Float on drag")},
                     {QStringLiteral("reorder"), PlacementI18n::tr("Reorder on drag")},
                 });
        t.insert(
            pairKey(CD::tilingBehaviorGroup(), CD::overflowBehaviorKey()),
            {
                {QStringLiteral("float"), PlacementI18n::tr("Float excess")},
                {QStringLiteral("unlimited"), PlacementI18n::tr("Unlimited")},
                {QStringLiteral("nextScreen"), PlacementI18n::tr("Move to the next screen")},
                {QStringLiteral("nextDesktop"), PlacementI18n::tr("Move to the next desktop")},
                {QStringLiteral("nextScreenThenDesktop"), PlacementI18n::tr("Move to the next screen, then desktop")},
            });
        t.insert(
            pairKey(CD::snappingBehaviorWindowHandlingGroup(), CD::overflowBehaviorKey()),
            {
                {QStringLiteral("leave"), PlacementI18n::tr("Leave on this screen")},
                {QStringLiteral("nextScreen"), PlacementI18n::tr("Move to the next screen")},
                {QStringLiteral("nextDesktop"), PlacementI18n::tr("Move to the next desktop")},
                {QStringLiteral("nextScreenThenDesktop"), PlacementI18n::tr("Move to the next screen, then desktop")},
            });

        // ── Scrolling ──
        // DefaultColumnWidthValue is the one key in this family with no
        // descriptor, and deliberately: its unit is kind-dependent (a fraction
        // under Proportion, pixels under Fixed), so a fixed pct/px declaration
        // would mislabel one of the two. The diff view shows the raw number.
        // Its siblings all carry descriptors (see the table below).
        t.insert(pairKey(CD::scrollingGroup(), CD::centerFocusedColumnKey()),
                 {
                     {QStringLiteral("never"), PlacementI18n::tr("Never")},
                     {QStringLiteral("always"), PlacementI18n::tr("Always")},
                     {QStringLiteral("onOverflow"), PlacementI18n::tr("On overflow")},
                 });
        t.insert(pairKey(CD::scrollingGroup(), CD::stripAxisKey()),
                 {
                     {QStringLiteral("auto"), PlacementI18n::tr("Match the screen shape")},
                     {QStringLiteral("horizontal"), PlacementI18n::tr("Side to side")},
                     {QStringLiteral("vertical"), PlacementI18n::tr("Top to bottom")},
                 });
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultColumnWidthKindKey()),
                 {
                     {QStringLiteral("proportion"), PlacementI18n::tr("Proportion of the strip")},
                     {QStringLiteral("fixed"), PlacementI18n::tr("Fixed width")},
                     {QStringLiteral("clientDecides"), PlacementI18n::tr("Window decides")},
                     {QStringLiteral("preset"), PlacementI18n::tr("Preset width")},
                 });
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultWindowHeightKindKey()),
                 {
                     {QStringLiteral("auto"), PlacementI18n::tr("Share the column evenly")},
                     {QStringLiteral("fixed"), PlacementI18n::tr("Fixed height")},
                     {QStringLiteral("preset"), PlacementI18n::tr("Preset height")},
                     {QStringLiteral("clientDecides"), PlacementI18n::tr("Window decides")},
                 });
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::insertPositionKey()),
                 {
                     {QStringLiteral("rightOfActive"), PlacementI18n::tr("Right of the focused column")},
                     {QStringLiteral("leftOfActive"), PlacementI18n::tr("Left of the focused column")},
                     {QStringLiteral("first"), PlacementI18n::tr("Start of the strip")},
                     {QStringLiteral("last"), PlacementI18n::tr("End of the strip")},
                     {QStringLiteral("intoActiveColumn"), PlacementI18n::tr("Into the focused column")},
                 });
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultColumnDisplayKey()),
                 {
                     {QStringLiteral("normal"), PlacementI18n::tr("Normal")},
                     {QStringLiteral("tabbed"), PlacementI18n::tr("Tabbed")},
                 });
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::styleKey()),
                 {
                     {QStringLiteral("chips"), PlacementI18n::tr("Titled chips")},
                     {QStringLiteral("bar"), PlacementI18n::tr("Segment bar")},
                 });
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::positionKey()),
                 {
                     {QStringLiteral("left"), PlacementI18n::tr("Left of the column")},
                     {QStringLiteral("right"), PlacementI18n::tr("Right of the column")},
                     {QStringLiteral("top"), PlacementI18n::tr("Above the column")},
                     {QStringLiteral("bottom"), PlacementI18n::tr("Below the column")},
                 });
        if (const auto hostLabels = hostSettingsExtension().enumLabels) {
            for (const HostEnumLabels& entry : hostLabels()) {
                t.insert(pairKey(entry.group, entry.key), entry.labels);
            }
        }
        return t;
    }();
    return table;
}

/// Presentation for the non-enum keys: units, display scaling, and the id kinds
/// the view resolves against live data.
const QHash<QString, ValueDescriptor>& descriptorTable()
{
    static const QHash<QString, ValueDescriptor> table = [] {
        QHash<QString, ValueDescriptor> t;

        const QString px = QStringLiteral("px");
        const QString pxPerSec = QStringLiteral("px/s");
        const QString ms = QStringLiteral("ms");
        const QString pct = QStringLiteral("%");

        const auto number = [](const QString& unit, double scale = 1.0, bool zeroOff = false) {
            return ValueDescriptor{ValueKind::Number, unit, scale, 0.0, zeroOff};
        };
        // Stored 0-based, displayed 1-based. The offset rides the descriptor
        // rather than the page, so the diff and profile views agree with the
        // spin box the user set the value in.
        const auto oneBasedIndex = [] {
            return ValueDescriptor{ValueKind::Number, {}, 1.0, 1.0, false};
        };
        const auto idKind = [](ValueKind kind) {
            return ValueDescriptor{kind, {}, 1.0, 0.0, false};
        };

        // ── Ratios persisted 0.0-1.0 that read as a percentage ──────────────
        t.insert(pairKey(CD::snappingZonesOpacityGroup(), CD::activeKey()), number(pct, 100.0));
        t.insert(pairKey(CD::snappingZonesOpacityGroup(), CD::inactiveKey()), number(pct, 100.0));
        t.insert(pairKey(CD::snappingZonesLabelsGroup(), CD::fontSizeScaleKey()), number(pct, 100.0));
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::opacityKey()), number(pct, 100.0));
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::tintStrengthKey()), number(pct, 100.0));
        t.insert(pairKey(CD::tilingAlgorithmGroup(), CD::splitRatioKey()), number(pct, 100.0));
        t.insert(pairKey(CD::tilingAlgorithmGroup(), CD::splitRatioStepKey()), number(pct, 100.0));
        // The editor's grid snapping interval is a FRACTION of the canvas
        // (0.01-0.5, default 0.1), not a pixel step. The editor's own control
        // bar renders it as a percentage for the same reason.
        t.insert(pairKey(CD::editorSnappingGroup(), CD::intervalXKey()), number(pct, 100.0));
        t.insert(pairKey(CD::editorSnappingGroup(), CD::intervalYKey()), number(pct, 100.0));
        t.insert(pairKey(CD::editorBackgroundGroup(), CD::opacityKey()), number(pct, 100.0));

        // ── Pixel quantities ────────────────────────────────────────────────
        t.insert(pairKey(CD::snappingZonesBorderGroup(), CD::widthKey()), number(px));
        t.insert(pairKey(CD::snappingZonesBorderGroup(), CD::radiusKey()), number(px));
        t.insert(pairKey(CD::snappingGapsGroup(), CD::adjacentThresholdKey()), number(px));
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::widthKey()), number(px));
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::radiusKey()), number(px));
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::triggerDistanceKey()), number(px));
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::previewWidthKey()), number(px));
        t.insert(pairKey(CD::snappingZoneSelectorGroup(), CD::previewHeightKey()), number(px));
        t.insert(pairKey(CD::scrollingZoneSelectorGroup(), CD::triggerDistanceKey()), number(px));
        t.insert(pairKey(CD::scrollingZoneSelectorGroup(), CD::previewWidthKey()), number(px));
        t.insert(pairKey(CD::scrollingZoneSelectorGroup(), CD::previewHeightKey()), number(px));

        // ── Durations. IdleTimeoutSec is the one stored in seconds. ─────────
        t.insert(pairKey(CD::windowsAppearanceGroup(), CD::focusFadeDurationKey()), number(ms));
        t.insert(pairKey(CD::decorationsPerformanceGroup(), CD::idleTimeoutSecKey()), number(QStringLiteral("s")));

        // ── Gaps, all six in pixels. The group is flat, so the inner gap and
        // the four per-edge outer gaps sit beside the uniform outer one. ────
        for (const QString& key : {CD::innerGapKey(), CD::outerGapKey(), CD::outerGapTopKey(), CD::outerGapBottomKey(),
                                   CD::outerGapLeftKey(), CD::outerGapRightKey()}) {
            t.insert(pairKey(CD::gapsGroup(), key), number(px));
        }

        // ── Performance scalars. The two zone-size floors are pixels and the
        // poll interval is milliseconds, as their key names say. ────────────
        t.insert(pairKey(CD::performanceGroup(), CD::minimumZoneSizePxKey()), number(px));
        t.insert(pairKey(CD::performanceGroup(), CD::minimumZoneDisplaySizePxKey()), number(px));
        t.insert(pairKey(CD::performanceGroup(), CD::pollIntervalMsKey()), number(ms));

        // ── Trigger release grace, one per family with a hold mode. Zero is
        // the off switch here, same as the window-size filters below. ───────
        for (const QString& group :
             {CD::snappingBehaviorGroup(), CD::snappingBehaviorZoneSpanGroup(), CD::snappingBehaviorSnapAssistGroup(),
              CD::tilingBehaviorGroup(), CD::scrollingBehaviorGroup()}) {
            t.insert(pairKey(group, CD::releaseGraceMsKey()), number(ms, 1.0, true));
        }

        // ── Blur density multiplier, percent-rendered ───────────────────────
        // A MULTIPLIER (band 0.25-2.0), not a 0-1 ratio like the percent block
        // above: the tiers the UI offers read as 50% / 100% / 200% here, which
        // is how the profile diff should speak about them. The ratio guard in
        // test_settingsvaluelabels.cpp (percentScaledKeysStoreARatio) clears
        // this key only via its 1.0 default; that is expected and documented
        // there.
        t.insert(pairKey(CD::decorationsPerformanceGroup(), CD::blurScaleMultiplierKey()), number(pct, 100.0));

        // ── Audio / shader scalars ──────────────────────────────────────────
        t.insert(pairKey(CD::shadersGroup(), CD::frameRateKey()), number(QStringLiteral("fps")));
        t.insert(pairKey(CD::shadersAudioGroup(), CD::sensitivityKey()), number(pct));
        t.insert(pairKey(CD::shadersAudioGroup(), CD::extraSmoothingKey()), number(pct));
        t.insert(pairKey(CD::shadersAudioGroup(), CD::lowerCutoffHzKey()), number(QStringLiteral("Hz")));
        t.insert(pairKey(CD::shadersAudioGroup(), CD::higherCutoffHzKey()), number(QStringLiteral("Hz")));

        // ── Window-size filters, where 0 disables rather than meaning zero ──
        for (const QString& group :
             {CD::exclusionsGroup(), CD::animationsWindowFilteringGroup(), CD::decorationsWindowFilteringGroup()}) {
            t.insert(pairKey(group, CD::minimumWindowWidthKey()), number(px, 1.0, true));
            t.insert(pairKey(group, CD::minimumWindowHeightKey()), number(px, 1.0, true));
        }

        // ── Scrolling ───────────────────────────────────────────────────────
        // The step percents are stored as whole percents already, so they take
        // the unit without a scale, unlike the 0.0-1.0 ratios above.
        // DefaultWindowHeightValue is always a pixel height (its kind vocabulary
        // has no proportion arm). Its column-width twin deliberately gets NO
        // row: that key is dual-kind, holding a 0.05-1.0 proportion or a pixel
        // width depending on DefaultColumnWidthKind, and proportion is the
        // shipped default. A static unit table cannot express that, and "px"
        // would render the out-of-box 0.5 as "0.5 px". It is declared in the
        // unitless allowlist instead, so the tripwire stays honest about it.
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultWindowHeightValueKey()), number(px));
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::columnWidthStepPercentKey()), number(pct));
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::windowHeightStepPercentKey()), number(pct));
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::viewScrollStepPercentKey()), number(pct));
        t.insert(pairKey(CD::scrollingBehaviorGroup(), CD::focusFollowsMouseMaxScrollKey()), number(pct));
        // Edge auto-scroll: a band width in pixels, a delay in milliseconds
        // and a speed in pixels per second. The speed gets its own unit
        // rather than borrowing px, which would render 1500 as a distance.
        t.insert(pairKey(CD::scrollingDragScrollGroup(), CD::triggerWidthKey()), number(px));
        t.insert(pairKey(CD::scrollingDragScrollGroup(), CD::delayMsKey()), number(ms));
        t.insert(pairKey(CD::scrollingDragScrollGroup(), CD::maxSpeedKey()), number(pxPerSec));
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultColumnWidthPresetIndexKey()), oneBasedIndex());
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultWindowHeightPresetIndexKey()), oneBasedIndex());
        // Tab indicator numerics: pixels for the geometry knobs (same
        // treatment as the zone border width/radius above), and the length
        // proportion is a stored 0.0-1.0 ratio that reads as a percentage.
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::gapKey()), number(px));
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::widthKey()), number(px));
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::gapsBetweenTabsKey()), number(px));
        // The corner radius reads as plain pixels even though -1 is the PILL
        // sentinel ("fully rounded", and configdefaults_scrolling.h pins the
        // floor to it. 0 is an honest square, the shipped default). The
        // profile diff therefore shows "-1 px" for a pill, which reads as
        // nonsense. Left as is: a unit table maps a key to a unit, and a
        // sentinel needs a value RENDERER, which is a different mechanism
        // from the one this table implements.
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::cornerRadiusKey()), number(px));
        t.insert(pairKey(CD::scrollingTabIndicatorGroup(), CD::lengthProportionKey()), number(pct, 100.0));
        // Drop indicator: same treatment as the zone border it mirrors, with
        // the fill opacity as a stored 0.0-1.0 ratio read as a percentage.
        t.insert(pairKey(CD::scrollingDropIndicatorGroup(), CD::opacityKey()), number(pct, 100.0));
        t.insert(pairKey(CD::scrollingDropIndicatorGroup(), CD::widthKey()), number(px));
        t.insert(pairKey(CD::scrollingDropIndicatorGroup(), CD::radiusKey()), number(px));

        // ── Touchpad gestures ────────────────────────────────────────────────
        t.insert(pairKey(CD::gesturesGroup(), CD::gesturesSwipeThresholdKey()), number(px));
        t.insert(pairKey(CD::gesturesGroup(), CD::gesturesAxisLockDeadzoneKey()), number(px));
        t.insert(pairKey(CD::gesturesGroup(), CD::gesturesPinchThresholdKey()), number(pct, 100.0));
        t.insert(pairKey(CD::gesturesGroup(), CD::gesturesPanSensitivityKey()), number(pct, 100.0));

        // ── Ids resolved against live runtime data ──────────────────────────
        t.insert(pairKey(CD::snappingBehaviorWindowHandlingGroup(), CD::defaultLayoutIdKey()),
                 idKind(ValueKind::LayoutId));
        t.insert(pairKey(CD::tilingAlgorithmGroup(), CD::defaultKey()), idKind(ValueKind::TilingAlgorithm));
        // The default scrolling template is a braced template UUID. Described
        // as LayoutId on purpose: templates ride the unified layout list
        // under their own ids, so the diff view's layout resolver answers
        // for them (and falls back to the raw id like every id kind) with no
        // resolver of their own.
        t.insert(pairKey(CD::scrollingGroup(), CD::defaultTemplateKey()), idKind(ValueKind::LayoutId));
        t.insert(pairKey(CD::tilingBehaviorGroup(), CD::lockedScreensKey()), idKind(ValueKind::ScreenId));
        t.insert(pairKey(CD::animationsGroup(), CD::shaderProfileTreeKey()), idKind(ValueKind::ShaderPack));
        t.insert(pairKey(CD::decorationsGroup(), CD::decorationProfileTreeKey()), idKind(ValueKind::DecorationPack));
        t.insert(pairKey(CD::overlaysGroup(), CD::overlayShaderTreeKey()), idKind(ValueKind::OverlayShader));

        // ── Triggers ────────────────────────────────────────────────────────
        // the tiling drag-insert triggers are a leaf of Tiling.Behavior, not a sub-group of their own.
        // The tiling triggers live in Tiling.Behavior itself.
        // The two wheel chords sit in groups of their own
        // (Scrolling.Wheel.Focus and .View), so they need their own entries
        // here. A trigger list this loop does not name renders as a raw
        // maplist in the profile diff instead of as a chord.
        for (const QString& group :
             {CD::snappingBehaviorGroup(), CD::snappingBehaviorZoneSpanGroup(), CD::snappingBehaviorSnapAssistGroup(),
              CD::tilingBehaviorGroup(), CD::scrollingBehaviorGroup(), CD::scrollingWheelFocusGroup(),
              CD::scrollingWheelViewGroup()}) {
            t.insert(pairKey(group, CD::triggersKey()), idKind(ValueKind::Trigger));
        }
        t.insert(pairKey(CD::editorSnappingGroup(), CD::overrideModifierKey()), idKind(ValueKind::Trigger));
        t.insert(pairKey(CD::editorFillOnDropGroup(), CD::modifierKey()), idKind(ValueKind::Trigger));

        return t;
    }();
    return table;
}

} // namespace

QStringList uiChoiceSubset(const QString& group, const QString& key)
{
    // Shaders.Audio/InputMethod declares ten legal tokens so a hand-edited
    // config still resolves to a name in the diff, but the picker offers only
    // the supported three (the contract configdefaults.h documents). Every
    // other enum key offers its full legal set.
    if (group == CD::shadersAudioGroup() && key == CD::inputMethodKey()) {
        return {QStringLiteral("auto"), QStringLiteral("pipewire"), QStringLiteral("pulse")};
    }
    return {};
}

QString kindName(ValueKind kind)
{
    switch (kind) {
    case ValueKind::Enum:
        return QStringLiteral("enum");
    case ValueKind::Number:
        return QStringLiteral("number");
    case ValueKind::Color:
        return QStringLiteral("color");
    case ValueKind::LayoutId:
        return QStringLiteral("layoutId");
    case ValueKind::ScreenId:
        return QStringLiteral("screenId");
    case ValueKind::VirtualDesktop:
        return QStringLiteral("virtualDesktop");
    case ValueKind::TilingAlgorithm:
        return QStringLiteral("tilingAlgorithm");
    case ValueKind::ShaderPack:
        return QStringLiteral("shaderPack");
    case ValueKind::DecorationPack:
        return QStringLiteral("decorationPack");
    case ValueKind::OverlayShader:
        return QStringLiteral("overlayShader");
    case ValueKind::Trigger:
        return QStringLiteral("trigger");
    case ValueKind::Shortcut:
        return QStringLiteral("shortcut");
    case ValueKind::Plain:
        break;
    }
    return QStringLiteral("plain");
}

QString displayText(const QString& group, const QString& key, const QVariant& value)
{
    return displayText(group, key, value, descriptorFor(group, key));
}

QString displayText(const QString& group, const QString& key, const QVariant& value, const ValueDescriptor& descriptor)
{
    switch (descriptor.kind) {
    case ValueKind::Enum: {
        // The schema owns the value → token mapping; this owns token → word.
        for (const PhosphorConfig::ChoiceDef& choice : cachedSettingsSchema().choicesFor(group, key)) {
            if (choice.value == value) {
                return enumLabel(group, key, choice.token);
            }
        }
        // A value outside the declared set (hand-edited config, or a choice
        // list that has fallen behind). The caller shows the raw value.
        return {};
    }
    case ValueKind::Number: {
        bool ok = false;
        const double raw = value.toDouble(&ok);
        if (!ok) {
            return {};
        }
        if (descriptor.zeroMeansOff && qFuzzyIsNull(raw)) {
            return PlacementI18n::tr("Off");
        }
        const double scaled = raw * descriptor.displayScale + descriptor.displayOffset;
        // Whole numbers read as integers; a scaled ratio can land on a fraction
        // (0.335 → 33.5%), so keep one decimal rather than rounding it away.
        const QString number =
            qFuzzyCompare(scaled, qRound(scaled)) ? QString::number(qRound(scaled)) : QString::number(scaled, 'f', 1);
        if (descriptor.unit.isEmpty()) {
            return number;
        }
        // "80%" but "2 px": a percent sign sits tight against its number, a
        // unit word does not.
        if (descriptor.unit == QLatin1String("%")) {
            return number + descriptor.unit;
        }
        return PlacementI18n::tr("%1 %2", "a number followed by its unit").arg(number, descriptor.unit);
    }
    default:
        // Ids, triggers, shortcuts, colors and plain values are the view's to
        // render, because it has the live data and the swatch.
        return {};
    }
}

ValueDescriptor descriptorFor(const QString& group, const QString& key)
{
    const QString pair = pairKey(group, key);
    if (const auto it = descriptorTable().constFind(pair); it != descriptorTable().constEnd()) {
        return *it;
    }
    // An enum key needs no descriptor entry of its own. Carrying choices in
    // the schema is what makes it an enum.
    if (enumLabelTable().contains(pair)) {
        return ValueDescriptor{ValueKind::Enum, {}, 1.0, 0.0, false};
    }
    return {};
}

QString enumLabel(const QString& group, const QString& key, const QString& token)
{
    const auto it = enumLabelTable().constFind(pairKey(group, key));
    if (it == enumLabelTable().constEnd()) {
        return {};
    }
    return it->value(token);
}

QVariantList allDescribedKeys()
{
    QVariantList out;
    // Named appendPair, not `emit`: that identifier only compiles because the
    // build defines QT_NO_KEYWORDS, and shadowing the Qt macro the rest of the
    // codebase avoids via Q_EMIT invites confusion.
    const auto appendPair = [&out](const QString& pair) {
        const QStringList parts = pair.split(QLatin1Char('\x1f'));
        if (parts.size() == 2) {
            out.append(QVariantMap{
                {QStringLiteral("group"), parts.at(0)},
                {QStringLiteral("key"), parts.at(1)},
            });
        }
    };
    for (auto it = descriptorTable().constBegin(); it != descriptorTable().constEnd(); ++it) {
        appendPair(it.key());
    }
    for (auto it = enumLabelTable().constBegin(); it != enumLabelTable().constEnd(); ++it) {
        appendPair(it.key());
    }
    return out;
}

QVariantList allEnumLabels()
{
    QVariantList out;
    for (auto git = enumLabelTable().constBegin(); git != enumLabelTable().constEnd(); ++git) {
        const QStringList pair = git.key().split(QLatin1Char('\x1f'));
        if (pair.size() != 2) {
            continue;
        }
        for (auto tit = git.value().constBegin(); tit != git.value().constEnd(); ++tit) {
            out.append(QVariantMap{
                {QStringLiteral("group"), pair.at(0)},
                {QStringLiteral("key"), pair.at(1)},
                {QStringLiteral("token"), tit.key()},
                {QStringLiteral("label"), tit.value()},
            });
        }
    }
    return out;
}

} // namespace SettingsValueLabels
} // namespace PhosphorPlacementSettings
