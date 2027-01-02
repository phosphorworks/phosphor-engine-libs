// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animations_qml_contracts.cpp
 * @brief Contracts between the animations settings QML and its C++ controller,
 *        pinned by parsing the QML source itself.
 *
 * Contracts the compiler cannot check, because QML resolves names at
 * run time, and the C++ tests of the controller do not load the QML:
 *
 *   - every `animationsPage.<name>` the QML calls exists on the controller's
 *     meta-object, so a rename on either side fails here rather than as a
 *     silent no-op in the running window (and likewise for the shader browser's
 *     bridge calls);
 *   - every event path the simple Animations page hosts falls inside the C++
 *     page-scope roots, so a per-page Reset covers what the page shows;
 *   - `AnimationEventCard` exposes direct timing editing without an override
 *     switch, and its Reset action clears both shader and timing overrides;
 *   - the shader browser's `typeCatalog` declares exactly the event-class
 *     vocabulary (every class present, the synthetic universal bucket absent,
 *     keying independent of declaration order).
 *
 * Split out of `test_animations_page_controller.cpp`, which owns the
 * controller's own behavior. These slots read the QML of this module from
 * `P_MODULE_QML_DIR`, so they are a separate concern from the controller.
 */

#include <PhosphorAnimation/ProfilePaths.h>
#include <QFileInfo>
#include <QTest>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QSet>

#include "pages/animationpagescope.h"
#include "pages/animationpreviewcontroller.h"
#include "pages/animationspagecontroller.h"
#include "helpers/AnimationsControllerFixture.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

QString readFile(const QString& path)
{
    return PlacementTest::readFile(path);
}

} // namespace

class TestAnimationsQmlContracts : public QObject
{
    Q_OBJECT

private Q_SLOTS:

    // ─── QML → controller name reachability ───────────────────────────────

