// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_librarysets.cpp
 * @brief The sets of the Library page, over the real stores of the three parts.
 *
 *   - A set holds the animations, the decorations and the overlays, and "Use"
 *     puts all three back.
 *   - A set file of each earlier version shows as a set with one part. Its file
 *     stays where it is and does not change.
 *   - An import takes the file of this version and of each earlier one.
 *   - A set with an entry that no part accepts is refused whole.
 */

#include "placementsettingsnamespace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorAnimation/ShaderProfile.h>
#include <PhosphorAnimation/ShaderProfileTree.h>
#include <PhosphorEngineRuntime/OverlayShaderTree.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>

#include "helpers/AnimationsControllerFixture.h"
#include "helpers/LayoutRegistryTestHelpers.h"
#include "helpers/StubSettings.h"
#include "helpers/TreeStubSettings.h"
#include "pages/decorationpagecontroller.h"
#include "pages/overlayspagecontroller.h"
#include "placementi18n.h"
#include "stores/librarysets.h"

using namespace PhosphorPlacementSettings;

namespace {

const QString kEvent = QStringLiteral("editor.snapIn");
const QString kSurface = QStringLiteral("osd");

/// The three controllers and the sets over them, in a data folder of its own.
struct Fixture
{
    TestHelpers::TimingControllerFixture animations;
    TreeStubSettings decorationSettings;
    DecorationPageController decorations{nullptr, &decorationSettings};
    StubSettings overlaySettings;
    std::unique_ptr<PhosphorZones::LayoutRegistry> layouts{
        TestHelpers::makeLayoutRegistry(QStringLiteral("phosphor-works/layouts"))};
    OverlaysPageController overlays{nullptr, layouts.get(), &overlaySettings, nullptr};
    LibrarySets sets{{.animations = animations.c.setsBridge(),
                      .decorations = decorations.setsBridge(),
                      .overlays = overlays.setsBridge()},
                     [this] {
                         return dir(ConfigDefaults::userLibrarySetsSubdir());
                     }};

    QString dir(const QString& subdir) const
    {
        return animations.guard.dataPath() + subdir;
    }

    /// Give each part one value: a duration, a chain and a global overlay.
    [[nodiscard]] bool setValues(int duration, const QString& decoration, const QString& overlay)
    {
        decorations.setChain(kSurface, QStringList{decoration});
        OverlayShaderTree tree;
        tree.setBaseline({overlay, {}});
        overlaySettings.setOverlayShaderTree(tree);
        return animations.c.setOverride(kEvent, {{QStringLiteral("duration"), duration}});
    }

    int duration() const
    {
        return animations.c.rawProfile(kEvent).value(QStringLiteral("duration")).toInt();
    }

    QString overlay() const
    {
        return overlaySettings.overlayShaderTree().baseline().shaderId;
    }

    bool active() const
    {
        return row(QStringLiteral("sets/evening")).value(QStringLiteral("active")).toBool();
    }

    QVariantMap row(const QString& id) const
    {
        const QVariantList rows = sets.availableSets();
        for (const QVariant& value : rows) {
            if (value.toMap().value(QStringLiteral("id")).toString() == id) {
                return value.toMap();
            }
        }
        return {};
    }

    QStringList ids() const
    {
        QStringList result;
        const QVariantList rows = sets.availableSets();
        for (const QVariant& value : rows) {
            result.append(value.toMap().value(QStringLiteral("id")).toString());
        }
        return result;
    }
};

/// The same with registries, which know the packs on this computer. There is
/// no overlay pack.
struct PackFixture
{
    TestHelpers::PopulatedControllerFixture animations;
    TreeStubSettings decorationSettings;
    DecorationPageController decorations{nullptr, &decorationSettings};
    StubSettings overlaySettings;
    std::unique_ptr<PhosphorZones::LayoutRegistry> layouts{
        TestHelpers::makeLayoutRegistry(QStringLiteral("phosphor-works/layouts"))};
    PhosphorEngineRuntime::ShaderRegistry overlayPacks;
    OverlaysPageController overlays{&overlayPacks, layouts.get(), &overlaySettings, nullptr};
    LibrarySets sets{{.animations = animations.c.setsBridge(),
                      .decorations = decorations.setsBridge(),
                      .overlays = overlays.setsBridge()},
                     [this] {
                         return animations.guard.dataPath() + ConfigDefaults::userLibrarySetsSubdir();
                     }};
};

/// The files of the earlier versions, as they wrote them.
const QByteArray kMotionFile = R"({
    "name": "Old", "description": "from before", "version": 2,
    "overrides": [{"path": "editor.snapIn", "profile": {"duration": 321}}]
})";
const QByteArray kFirstMotionFile = R"({
    "name": "Old", "version": 1,
    "overrides": [{"path": "editor.snapIn", "profile": {"duration": 321}}]
})";
const QByteArray kDecorationFile = R"({
    "name": "Old", "description": "from before", "version": 1,
    "overrides": [{"path": "osd", "profile": {"chain": ["glow"]}}]
})";
const QByteArray kOverlayFile = R"({
    "name": "Old", "description": "from before", "version": 1,
    "overrides": [{"path": "overlay:global", "profile": {"shaderId": "aurora"}}]
})";

