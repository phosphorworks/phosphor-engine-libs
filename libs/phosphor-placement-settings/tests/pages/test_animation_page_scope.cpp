// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animation_page_scope.cpp
 * @brief Animation page→event-root scoping behind per-page Reset/Discard/dirty.
 *
 * Pins the pure logic the composition root's animation branches dispatch
 * through (animationpagescope.{h,cpp}): the page→roots mapping, the segment-aware
 * membership test, the built-in path filter, and the scope-limited tree diff.
 *
 * Transitions and Motion partition the animation event roots cleanly without
 * overlap. Both also have "global" and "window", which are above them, and prefix matching is segment-aware so
 * sibling prefixes such as "window.movementX" or "shellfish" never leak into a scope.
 */

#include <QTest>
#include <PhosphorAnimation/ShaderProfile.h>
#include <PhosphorAnimation/ShaderProfileTree.h>

#include "pages/animationpagescope.h"

using namespace PhosphorPlacementSettings;
using PhosphorAnimationShaders::ShaderProfile;
using PhosphorAnimationShaders::ShaderProfileTree;

namespace {

ShaderProfile effectProfile(const QString& effectId)
{
    ShaderProfile p;
    p.effectId = effectId;
    return p;
}

} // namespace

class TestAnimationPageScope : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generalIsConfigOnly()
    {
        const AnimationPageScope scope = animationPageScope(QStringLiteral("animations-general"));
        QCOMPARE(scope.kind, AnimationPageScope::ConfigOnly);
        QVERIFY(scope.include.isEmpty());
    }

    void unknownPageOwnsNoEvent()
    {
        const AnimationPageScope scope = animationPageScope(QStringLiteral("library"));
        QCOMPARE(scope.kind, AnimationPageScope::EventSubtree);
        QVERIFY(scope.include.isEmpty());
        QVERIFY(!animationPathInScope(QStringLiteral("window.appearance.open"), scope));
    }

    void simplePageScopesToItsOwnCards()
    {
        // The condensed page shows five event cards plus the global timing and
        // window-filter cards. A scope that is too wide would make its
        // Reset clear every override on surfaces it does not even display
        // (osd / popup / panel / widget / editor), which is silent data loss.
        const AnimationPageScope simple = animationPageScope(QStringLiteral("animations-simple"));
        QCOMPARE(simple.kind, AnimationPageScope::EventSubtree);

        // Every card the page binds is in scope, including the movement parent
        // and the .move leaf it shows alongside it.
        // window.movement.placeIn rides the parent card, as intended.
        for (const auto* path :
             {"window.appearance.open", "window.appearance.close", "window.appearance.minimize", "window.movement",
              "window.movement.move", "window.movement.placeIn", "desktop.switch"}) {
            QVERIFY2(animationPathInScope(QLatin1String(path), simple), path);
        }

        // Surfaces the page does not show stay untouched by its Reset. All real
        // taxonomy paths (ProfilePaths). A typo here would assert nothing,
        // since any unknown string is trivially out of scope.
        for (const auto* path : {"osd.show", "popup.snapAssist.show", "panel.slideIn", "widget.fadeIn", "editor.snapIn",
                                 "desktop.peek", "window.appearance.focus"}) {
            QVERIFY2(!animationPathInScope(QLatin1String(path), simple), path);
        }
    }

    void transitionsPageOwnsAllFiveTransitionSubtrees()
    {
        const AnimationPageScope transitions = animationPageScope(QStringLiteral("animations-transitions"));
        QCOMPARE(transitions.kind, AnimationPageScope::EventSubtree);
        QCOMPARE(transitions.include,
                 (QStringList{QStringLiteral("window.appearance"), QStringLiteral("osd"), QStringLiteral("popup"),
                              QStringLiteral("desktop"), QStringLiteral("shell")}));

        for (const char* path :
             {"window.appearance", "window.appearance.open", "window.appearance.focus", "osd", "osd.show", "osd.pop",
              "popup", "popup.zoneSelector.show", "popup.cheatsheet.hide", "desktop", "desktop.switch", "desktop.peek",
              "shell", "shell.appletPopup", "shell.appletPopup.show", "shell.appletPopup.hide"}) {
            QVERIFY2(animationPathInScope(QLatin1String(path), transitions), path);
        }

        // "global" and "window" are above the events of both pages. Transitions has the two, and not what is below.
        QCOMPARE(transitions.exact, (QStringList{QStringLiteral("global"), QStringLiteral("window")}));
        QVERIFY(animationPathInScope(QStringLiteral("global"), transitions));
        QVERIFY(animationPathInScope(QStringLiteral("window"), transitions));

        // Motion subtrees remain outside Transitions.
        for (const char* path :
             {"window.movement", "window.movement.placeIn", "window.movement.move", "scrolling.view", "panel.slideIn",
              "widget.hover", "cursor.hover", "editor.snapIn", "shellfish", "shellfish.show"}) {
            QVERIFY2(!animationPathInScope(QLatin1String(path), transitions), path);
        }
    }

    void motionPageOwnsAllSixMotionSubtreesIncludingCursorAndDragging()
    {
        const AnimationPageScope motion = animationPageScope(QStringLiteral("animations-motion"));
        QCOMPARE(motion.kind, AnimationPageScope::EventSubtree);
        QCOMPARE(motion.include,
                 (QStringList{QStringLiteral("window.movement"), QStringLiteral("scrolling"), QStringLiteral("panel"),
                              QStringLiteral("widget"), QStringLiteral("cursor"), QStringLiteral("editor")}));

        for (const char* path :
             {"window.movement", "window.movement.placeIn", "window.movement.placeOut", "window.movement.layoutSwitch",
              "window.movement.move", "scrolling", "scrolling.view", "scrolling.tabSwitch", "panel", "panel.slideIn",
              "widget", "widget.hover", "cursor", "cursor.hover", "cursor.click", "editor", "editor.snapIn"}) {
            QVERIFY2(animationPathInScope(QLatin1String(path), motion), path);
        }

        // Motion has "global" and "window" too. Transitions subtrees remain outside Motion.
        QCOMPARE(motion.exact, (QStringList{QStringLiteral("global"), QStringLiteral("window")}));
        QVERIFY(animationPathInScope(QStringLiteral("global"), motion));
        QVERIFY(animationPathInScope(QStringLiteral("window"), motion));
        for (const char* path : {"window.appearance", "window.appearance.open", "osd.show", "popup.snapAssist.show",
                                 "desktop.switch", "shell.appletPopup.show"}) {
            QVERIFY2(!animationPathInScope(QLatin1String(path), motion), path);
        }
    }

    void prefixMatchIsSegmentAware()
    {
        // "window.movementX" must NOT count as under "window.movement". A
        // bare startsWith without the dot separator would leak it in.
        const QStringList roots{QStringLiteral("window.movement")};
        QVERIFY(animationPathUnderAny(QStringLiteral("window.movement"), roots));
        QVERIFY(animationPathUnderAny(QStringLiteral("window.movement.placeIn"), roots));
        QVERIFY(!animationPathUnderAny(QStringLiteral("window.movementX"), roots));
        QVERIFY(!animationPathUnderAny(QStringLiteral("window.appearance.open"), roots));
        QVERIFY(!animationPathUnderAny(QStringLiteral("window.movement"), QStringList{}));
    }

    void scopedBuiltInPathsPartitionTransitionsAndMotion()
    {
        const QStringList transitions =
            animationScopedBuiltInPaths(animationPageScope(QStringLiteral("animations-transitions")));
        const QStringList motion = animationScopedBuiltInPaths(animationPageScope(QStringLiteral("animations-motion")));
        QVERIFY(!transitions.isEmpty());
        QVERIFY(!motion.isEmpty());

        QVERIFY(transitions.contains(QStringLiteral("window.appearance.open")));
        QVERIFY(transitions.contains(QStringLiteral("osd.show")));
        QVERIFY(transitions.contains(QStringLiteral("popup.zoneSelector.show")));
        QVERIFY(transitions.contains(QStringLiteral("desktop.switch")));
        QVERIFY(transitions.contains(QStringLiteral("shell.appletPopup.show")));

        QVERIFY(motion.contains(QStringLiteral("window.movement.placeIn")));
        QVERIFY(motion.contains(QStringLiteral("window.movement.move")));
        QVERIFY(motion.contains(QStringLiteral("scrolling.view")));
        QVERIFY(motion.contains(QStringLiteral("panel.slideIn")));
        QVERIFY(motion.contains(QStringLiteral("widget.hover")));
        QVERIFY(motion.contains(QStringLiteral("cursor.hover")));
        QVERIFY(motion.contains(QStringLiteral("editor.snapIn")));

        // Transitions and Motion share only the two paths above their events.
        QStringList shared;
        for (const QString& path : transitions) {
            if (motion.contains(path))
                shared.append(path);
        }
        shared.sort();
        QCOMPARE(shared, (QStringList{QStringLiteral("global"), QStringLiteral("window")}));
    }

    void treeDiffSeesOnlyItsOwnScope()
    {
        const AnimationPageScope transitions = animationPageScope(QStringLiteral("animations-transitions"));
        const AnimationPageScope motion = animationPageScope(QStringLiteral("animations-motion"));
        ShaderProfileTree baseline;
        ShaderProfileTree current;

        // Identical trees never differ.
        QVERIFY(!shaderTreeScopeDiffers(current, baseline, motion));
        QVERIFY(!shaderTreeScopeDiffers(current, baseline, transitions));

        // An edit in Transitions must not register on Motion.
        current.setOverride(QStringLiteral("osd.show"), effectProfile(QStringLiteral("fade")));
        QVERIFY(!shaderTreeScopeDiffers(current, baseline, motion));
        QVERIFY(shaderTreeScopeDiffers(current, baseline, transitions));

        // An edit in Motion registers on Motion only.
        current.setOverride(QStringLiteral("window.movement.placeIn"), effectProfile(QStringLiteral("slide")));
        QVERIFY(shaderTreeScopeDiffers(current, baseline, motion));
    }

    void treeDiffIsDirectionAgnostic()
    {
        // The walk unions both trees' overridden paths, so an override
        // present in the BASELINE and absent from current counts too.
        // Otherwise a cleared override would read as clean.
        const AnimationPageScope motion = animationPageScope(QStringLiteral("animations-motion"));
        ShaderProfileTree baseline;
        baseline.setOverride(QStringLiteral("window.movement.placeIn"), effectProfile(QStringLiteral("slide")));
        const ShaderProfileTree current;
        QVERIFY(shaderTreeScopeDiffers(current, baseline, motion));
    }

    void aScopeWithoutRootsYieldsNothingFromTheSubtreeHelpers()
    {
        // Both helpers use animationPathInScope, which requires an
        // `include` root or an `exact` path. A scope without both yields no path and no difference.
        const AnimationPageScope general = animationPageScope(QStringLiteral("animations-general"));
        QVERIFY(general.include.isEmpty());
        QVERIFY(animationScopedBuiltInPaths(general).isEmpty());

        ShaderProfileTree current;
        current.setOverride(QStringLiteral("window.movement.placeIn"), effectProfile(QStringLiteral("slide")));
        const ShaderProfileTree baseline;
        QVERIFY(!shaderTreeScopeDiffers(current, baseline, general));
    }
};

QTEST_MAIN(TestAnimationPageScope)
#include "test_animation_page_scope.moc"