    void everyAnimationsPageCallFromQmlIsReachable()
    {
        // The QML of this module, under qml/.
        static const QStringList kQmlRoots{QStringLiteral(P_MODULE_QML_DIR)};

        // `<receiver>.<name>`, with or without a call paren. Word-boundary
        // anchored so a longer identifier ending in the receiver name cannot
        // match.
        //
        // What this deliberately does NOT see, so its greenness is not
        // overread. It matches a LITERAL `receiver.name` only, so it is blind
        // to bracket access (`bridge["previewChain"]`), to a JS-local rebind
        // (`const b = bridge; b.foo()`), and to names reached through a
        // `Connections { target: bridge }` handler. Signal names are never
        // checked at all. It also checks existence by NAME, so an arity or
        // parameter-type change is invisible: reducing
        // `previewChain(packId, params)` to `previewChain(packId)` passes here
        // and fails at runtime. Each of those is a real gap rather than a
        // theoretical one; they are accepted because the common regression is a
        // rename, which this does catch.
        const auto namesUsedOn = [](const QString& src, const QString& receiver) {
            QSet<QString> names;
            const QRegularExpression re(QStringLiteral("\\b%1\\.([A-Za-z_][A-Za-z0-9_]*)").arg(receiver));
            auto it = re.globalMatch(src);
            while (it.hasNext())
                names.insert(it.next().captured(1));
            return names;
        };

        // The binding must END at `animationsPage`. Without the lookahead this
        // also matched `... : settingsController.animationsPage.userPresets`,
        // aliasing a LIST rather than the controller, and then reported that
        // list's `length` as a missing controller member.
        static const QRegularExpression aliasRe(
            QStringLiteral("property\\s+var\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*:"
                           "\\s*(?:settingsController\\.animationsPage|page\\.controller\\.parts\\.animations)"
                           "\\s*(?![.A-Za-z0-9_])"));

        QSet<QString> used;
        QSet<QString> aliasNames;
        for (const QString& rootDir : kQmlRoots) {
            QDirIterator dirIt(rootDir, QStringList{QStringLiteral("*.qml")}, QDir::Files,
                               QDirIterator::Subdirectories);
            while (dirIt.hasNext()) {
                // Comments stripped first, LINE and BLOCK alike: this tree's
                // comments (including /** doc blocks */) name controller
                // methods freely, and a comment mentioning a method that was
                // since removed would fail the slot for prose.
                const QString path = dirIt.next();
                const QString src = PlacementTest::stripComments(readFile(path));
                used.unite(namesUsedOn(src, QStringLiteral("animationsPage")));
                // The animation pages reach the controller as the `shaders`
                // part of their ConfigPage (`card.shaders`, `root.shaders`).
                // Only there: the decoration pages give their own controller
                // the same part name.
                // The profile editor and its curve dialog take the same
                // controller as `animations` (`root.animations`).
                if (path.contains(QLatin1String("/pages/animations/"))) {
                    used.unite(namesUsedOn(src, QStringLiteral("shaders")));
                    used.unite(namesUsedOn(src, QStringLiteral("animations")));
                }
                // The alias receiver, scraped TREE-WIDE rather than only in the
                // file that declares it. The sole alias today is RulesPage.qml's
                // `animationsController`, and RulesPage.qml never calls anything
                // on it. The real call sites are in ActionParamEditors.qml, via
                // `row.appSettings.animationsController`. Scraping same-file only
                // therefore contributed ZERO names and left three live calls
                // (eventSections, eventLabel, availableShaderEffectsForPath)
                // entirely unchecked, while the floor below still passed.
                used.unite(namesUsedOn(src, QStringLiteral("animationsController")));
                auto aliasIt = aliasRe.globalMatch(src);
                while (aliasIt.hasNext()) {
                    aliasNames.insert(aliasIt.next().captured(1));
                }
            }
        }

        // Non-vacuity floors. The direct surface alone is well over a dozen
        // names, and at least one alias exists (RulesPage.qml). A collapse
        // means the scrape broke, not that the call sites went away.
        QVERIFY2(used.size() >= 15,
                 qPrintable(QStringLiteral("scraped only %1 animationsPage names from the QML tree").arg(used.size())));
        // The names reached through an alias are covered by the tree-wide
        // `animationsController` receiver scraped above, but ONLY because every
        // alias to animationsPage is in fact named `animationsController`. Use
        // the captured alias names to hold that assumption honest: a new alias
        // under a different name would slip past the hardcoded receiver above and
        // leave its call sites unchecked, so assert every captured name is the
        // one the scrape covers. This also floors non-vacuity: an empty set
        // means the alias regex matched nothing.
        QVERIFY2(!aliasNames.isEmpty(), "the alias regex matched nothing — the alias receiver name may have changed");
        for (const QString& alias : aliasNames) {
            QVERIFY2(alias == QLatin1String("animationsController"),
                     qPrintable(QStringLiteral("a new alias '%1' targets animationsPage, but the tree-wide scrape "
                                               "above only covers 'animationsController' — add it there")
                                    .arg(alias)));
        }

        TestHelpers::TimingControllerFixture fx;
        auto& c = fx.c;
        const QMetaObject* meta = c.metaObject();
        QStringList unreachable;
        for (const QString& name : used) {
            const QByteArray raw = name.toUtf8();
            if (meta->indexOfProperty(raw.constData()) >= 0)
                continue;
            // By NAME, not signature: indexOfMethod needs an exact parameter
            // list, and QML reaches these through every overload.
            bool found = false;
            for (int i = 0; i < meta->methodCount() && !found; ++i)
                found = meta->method(i).name() == raw;
            if (!found)
                unreachable.append(name);
        }
        QVERIFY2(unreachable.isEmpty(),
                 qPrintable(QStringLiteral("QML calls these, but they are absent from the meta-object "
                                           "(missing Q_INVOKABLE / Q_PROPERTY): %1")
                                .arg(unreachable.join(QStringLiteral(", ")))));
    }

