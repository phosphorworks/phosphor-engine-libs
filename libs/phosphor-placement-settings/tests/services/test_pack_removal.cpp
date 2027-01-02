// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// PackRemoval: the question before the delete of a pack names each place that
// uses it, and the delete stages "None", or the rest of the chain, at these
// places. A failed delete changes no setting. Each test has its own data
// folder, and the trash is in it.

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorPointer/PointerShaderRegistry.h>
#include <PhosphorSurface/DecorationProfileTree.h>
#include <PhosphorSurface/DecorationSurfaceRegistry.h>
#include <PhosphorSurface/SurfacePackLocation.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>

#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TreeStubSettings.h"
#include "pageids.h"
#include "pages/animationspagecontroller.h"
#include "pages/decorationpagecontroller.h"
#include "pages/overlayspagecontroller.h"
#include "placementsettingsnamespace.h"
#include "rules/rulecontroller.h"
#include "rules/rulemodel.h"
#include "services/packremoval.h"

using namespace PhosphorPlacementSettings;
using namespace PhosphorRules;
namespace ActionParam = PhosphorEngineRules::ActionParam;
namespace ActionType = PhosphorEngineRules::ActionType;
using PhosphorEngineRuntime::ConfigDefaults;

namespace {

const QString kInk = QStringLiteral("ink");
const QString kToTrash = QStringLiteral("The pack goes to the trash.");

Rule ruleFor(const QString& name, QLatin1StringView type, const QJsonObject& params)
{
    Rule rule;
    rule.id = QUuid::createUuid();
    rule.name = name;
    // An overlay belongs to a screen, and the other packs to a window.
    const bool isOverlay = type == ActionType::OverrideOverlayShader;
    // The Rules page shows no name that is the same as the match.
    rule.match = MatchExpression::makeLeaf(isOverlay ? Field::ScreenId : Field::AppId, Operator::Equals,
                                           QString(QStringLiteral("match of ") + name));
    RuleAction action;
    action.type = QString(type);
    action.params = params;
    rule.actions = {action};
    return rule;
}

/// The data folder of one test with the packs, and the rules.
struct Fixture
{
    TestHelpers::IsolatedConfigGuard guard;
    QTemporaryDir included;
    RuleController rules{scopedPageId(QStringLiteral("rules"))};
    PackRemoval removal{&rules};
    QSignalSpy toasts{&removal, &PackRemoval::toastRequested};

    static bool writePack(const QString& root, const QString& folder, const QByteArray& name, const QString& id = kInk)
    {
        const QString pack = root + QLatin1Char('/') + folder;
        QFile metadata(pack + QStringLiteral("/metadata.json"));
        QFile shader(pack + QStringLiteral("/effect.frag"));
        return QDir().mkpath(pack) && metadata.open(QIODevice::WriteOnly) && shader.open(QIODevice::WriteOnly)
            && metadata.write(R"({"id": ")" + id.toUtf8() + R"(", "name": ")" + name
                              + R"(", "fragmentShader": "effect.frag"})")
            > 0
            && shader.write("void main() {}\n") > 0;
    }

    QString userFolder(const QString& subdir) const
    {
        return QDir::cleanPath(guard.dataPath() + subdir);
    }

    /// Scan the included packs and those of the user in @p subdir.
    template<typename Registry>
    void scan(Registry& registry, const QString& subdir) const
    {
        registry.setUserPath(userFolder(subdir));
        registry.addSearchPaths({included.path(), userFolder(subdir)}, PhosphorFsLoader::LiveReload::Off);
    }

    bool isInTrash(const QString& folder) const
    {
        return QFileInfo::exists(guard.dataPath() + QStringLiteral("/Trash/files/") + folder);
    }

    bool removeTrash() const
    {
        QFile file(guard.dataPath() + QStringLiteral("/Trash"));
        return file.open(QIODevice::WriteOnly);
    }
};