bool writeFile(const QString& path, const QByteArray& text)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(text) == text.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void addOldFiles()
{
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<QString>("subdir");
    QTest::addColumn<QString>("id");
    QTest::newRow("animations") << kMotionFile << ConfigDefaults::userMotionSetsSubdir()
                                << QStringLiteral("animations/old");
    QTest::newRow("animations, first format")
        << kFirstMotionFile << ConfigDefaults::userMotionSetsSubdir() << QStringLiteral("animations/old");
    QTest::newRow("decorations") << kDecorationFile << ConfigDefaults::userDecorationSetsSubdir()
                                 << QStringLiteral("decorations/old");
    QTest::newRow("overlays") << kOverlayFile << ConfigDefaults::userOverlaySetsSubdir()
                              << QStringLiteral("overlays/old");
}

} // namespace

class TestLibrarySets : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void aSetHoldsTheThreeParts()
    {
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral(" Evening ")));
        QCOMPARE(f.ids(), QStringList{QStringLiteral("sets/evening")});
        QVariantMap row = f.row(QStringLiteral("sets/evening"));
        QCOMPARE(row.value(QStringLiteral("name")).toString(), QStringLiteral("Evening"));
        QCOMPARE(row.value(QStringLiteral("animations")).toBool(), true);
        QCOMPARE(row.value(QStringLiteral("surfaces")).toInt(), 1);
        QCOMPARE(row.value(QStringLiteral("overlays")).toInt(), 1);
        QCOMPARE(row.value(QStringLiteral("active")).toBool(), true);
        // The set is one file, and the folders of the earlier versions get none.
        QVERIFY(QFileInfo::exists(f.dir(ConfigDefaults::userLibrarySetsSubdir()) + QStringLiteral("/evening.json")));
        QVERIFY(!QFileInfo::exists(f.dir(ConfigDefaults::userMotionSetsSubdir()) + QStringLiteral("/evening.json")));

        QVERIFY(f.setValues(444, QStringLiteral("glow"), QStringLiteral("aurora")));
        QCOMPARE(f.row(QStringLiteral("sets/evening")).value(QStringLiteral("active")).toBool(), false);
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        QCOMPARE(f.duration(), 222);
        QCOMPARE(f.decorations.chainAt(kSurface), QStringList{QStringLiteral("border")});
        QCOMPARE(f.overlay(), QStringLiteral("cosmic"));
        QCOMPARE(f.row(QStringLiteral("sets/evening")).value(QStringLiteral("active")).toBool(), true);
    }

    /// One part that differs is enough: the app does not have the values of the
    /// set.
    void aSetIsActiveOnlyWithEachPart()
    {
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QVERIFY(f.setValues(223, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(!f.active());
        QVERIFY(f.setValues(222, QStringLiteral("glow"), QStringLiteral("cosmic")));
        QVERIFY(!f.active());
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("aurora")));
        QVERIFY(!f.active());
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.active());
    }

    void anOldSetShowsAndKeepsItsFile_data()
    {
        addOldFiles();
    }

    void anOldSetShowsAndKeepsItsFile()
    {
        QFETCH(QByteArray, text);
        QFETCH(QString, subdir);
        QFETCH(QString, id);
        Fixture f;
        const QString path = f.dir(subdir) + QStringLiteral("/old.json");
        QVERIFY(writeFile(path, text));
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));

        QCOMPARE(f.ids(), QStringList{id});
        const QVariantMap row = f.row(id);
        const QString part = id.section(QLatin1Char('/'), 0, 0);
        QCOMPARE(row.value(QStringLiteral("name")).toString(), QStringLiteral("Old"));
        QCOMPARE(row.value(QStringLiteral("animations")).toBool(), part == QLatin1String("animations"));
        QCOMPARE(row.value(QStringLiteral("surfaces")).toInt(), part == QLatin1String("decorations") ? 1 : 0);
        QCOMPARE(row.value(QStringLiteral("overlays")).toInt(), part == QLatin1String("overlays") ? 1 : 0);
        QCOMPARE(row.value(QStringLiteral("active")).toBool(), false);

        // "Use" changes only the part of the set.
        QVERIFY(f.sets.applySet(id));
        QCOMPARE(f.duration(), part == QLatin1String("animations") ? 321 : 222);
        QCOMPARE(f.decorations.chainAt(kSurface),
                 QStringList{part == QLatin1String("decorations") ? QStringLiteral("glow") : QStringLiteral("border")});
        QCOMPARE(f.overlay(), part == QLatin1String("overlays") ? QStringLiteral("aurora") : QStringLiteral("cosmic"));
        QCOMPARE(f.row(id).value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(readFile(path), text);
    }

    void anImportTakesAnOldFile_data()
    {
        addOldFiles();
    }

    void anImportTakesAnOldFile()
    {
        QFETCH(QByteArray, text);
        QFETCH(QString, subdir);
        QFETCH(QString, id);
        Fixture f;
        QTemporaryDir other;
        const QString path = other.filePath(QStringLiteral("my set.json"));
        QVERIFY(writeFile(path, text));
        QSignalSpy messages(&f.sets, &LibrarySets::toastRequested);
        // A drop gives an address, and the dialog can give a path.
        QVERIFY(f.sets.importSet(QUrl::fromLocalFile(path).toString()));
        QVERIFY(f.sets.importSet(path));
        QVERIFY(messages.isEmpty());
        QVERIFY(f.ids().contains(id));
        QCOMPARE(f.ids().size(), 2);
        QCOMPARE(QDir(f.dir(subdir)).entryList({QStringLiteral("*.json")}).size(), 2);
        QCOMPARE(readFile(path), text);
    }

    void anExportedSetComesBack()
    {
        Fixture f;
        QTemporaryDir other;
        const QString path = other.filePath(QStringLiteral("evening.json"));
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QVERIFY(f.sets.exportSet(QStringLiteral("sets/evening"), path));
        QVERIFY(f.sets.removeSet(QStringLiteral("sets/evening")));
        QVERIFY(f.ids().isEmpty());
        QVERIFY(f.sets.importSet(path));
        QCOMPARE(f.ids(), QStringList{QStringLiteral("sets/evening")});
        QVERIFY(f.setValues(444, QStringLiteral("glow"), QStringLiteral("aurora")));
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        QCOMPARE(f.duration(), 222);
    }

    void aSetWithAnUnknownEntryIsRefusedWhole_data()
    {
        QTest::addColumn<QByteArray>("entry");
        QTest::newRow("unknown part") << QByteArray(R"({"path": "sounds.start", "profile": {"chain": ["glow"]}})");
        QTest::newRow("no part") << QByteArray(R"({"path": "osd", "profile": {"chain": ["glow"]}})");
        QTest::newRow("no path in the part")
            << QByteArray(R"({"path": "decorations.", "profile": {"chain": ["glow"]}})");
        QTest::newRow("the part refuses the path")
            << QByteArray(R"({"path": "decorations.nowhere", "profile": {"chain": ["glow"]}})");
        QTest::newRow("the part refuses the values")
            << QByteArray(R"({"path": "animations.editor.snapIn", "profile": {"chain": ["glow"]}})");
        QTest::newRow("not an object") << QByteArray("3");
    }

    void aSetWithAnUnknownEntryIsRefusedWhole()
    {
        QFETCH(QByteArray, entry);
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        const QByteArray text = R"({"name": "Wrong", "version": 1, "overrides": [
            {"path": "overlays.overlay:global", "profile": {"shaderId": "aurora"}}, )"
            + entry + "]}";
        QVERIFY(QJsonDocument::fromJson(text).isObject());
        QTemporaryDir other;
        QVERIFY(writeFile(other.filePath(QStringLiteral("wrong.json")), text));
        QSignalSpy messages(&f.sets, &LibrarySets::toastRequested);
        QVERIFY(!f.sets.importSet(other.filePath(QStringLiteral("wrong.json"))));
        QCOMPARE(messages.size(), 1);

        // A file that the user puts into the folder by hand.
        QVERIFY(writeFile(f.dir(ConfigDefaults::userLibrarySetsSubdir()) + QStringLiteral("/wrong.json"), text));
        QVERIFY(!f.sets.applySet(QStringLiteral("sets/wrong")));
        QCOMPARE(messages.size(), 2);
        QCOMPARE(f.overlay(), QStringLiteral("cosmic"));
    }

    /// A file that no store accepts gets the reason of the store of its kind.
    void aRefusedFileGetsItsOwnReason_data()
    {
        const QString newer = PlacementI18n::tr("That set was written by a newer version of the program.");
        const QString missing = PlacementI18n::tr(
            "That set could not be imported. It may need packs or entries this version does not have.");
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<QString>("message");
        QTest::newRow("an animation with an illegal pack id")
            << QByteArray(R"({"name": "X", "version": 2, "overrides": [
                {"path": "osd.show", "profile": {"shader": {"effectId": "../gone"}}}]})")
            << missing;
        QTest::newRow("a newer set of animations") << QByteArray(R"({"name": "X", "version": 3, "overrides": [
                {"path": "nowhere", "profile": {"duration": 1}}]})")
                                                   << newer;
        QTest::newRow("a newer set of decorations") << QByteArray(R"({"name": "X", "version": 2, "overrides": [
                {"path": "nowhere", "profile": {"chain": ["glow"]}}]})")
                                                    << newer;
        QTest::newRow("an overlay with an illegal pack id") << QByteArray(R"({"name": "X", "version": 1, "overrides": [
                {"path": "overlay:global", "profile": {"shaderId": "../gone"}}]})")
                                                            << missing;
        QTest::newRow("a part with an illegal pack id") << QByteArray(R"({"name": "X", "version": 1, "overrides": [
                {"path": "overlays.overlay:global", "profile": {"shaderId": "../gone"}}]})")
                                                        << missing;
        QTest::newRow("an envelope key that no part takes")
            << QByteArray(R"({"name": "X", "version": 1, "baseline": {}, "overrides": [
                {"path": "decorations.osd", "profile": {"chain": ["glow"]}}]})")
            << missing;
        QTest::newRow("an empty set of animations")
            << QByteArray(R"({"name": "X", "version": 2, "overrides": []})") << PlacementI18n::tr("That set is empty.");
        QTest::newRow("no set") << QByteArray("[]") << PlacementI18n::tr("That file is not a readable set.");
    }

    void aRefusedFileGetsItsOwnReason()
    {
        QFETCH(QByteArray, text);
        QFETCH(QString, message);
        if (!TestHelpers::PopulatedControllerFixture::dataAvailable()) {
            QSKIP("no animation packs");
        }
        PackFixture f;
        QTemporaryDir other;
        const QString path = other.filePath(QStringLiteral("refused.json"));
        QVERIFY(writeFile(path, text));
        QSignalSpy messages(&f.sets, &LibrarySets::toastRequested);
        QVERIFY(!f.sets.importSet(path));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.first().first().toString(), message);
        QVERIFY(f.sets.availableSets().isEmpty());
    }

    /// An event, a surface or a layout can name a pack that is not installed.
    /// The settings file keeps the name, and a set does too, so the look comes
    /// back with the pack.
    void aSetKeepsTheNameOfAMissingPack()
    {
        if (!TestHelpers::PopulatedControllerFixture::dataAvailable()) {
            QSKIP("no animation packs");
        }
        const QString goneId = QStringLiteral("gone");
        const QString event = QStringLiteral("osd.show");
        const QString group = QStringLiteral("window.appearance");
        PackFixture f;
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Columns"), f.layouts.get());
        f.layouts->addLayout(layout);
        const QString layoutId = layout->id().toString();

        PhosphorAnimationShaders::ShaderProfile gone;
        gone.effectId = goneId;
        PhosphorAnimationShaders::ShaderProfile tuned = gone;
        tuned.parameters = QVariantMap{{QStringLiteral("strength"), 0.5}};
        PhosphorAnimationShaders::ShaderProfileTree shaders;
        shaders.setOverride(event, tuned);
        shaders.setOverride(group, gone);
        const OverlayShaderProfile overlay{goneId, {{QStringLiteral("speed"), 2}}};
        OverlayShaderTree overlays;
        overlays.setBaseline(overlay);
        overlays.setOverride(layoutId, overlay);
        f.animations.settings.setShaderProfileTree(shaders);
        QVERIFY(f.animations.c.setOverride(event, {{QStringLiteral("duration"), 222}}));
        f.decorations.setChain(kSurface, QStringList{goneId});
        f.overlaySettings.setOverlayShaderTree(overlays);

        // A lambda that captures the fixture gives a warning in a unity build, because its type has no name outside.
        auto& sets = f.sets;
        auto& animationSettings = f.animations.settings;
        auto& decorations = f.decorations;
        auto& decorationSettings = f.decorationSettings;
        auto& overlaySettings = f.overlaySettings;
        const auto row = [&] {
            return sets.availableSets().value(0).toMap();
        };
        const auto setOtherValues = [&] {
            animationSettings.setShaderProfileTree({});
            decorations.setChain(kSurface, QStringList{QStringLiteral("glow")});
            overlaySettings.setOverlayShaderTree({});
        };
        const auto checkValues = [&] {
            const auto tree = animationSettings.shaderProfileTree();
            QCOMPARE(tree.directOverride(event), tuned);
            QCOMPARE(tree.directOverride(group), gone);
            // An event of the group continues to get the pack from the group.
            QVERIFY(!tree.hasOverride(group + QStringLiteral(".open")));
            QCOMPARE(decorationSettings.decorationProfileTree().directOverride(kSurface).chain,
                     std::optional(QStringList{goneId}));
            QCOMPARE(overlaySettings.overlayShaderTree().baseline(), overlay);
            QCOMPARE(overlaySettings.overlayShaderTree().directOverride(layoutId), overlay);
            QCOMPARE(row().value(QStringLiteral("active")).toBool(), true);
        };

        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QCOMPARE(row().value(QStringLiteral("animations")).toBool(), true);
        QCOMPARE(row().value(QStringLiteral("overlays")).toInt(), 2);
        QVERIFY(row().value(QStringLiteral("surfaces")).toInt() > 0);
        QCOMPARE(row().value(QStringLiteral("active")).toBool(), true);

        setOtherValues();
        QCOMPARE(row().value(QStringLiteral("active")).toBool(), false);
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        checkValues();
        if (QTest::currentTestFailed()) {
            return;
        }

        // The same after an export and an import.
        QTemporaryDir other;
        const QString path = other.filePath(QStringLiteral("evening.json"));
        QVERIFY(f.sets.exportSet(QStringLiteral("sets/evening"), path));
        QVERIFY(f.sets.removeSet(QStringLiteral("sets/evening")));
        setOtherValues();
        QVERIFY(f.sets.importSet(path));
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        checkValues();
        if (QTest::currentTestFailed()) {
            return;
        }

        // A card still takes only a pack that it can show.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("unknown effectId")));
        QVERIFY(!f.animations.c.setShaderOverride(event, QStringLiteral("other-gone"), {}));
    }

    /// Only a file that was written by hand has such an id. The set leaves it
    /// out and keeps all other values.
    void anIllegalPackIdDoesNotPreventASave()
    {
        if (!TestHelpers::PopulatedControllerFixture::dataAvailable()) {
            QSKIP("no animation packs");
        }
        PackFixture f;
        PhosphorAnimationShaders::ShaderProfile illegal;
        illegal.effectId = QStringLiteral("../illegal");
        PhosphorAnimationShaders::ShaderProfileTree shaders;
        shaders.setOverride(QStringLiteral("osd.show"), illegal);
        shaders.setOverride(QStringLiteral("window.appearance"), illegal);
        f.animations.settings.setShaderProfileTree(shaders);
        QVERIFY(f.animations.c.setOverride(QStringLiteral("osd.show"), {{QStringLiteral("duration"), 222}}));
        OverlayShaderTree overlays;
        overlays.setBaseline({QStringLiteral("../illegal"), {}});
        f.overlaySettings.setOverlayShaderTree(overlays);

        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        const QByteArray text = readFile(f.animations.guard.dataPath() + ConfigDefaults::userLibrarySetsSubdir()
                                         + QStringLiteral("/evening.json"));
        QVERIFY(!text.contains("illegal"));
        QVERIFY(text.contains("222"));
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
    }

    /// The set replaces all of the effect of an event, so it is active after
    /// "Use". A preset or values that the user picked later do not stay.
    void useReplacesAllOfAnEffect_data()
    {
        QTest::addColumn<QByteArray>("effect");
        QTest::newRow("no preset") << QByteArray(R"({"effectId": "gone", "parameters": {"a": 1}})");
        QTest::newRow("no changed values") << QByteArray(R"({"effectId": "gone", "parameters": {}})");
        QTest::newRow("no pack") << QByteArray(R"({"effectId": ""})");
        QTest::newRow("only values") << QByteArray(R"({"parameters": {"a": 1}})");
        QTest::newRow("only a preset") << QByteArray(R"({"presetId": "calm"})");
        QTest::newRow("no preset of a parent") << QByteArray(R"({"effectId": "gone", "presetId": ""})");
    }

    void useReplacesAllOfAnEffect()
    {
        QFETCH(QByteArray, effect);
        const auto profile = [](const QByteArray& text) {
            return PhosphorAnimationShaders::ShaderProfile::fromJson(QJsonDocument::fromJson(text).object());
        };
        const QString event = QStringLiteral("osd.show");
        Fixture f;
        PhosphorAnimationShaders::ShaderProfileTree tree;
        tree.setOverride(event, profile(effect));
        f.animations.settings.setShaderProfileTree(tree);
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));

        tree.setOverride(event, profile(R"({"effectId": "gone", "parameters": {"b": 2}, "presetId": "loud"})"));
        f.animations.settings.setShaderProfileTree(tree);
        QVERIFY(!f.active());
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        QCOMPARE(f.animations.settings.shaderProfileTree().directOverride(event), profile(effect));
        QVERIFY(f.active());
    }

    /// An event with a duration comes first in the file, and its group later.
    /// "Use" must not compare the event with the old pack of the group.
    void useSetsAGroupBeforeItsEvents()
    {
        const QString event = QStringLiteral("osd.show");
        const QString group = QStringLiteral("osd");
        const auto pack = [](const QString& id) {
            PhosphorAnimationShaders::ShaderProfile profile;
            profile.effectId = id;
            return profile;
        };
        Fixture f;
        PhosphorAnimationShaders::ShaderProfileTree tree;
        tree.setOverride(event, pack(QStringLiteral("first")));
        tree.setOverride(group, pack(QStringLiteral("second")));
        f.animations.settings.setShaderProfileTree(tree);
        QVERIFY(f.animations.c.setOverride(event, {{QStringLiteral("duration"), 222}}));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));

        PhosphorAnimationShaders::ShaderProfileTree other;
        other.setOverride(group, pack(QStringLiteral("first")));
        f.animations.settings.setShaderProfileTree(other);
        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        QCOMPARE(f.animations.settings.shaderProfileTree().resolve(event).effectiveEffectId(), QStringLiteral("first"));
        QCOMPARE(f.animations.settings.shaderProfileTree().resolve(group).effectiveEffectId(),
                 QStringLiteral("second"));
        QVERIFY(f.active());
    }

    /// "Use" leaves out an effect that the event gets from its group. The set is
    /// active all the same, also when the event has a duration.
    void aSetWithAnInheritedEffectIsActiveAfterUse()
    {
        const QString event = QStringLiteral("osd.show");
        PhosphorAnimationShaders::ShaderProfile pack;
        pack.effectId = QStringLiteral("first");
        Fixture f;
        PhosphorAnimationShaders::ShaderProfileTree tree;
        tree.setOverride(event, pack);
        tree.setOverride(QStringLiteral("osd"), pack);
        f.animations.settings.setShaderProfileTree(tree);
        QVERIFY(f.animations.c.setOverride(event, {{QStringLiteral("duration"), 222}}));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QVERIFY(f.active());

        QVERIFY(f.sets.applySet(QStringLiteral("sets/evening")));
        QVERIFY(!f.animations.settings.shaderProfileTree().hasOverride(event));
        QVERIFY(f.active());

        // The set holds the pack for the event too, so another group does not change it.
        pack.effectId = QStringLiteral("second");
        tree = {};
        tree.setOverride(QStringLiteral("osd"), pack);
        f.animations.settings.setShaderProfileTree(tree);
        QVERIFY(!f.active());
    }

    void aSetOfANewerVersionIsRefused()
    {
        Fixture f;
        QTemporaryDir other;
        const QString path = other.filePath(QStringLiteral("newer.json"));
        QVERIFY(writeFile(path, R"({"name": "Newer", "version": 2, "overrides": [
            {"path": "overlays.overlay:global", "profile": {"shaderId": "aurora"}}]})"));
        QSignalSpy messages(&f.sets, &LibrarySets::toastRequested);
        QVERIFY(!f.sets.importSet(path));
        QCOMPARE(messages.size(), 1);
        QVERIFY2(messages.first().first().toString().contains(QLatin1String("newer version")),
                 qPrintable(messages.first().first().toString()));
        QVERIFY(f.ids().isEmpty());
    }

    void saveReplacesOnlyWithTheAnswerYes()
    {
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QCOMPARE(f.sets.existingSetName(QStringLiteral("evening")), QString());
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QCOMPARE(f.sets.existingSetName(QStringLiteral(" evening ")), QStringLiteral("Evening"));

        QVERIFY(f.setValues(444, QStringLiteral("border"), QStringLiteral("cosmic")));
        QSignalSpy messages(&f.sets, &LibrarySets::toastRequested);
        QVERIFY(!f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(f.row(QStringLiteral("sets/evening")).value(QStringLiteral("active")).toBool(), false);
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening"), true));
        QCOMPARE(f.row(QStringLiteral("sets/evening")).value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(f.ids().size(), 1);
    }

    /// The page shows no description, so the user cannot write a lost one again.
    void aReplaceKeepsTheDescription()
    {
        Fixture f;
        const QString path = f.dir(ConfigDefaults::userLibrarySetsSubdir()) + QStringLiteral("/evening.json");
        const auto root = [&path] {
            return QJsonDocument::fromJson(readFile(path)).object();
        };
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        QVERIFY(!root().contains(QLatin1String("description")));

        QJsonObject described = root();
        described.insert(QStringLiteral("description"), QStringLiteral("from a friend"));
        QVERIFY(writeFile(path, QJsonDocument(described).toJson()));
        QVERIFY(f.setValues(444, QStringLiteral("glow"), QStringLiteral("aurora")));
        // Spaces at the ends and capital letters make no other file.
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral(" evening "), true));

        QCOMPARE(root().value(QLatin1String("description")).toString(), QStringLiteral("from a friend"));
        QCOMPARE(root().value(QLatin1String("name")).toString(), QStringLiteral("evening"));
        // The values are the new ones.
        QVERIFY(root().value(QLatin1String("overrides")) != described.value(QLatin1String("overrides")));
        QVERIFY(f.active());

        // A new set does not take the description of another one.
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Night"), true));
        const QString night = f.dir(ConfigDefaults::userLibrarySetsSubdir()) + QStringLiteral("/night.json");
        QVERIFY(!QJsonDocument::fromJson(readFile(night)).object().contains(QLatin1String("description")));
    }

    /// A save never replaces a set of an earlier version, so the two show.
    void anOldSetCanHaveTheNameOfANewOne()
    {
        Fixture f;
        const QString path = f.dir(ConfigDefaults::userDecorationSetsSubdir()) + QStringLiteral("/old.json");
        QVERIFY(writeFile(path, kDecorationFile));
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QCOMPARE(f.sets.existingSetName(QStringLiteral("Old")), QString());
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Old")));
        QCOMPARE(f.ids(), (QStringList{QStringLiteral("sets/old"), QStringLiteral("decorations/old")}));
        QCOMPARE(readFile(path), kDecorationFile);
        QVERIFY(f.sets.removeSet(QStringLiteral("sets/old")));
        QCOMPARE(f.ids(), QStringList{QStringLiteral("decorations/old")});
    }

    void aRenameKeepsTheDescription()
    {
        Fixture f;
        const QString dir = f.dir(ConfigDefaults::userDecorationSetsSubdir());
        QVERIFY(writeFile(dir + QStringLiteral("/old.json"), kDecorationFile));
        const QString id = QStringLiteral("decorations/old");
        QVERIFY(f.sets.canRenameSet(id, QStringLiteral("old")));
        QVERIFY(!f.sets.canRenameSet(id, QStringLiteral(" ")));
        QVERIFY(f.sets.renameSet(id, QStringLiteral("Morning")));
        QCOMPARE(f.ids(), QStringList{QStringLiteral("decorations/morning")});
        const QJsonObject root = QJsonDocument::fromJson(readFile(dir + QStringLiteral("/morning.json"))).object();
        QCOMPARE(root.value(QLatin1String("name")).toString(), QStringLiteral("Morning"));
        QCOMPARE(root.value(QLatin1String("description")).toString(), QStringLiteral("from before"));

        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("One")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Two")));
        QVERIFY(!f.sets.canRenameSet(QStringLiteral("sets/one"), QStringLiteral("Two")));
        // The names of two folders do not meet.
        QVERIFY(f.sets.canRenameSet(QStringLiteral("sets/one"), QStringLiteral("Morning")));
    }

    void anUnknownIdDoesNothing()
    {
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QVERIFY(f.sets.saveCurrentAsSet(QStringLiteral("Evening")));
        for (const QString& id : {QString(), QStringLiteral("evening"), QStringLiteral("sets/none"),
                                  QStringLiteral("nowhere/evening"), QStringLiteral("overlays/evening")}) {
            QVERIFY2(!f.sets.applySet(id), qPrintable(id));
            QVERIFY2(!f.sets.removeSet(id), qPrintable(id));
            QVERIFY2(!f.sets.canRenameSet(id, QStringLiteral("Night")), qPrintable(id));
            QVERIFY2(!f.sets.renameSet(id, QStringLiteral("Night")), qPrintable(id));
        }
        QCOMPARE(f.ids(), QStringList{QStringLiteral("sets/evening")});
    }

    void theSetsAreInTheOrderOfTheirNames()
    {
        Fixture f;
        QVERIFY(writeFile(f.dir(ConfigDefaults::userDecorationSetsSubdir()) + QStringLiteral("/old.json"),
                          kDecorationFile));
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        for (const char* name : {"Set 10", "set 2", "Zebra", "apple"}) {
            QVERIFY(f.sets.saveCurrentAsSet(QLatin1String(name)));
        }
        QCOMPARE(
            f.ids(),
            (QStringList{QStringLiteral("sets/apple"), QStringLiteral("decorations/old"), QStringLiteral("sets/set-2"),
                         QStringLiteral("sets/set-10"), QStringLiteral("sets/zebra")}));
    }

    /// The mark "Active" follows the values of each part.
    void aChangeOfAPartTellsThePage()
    {
        Fixture f;
        QVERIFY(f.setValues(222, QStringLiteral("border"), QStringLiteral("cosmic")));
        QCoreApplication::processEvents();
        QSignalSpy changed(&f.sets, &LibrarySets::setsChanged);
        f.decorations.setChain(kSurface, QStringList{QStringLiteral("glow")});
        QTRY_VERIFY(!changed.isEmpty());
        QCoreApplication::processEvents();
        changed.clear();
        OverlayShaderTree tree;
        tree.setBaseline({QStringLiteral("aurora"), {}});
        f.overlaySettings.setOverlayShaderTree(tree);
        QTRY_VERIFY(!changed.isEmpty());
        QCoreApplication::processEvents();
        changed.clear();
        QVERIFY(f.animations.c.setOverride(kEvent, {{QStringLiteral("duration"), 444}}));
        QTRY_VERIFY(!changed.isEmpty());
    }
};

QTEST_MAIN(TestLibrarySets)
#include "test_librarysets.moc"