    // ─── No-override-switch direct-edit contracts ─────────────────────────

    /// Step 12 removes the per-event Override switch: timing controls are
    /// always visible and directly editable, and a card with overrides exposes
    /// a Reset button that clears both shader and timing overrides.
    void eventCardHasNoOverrideSwitchAndDirectEditingContractsHold()
    {
        // The card is the look, and AnimationEventState has the state and the writers.
        QString src;
        for (const char* file :
             {"/pages/animations/AnimationEventState.qml", "/pages/animations/AnimationEventCard.qml"}) {
            const QString qmlPath = QStringLiteral(P_MODULE_QML_DIR) + QLatin1String(file);
            const QString text = readFile(qmlPath);
            QVERIFY2(!text.isEmpty(), qPrintable(QStringLiteral("could not read ") + qmlPath));
            src += PlacementTest::stripComments(text);
        }
        static const QRegularExpression wsRe(QStringLiteral("\\s+"));
        const QString flat = QString(src).replace(wsRe, QStringLiteral(" "));

        // (1) Override switch and its latch machinery are absent.
        QVERIFY2(!flat.contains(QLatin1String("overrideSwitch")), "overrideSwitch must stay removed");
        QVERIFY2(!flat.contains(QLatin1String("engageOverridesUnder")), "card must not call engageOverridesUnder");
        QVERIFY2(!flat.contains(QLatin1String("_editingTiming")), "_editingTiming latch must stay removed");
        QVERIFY2(!flat.contains(QLatin1String("_timingEditorOpen")), "_timingEditorOpen must stay removed");

        // (2) Timing section is always shown and edits commit directly.
        QVERIFY2(flat.contains(QLatin1String("showTimingSection: true")),
                 "AnimationProfileEditor must keep showTimingSection: true");
        QVERIFY2(flat.contains(QLatin1String("onDurationEdited: root.commitDurationOverride()")),
                 "onDurationEdited must commit directly");
        QVERIFY2(flat.contains(QLatin1String("onCurveEdited: root.commitCurveOverride()")),
                 "onCurveEdited must commit directly");
        QVERIFY2(flat.contains(QLatin1String("onCurveRevertRequested: root._clearFieldOnAll(\"curve\")")),
                 "onCurveRevertRequested must clear curve directly");
        QVERIFY2(flat.contains(QLatin1String("onDurationRevertRequested: root._clearFieldOnAll(\"duration\")")),
                 "onDurationRevertRequested must clear duration directly");

        // (3) Reset button clears both shader and timing overrides.
        QVERIFY2(flat.contains(QLatin1String("objectName: \"resetOverrideButton\"")),
                 "card must expose resetOverrideButton");
        QVERIFY2(flat.contains(QLatin1String("if (root._anyWritePathSupportsShaderLeg()) "
                                             "root._clearShaderOverrideOnAll(); root._clearOverrideOnAll();")),
                 "resetOverrides must clear both shader and timing overrides");
    }