QVariantMap effectRow(const QString& type = {})
{
    QVariantMap row{{QStringLiteral("id"), kInk}};
    if (!type.isEmpty()) {
        row.insert(QStringLiteral("type"), type);
    }
    return row;
}

/// The row of the overlay "Broken Ink". The registry makes its id from the one in the file.
QVariantMap overlayRow(const OverlaysPageController& page)
{
    for (const QVariant& pack : page.availableShaderEffects()) {
        if (pack.toMap().value(QStringLiteral("name")).toString() == QLatin1String("Broken Ink")) {
            return pack.toMap();
        }
    }
    return {};
}

QStringList labels(const QVariantList& usages)
{
    QStringList list;
    for (const QVariant& usage : usages) {
        list.append(usage.toMap().value(QStringLiteral("label")).toString());
    }
    return list;
}

} // namespace

class TestPackRemoval : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // A host program sets this folder.
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(QStringLiteral("packs-test/surface"));
    }

    void anEffectWithoutAUse()
    {
        Fixture f;
        const QString folder = f.userFolder(ConfigDefaults::userAnimationsSubdir());
        QVERIFY(Fixture::writePack(folder, kInk, "Broken Ink"));
        PhosphorAnimationShaders::AnimationShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userAnimationsSubdir());
        Settings settings;
        AnimationsPageController page{&registry, &settings};
        QCOMPARE(f.removal.question(&page, effectRow()), kToTrash);
        QVERIFY(f.removal.remove(&page, effectRow()));
        QVERIFY(f.isInTrash(kInk));
        QVERIFY(!QFileInfo::exists(folder + QStringLiteral("/ink")));
        QVERIFY(f.toasts.isEmpty());
        QVERIFY(!f.rules.isDirty());
    }

    void anEffectGoesOnWithNone()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userAnimationsSubdir()), kInk, "Broken Ink"));
        PhosphorAnimationShaders::AnimationShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userAnimationsSubdir());
        Settings settings;
        AnimationsPageController page{&registry, &settings};
        const QString open = QStringLiteral("window.appearance.open");
        const QString close = QStringLiteral("window.appearance.close");
        page.setShaderOverride(open, kInk, {});
        const QStringList one = labels(page.shaderEffectUsages(kInk));
        QCOMPARE(one.size(), 1);
        QCOMPARE(f.removal.question(&page, effectRow()),
                 kToTrash + QStringLiteral(" %1 goes on with “None”.").arg(one.first()));

        page.setShaderOverride(close, kInk, {});
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideAnimationShader,
                                        {{QString(ActionParam::Event), open}, {QString(ActionParam::EffectId), kInk}}),
                                ruleFor(QStringLiteral("Mail"), ActionType::OverrideAnimationShader,
                                        {{QString(ActionParam::Event), open},
                                         {QString(ActionParam::EffectId), QStringLiteral("dissolve")}})});
        QCOMPARE(f.rules.model()->rules().size(), 2);
        const QStringList two = labels(page.shaderEffectUsages(kInk));
        QCOMPARE(two.size(), 2);
        QCOMPARE(f.removal.question(&page, effectRow()),
                 kToTrash
                     + QStringLiteral(" These places go on with “None”: %1, rule “Files”.")
                           .arg(two.join(QStringLiteral(", "))));

        QVERIFY(f.removal.remove(&page, effectRow()));
        QVERIFY(f.isInTrash(kInk));
        QVERIFY(page.shaderEffectUsages(kInk).isEmpty());
        // "None" is a choice, not the value of the group above.
        for (const QString& path : {open, close}) {
            const QVariantMap raw = page.rawShaderProfile(path);
            QVERIFY(raw.contains(QStringLiteral("effectId")));
            QCOMPARE(raw.value(QStringLiteral("effectId")).toString(), QString());
        }
        const QList<Rule> rules = f.rules.model()->rules();
        QCOMPARE(rules.size(), 2);
        for (const Rule& rule : rules) {
            QCOMPARE(rule.actions.size(), 1);
            QCOMPARE(rule.actions.first().params.value(ActionParam::EffectId).toString(),
                     rule.name == QLatin1String("Files") ? QString() : QStringLiteral("dissolve"));
        }
    }

    void oneRuleStartsTheSentence()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userAnimationsSubdir()), kInk, "Broken Ink"));
        PhosphorAnimationShaders::AnimationShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userAnimationsSubdir());
        Settings settings;
        AnimationsPageController page{&registry, &settings};
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideAnimationShader,
                                        {{QString(ActionParam::Event), QStringLiteral("window.appearance.open")},
                                         {QString(ActionParam::EffectId), kInk}})});
        QCOMPARE(f.removal.question(&page, effectRow()),
                 kToTrash + QStringLiteral(" Rule “Files” goes on with “None”."));
    }

    void aDecorationChainKeepsItsOtherPacks()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Broken Ink"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings);
        const QString glow = QStringLiteral("glow");
        const QString tiled = QStringLiteral("window.tiled");
        const QString snapped = QStringLiteral("window.snapped");
        // A pack that is off stays in the stored chain.
        PhosphorSurfaceShaders::DecorationProfileTree tree;
        PhosphorSurfaceShaders::DecorationProfile rest;
        rest.chain = QStringList{glow, kInk};
        rest.disabledPacks = QStringList{glow};
        tree.setOverride(tiled, rest);
        PhosphorSurfaceShaders::DecorationProfile only;
        only.chain = QStringList{kInk};
        tree.setOverride(snapped, only);
        settings.setDecorationProfileTree(tree);
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideDecorationChain,
                                        {{QString(ActionParam::Chain), QJsonArray{kInk}}}),
                                ruleFor(QStringLiteral("Mail"), ActionType::OverrideDecorationChain,
                                        {{QString(ActionParam::Chain), QJsonArray{kInk, glow}},
                                         {QString(ActionParam::Params),
                                          QJsonObject{{kInk, QJsonObject{{QStringLiteral("width"), 3}}},
                                                      {glow, QJsonObject{{QStringLiteral("width"), 4}}}}}})});
        QCOMPARE(f.rules.model()->rules().size(), 2);

        QMap<QString, QString> names;
        for (const QVariant& usage : page.shaderEffectUsages(kInk)) {
            names.insert(usage.toMap().value(QStringLiteral("path")).toString(),
                         usage.toMap().value(QStringLiteral("label")).toString());
        }
        QCOMPARE(names.size(), 2);
        QCOMPARE(f.removal.question(&page, effectRow(QStringLiteral("surface"))),
                 kToTrash
                     + QStringLiteral(" These places go on with “None”: %1, rule “Files”."
                                      " These places go on without it: %2, rule “Mail”.")
                           .arg(names.value(snapped), names.value(tiled)));

        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        const auto after = settings.decorationProfileTree();
        QCOMPARE(after.directOverride(tiled).chain.value_or(QStringList{kInk}), QStringList{glow});
        QCOMPARE(after.directOverride(tiled).disabledPacks.value_or(QStringList()), QStringList{glow});
        QVERIFY(after.hasOverride(snapped));
        QCOMPARE(after.directOverride(snapped).chain.value_or(QStringList{kInk}), QStringList());
        const QList<Rule> rules = f.rules.model()->rules();
        QCOMPARE(rules.size(), 2);
        for (const Rule& rule : rules) {
            const bool isMail = rule.name == QLatin1String("Mail");
            const QJsonObject params = rule.actions.first().params;
            QCOMPARE(params.value(ActionParam::Chain).toArray(), isMail ? QJsonArray{glow} : QJsonArray{});
            QCOMPARE(params.value(ActionParam::Params).toObject().keys(), isMail ? QStringList{glow} : QStringList());
        }
    }

    /// A pointer pack and a surface pack can have the same id.
    void aPointerPackLeavesTheSurfacePackAlone()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Ink border"));
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userPointerSubdir()), kInk, "Ink pointer"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        PhosphorPointerShaders::PointerShaderRegistry pointers;
        f.scan(pointers, ConfigDefaults::userPointerSubdir());
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings, &pointers);
        const QString tiled = QStringLiteral("window.tiled");
        const QString pointer = PhosphorSurfaceShaders::decorationPointerPath();
        PhosphorSurfaceShaders::DecorationProfileTree tree;
        PhosphorSurfaceShaders::DecorationProfile profile;
        profile.chain = QStringList{kInk};
        tree.setOverride(tiled, profile);
        tree.setOverride(pointer, profile);
        settings.setDecorationProfileTree(tree);
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideDecorationChain,
                                        {{QString(ActionParam::Chain), QJsonArray{kInk}}})});

        QVERIFY(!f.removal.question(&page, effectRow(QStringLiteral("pointer"))).contains(QLatin1String("Files")));
        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("pointer"))));
        QVERIFY(!QFileInfo::exists(f.userFolder(ConfigDefaults::userPointerSubdir()) + QStringLiteral("/ink")));
        QVERIFY(QFileInfo::exists(f.userFolder(ConfigDefaults::userSurfaceSubdir()) + QStringLiteral("/ink")));
        const auto after = settings.decorationProfileTree();
        QCOMPARE(after.directOverride(pointer).chain.value_or(QStringList{kInk}), QStringList());
        QCOMPARE(after.directOverride(tiled).chain.value_or(QStringList()), QStringList{kInk});
        QCOMPARE(f.rules.model()->rules().first().actions.first().params.value(ActionParam::Chain).toArray(),
                 QJsonArray{kInk});
    }

    void anOverlayGoesOnWithNone()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userOverlayShadersSubdir()), kInk, "Broken Ink"));
        ShaderRegistry registry;
        TreeStubSettings settings;
        OverlaysPageController page(&registry, nullptr, &settings, nullptr);
        const QVariantMap row = overlayRow(page);
        QVERIFY(!row.isEmpty());
        const QString id = row.value(QStringLiteral("id")).toString();
        page.setShaderOverride(QString(), id, {});
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideOverlayShader,
                                        {{QString(ActionParam::EffectId), id}})});
        QCOMPARE(f.rules.model()->rules().size(), 1);
        QCOMPARE(f.removal.question(&page, row),
                 kToTrash + QStringLiteral(" These places go on with “None”: Global default, rule “Files”."));
        QVERIFY(f.removal.remove(&page, row));
        QVERIFY(f.isInTrash(kInk));
        QVERIFY(page.shaderEffectUsages(id).isEmpty());
        QCOMPARE(f.rules.model()->rules().size(), 1);
        QCOMPARE(f.rules.model()
                     ->rules()
                     .first()
                     .actions.first()
                     .params.value(ActionParam::EffectId)
                     .toString(QStringLiteral("x")),
                 QString());
    }

    void anIncludedPackTakesThePlace()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.included.path(), kInk, "Ink"));
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Broken Ink"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        QCOMPARE(registry.effect(kInk).name, QStringLiteral("Broken Ink"));
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings);
        page.setChain(QStringLiteral("window.tiled"), {kInk});
        const auto before = settings.decorationProfileTree();
        QCOMPARE(f.removal.question(&page, effectRow(QStringLiteral("surface"))),
                 kToTrash + QStringLiteral(" The included pack “Ink” takes its place."));
        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        QVERIFY(f.isInTrash(kInk));
        QVERIFY(QFileInfo::exists(f.included.path() + QStringLiteral("/ink")));
        QCOMPARE(settings.decorationProfileTree(), before);
    }

    /// A half copied overlay has the same id, but the program cannot load it.
    void anOverlayThatDoesNotLoadTakesNoPlace()
    {
        Fixture f;
        const QString folder = f.userFolder(ConfigDefaults::userOverlayShadersSubdir());
        QVERIFY(Fixture::writePack(folder, kInk, "Broken Ink"));
        QVERIFY(Fixture::writePack(folder, QStringLiteral("ink-copy"), "Ink copy"));
        QVERIFY(QFile::remove(folder + QStringLiteral("/ink-copy/effect.frag")));
        ShaderRegistry registry;
        TreeStubSettings settings;
        OverlaysPageController page(&registry, nullptr, &settings, nullptr);
        const QVariantMap row = overlayRow(page);
        QVERIFY(!row.isEmpty());
        const QString id = row.value(QStringLiteral("id")).toString();
        page.setShaderOverride(QString(), id, {});
        QCOMPARE(f.removal.question(&page, row), kToTrash + QStringLiteral(" Global default goes on with “None”."));
        QVERIFY(f.removal.remove(&page, row));
        QVERIFY(page.shaderEffectUsages(id).isEmpty());
    }

    /// A chain that no page writes, with a pack of the other kind, loses the pack too.
    void eachStoredChainLosesThePack()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Broken Ink"));
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userPointerSubdir()), QStringLiteral("halo"), "Halo",
                                   QStringLiteral("halo")));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        PhosphorPointerShaders::PointerShaderRegistry pointers;
        f.scan(pointers, ConfigDefaults::userPointerSubdir());
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings, &pointers);
        PhosphorSurfaceShaders::DecorationProfileTree tree;
        PhosphorSurfaceShaders::DecorationProfile profile;
        profile.chain = QStringList{kInk, QStringLiteral("halo")};
        profile.parameters = QVariantMap{{kInk, QVariantMap{{QStringLiteral("width"), 3}}}};
        profile.presetIds = QVariantMap{{kInk, QStringLiteral("wide")}};
        profile.disabledPacks = QStringList{kInk};
        tree.setBaseline(profile);
        tree.setOverride(QStringLiteral("window.tiled"), profile);
        settings.setDecorationProfileTree(tree);
        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        const auto after = settings.decorationProfileTree();
        for (const auto& left : {after.baseline(), after.directOverride(QStringLiteral("window.tiled"))}) {
            QCOMPARE(left.chain.value_or(QStringList()), QStringList{QStringLiteral("halo")});
            QVERIFY(left.parameters.value_or(QVariantMap()).isEmpty());
            QVERIFY(left.presetIds.value_or(QVariantMap()).isEmpty());
            QVERIFY(left.disabledPacks.value_or(QStringList()).isEmpty());
        }
    }

    /// The real settings keep "None" as a choice, also for a surface that has a default chain.
    void noneStaysInTheRealSettings_data()
    {
        QTest::addColumn<QString>("path");
        QTest::newRow("tiled windows") << QStringLiteral("window.tiled");
        QTest::newRow("on-screen display") << QStringLiteral("osd");
        QTest::newRow("popups") << QStringLiteral("popup");
    }

    void noneStaysInTheRealSettings()
    {
        QFETCH(QString, path);
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Broken Ink"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        Settings settings;
        DecorationPageController page(&registry, &settings);
        page.setChain(path, {kInk});
        QCOMPARE(page.chainAt(path), QStringList{kInk});
        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        QVERIFY(page.hasOverride(path));
        QCOMPARE(page.chainAt(path), QStringList());
    }

    void eachActionOfARuleLosesThePack()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userAnimationsSubdir()), kInk, "Broken Ink"));
        PhosphorAnimationShaders::AnimationShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userAnimationsSubdir());
        Settings settings;
        AnimationsPageController page{&registry, &settings};
        Rule rule = ruleFor(QStringLiteral("Files"), ActionType::OverrideAnimationShader,
                            {{QString(ActionParam::Event), QStringLiteral("window.appearance.open")},
                             {QString(ActionParam::EffectId), kInk}});
        RuleAction second = rule.actions.first();
        second.params.insert(ActionParam::Event, QStringLiteral("window.appearance.close"));
        rule.actions.append(second);
        f.rules.stageUserRules({rule});
        QCOMPARE(f.removal.question(&page, effectRow()),
                 kToTrash + QStringLiteral(" Rule “Files” goes on with “None”."));
        QVERIFY(f.removal.remove(&page, effectRow()));
        const QList<Rule> rules = f.rules.model()->rules();
        QCOMPARE(rules.size(), 1);
        QCOMPARE(rules.first().actions.size(), 2);
        for (const RuleAction& action : rules.first().actions) {
            QCOMPARE(action.params.value(ActionParam::EffectId).toString(QStringLiteral("x")), QString());
        }
    }

    void anotherPackOfTheUserTakesThePlace()
    {
        Fixture f;
        const QString folder = f.userFolder(ConfigDefaults::userSurfaceSubdir());
        QVERIFY(Fixture::writePack(folder, kInk, "Ink one"));
        QVERIFY(Fixture::writePack(folder, QStringLiteral("ink-2"), "Ink two"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings);
        const bool showsOne = registry.effect(kInk).name == QLatin1String("Ink one");
        QCOMPARE(f.removal.question(&page, effectRow(QStringLiteral("surface"))),
                 kToTrash
                     + QStringLiteral(" The pack “%1” takes its place.")
                           .arg(showsOne ? QStringLiteral("Ink two") : QStringLiteral("Ink one")));
        page.setChain(QStringLiteral("window.tiled"), {kInk});
        QVERIFY(f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        QVERIFY(registry.hasEffect(kInk));
        QCOMPARE(page.chainAt(QStringLiteral("window.tiled")), QStringList{kInk});
    }

    void aFailedDeleteChangesNoSetting()
    {
        Fixture f;
        QVERIFY(f.removeTrash());
        QVERIFY(Fixture::writePack(f.userFolder(ConfigDefaults::userSurfaceSubdir()), kInk, "Broken Ink"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings);
        page.setChain(QStringLiteral("window.tiled"), {kInk});
        f.rules.stageUserRules({ruleFor(QStringLiteral("Files"), ActionType::OverrideDecorationChain,
                                        {{QString(ActionParam::Chain), QJsonArray{kInk}}})});
        const auto before = settings.decorationProfileTree();
        const QList<Rule> rules = f.rules.model()->rules();
        QSignalSpy changes(&page, &DecorationPageController::profilesChanged);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("PackTrash: could not move")));
        QVERIFY(!f.removal.remove(&page, effectRow(QStringLiteral("surface"))));
        QCOMPARE(f.toasts.size(), 1);
        QCOMPARE(f.toasts.first().first().toString(),
                 QStringLiteral("An error occurred. Broken Ink is not moved to the trash."));
        QVERIFY(QFileInfo::exists(f.userFolder(ConfigDefaults::userSurfaceSubdir())
                                  + QStringLiteral("/ink/metadata.json")));
        QCOMPARE(settings.decorationProfileTree(), before);
        QCOMPARE(f.rules.model()->rules(), rules);
        QVERIFY(changes.isEmpty());
    }

    void anIncludedPackIsNotForDelete()
    {
        Fixture f;
        QVERIFY(Fixture::writePack(f.included.path(), kInk, "Ink"));
        PhosphorSurfaceShaders::SurfaceShaderRegistry registry;
        f.scan(registry, ConfigDefaults::userSurfaceSubdir());
        QVERIFY(registry.hasEffect(kInk));
        TreeStubSettings settings;
        DecorationPageController page(&registry, &settings);
        for (QObject* bridge :
             {static_cast<QObject*>(&page), static_cast<QObject*>(&settings), static_cast<QObject*>(nullptr)}) {
            QCOMPARE(f.removal.question(bridge, effectRow(QStringLiteral("surface"))), QString());
            QVERIFY(!f.removal.remove(bridge, effectRow(QStringLiteral("surface"))));
        }
        QVERIFY(QFileInfo::exists(f.included.path() + QStringLiteral("/ink/metadata.json")));
        QVERIFY(f.toasts.isEmpty());
    }
};

QTEST_MAIN(TestPackRemoval)
#include "test_pack_removal.moc"