    /// The shader-ownership contracts that live ONLY in QML.
    ///
    /// None of these is reachable from C++. `setShaderOverrideOnPaths` receives
    /// an already-chosen parameter map, so no controller-level slot can tell
    /// "the card decided to carry the event's own values" from "the card decided
    /// to carry nothing". The decision itself is the thing under test, and it
    /// is made here. The caption and the remove button's arm are the same shape:
    /// derived properties feeding a label, with no observable that leaves the
    /// QML layer. A source scrape is what is left, and this suite already keeps
    /// one for exactly this hazard class two slots up.
    void shaderOwnershipContractsHoldInTheQml()
    {
        static const QRegularExpression wsRe(QStringLiteral("\\s+"));
        const auto flattened = [](const QString& path) {
            QString src = readFile(path);
            src = PlacementTest::stripComments(src);
            return src.replace(wsRe, QStringLiteral(" "));
        };

        const QString cardPath = QStringLiteral(P_MODULE_QML_DIR "/pages/animations/AnimationEventCard.qml");
        const QString editorPath = QStringLiteral(P_MODULE_QML_DIR "/pages/animations/AnimationProfileEditor.qml");
        const QString statePath = QStringLiteral(P_MODULE_QML_DIR "/pages/animations/AnimationEventState.qml");
        const QString state = flattened(statePath);
        QVERIFY2(!state.isEmpty(), qPrintable(QStringLiteral("could not read ") + statePath));
        const QString card = state + flattened(cardPath);
        const QString editor = flattened(editorPath);
        // Read failures first: without this every contains() below fails with a
        // message about the contract rather than about the missing file.
        QVERIFY2(!card.isEmpty(), qPrintable(QStringLiteral("could not read ") + cardPath));
        QVERIFY2(!editor.isEmpty(), qPrintable(QStringLiteral("could not read ") + editorPath));

        // (1) A promotion carries what the event STORES, never the resolved
        // map. `currentShaderParams` is the resolved one, so on an event that
        // tuned nothing it holds the ANCESTOR's values, and carrying it pins a
        // frozen copy of them, which severs the cascade this whole branch exists
        // to preserve. Reading the stored map answers both cases at once:
        // empty means there is nothing of this event's own to keep.
        QVERIFY2(card.contains(QStringLiteral(
                     "const ownParams = (root._primaryRawShader && root._primaryRawShader.parameters) || ({});")),
                 "the promotion no longer sources its parameters from what the event STORES");
        QVERIFY2(card.contains(QStringLiteral("const keepParams = sid.length > 0 && sid === "
                                              "root.currentShaderEffectId && Object.keys(ownParams).length > 0;")),
                 "the promotion test no longer requires the event to own parameters of its own");
        QVERIFY2(card.contains(QStringLiteral("root._setShaderOverrideOnAll(sid, keepParams ? ownParams : ({}));")),
                 "a promotion no longer carries the event's own params, or a switch no longer drops them");

        // (2) The remove control's two inputs stay group-aware. The label names
        // a pack only when EVERY path the click writes holds it, and the arm it
        // takes keys on whether any path owns one at all. A per-path spelling
        // would name one member's pack on a button that clears several.
        QVERIFY2(card.contains(QStringLiteral("shaderPackRemovable: root._anyWritePathOwnsShaderPack")),
                 "the remove button's arm is no longer chosen by the GROUP predicate");
        QVERIFY2(card.contains(QStringLiteral("shaderPackNameIsExact: root._allWritePathsHoldShownPack")),
                 "the remove button's label is no longer gated on every path holding the shown pack");

        // (3) No refusal latch. It was removed with the async-discard machinery
        // it existed for: since schema v8 no writer this card calls on a user
        // gesture can return the -1 that armed it, and the repeat-toast problem
        // it solved is handled controller-side by m_mergedWriteFailureToasted.
        // Pinned as an ABSENCE so a reintroduction has to be deliberate. A
        // latch that can never arm is dead code that reads as live safety.
        QVERIFY2(!card.contains(QStringLiteral("_writesRefused")),
                 "the refusal latch is back; it cannot arm, so it must not exist");

        // (4) The ownership caption's arms, in order. Ordering is the
        // contract: owning a pack outranks owning only parameters, the
        // orphaned-values spelling is nested INSIDE the params-only arm (a
        // stale map IS a params-only map, so a sibling arm would let the two
        // orderings disagree), and inherited-value is the fallthrough.
        QVERIFY2(editor.contains(
                     QStringLiteral("if (shaderOwnsPack) return PlacementI18n.i18n(\"Overridden for this event\");")),
                 "the caption's owned-pack arm changed");
        QVERIFY2(editor.contains(QStringLiteral("if (shaderOwnsParamsOnly) {")),
                 "the caption's params-only arm is no longer the outer test");
        QVERIFY2(editor.contains(
                     QStringLiteral("if (shaderParamsStale) return PlacementI18n.i18n(\"Following the inherited pack, "
                                    "with saved settings that no longer apply\");")),
                 "the caption's orphaned-parameters arm changed, or left the params-only arm");
        QVERIFY2(editor.contains(QStringLiteral("return PlacementI18n.i18n(\"Following the inherited "
                                                "pack, with settings of its own\");")),
                 "the caption's params-only arm changed");
        QVERIFY2(editor.contains(QStringLiteral("return PlacementI18n.i18n(\"Following the inherited value\");")),
                 "the caption's inherited fallthrough changed");
    }

    /// The dialog of a pack has a sentence for what the preview shows. Each
    /// event class has its own, and "appearance" has the default one.
    void packDialogCaptionsCoverEveryEventClass()
    {
        const QString path = QStringLiteral(P_MODULE_QML_DIR "/pages/library/LibraryPackDialog.qml");
        const QString src = PlacementTest::stripComments(readFile(path));
        QVERIFY2(!src.isEmpty(), qPrintable(path));
        const QStringList classTokens = PhosphorAnimation::ProfilePaths::allEventClassTokens();
        QVERIFY(classTokens.contains(QStringLiteral("appearance")));
        QStringList missing;
        for (const QString& token : classTokens) {
            if (token != QLatin1String("appearance")
                && !src.contains(QStringLiteral("case \"") + token + QStringLiteral("\":"))) {
                missing << token;
            }
        }
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QLatin1String(", "))));
    }

    // ─── Library bridge route ─────────────────────────────────────────────

    /// The Library page gives AnimationsPageController to the tab "Effects" as
    /// `bridge`, and the tab gives it to the dialog of a pack. Each name that
    /// the two use must be on the controller, except the optional ones, which
    /// the dialog asks for with a guard.
    void everyBridgeCallFromTheLibraryIsReachable()
    {
        const QSet<QString> documentedOptional{QStringLiteral("previewControllerFor"),
                                               QStringLiteral("previewKindFor")};
        const QString libraryDir = QStringLiteral(P_MODULE_QML_DIR "/pages/library");
        const QStringList routeFiles{libraryDir + QStringLiteral("/LibraryPackTab.qml"),
                                     libraryDir + QStringLiteral("/LibraryPackDialog.qml")};
        QSet<QString> used;
        static const QRegularExpression bridgeRe(QStringLiteral("\\bbridge\\.([A-Za-z_][A-Za-z0-9_]*)"));
        for (const QString& file : routeFiles) {
            const QString src = PlacementTest::stripComments(readFile(file));
            QVERIFY2(!src.isEmpty(), qPrintable(QStringLiteral("could not read ") + file));
            auto it = bridgeRe.globalMatch(src);
            while (it.hasNext())
                used.insert(it.next().captured(1));
        }
        QVERIFY2(!used.isEmpty(), "scraped no bridge.* names — the tab or receiver name moved");

        TestHelpers::TimingControllerFixture fx;
        auto& c = fx.c;
        const QMetaObject* meta = c.metaObject();
        QStringList unreachable;
        for (const QString& name : used) {
            if (documentedOptional.contains(name))
                continue;
            const QByteArray raw = name.toUtf8();
            if (meta->indexOfProperty(raw.constData()) >= 0)
                continue;
            bool found = false;
            for (int i = 0; i < meta->methodCount() && !found; ++i)
                found = meta->method(i).name() == raw;
            if (!found)
                unreachable.append(name);
        }
        QVERIFY2(unreachable.isEmpty(),
                 qPrintable(QStringLiteral("the library calls these on its bridge, but the animations "
                                           "route's controller lacks them: %1")
                                .arg(unreachable.join(QStringLiteral(", ")))));
    }

    // ─── Simple-page scope contract ───────────────────────────────────────

    /// Every event card on AnimationsSimplePage.qml must fall inside the
    /// `animations-simple` scope in animationpagescope.cpp. That scope drives
    /// the page's Reset, Discard and dirty walk, so a card whose path is not
    /// under one of the scope's roots is silently exempt from all three: the
    /// user edits it, the page reports itself clean, and Reset leaves it set.
    ///
    /// Mirror paths are held to the same contract. A mirror receives every
    /// write the primary does (AnimationEventCard's group writers loop
    /// `_writePaths`), so it is exactly as dependent on the scope's roots: a
    /// mirror declared outside them would be edited by the page, reported clean
    /// by it, and survive its Reset.
    ///
    /// The two lists were previously held together by a comment alone. This
    /// reads the QML as TEXT (no Qt Quick engine, no page construction) and
    /// pulls the eventPath and mirrorPaths literals straight out of the
    /// eventModel, so adding a card or a mirror there without widening the
    /// scope fails here.
    ///
    /// Scope limit, stated plainly: the parse sees `"eventPath": "…"` and
    /// `"mirrorPaths": [ … ]` string literals only. A path that came from a JS
    /// expression or a property reference would not be seen, and the page has
    /// never used one. The count guards below are what stop a rewrite in that
    /// style from turning this into a test that asserts nothing.
    void simpleScopeCoversEverySimplePageCard()
    {
        const QString qmlPath = QStringLiteral(P_MODULE_QML_DIR "/pages/animations/AnimationsSimplePage.qml");
        const QString src = readFile(qmlPath);
        QVERIFY2(!src.isEmpty(), qPrintable(QStringLiteral("could not read ") + qmlPath));

        static const QRegularExpression re(QStringLiteral("\"eventPath\"\\s*:\\s*\"([^\"]+)\""));
        QStringList cardPaths;
        auto it = re.globalMatch(src);
        while (it.hasNext())
            cardPaths.append(it.next().captured(1));

        // The page hosts five grouped cards today. A drop below that means the
        // regex or the file stopped matching rather than that a card was
        // removed, and the loop below would then pass vacuously.
        QVERIFY2(cardPaths.size() >= 5,
                 qPrintable(QStringLiteral("parsed only %1 eventPath literals from AnimationsSimplePage.qml")
                                .arg(cardPaths.size())));

        // Mirrors: pull each `"mirrorPaths": [...]` array body, then the string
        // literals inside it. Checked against the same scope and reported
        // through the same list as the primaries, since the consequence of an
        // out-of-scope mirror is identical.
        static const QRegularExpression mirrorArrayRe(QStringLiteral("\"mirrorPaths\"\\s*:\\s*\\[([^\\]]*)\\]"));
        static const QRegularExpression mirrorEntryRe(QStringLiteral("\"([^\"]+)\""));
        QStringList mirrorPaths;
        auto arrayIt = mirrorArrayRe.globalMatch(src);
        while (arrayIt.hasNext()) {
            const QString body = arrayIt.next().captured(1);
            auto entryIt = mirrorEntryRe.globalMatch(body);
            while (entryIt.hasNext())
                mirrorPaths.append(entryIt.next().captured(1));
        }

        // One mirror on the page today (the combined opened & closed card). Its
        // own non-vacuity floor, so a rewrite that stopped matching mirrors
        // fails here rather than silently checking the primaries alone.
        QVERIFY2(mirrorPaths.size() >= 1,
                 qPrintable(QStringLiteral("parsed only %1 mirrorPaths literals from AnimationsSimplePage.qml")
                                .arg(mirrorPaths.size())));
        cardPaths.append(mirrorPaths);

        const AnimationPageScope scope = animationPageScope(QStringLiteral("animations-simple"));
        QCOMPARE(scope.kind, AnimationPageScope::EventSubtree);
        // Collected rather than QVERIFY'd per row: a QVERIFY failure aborts the
        // slot, so the first out-of-scope card would hide every other one and
        // widening the scope would turn into a one-at-a-time hunt.
        QStringList outOfScope;
        for (const QString& path : cardPaths) {
            if (!animationPathInScope(path, scope))
                outOfScope.append(path);
        }
        QVERIFY2(outOfScope.isEmpty(),
                 qPrintable(QStringLiteral("simple-page cards outside the animations-simple scope: ")
                            + outOfScope.join(QLatin1String(", "))));
    }

    /// Every event-path literal a surface page spells must (a) name a real
    /// built-in path and (b) fall inside that page's own scope.
    ///
    /// Both halves fail silently without this. A path that is not in
    /// allBuiltInPaths() is refused by AnimationsPageController's writers, so the
    /// card renders normally and every control on it no-ops. The user toggles the
    /// override, picks a shader, drags the duration, and the card snaps back to
    /// inherited each refresh because nothing was ever written. A path that IS
    /// built-in but sits outside the page's scope writes fine and is then
    /// unreachable by that page's Reset and invisible to its dirty walk.
    ///
    /// An explicit table rather than a directory glob, deliberately: page ids are
    /// not derivable from filenames (AnimationsTransitionsPage →
    /// "animations-transitions", AnimationsMotionPage → "animations-motion"),
    /// and the General page has a ConfigOnly scope where the subtree assertion
    /// would be meaningless. Add a row when a surface page is
    /// added; the floor below catches a regex that stopped matching.
    void surfacePageCardsNameRealPathsInTheirOwnScope()
    {
        struct PageUnderTest
        {
            const char* qmlFile;
            const char* pageId;
            // The page's real card count, so a regex that half-matched is caught
            // rather than passing over a truncated list.
            int minCards;
        };
        static const PageUnderTest pages[] = {
            {"AnimationsTransitionsPage.qml", "animations-transitions", 24},
            {"AnimationsMotionPage.qml", "animations-motion", 38},
        };

        static const QRegularExpression re(QStringLiteral("\"eventPath\"\\s*:\\s*\"([^\"]+)\""));
        const QStringList builtIn = PhosphorAnimation::ProfilePaths::allBuiltInPaths();

        QStringList problems;
        for (const PageUnderTest& page : pages) {
            const QString qmlPath = QStringLiteral(P_MODULE_QML_DIR "/pages/animations/") + QLatin1String(page.qmlFile);
            const QString src = readFile(qmlPath);
            QVERIFY2(!src.isEmpty(), qPrintable(QStringLiteral("could not read ") + qmlPath));

            QStringList cardPaths;
            auto it = re.globalMatch(src);
            while (it.hasNext())
                cardPaths.append(it.next().captured(1));

            // Non-vacuity floor per page: a regex that stopped matching would
            // otherwise turn every row below into a pass over an empty list.
            QVERIFY2(cardPaths.size() >= page.minCards,
                     qPrintable(QStringLiteral("parsed only %1 eventPath literals from %2")
                                    .arg(cardPaths.size())
                                    .arg(QLatin1String(page.qmlFile))));

            const AnimationPageScope scope = animationPageScope(QLatin1String(page.pageId));
            QCOMPARE(scope.kind, AnimationPageScope::EventSubtree);
            for (const QString& path : cardPaths) {
                if (!builtIn.contains(path)) {
                    problems.append(QLatin1String(page.qmlFile) + QLatin1String(": ") + path
                                    + QLatin1String(" is not a built-in path"));
                }
                if (!animationPathInScope(path, scope)) {
                    problems.append(QLatin1String(page.qmlFile) + QLatin1String(": ") + path
                                    + QLatin1String(" is outside the ") + QLatin1String(page.pageId)
                                    + QLatin1String(" scope"));
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1String("; "))));
    }

    /// Every `previewController.<name>` AnimationPreviewPane.qml calls must
    /// exist on AnimationPreviewController. The decoration route carries the
    /// same guard for its own pane and deliberately excludes this file (its
    /// previewController is a different class), so without this mirror a
    /// renamed or mistyped invokable here is a silent runtime TypeError and
    /// a blank animation preview, not a build failure.
    void everyPreviewControllerCallFromTheAnimationPaneIsReachable()
    {
        const QString path = QStringLiteral(P_MODULE_QML_DIR "/pages/shaders/AnimationPreviewPane.qml");
        QString src = readFile(path);
        QVERIFY2(!src.isEmpty(), qPrintable(QStringLiteral("cannot read ") + path));

        // Comments stripped first, matching the decoration guard: a call that
        // survives only in prose is not a caller.
        src = PlacementTest::stripComments(src);

        static const QRegularExpression callRe(QStringLiteral("\\bpreviewController\\.([A-Za-z_][A-Za-z0-9_]*)"));
        QSet<QString> used;
        auto it = callRe.globalMatch(src);
        while (it.hasNext())
            used.insert(it.next().captured(1));
        QVERIFY2(!used.isEmpty(), "scraped no previewController.* names — the pane or receiver name moved");

        AnimationPreviewController c(nullptr, nullptr);
        const QMetaObject* meta = c.metaObject();
        QStringList unreachable;
        for (const QString& name : used) {
            const QByteArray raw = name.toUtf8();
            if (meta->indexOfProperty(raw.constData()) >= 0)
                continue;
            bool found = false;
            for (int i = 0; i < meta->methodCount() && !found; ++i)
                found = meta->method(i).name() == raw;
            if (!found)
                unreachable.append(name);
        }
        QVERIFY2(unreachable.isEmpty(),
                 qPrintable(QStringLiteral("AnimationPreviewPane calls these on previewController, but "
                                           "AnimationPreviewController lacks them: %1")
                                .arg(unreachable.join(QStringLiteral(", ")))));
    }

    /// The dialog of a pack loads the values before it shows, and makes the
    /// renderer of an overlay pack after it shows.
    ///
    /// A reset in onOpened is too late: the preview of a decoration pack then
    /// draws with the values of the pack before it. A renderer in
    /// onAboutToShow is too early: its shader compiles before the dialog is
    /// visible, so the dialog opens late. The renderer needs a GPU, so this
    /// test reads the source.
    void thePackDialogMakesTheZoneRendererAfterItOpens()
    {
        const QString dir = QStringLiteral(P_MODULE_QML_DIR "/pages/library");
        static const QRegularExpression spaceRe(QStringLiteral("\\s+"));
        const auto flat = [&dir](const QString& file) {
            return PlacementTest::stripComments(readFile(dir + file)).replace(spaceRe, QStringLiteral(" "));
        };
        const QString dialog = flat(QStringLiteral("/LibraryPackDialog.qml"));
        QVERIFY(dialog.contains(QLatin1String("onAboutToShow: root._reset()")));
        const int zoneAt = dialog.indexOf(QLatin1String("ZonePackPreview {"));
        QVERIFY(zoneAt > 0);
        const QString zone = dialog.mid(zoneAt, dialog.indexOf(QLatin1Char('}'), zoneAt) - zoneAt);
        QVERIFY2(zone.contains(QLatin1String("active: root.opened")), qPrintable(zone));
        // A window without the focus stops the clock. It keeps the preview.
        QVERIFY2(zone.contains(QLatin1String("animating: root._appActive")), qPrintable(zone));
        QVERIFY(!dialog.contains(QLatin1String("active: root.opened && root._appActive")));
        // A new pack gets a new preview.
        QVERIFY(dialog.contains(QLatin1String("root.packId === root._loadedPack")));

        const QString preview = flat(QStringLiteral("/ZonePackPreview.qml"));
        QVERIFY(preview.contains(QLatin1String("active: root.active && root.packId.length > 0")));
    }
};

QTEST_MAIN(TestAnimationsQmlContracts)
#include "test_animations_qml_contracts.moc"
