// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_session.cpp
 * @brief SettingsSession owns the load, the save and the dirty tracking.
 *
 * The session runs over real services: Settings in an isolated config home,
 * a PageRegistry with no ApplicationController, and the staging of the
 * virtual screens and the orders. ctest gives each test a private session
 * bus where no daemon answers, so every daemon call fails at once. The cases
 * pin what an edit marks, what a load, a save and a factory reset do to the
 * marks, and how an external change keeps the edits.
 */

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "pages/animationspagecontroller.h"
#include "pages/namedworkspaces.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"
#include "pages/placementorder.h"
#include "pages/settingscatalog.h"
#include "pages/virtualscreenstaging.h"
#include "placementsettingsnamespace.h"
#include "services/externaleditscope.h"
#include "services/layoutstore.h"
#include "services/pageregistry.h"
#include "services/settingssession.h"
#include "services/settingsstagingdomain.h"
#include "services/stagingservice.h"
#include "utils/placementipcclient.h"
#include "utils/screenhelper.h"

#include <PhosphorAnimation/ShaderProfileTree.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSurface/DecorationProfileTree.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <array>
#include <memory>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The session and the services that it holds, in an isolated config home.
struct Fixture
{
    IsolatedConfigGuard guard;
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    LayoutStore store{layouts, sources, templates};
    Settings settings{&rules, nullptr};
    PageRegistry pages;
    StagingService staging;
    ScreenHelper screens{&settings, nullptr};
    SettingsCatalog catalog{store};
    NamedWorkspaces workspaces{settings,
                               [] {
                                   return false;
                               },
                               20};
    VirtualScreenStaging virtualScreens;
    PlacementOrder snappingOrder{settings, PlacementOrder::Mode::Snapping, noCandidates()};
    PlacementOrder tilingOrder{settings, PlacementOrder::Mode::Tiling, noCandidates()};
    PlacementOrder scrollingOrder{settings, PlacementOrder::Mode::Scrolling, noCandidates()};
    SettingsSession::Services services;
    std::unique_ptr<SettingsSession> session;

    /// @p showPage false leaves the registry with no active page, as while
    /// the host shows a page of another module.
    explicit Fixture(bool showPage = true)
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
        services.settings = &settings;
        services.pages = &pages;
        services.staging = &staging;
        services.screens = &screens;
        services.localRuleStore = &rules;
        services.layoutStore = &store;
        services.catalog = &catalog;
        services.workspaces = &workspaces;
        services.virtualScreens = &virtualScreens;
        services.snappingOrder = &snappingOrder;
        services.tilingOrder = &tilingOrder;
        services.scrollingOrder = &scrollingOrder;
        session = std::make_unique<SettingsSession>(services);
        session->connectSettingsEdits();
        if (showPage) {
            pages.setActivePage(QStringLiteral("shaders"));
        }
    }

    static PlacementOrder::Candidates noCandidates()
    {
        return [](bool) {
            return QVariantList();
        };
    }

    /// A frame rate that differs from the committed one.
    int editedFrameRate() const
    {
        return settings.shaderFrameRate() == 30 ? 45 : 30;
    }
};

QJsonObject readConfig()
{
    QFile file(ConfigDefaults::configFilePath());
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool writeConfig(const QJsonObject& root)
{
    const QString path = ConfigDefaults::configFilePath();
    const QByteArray text = QJsonDocument(root).toJson();
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(text) == text.size();
}

void setShader(Settings& settings, const QString& path)
{
    PhosphorAnimationShaders::ShaderProfileTree tree = settings.shaderProfileTree();
    PhosphorAnimationShaders::ShaderProfile profile;
    profile.effectId = QStringLiteral("genie");
    tree.setOverride(path, profile);
    settings.setShaderProfileTree(tree);
}

void setDecoration(Settings& settings, const QString& path)
{
    PhosphorSurfaceShaders::DecorationProfileTree tree = settings.decorationProfileTree();
    PhosphorSurfaceShaders::DecorationProfile profile;
    profile.chain = QStringList{QStringLiteral("glow")};
    tree.setOverride(path, profile);
    settings.setDecorationProfileTree(tree);
}

/// Runs the queued work of the current event-loop turn.
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
}

class FakeSessionSettingsTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QJsonArray appliedStatus;

    Q_INVOKABLE QJsonValue status()
    {
        return QJsonObject{{QStringLiteral("revision"), m_rev}, {QStringLiteral("applied"), appliedStatus}};
    }

    void emitChanged(const QStringList& keys = {})
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("keys"), QJsonArray::fromStringList(keys)}});
    }

    void emitApplied(const QString& file, const QString& hash, const QJsonArray& errors)
    {
        const QJsonObject entry{{QStringLiteral("file"), file},
                                {QStringLiteral("revision"), ++m_fileRev},
                                {QStringLiteral("hash"), hash},
                                {QStringLiteral("errors"), errors}};
        appliedStatus = QJsonArray{entry};
        Q_EMIT applied(entry);
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void applied(const QJsonObject& file);

private:
    qint64 m_rev = 0;
    qint64 m_fileRev = 0;
};

class FakeSessionRulesTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    void emitChanged(bool persisted = true)
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray{}},
                                   {QStringLiteral("removed"), QJsonArray{}},
                                   {QStringLiteral("persisted"), persisted}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

class FakeSessionAssignmentsTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    void emitSlotsChanged()
    {
        Q_EMIT slotsChanged(QJsonObject{{QStringLiteral("revision"), ++m_rev}});
    }

Q_SIGNALS:
    void slotsChanged(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

struct SessionIpcServer
{
    QTemporaryDir dir;
    QString socketPath;
    FakeSessionSettingsTarget settings;
    FakeSessionRulesTarget rules;
    FakeSessionAssignmentsTarget assignments;
    std::unique_ptr<PhosphorIpc::IpcRouter> router;

    SessionIpcServer()
    {
        if (dir.isValid()) {
            socketPath = dir.filePath(QStringLiteral("session.sock"));
        }
        QObject::connect(&settings, &FakeSessionSettingsTarget::changed, &settings, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Settings),
                                       QString(PhosphorPlacementIpc::Event::Changed), {payload});
            }
        });
        QObject::connect(&settings, &FakeSessionSettingsTarget::applied, &settings, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Settings),
                                       QString(PhosphorPlacementIpc::Event::Applied), {payload});
            }
        });
        QObject::connect(&rules, &FakeSessionRulesTarget::changed, &rules, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Rules),
                                       QString(PhosphorPlacementIpc::Event::Changed), {payload});
            }
        });
        QObject::connect(&assignments, &FakeSessionAssignmentsTarget::slotsChanged, &assignments,
                         [this](const QJsonObject& payload) {
                             if (router) {
                                 router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Assignments),
                                                        QString(PhosphorPlacementIpc::Event::SlotsChanged), {payload});
                             }
                         });
    }

    ~SessionIpcServer()
    {
        stop();
    }

    [[nodiscard]] bool start()
    {
        if (!dir.isValid() || socketPath.isEmpty()) {
            return false;
        }
        router = std::make_unique<PhosphorIpc::IpcRouter>();
        const bool ok = router->registerTarget(QString(PhosphorPlacementIpc::Target::Settings), &settings)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Rules), &rules)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Assignments), &assignments)
            && router->start(socketPath);
        if (!ok) {
            router.reset();
            return false;
        }
        return true;
    }

    void stop()
    {
        if (router) {
            router->stop();
            router.reset();
        }
    }
};

} // namespace

class TestSettingsSession : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A Settings edit marks the active page, and the reconcile of the next
    /// turn keeps the mark while the value differs from the saved one.
    void edit_marksTheActivePage()
    {
        Fixture f;
        QVERIFY(!f.session->needsSave());
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
        QVERIFY(f.session->isPageDirty(QStringLiteral("shaders")));
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
    }

    /// While the host shows no page of the module, an edit has no page to
    /// mark. It is not lost: the page whose value moved is marked, the staging
    /// domain is dirty, and Apply saves the edit.
    void edit_withNoActivePageSurvivesToApply()
    {
        Fixture f(false);
        QCOMPARE(f.pages.activePage(), QString());
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        QSignalSpy domainDirty(&domain, &PhosphorControl::StagingDomain::dirtyChanged);
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QVERIFY(f.session->needsSave());
        QVERIFY(f.pages.isMarked(QStringLiteral("shaders")));
        QVERIFY(domain.isDirty());
        QCOMPARE(domainDirty.count(), 1);
        settle();
        QVERIFY(domain.isDirty());

        QSignalSpy applied(&domain, &PhosphorControl::StagingDomain::applyResult);
        domain.apply();
        settle();
        QCOMPARE(applied.count(), 1);
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.shaderFrameRate(), edited);
    }

    /// An edit from outside the open page can have a key of another page. The
    /// page of the key gets the mark, and Apply saves the edit.
    void edit_ofAKeyOfAnotherPageSurvivesToApply()
    {
        Fixture f;
        f.pages.setActivePage(QStringLiteral("window-appearance"));
        QCOMPARE(f.pages.activePage(), QStringLiteral("window-appearance"));
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        const int saved = f.settings.shaderFrameRate();
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
        QVERIFY(domain.isDirty());

        // The same edit set back leaves nothing unsaved.
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(!domain.isDirty());

        f.settings.setShaderFrameRate(edited);
        settle();
        domain.apply();
        settle();
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.shaderFrameRate(), edited);
    }

    /// A Discard of the open page keeps an edit that came from outside it, also
    /// when a per-screen edit turned the reconcile off.
    void discardOfTheOpenPageKeepsAnEditOfAnotherPage_data()
    {
        QTest::addColumn<bool>("perScreen");
        QTest::newRow("own edit") << false;
        QTest::newRow("own and per-screen edit") << true;
    }

    void discardOfTheOpenPageKeepsAnEditOfAnotherPage()
    {
        QFETCH(bool, perScreen);
        Fixture f;
        const QString page = QStringLiteral("window-appearance");
        f.pages.setActivePage(page);
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        const int savedGap = f.settings.innerGap();
        f.settings.setInnerGap(savedGap + 3);
        if (perScreen) {
            f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        }
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        settle();
        QVERIFY(f.pages.isMarked(page));

        QSignalSpy domainDirty(&domain, &PhosphorControl::StagingDomain::dirtyChanged);
        f.session->discardPage(page);
        QCOMPARE(f.settings.innerGap(), savedGap);
        QCOMPARE(f.settings.shaderFrameRate(), edited);
        QVERIFY(domain.isDirty());
        QCOMPARE(domainDirty.count(), 0);
        domain.apply();
        settle();
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.shaderFrameRate(), edited);
        QCOMPARE(again.hasPerScreenAutotileSettings(QStringLiteral("DP-1")), perScreen);
    }

    /// The same for an override of one screen, which has no key.
    void discardOfTheOpenPageKeepsAPerScreenEdit()
    {
        Fixture f;
        const QString page = QStringLiteral("window-appearance");
        f.pages.setActivePage(page);
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        settle();
        QVERIFY(f.pages.isMarked(page));
        f.session->discardPage(page);
        settle();
        QVERIFY(domain.isDirty());
        domain.apply();
        settle();
        QVERIFY(!domain.isDirty());
        Settings again;
        QVERIFY(again.hasPerScreenAutotileSettings(QStringLiteral("DP-1")));
    }

    /// The page writes its part of a tree back. The wrong entry that the edit replaced comes back too, also when a
    /// reset of the page took a path away and the discard put it at the end of its tree.
    void discardOfAPartOfATreeGivesTheWrongEntryBack_data()
    {
        QTest::addColumn<bool>("isReset");
        QTest::newRow("edit") << false;
        QTest::newRow("reset") << true;
    }

    void discardOfAPartOfATreeGivesTheWrongEntryBack()
    {
        QFETCH(bool, isReset);
        Fixture f;
        AnimationsPageController animations(nullptr, &f.settings);
        f.services.animations = &animations;
        f.session = std::make_unique<SettingsSession>(f.services);
        QJsonObject root;
        if (isReset) {
            for (const char* path : {"osd.show", "window.movement.placeIn"}) {
                QVERIFY(animations.setOverride(QString::fromLatin1(path), {{QStringLiteral("duration"), 200}}));
            }
            setShader(f.settings, QStringLiteral("osd.show"));
            setShader(f.settings, QStringLiteral("window.movement.placeIn"));
            setDecoration(f.settings, QStringLiteral("osd"));
            setDecoration(f.settings, QStringLiteral("shell"));
            QVERIFY(f.settings.save());
            root = readConfig();
        }
        root.insert(ConfigDefaults::animationsGroup(), 5);
        root.insert(ConfigDefaults::decorationsGroup(), 5);
        QVERIFY(writeConfig(root));
        f.settings.reloadPreservingLocalEdits();
        const QVariantMap timings = f.settings.motionProfileTree();

        const QString animationPage = QStringLiteral("animations-transitions");
        const QString decorationPage = QStringLiteral("decorations-osds");
        if (isReset) {
            f.session->resetPage(animationPage);
            f.session->resetPage(decorationPage);
        } else {
            QVERIFY(animations.setOverride(QStringLiteral("osd.show"), {{QStringLiteral("duration"), 200}}));
            setShader(f.settings, QStringLiteral("osd.show"));
            setDecoration(f.settings, QStringLiteral("osd"));
        }
        QVERIFY(f.settings.isKeyModified(ConfigDefaults::animationsGroup(), ConfigDefaults::motionProfileTreeKey()));
        QVERIFY(f.settings.isKeyModified(ConfigDefaults::animationsGroup(), ConfigDefaults::shaderProfileTreeKey()));
        QVERIFY(
            f.settings.isKeyModified(ConfigDefaults::decorationsGroup(), ConfigDefaults::decorationProfileTreeKey()));

        f.session->discardPage(animationPage);
        f.session->discardPage(decorationPage);
        QCOMPARE(f.settings.motionProfileTree(), timings);
        QVERIFY(!f.settings.hasUnsavedOwnEdits());
        QVERIFY(f.settings.save());
        QCOMPARE(readConfig().value(ConfigDefaults::animationsGroup()), QJsonValue(5));
        QCOMPARE(readConfig().value(ConfigDefaults::decorationsGroup()), QJsonValue(5));
    }

    /// A reset of all trees and a discard of each page leave no edit.
    void discardOfEachPageAfterAResetLeavesNoEdit()
    {
        Fixture f;
        AnimationsPageController animations(nullptr, &f.settings);
        f.services.animations = &animations;
        f.session = std::make_unique<SettingsSession>(f.services);
        for (const char* path : {"osd.show", "window.movement.placeIn"}) {
            QVERIFY(animations.setOverride(QString::fromLatin1(path), {{QStringLiteral("duration"), 200}}));
        }
        QVERIFY(f.settings.save());
        const QVariantMap timings = f.settings.motionProfileTree();
        f.settings.resetKeys({{ConfigDefaults::animationsGroup(), ConfigDefaults::motionProfileTreeKey()}});
        QVERIFY(f.settings.motionProfileTree() != timings);
        f.session->discardPage(QStringLiteral("animations-transitions"));
        f.session->discardPage(QStringLiteral("animations-motion"));
        QCOMPARE(f.settings.motionProfileTree(), timings);
        QVERIFY(!f.settings.hasUnsavedOwnEdits());
    }

    /// The setter leaves out a path that has no shader, which the file can have.
    void discardOfAPageComparesWhatTheReadersGet()
    {
        Fixture f;
        setShader(f.settings, QStringLiteral("osd.show"));
        QVERIFY(f.settings.save());
        QJsonObject root = readConfig();
        QJsonObject group = root.value(ConfigDefaults::animationsGroup()).toObject();
        QJsonObject tree = group.value(ConfigDefaults::shaderProfileTreeKey()).toObject();
        QJsonArray overrides = tree.value(QStringLiteral("overrides")).toArray();
        QCOMPARE(overrides.size(), 1);
        QJsonObject other = overrides.at(0).toObject();
        other.insert(QStringLiteral("path"), QStringLiteral("panel.slideIn"));
        overrides.append(other);
        tree.insert(QStringLiteral("overrides"), overrides);
        group.insert(ConfigDefaults::shaderProfileTreeKey(), tree);
        root.insert(ConfigDefaults::animationsGroup(), group);
        QVERIFY(writeConfig(root));
        f.settings.reloadPreservingLocalEdits();
        root.insert(ConfigDefaults::animationsGroup(), 5);
        QVERIFY(writeConfig(root));
        f.settings.reloadPreservingLocalEdits();
        PhosphorAnimationShaders::ShaderProfileTree edited = f.settings.shaderProfileTree();
        QVERIFY(edited.clearOverride(QStringLiteral("osd.show")));
        f.settings.setShaderProfileTree(edited);
        f.session->discardPage(QStringLiteral("animations-transitions"));
        QVERIFY(f.settings.save());
        QCOMPARE(readConfig().value(ConfigDefaults::animationsGroup()), QJsonValue(5));
    }

    /// The setter leaves out what equals the default, and the default then comes last.
    void discardOfAPageIgnoresTheOrderOfTheDecorations()
    {
        Fixture f;
        const QString osd = QStringLiteral("osd");
        const auto seeds = f.settings.decorationSeedTree();
        QVERIFY(seeds.hasOverride(osd));
        PhosphorSurfaceShaders::DecorationProfile glow;
        glow.chain = QStringList{QStringLiteral("glow")};
        PhosphorSurfaceShaders::DecorationProfileTree tree;
        tree.setOverride(osd, seeds.directOverride(osd));
        tree.setOverride(QStringLiteral("shell"), glow);
        QVERIFY(writeConfig({{ConfigDefaults::decorationsGroup(),
                              QJsonObject{{ConfigDefaults::decorationProfileTreeKey(), tree.toJson()}}}}));
        f.settings.reloadPreservingLocalEdits();
        QVERIFY(f.settings.committedDecorationProfileTree().hasOverride(QStringLiteral("shell")));
        QVERIFY(writeConfig({{ConfigDefaults::decorationsGroup(), 5}}));
        f.settings.reloadPreservingLocalEdits();
        f.session->resetPage(QStringLiteral("decorations-osds"));
        QVERIFY(f.settings.hasUnsavedOwnEdits());
        f.session->discardPage(QStringLiteral("decorations-osds"));
        QVERIFY(!f.settings.hasUnsavedOwnEdits());
        QVERIFY(f.settings.save());
        QCOMPARE(readConfig().value(ConfigDefaults::decorationsGroup()), QJsonValue(5));
    }

    /// The wrong entry comes after the reset, and the reset stays a change of its own.
    void aMistakeAfterAResetDoesNotComeBack()
    {
        Fixture f;
        setShader(f.settings, QStringLiteral("osd.show"));
        QVERIFY(f.settings.save());
        f.settings.resetKeys({{ConfigDefaults::animationsGroup(), ConfigDefaults::shaderProfileTreeKey()}});
        QVERIFY(writeConfig(
            {{ConfigDefaults::animationsGroup(), QJsonObject{{ConfigDefaults::shaderProfileTreeKey(), 5}}}}));
        f.settings.reloadPreservingLocalEdits();
        f.session->discardPage(QStringLiteral("animations-transitions"));
        QVERIFY(f.settings.shaderProfileTree().hasOverride(QStringLiteral("osd.show")));
        QVERIFY(f.settings.save());
        QCOMPARE(f.settings.fileMistakes(readConfig()), QStringList());
    }

    /// The reset of the whole tree is a change of its own, also when the tree equals the one from before.
    void discardOfAPartOfATreeKeepsTheResetOfTheTree()
    {
        Fixture f;
        QVERIFY(writeConfig(
            {{ConfigDefaults::animationsGroup(), QJsonObject{{ConfigDefaults::shaderProfileTreeKey(), 5}}}}));
        f.settings.reloadPreservingLocalEdits();
        f.settings.resetKeys({{ConfigDefaults::animationsGroup(), ConfigDefaults::shaderProfileTreeKey()}});
        f.settings.reloadPreservingLocalEdits();
        setShader(f.settings, QStringLiteral("osd.show"));
        f.session->discardPage(QStringLiteral("animations-transitions"));
        QVERIFY(f.settings.save());
        QCOMPARE(f.settings.fileMistakes(readConfig()), QStringList());
    }

    /// The Discard of the splits keeps an edit of another page.
    void discardOfTheSplitsKeepsAnEditOfAnotherPage()
    {
        Fixture f;
        const QString page = QStringLiteral("screens");
        f.pages.setActivePage(page);
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        f.session->discardPage(page);
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
        QCOMPARE(f.settings.shaderFrameRate(), edited);
    }

    /// The order of the algorithms has a page, but the page shows its staged
    /// order. An edit of the key from outside is saved too.
    void edit_ofAKeyThatNoPageShowsSurvivesToApply()
    {
        Fixture f;
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        const QStringList order{QStringLiteral("bsp"), QStringLiteral("grid")};
        QVERIFY(f.settings.tilingAlgorithmOrder() != order);
        f.settings.setTilingAlgorithmOrder(order);
        settle();
        QVERIFY(domain.isDirty());
        domain.apply();
        settle();
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.tilingAlgorithmOrder(), order);
    }

    /// A per-screen edit with no active page keeps the session dirty after
    /// another page was marked and unmarked, and a later plain edit ran the
    /// reconcile.
    void perScreenEdit_withNoActivePageSurvivesAnotherPagesRoundTrip()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QVERIFY(f.session->needsSave());
        {
            ExternalEditScope scope(f.pages, QStringLiteral("shaders"));
            f.pages.markEdited();
        }
        QVERIFY(f.pages.isMarked(QStringLiteral("shaders")));
        f.session->reconcilePageDirty(QStringLiteral("shaders"));
        QVERIFY(!f.pages.isMarked(QStringLiteral("shaders")));

        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(f.session->needsSave());
    }

    /// An edit set back to its saved value with no active page leaves the
    /// session clean once the reconcile ran, with no unsaved state left.
    void edit_setBackWithNoActivePageLeavesNothingUnsaved()
    {
        Fixture f(false);
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(f.pages.markedPages().isEmpty());
        QVERIFY(!f.session->needsSave());
    }

    /// A Discard of the page that an edit with no active page marked leaves
    /// the session clean at once, with nothing unsaved left.
    void edit_withNoActivePageIsCleanAfterADiscardOfItsPage()
    {
        Fixture f(false);
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.pages.isMarked(QStringLiteral("shaders")));
        QVERIFY(f.session->needsSave());
        f.session->discardPage(QStringLiteral("shaders"));
        QVERIFY(!f.pages.isMarked(QStringLiteral("shaders")));
        QVERIFY(!f.session->needsSave());
    }

    /// A per-screen edit with no active page stays unsaved when a page that
    /// another edit marked is discarded.
    void perScreenEdit_withNoActivePageSurvivesADiscardOfAnotherPage()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.pages.isMarked(QStringLiteral("shaders")));
        f.session->discardPage(QStringLiteral("shaders"));
        settle();
        QVERIFY(f.session->needsSave());
    }

    /// An edit that no page can see, with no active page, still keeps the
    /// session dirty until a save.
    void perScreenEdit_withNoActivePageKeepsNeedsSave()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QVERIFY(f.pages.markedPages().isEmpty());
        QVERIFY(f.session->needsSave());
        settle();
        QVERIFY(f.session->needsSave());
        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());
    }

    /// A write of a key of the host marks no page of the module and asks for
    /// no save: the host's extension stages it in its own domain. This holds
    /// on a page that has page data and on one that has none.
    void hostEdit_marksNoPage_data()
    {
        QTest::addColumn<QString>("page");
        QTest::newRow("page with data") << QStringLiteral("general");
        QTest::newRow("page without data") << QStringLiteral("screens");
    }
    void hostEdit_marksNoPage()
    {
        QFETCH(QString, page);
        Fixture f;
        f.pages.setActivePage(page);
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), QStringLiteral("1002:73bf")));
        QVERIFY(f.pages.dirtyPages().isEmpty());
        QVERIFY(!f.session->needsSave());
        settle();
        QVERIFY(f.pages.dirtyPages().isEmpty());
        QVERIFY(!f.session->needsSave());
    }

    /// Whichever page is open, an edit of a setting makes the session dirty,
    /// and the same value set back makes it clean again.
    void edit_setBackLeavesTheSessionCleanOnEachPage()
    {
        for (const QString& page : validPageNames()) {
            Fixture f;
            f.pages.setActivePage(page);
            const int saved = f.settings.shaderFrameRate();
            f.settings.setShaderFrameRate(f.editedFrameRate());
            QVERIFY2(f.session->needsSave(), qPrintable(page));
            settle();
            QVERIFY2(f.pages.isMarked(QStringLiteral("shaders")), qPrintable(page));
            f.settings.setShaderFrameRate(saved);
            settle();
            QVERIFY2(!f.session->needsSave(), qPrintable(page));
        }
    }

    /// An override of one screen that goes again leaves nothing unsaved. An
    /// edit of a key beside it stays.
    void perScreenEdit_setBackLeavesOnlyTheOtherEdit()
    {
        Fixture f;
        const QString screen = QStringLiteral("DP-1");
        f.settings.setPerScreenAutotileSetting(screen, QStringLiteral("MasterCount"), 3);
        f.settings.clearPerScreenAutotileSettings(screen);
        settle();
        QVERIFY(!f.session->needsSave());

        f.settings.setPerScreenAutotileSetting(screen, QStringLiteral("MasterCount"), 3);
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.clearPerScreenAutotileSettings(screen);
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
    }

    /// Another process saves the same override. Nothing is unsaved then.
    void perScreenEdit_thatAnotherProcessSavedIsClean()
    {
        Fixture f;
        const QString screen = QStringLiteral("DP-1");
        const QString key = QStringLiteral("MasterCount");
        f.settings.setPerScreenAutotileSetting(screen, key, 3);
        QVERIFY(f.session->needsSave());
        {
            Settings other;
            other.setPerScreenAutotileSetting(screen, key, 3);
            QVERIFY(other.save());
        }
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        settle();
        QVERIFY(!f.session->needsSave());
        QVERIFY(f.settings.hasPerScreenAutotileSettings(screen));

        // The setter of the animation reads the file before the event of the other process comes.
        const int saved = f.settings.animationDuration() + 10;
        f.settings.setAnimationDuration(saved);
        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());
        f.settings.setPerScreenAutotileSetting(screen, key, 4);
        {
            Settings other;
            other.setPerScreenAutotileSetting(screen, key, 4);
            QVERIFY(other.save());
        }
        f.settings.setAnimationDuration(saved + 50);
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        settle();
        QVERIFY(f.session->needsSave());
        f.settings.setAnimationDuration(saved);
        settle();
        QVERIFY(!f.session->needsSave());
    }

    /// While a page with no setting of its own is open, a burst of edits marks
    /// the pages of all of them, also when an override of one screen turns the
    /// reconcile off in the same turn.
    void burstOfEditsOnAPageWithNoSettingMarksEachPage()
    {
        for (const bool perScreen : {false, true}) {
            Fixture f;
            f.pages.setActivePage(QStringLiteral("profiles"));
            f.settings.setShaderFrameRate(f.editedFrameRate());
            f.settings.setInnerGap(f.settings.innerGap() + 3);
            if (perScreen) {
                f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
            }
            QVERIFY(f.session->needsSave());
            settle();
            QVERIFY(f.pages.isMarked(QStringLiteral("shaders")));
            QVERIFY(f.pages.isMarked(QStringLiteral("window-appearance")));
            QVERIFY(!f.pages.isMarked(QStringLiteral("profiles")));
        }
    }

    /// A split that does not come from its page is saved too.
    void splitFromOutsideItsPageSurvivesToApply()
    {
        Fixture f;
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        const QString screen = QStringLiteral("DP-1");
        PhosphorScreens::VirtualScreenConfig split;
        split.physicalScreenId = screen;
        for (int i = 0; i < 2; ++i) {
            PhosphorScreens::VirtualScreenDef part;
            part.id = PhosphorIdentity::VirtualScreenId::make(screen, i);
            part.physicalScreenId = screen;
            part.displayName = QString::number(i);
            part.region = QRectF(i * 0.5, 0.0, 0.5, 1.0);
            part.index = i;
            split.screens.append(part);
        }
        QVERIFY(f.settings.setVirtualScreenConfig(screen, split));
        settle();
        QVERIFY(domain.isDirty());
        domain.apply();
        settle();
        QVERIFY(!domain.isDirty());

        // A split that goes back to its place, but for the drift of a float, is no edit.
        const auto withEdgeAt = [&split](double edge) {
            PhosphorScreens::VirtualScreenConfig moved = split;
            moved.screens[0].region.setWidth(edge);
            moved.screens[1].region = QRectF(edge, 0.0, 1.0 - edge, 1.0);
            return moved;
        };
        QVERIFY(f.settings.setVirtualScreenConfig(screen, withEdgeAt(0.6)));
        settle();
        QVERIFY(domain.isDirty());
        QVERIFY(f.settings.setVirtualScreenConfig(screen, withEdgeAt(0.5 + 1e-9)));
        settle();
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.virtualScreenConfigs().value(screen).screens.size(), 2);
    }

    /// An edit between the end of a save and the next event-loop turn is not
    /// part of the save, so the session is dirty after it.
    void editRightAfterASaveIsUnsaved()
    {
        Fixture f;
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        f.session->save();
        f.settings.setShaderFrameRate(edited + 1);
        settle();
        QVERIFY(f.session->needsSave());
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
    }

    /// The reset of the splits keeps an edit of another page.
    void resetOfTheSplitsKeepsAnEditOfAnotherPage()
    {
        Fixture f;
        const QString page = QStringLiteral("screens");
        f.pages.setActivePage(page);
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        f.session->resetPage(page);
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
        QCOMPARE(f.settings.shaderFrameRate(), edited);
    }

    /// A reconcile with an unsaved edit of the host leaves the session clean.
    /// The host saves its keys itself.
    void hostEdit_leavesTheSessionCleanAfterAReconcile()
    {
        Fixture f;
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), QStringLiteral("1002:73bf")));
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(f.settings.isKeyModified(TestHost::renderingGroup(), TestHost::gpuKey()));
        QVERIFY(!f.session->needsSave());
    }

    /// An unsaved edit of a key of the host stays across an external reload,
    /// and still reads as unsaved, when no page of the module is dirty.
    void externalChange_keepsAHostEdit()
    {
        Fixture f;
        const QString gpu = QStringLiteral("1002:73bf");
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), gpu));
        QVERIFY(!f.session->needsSave());
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QCOMPARE(f.settings.hostValue(TestHost::renderingGroup(), TestHost::gpuKey()).toString(), gpu);
        QVERIFY(f.settings.isKeyModified(TestHost::renderingGroup(), TestHost::gpuKey()));
        QVERIFY(f.pages.dirtyPages().isEmpty());
    }

    /// A save of the module writes an unsaved edit of a key of the host too:
    /// Save commits the whole document that the module shares with the host.
    void save_writesAHostEdit()
    {
        Fixture f;
        const QString gpu = QStringLiteral("1002:73bf");
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), gpu));
        f.session->save();
        settle();
        QVERIFY(!f.settings.isKeyModified(TestHost::renderingGroup(), TestHost::gpuKey()));
        Settings again;
        QCOMPARE(again.hostValue(TestHost::renderingGroup(), TestHost::gpuKey()).toString(), gpu);
    }

    /// A desktop that the user turned off stays off when Save writes a mode for it.
    void save_writesAModeAndLeavesTheDesktopOff()
    {
        using Mode = PhosphorZones::AssignmentEntry::Mode;
        Fixture f;
        const QString screen = QStringLiteral("DP-1");
        const QStringList off{screen + QStringLiteral("/2")};
        const std::array modes{Mode::Snapping, Mode::Autotile, Mode::Scrolling};
        for (const Mode mode : modes) {
            QVERIFY(f.settings.setDisabledDesktops(mode, off));
        }
        f.staging.stageAssignmentEntry(screen, 2, QString(), int(Mode::Autotile), QString(), QStringLiteral("bsp"));
        f.session->save();
        settle();
        QVERIFY(!f.staging.hasPendingAssignments());
        QCOMPARE(f.layouts.exactContextEntry(screen, 2, QString()).mode, Mode::Autotile);
        for (const Mode mode : modes) {
            QCOMPARE(f.settings.disabledDesktops(mode), off);
        }
    }

    /// The user types the number that the style of the tabs has. The number on
    /// the page stays, and Save writes it.
    void save_writesTheNumberOfTheStyle()
    {
        Fixture f(false);
        const QString group = ConfigDefaults::scrollingTabIndicatorGroup();
        const QString key = ConfigDefaults::widthKey();
        QVERIFY(!f.settings.isKeyModified(group, key));
        QVERIFY(f.settings.setValue(group, key, f.settings.scrollingTabIndicatorWidth()));
        QVERIFY(f.settings.isKeyModified(group, key));
        QVERIFY(f.session->needsSave());
        settle();
        QVERIFY(f.session->needsSave());
        f.session->save();
        settle();
        QVERIFY(!f.settings.isKeyModified(group, key));
        QVERIFY(!f.session->needsSave());
    }

    /// A value edited back to the saved one drops the mark on the next turn.
    void editBackToSaved_dropsTheMark()
    {
        Fixture f;
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        QVERIFY(f.session->needsSave());
        settle();
        QVERIFY(!f.session->needsSave());
    }

    /// A load adopts the file: the edit is gone, and the NOTIFYs of the load
    /// are not edits.
    void load_dropsTheEditsAndMarksNothing()
    {
        Fixture f;
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->load();
        QCOMPARE(f.settings.shaderFrameRate(), saved);
        QVERIFY(!f.session->needsSave());
        QVERIFY(!f.session->loading());
    }

    /// A save writes the file and clears the marks. The saving flag holds for
    /// one more turn, and savingFinished comes after it, once.
    void save_writesClearsAndFinishesOnTheNextTurn()
    {
        Fixture f;
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QSignalSpy finished(f.session.get(), &SettingsSession::savingFinished);
        QSignalSpy writeFailed(f.session.get(), &SettingsSession::configWriteFailed);
        f.session->save();
        QVERIFY(!f.session->needsSave());
        QVERIFY(f.session->saving());
        QCOMPARE(finished.count(), 0);
        settle();
        QVERIFY(!f.session->saving());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(writeFailed.count(), 0);
        f.session->load();
        QCOMPARE(f.settings.shaderFrameRate(), edited);
    }

    /// An edit while the save runs is the save's own echo, not an edit.
    void editWhileSaving_marksNothing()
    {
        Fixture f;
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->save();
        QVERIFY(f.session->saving());
        f.session->onSettingsPropertyChanged();
        QVERIFY(!f.session->needsSave());
        settle();
    }

    /// A per-screen override edit has no manifest key, so it latches the
    /// reconcile off, and the mark stays.
    void perScreenEdit_latchesTheReconcile()
    {
        Fixture f;
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
        QVERIFY(f.pages.valueBlindDirty());
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("shaders")});
    }

    /// An external change with no edits is a load. With edits, the untouched
    /// keys are adopted and the edit and its mark stay.
    void externalChange_keepsTheEdits()
    {
        Fixture f;
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QCOMPARE(f.settings.shaderFrameRate(), edited);
        QVERIFY(f.session->needsSave());

        Fixture clean;
        QVERIFY(QMetaObject::invokeMethod(clean.session.get(), "onExternalSettingsChanged"));
        QVERIFY(!clean.session->needsSave());
    }

    /// An external change of a per-screen override, while a page has an
    /// edit, shows at once, and the edit stays. A Save of the edit then
    /// keeps the external override in the file. Before, the override did not
    /// show until the next load, and the Save removed it from the file.
    void externalPerScreenChange_showsAndSurvivesASave()
    {
        Fixture f;
        const QString screen = QStringLiteral("DP-2");
        const QString key = QStringLiteral("MasterCount");
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QVERIFY(f.session->needsSave());
        {
            // Another process, such as the daemon, saves an override.
            Settings other;
            other.setPerScreenAutotileSetting(screen, key, 4);
            QVERIFY(other.save());
        }
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QVERIFY(f.session->needsSave());
        QCOMPARE(f.settings.shaderFrameRate(), edited);
        QCOMPARE(f.settings.getPerScreenAutotileSettings(screen).value(key).toInt(), 4);

        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());
        Settings disk;
        QCOMPARE(disk.shaderFrameRate(), edited);
        QCOMPARE(disk.getPerScreenAutotileSettings(screen).value(key).toInt(), 4);
    }

    /// A per-screen edit kept across an external change of another screen's
    /// override: both reach the file at the next Save.
    void perScreenEdit_survivesAnExternalChangeOfAnotherScreen()
    {
        Fixture f;
        const QString key = QStringLiteral("MasterCount");
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), key, 3);
        QVERIFY(f.session->needsSave());
        {
            Settings other;
            other.setPerScreenAutotileSetting(QStringLiteral("DP-2"), key, 4);
            QVERIFY(other.save());
        }
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QVERIFY(f.session->needsSave());
        QCOMPARE(f.settings.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
        QCOMPARE(f.settings.getPerScreenAutotileSettings(QStringLiteral("DP-2")).value(key).toInt(), 4);

        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());
        Settings disk;
        QCOMPARE(disk.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
        QCOMPARE(disk.getPerScreenAutotileSettings(QStringLiteral("DP-2")).value(key).toInt(), 4);
    }

    /// An override that another process removes stays removed across a
    /// reload that keeps a per-screen edit of another screen, and across the
    /// next save.
    void externalPerScreenRemoval_survivesASave()
    {
        IsolatedConfigGuard guard;
        const QString key = QStringLiteral("MasterCount");
        {
            Settings first;
            first.setPerScreenAutotileSetting(QStringLiteral("DP-2"), key, 4);
            QVERIFY(first.save());
        }
        Settings settings;
        settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), key, 3);
        {
            Settings other;
            other.clearPerScreenAutotileSettings(QStringLiteral("DP-2"));
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QVERIFY(!settings.hasPerScreenAutotileSettings(QStringLiteral("DP-2")));
        QCOMPARE(settings.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
        QVERIFY(settings.save());
        Settings disk;
        QVERIFY(!disk.hasPerScreenAutotileSettings(QStringLiteral("DP-2")));
        QCOMPARE(disk.getPerScreenAutotileSettings(QStringLiteral("DP-1")).value(key).toInt(), 3);
    }

    /// A local removal of an override stays across a reload that adopts an
    /// external change of another screen.
    void localPerScreenRemoval_survivesAnExternalChange()
    {
        IsolatedConfigGuard guard;
        const QString key = QStringLiteral("MasterCount");
        {
            Settings first;
            first.setPerScreenAutotileSetting(QStringLiteral("DP-1"), key, 3);
            QVERIFY(first.save());
        }
        Settings settings;
        settings.clearPerScreenAutotileSettings(QStringLiteral("DP-1"));
        {
            Settings other;
            other.setPerScreenAutotileSetting(QStringLiteral("DP-2"), key, 4);
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QVERIFY(!settings.hasPerScreenAutotileSettings(QStringLiteral("DP-1")));
        QCOMPARE(settings.getPerScreenAutotileSettings(QStringLiteral("DP-2")).value(key).toInt(), 4);
    }

    /// A reload that adopts a per-screen change announces it once, and a
    /// reload that adopts nothing announces nothing.
    void adoptedPerScreenChange_isAnnouncedOnce()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QSignalSpy autotile(&settings, &Settings::perScreenAutotileSettingsChanged);
        QSignalSpy any(&settings, &Settings::settingsChanged);
        settings.reloadPreservingLocalEdits();
        QCOMPARE(autotile.count(), 0);
        QCOMPARE(any.count(), 0);
        {
            Settings other;
            other.setPerScreenAutotileSetting(QStringLiteral("DP-2"), QStringLiteral("MasterCount"), 4);
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QCOMPARE(autotile.count(), 1);
        QCOMPARE(any.count(), 1);
    }

    /// A reload that keeps the unsaved edits adopts the virtual screens that
    /// another process saved, and announces them.
    void adoptedVirtualScreens_areAnnounced()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QSignalSpy changed(&settings, &Settings::virtualScreenConfigsChanged);
        const QString physical = QStringLiteral("DP-3");
        PhosphorScreens::VirtualScreenConfig config;
        config.physicalScreenId = physical;
        for (int i = 0; i < 2; ++i) {
            PhosphorScreens::VirtualScreenDef def;
            def.id = physical + QStringLiteral("/vs:") + QString::number(i);
            def.physicalScreenId = physical;
            def.displayName = i == 0 ? QStringLiteral("Left") : QStringLiteral("Right");
            def.region = QRectF(i * 0.5, 0.0, 0.5, 1.0);
            def.index = i;
            config.screens.append(def);
        }
        {
            Settings other;
            QVERIFY(other.setVirtualScreenConfig(physical, config));
            QVERIFY(other.save());
        }
        settings.reloadPreservingLocalEdits();
        QCOMPARE(settings.virtualScreenConfig(physical).screens.size(), 2);
        QCOMPARE(changed.count(), 1);
        settings.reloadPreservingLocalEdits();
        QCOMPARE(changed.count(), 1);

        // During a screen rename, the announcement waits for its end.
        {
            Settings other;
            QVERIFY(other.setVirtualScreenConfig(physical, PhosphorScreens::VirtualScreenConfig{physical, {}}));
            QVERIFY(other.save());
        }
        settings.beginScreenRename();
        settings.reloadPreservingLocalEdits();
        QVERIFY(settings.virtualScreenConfig(physical).screens.isEmpty());
        QCOMPARE(changed.count(), 1);
        settings.endScreenRename();
        QCOMPARE(changed.count(), 2);
    }

    /// With rules.json broken, a factory reset changes nothing, keeps the
    /// unsaved edits, and names the cause.
    void defaults_withBrokenRulesChangesNothing()
    {
        Fixture f;
        const QString monitor = QStringLiteral("Acme:DisplayA:1001");
        const auto mode = PhosphorZones::AssignmentEntry::Snapping;
        f.settings.setDisabledMonitors(mode, {monitor});
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        settle();
        QFile file(f.settings.rulesFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("{ broken user edit") > 0);
        file.close();

        QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
        f.session->defaults();
        QCOMPARE(refused.count(), 1);
        QCOMPARE(refused.at(0).at(0).toString(), QString());
        QCOMPARE(refused.at(0).at(1).toString(), QString(SettingsSession::ReasonRulesNotWritten));
        QCOMPARE(f.settings.disabledMonitors(mode), QStringList{monitor});
        QCOMPARE(f.settings.shaderFrameRate(), edited);
        QVERIFY(f.session->isPageDirty(QStringLiteral("shaders")));
    }

    /// With config.json broken, the page names it when it cannot be read, and
    /// says "not written" when the write finds the problem.
    void defaults_withBrokenConfigNamesTheCause()
    {
        Fixture f;
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.settings.save());
        const int saved = f.settings.shaderFrameRate();
        QFile file(f.settings.configFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("{ broken user edit") > 0);
        file.close();
        f.settings.load();
        QVERIFY(f.settings.configUnreadable());
        QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
        f.session->defaults();
        QCOMPARE(refused.count(), 1);
        QCOMPARE(refused.at(0).at(1).toString(), QString(SettingsSession::ReasonConfigUnreadable));
        QCOMPARE(f.settings.resetProblem(), Settings::ResetProblem::ConfigUnreadable);
        QCOMPARE(f.settings.shaderFrameRate(), saved);
    }

    /// When only the disable lists were reset, the page says that.
    void defaults_thatCannotPutTheRulesBackSaysSo()
    {
        Fixture f;
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.settings.save());
        QVERIFY(f.settings.setDisabledMonitors(PhosphorZones::AssignmentEntry::Snapping,
                                               {QStringLiteral("Acme:DisplayA:1001")}));
        const auto breakFile = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("{ broken user edit") > 0;
        };
        QVERIFY(breakFile(f.settings.configFilePath()));
        QMetaObject::Connection connection;
        const QString rulesPath = f.settings.rulesFilePath();
        connection = connect(&f.rules, &PhosphorRules::RuleStore::rulesChanged, &f.rules, [&] {
            disconnect(connection);
            QVERIFY(breakFile(rulesPath));
        });
        QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
        QSignalSpy written(f.session.get(), &SettingsSession::filesWritten);
        f.session->defaults();
        QCOMPARE(refused.count(), 1);
        QCOMPARE(refused.at(0).at(1).toString(), QString(SettingsSession::ReasonOnlyDisableListsReset));
        // The disable lists are in a file too.
        QCOMPARE(written.count(), 1);
    }

    /// The monitor switch says when its list cannot be written.
    void monitorSwitch_withBrokenRulesFails()
    {
        Fixture f;
        const QString monitor = QStringLiteral("Acme:DisplayA:1001");
        const auto mode = PhosphorZones::AssignmentEntry::Snapping;
        f.screens.setMonitorDisabled(mode, monitor, true);
        QVERIFY(f.screens.isMonitorDisabled(mode, monitor));
        QFile file(f.settings.rulesFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("{ broken user edit") > 0);
        file.close();
        QSignalSpy failed(&f.screens, &ScreenHelper::monitorDisableFailed);
        QSignalSpy edited(&f.screens, &ScreenHelper::needsSave);
        f.screens.setMonitorDisabled(mode, monitor, false);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(edited.count(), 0);
        QVERIFY(f.screens.isMonitorDisabled(mode, monitor));
    }

    /// A factory reset writes the defaults and leaves the config pages clean
    /// without needing a running daemon. When quicklayouts.json is unreadable,
    /// each Quick Shortcuts page reports ReasonConfigUnreadable.
    void defaults_resetsAndReportsTheUnreadableSlots()
    {
        Fixture f;
        const int defaultRate = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->save();
        settle();
        QVERIFY(f.settings.shaderFrameRate() != defaultRate);

        // With readable (absent) quicklayouts.json, factory reset succeeds
        // cleanly with zero D-Bus calls and zero refusals.
        {
            QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
            f.session->defaults();
            QCOMPARE(f.settings.shaderFrameRate(), defaultRate);
            QVERIFY(!f.session->isPageDirty(QStringLiteral("shaders")));
            QCOMPARE(refused.count(), 0);
        }

        // Corrupt quicklayouts.json causes quick-slot reset staging to refuse
        // with ReasonConfigUnreadable rather than silently clearing slots.
        const QString quickPath =
            QFileInfo(ConfigDefaults::rulesFilePath()).absolutePath() + QStringLiteral("/quicklayouts.json");
        {
            QFile bad(quickPath);
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            bad.write("{not-valid-json");
            bad.close();
        }
        f.layouts.loadAssignments();
        QVERIFY(f.layouts.quickLayoutsLoadFailed());

        QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
        f.session->defaults();
        QCOMPARE(refused.count(), 1);
        QCOMPARE(refused.at(0).at(0).toString(), QStringLiteral("shortcuts"));
        QCOMPARE(refused.at(0).at(1).toString(), QString(SettingsSession::ReasonConfigUnreadable));
    }

    /// A delayed daemon settingsChanged echo arriving after save() completed
    /// (with m_saving already false) is a complete no-op when disk matches our
    /// committed baseline, and preserves newly staged edits without setting a
    /// pending reload or dropping staging.
    void externalEcho_afterSaveIsNoOpAndPreservesNewEdits()
    {
        Fixture f;
        const int savedRate = f.editedFrameRate();
        f.settings.setShaderFrameRate(savedRate);
        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());

        // User immediately stages a new edit, a quick slot, and an assignment.
        const int secondRate = (savedRate == 55) ? 50 : 55;
        f.settings.setShaderFrameRate(secondRate);
        f.staging.stageQuickSlot(QuickSlotModeTiling, 1, QStringLiteral("autotile:bsp"));
        f.staging.stageAssignmentEntry(QStringLiteral("DP-1"), 0, QString(),
                                       static_cast<int>(PhosphorZones::AssignmentEntry::Autotile), QString(),
                                       QStringLiteral("bsp"));
        QVERIFY(f.session->needsSave());

        // Simulated ~100 ms late daemon settingsChanged echo of the earlier Save.
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        settle();

        // All newly staged edits survive intact.
        QCOMPARE(f.settings.shaderFrameRate(), secondRate);
        QString stagedSlot;
        QVERIFY(f.staging.stagedQuickSlot(QuickSlotModeTiling, 1, stagedSlot));
        QCOMPARE(stagedSlot, QStringLiteral("autotile:bsp"));
        QVERIFY(f.staging.hasPendingAssignments());
        QVERIFY(f.session->needsSave());
    }

    /// Save persists config, virtual screens, quick slots, and assignments
    /// directly to disk with zero D-Bus calls, and preserves concurrent
    /// external edits written between load and save across all three files.
    void save_persistsAllFilesDirectlyAndPreservesConcurrentExternalEdits()
    {
        Fixture f;
        f.layouts.setLiveReload(false);
        f.layouts.loadAssignments();
        QVERIFY(f.settings.save());

        // Concurrent external writer modifies config.json, quicklayouts.json,
        // and rules.json between our load and our save.
        const int externalThreshold = (f.settings.adjacentThreshold() == 22) ? 30 : 22;
        {
            Settings extSettings;
            extSettings.setAdjacentThreshold(externalThreshold);
            QVERIFY(extSettings.save());
        }
        {
            PhosphorRules::RuleStore extRules(ConfigDefaults::rulesFilePath());
            PhosphorZones::LayoutRegistry extReg(&extRules, ConfigDefaults::layoutsSubdir());
            extReg.setLiveReload(false);
            extReg.loadAssignments();
            QVERIFY(extReg.applyQuickLayoutSlotEdits(
                {{PhosphorZones::AssignmentEntry::Autotile, 2, QStringLiteral("autotile:master-stack")}}));
            QVERIFY(extReg.saveAssignmentEntries({{
                QStringLiteral("HDMI-1"),
                0,
                QString(),
                PhosphorZones::AssignmentEntry{PhosphorZones::AssignmentEntry::Autotile, QString(),
                                               QStringLiteral("master-stack"), QString()},
            }}));
        }

        // Now this session stages its own disjoint edits and saves with no daemon.
        const int localRate = f.editedFrameRate();
        f.settings.setShaderFrameRate(localRate);
        f.virtualScreens.stage(QStringLiteral("DP-1"),
                               QVariantList{
                                   QVariantMap{{QStringLiteral("displayName"), QStringLiteral("Left")},
                                               {QStringLiteral("x"), 0.0},
                                               {QStringLiteral("y"), 0.0},
                                               {QStringLiteral("width"), 0.5},
                                               {QStringLiteral("height"), 1.0}},
                                   QVariantMap{{QStringLiteral("displayName"), QStringLiteral("Right")},
                                               {QStringLiteral("x"), 0.5},
                                               {QStringLiteral("y"), 0.0},
                                               {QStringLiteral("width"), 0.5},
                                               {QStringLiteral("height"), 1.0}},
                               });
        f.staging.stageQuickSlot(QuickSlotModeTiling, 1, QStringLiteral("autotile:bsp"));
        f.staging.stageAssignmentEntry(QStringLiteral("DP-1"), 0, QString(),
                                       static_cast<int>(PhosphorZones::AssignmentEntry::Autotile), QString(),
                                       QStringLiteral("bsp"));

        f.session->save();
        settle();

        QVERIFY(!f.session->needsSave());
        QVERIFY(!f.virtualScreens.hasStaged());
        QVERIFY(!f.staging.hasPendingAssignments());
        QVERIFY(!f.staging.hasAnyStagedQuickSlots());

        // Verify a fresh reader sees BOTH our edits AND the concurrent external edits!
        Settings verifySettings;
        QCOMPARE(verifySettings.shaderFrameRate(), localRate);
        QCOMPARE(verifySettings.adjacentThreshold(), externalThreshold);
        QCOMPARE(verifySettings.virtualScreenConfig(QStringLiteral("DP-1")).screens.size(), 2);

        PhosphorRules::RuleStore verifyRules(ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry verifyReg(&verifyRules, ConfigDefaults::layoutsSubdir());
        verifyReg.setLiveReload(false);
        verifyReg.loadAssignments();
        const auto tilingSlots = verifyReg.quickLayoutSlots(PhosphorZones::AssignmentEntry::Autotile);
        QCOMPARE(tilingSlots.value(1), QStringLiteral("autotile:bsp"));
        QCOMPARE(tilingSlots.value(2), QStringLiteral("autotile:master-stack"));
        QCOMPARE(verifyReg.tilingAlgorithmForScreen(QStringLiteral("DP-1"), 1, QString()), QStringLiteral("bsp"));
        QCOMPARE(verifyReg.tilingAlgorithmForScreen(QStringLiteral("HDMI-1"), 1, QString()),
                 QStringLiteral("master-stack"));
    }

    /// Discarding via load() or resetting via defaults() when staged quick
    /// slots exist over unchanged or empty disk slots must still emit
    /// quickLayoutSlotsChanged() so Quick Shortcuts cards refresh.
    void quickSlots_emitChangedWhenDiscardedOrResetOverUnchangedDisk()
    {
        Fixture f;
        f.layouts.setLiveReload(false);
        f.layouts.loadAssignments();
        QVERIFY(f.settings.save());

        // 1. Discard via load() against unchanged disk slots.
        f.staging.stageQuickSlot(QuickSlotModeTiling, 1, QStringLiteral("autotile:bsp"));
        QVERIFY(f.staging.hasAnyStagedQuickSlots());
        {
            QSignalSpy slotsSpy(f.session.get(), &SettingsSession::quickLayoutSlotsChanged);
            f.session->load();
            QCOMPARE(slotsSpy.count(), 1);
            QVERIFY(!f.staging.hasAnyStagedQuickSlots());
        }

        // 2. Reset via defaults() over empty disk slots.
        f.staging.stageQuickSlot(QuickSlotModeTiling, 2, QStringLiteral("autotile:master-stack"));
        QVERIFY(f.staging.hasAnyStagedQuickSlots());
        {
            QSignalSpy slotsSpy(f.session.get(), &SettingsSession::quickLayoutSlotsChanged);
            f.session->defaults();
            QCOMPARE(slotsSpy.count(), 1);
            QVERIFY(!f.staging.hasAnyStagedQuickSlots());
        }
    }

    /// The save of a staged mode was refused, and the repaired file has another
    /// template for that monitor. The next save keeps the template of the file.
    void flushAssignments_startsFromTheRepairedFile()
    {
        using PhosphorZones::AssignmentEntry;
        Fixture f;
        f.layouts.setLiveReload(false);
        f.layouts.loadAssignments();
        const QString screen = QStringLiteral("HDMI-1");
        const QString oldTemplate = QUuid::createUuid().toString();
        const QString newTemplate = QUuid::createUuid().toString();
        const auto withTemplate = [](const QString& id) {
            return AssignmentEntry{AssignmentEntry::Scrolling, QString(), QString(), id};
        };
        QVERIFY(f.layouts.saveAssignmentEntries({{screen, 0, QString(), withTemplate(oldTemplate)}}));
        f.staging.stageAssignmentEntry(screen, 0, QString(), static_cast<int>(AssignmentEntry::Autotile), QString(),
                                       QStringLiteral("bsp"));
        const QString path = ConfigDefaults::rulesFilePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray good = file.readAll();
        file.close();
        const auto write = [&file](const QByteArray& content) {
            const bool written =
                file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(content) == content.size();
            file.close();
            return written;
        };
        QVERIFY(write(QByteArrayLiteral("{ broken user edit")));
        QVERIFY(!f.staging.flushAssignments(f.layouts, {}));
        QVERIFY(f.staging.hasPendingAssignments());

        QVERIFY(write(good));
        {
            PhosphorRules::RuleStore otherRules(path);
            PhosphorZones::LayoutRegistry other(&otherRules, ConfigDefaults::layoutsSubdir());
            other.setLiveReload(false);
            QVERIFY(other.saveAssignmentEntries({{screen, 0, QString(), withTemplate(newTemplate)}}));
        }
        QVERIFY(f.staging.flushAssignments(f.layouts, {}));
        const AssignmentEntry saved = f.layouts.exactContextEntry(screen, 0, QString());
        QCOMPARE(saved.mode, AssignmentEntry::Autotile);
        QCOMPARE(saved.tilingAlgorithm, QStringLiteral("bsp"));
        QCOMPARE(saved.scrollingTemplateLayout, newTemplate);
    }

    /// StagingService::flushAssignments() rejects a malformed scrollingTemplateId
    /// even when no templateExists callback is supplied, instead of silently
    /// coercing it to NoScrollingTemplate.
    void staging_rejectsMalformedScrollingTemplateId()
    {
        Fixture f;
        f.layouts.setLiveReload(false);
        f.layouts.loadAssignments();

        f.staging.stageAssignmentEntry(QStringLiteral("DP-1"), 0, QString(),
                                       static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling), QString(),
                                       QString());
        f.staging.stageScrollingTemplate(QStringLiteral("DP-1"), 0, QString(), QStringLiteral("not-a-valid-uuid"));

        QVERIFY(!f.staging.flushAssignments(f.layouts, {}));
        const PhosphorZones::AssignmentEntry entry = f.layouts.exactContextEntry(QStringLiteral("DP-1"), 0, QString());
        QVERIFY(entry.scrollingTemplateLayout != PhosphorZones::NoScrollingTemplate);
    }

    /// SettingsSession subscribes over PlacementIpcClient to settings.changed,
    /// rules.changed, assignments.slotsChanged, and settings.applied, surfacing
    /// refused/changed/unreadable apply errors with deduplication and clean
    /// disconnect/reconnect recovery.
    void ipc_eventsAndSettingsAppliedErrorReporting()
    {
        SessionIpcServer server;
        QVERIFY(server.start());

        // Declare ipc before Fixture so ~SettingsSession() unsubscribes while ipc is alive.
        PlacementIpcClient ipc(server.socketPath);
        Fixture f;
        f.services.ipc = &ipc;
        f.session->subscribeToDaemon();

        const QString cfgName = QFileInfo(f.settings.configFilePath()).fileName();
        const QJsonArray preExistingErrors{
            QJsonObject{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                        {QStringLiteral("reason"), QStringLiteral("refused")}},
        };
        server.settings.appliedStatus = QJsonArray{QJsonObject{{QStringLiteral("file"), cfgName},
                                                               {QStringLiteral("revision"), 1},
                                                               {QStringLiteral("hash"), QStringLiteral("hash-boot")},
                                                               {QStringLiteral("errors"), preExistingErrors}}};

        QSignalSpy applyFailed(f.session.get(), &SettingsSession::settingsApplyFailed);
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());

        // 0. Pre-existing settings.status error is reported on ready() and deduplicated across reconnect.
        QTRY_COMPARE(applyFailed.count(), 1);
        QCOMPARE(applyFailed.at(0).at(0).toString(), cfgName);
        QCOMPARE(applyFailed.at(0).at(1).toList().size(), 1);

        server.stop();
        QTRY_VERIFY(!ipc.isConnected());
        QVERIFY(server.start());
        QTRY_VERIFY(ipc.isConnected());
        bool fenced = false;
        ipc.call(PhosphorPlacementIpc::Target::Settings, QLatin1StringView("status"), {}, this,
                 [&fenced](const PhosphorIpc::IpcReply&) {
                     fenced = true;
                 });
        QTRY_VERIFY(fenced);
        QCOMPARE(applyFailed.count(), 1);

        // Clear pre-existing status error before live event checks.
        server.settings.emitApplied(cfgName, QStringLiteral("hash-init-clean"), QJsonArray{});
        fenced = false;
        ipc.call(PhosphorPlacementIpc::Target::Settings, QLatin1StringView("status"), {}, this,
                 [&fenced](const PhosphorIpc::IpcReply&) {
                     fenced = true;
                 });
        QTRY_VERIFY(fenced);

        // 1. settings.changed triggers external config reload while preserving local edits.
        const int externalThreshold = (f.settings.adjacentThreshold() == 22) ? 30 : 22;
        {
            Settings other;
            other.setAdjacentThreshold(externalThreshold);
            QVERIFY(other.save());
        }
        server.settings.emitChanged({QStringLiteral("adjacentThreshold")});
        QTRY_COMPARE(f.settings.adjacentThreshold(), externalThreshold);

        // 1b. Clean settings.applied reloads external Editor.* edits even when settings.changed does not fire.
        const bool flippedGrid = !f.settings.editorGridSnappingEnabled();
        {
            Settings other;
            other.setEditorGridSnappingEnabled(flippedGrid);
            QVERIFY(other.save());
        }
        server.settings.emitApplied(cfgName, QStringLiteral("hash-editor-edit"), QJsonArray{});
        QTRY_COMPARE(f.settings.editorGridSnappingEnabled(), flippedGrid);

        // 2. rules.changed reloads localRuleStore from disk.
        {
            PhosphorRules::Rule rule;
            rule.id = QUuid::createUuid();
            rule.name = QStringLiteral("IPC rule");
            rule.match = PhosphorRules::MatchExpression::makeLeaf(
                PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals, QStringLiteral("ipc-app"));
            PhosphorRules::RuleAction act;
            act.type = QString(PhosphorEngineRules::ActionType::Float);
            rule.actions = {act};
            PhosphorRules::RuleStore other(ConfigDefaults::rulesFilePath());
            QVERIFY(other.setAllRules({rule}));
        }
        server.rules.emitChanged(true);
        QTRY_COMPARE(f.rules.count(), 1);

        // 3. assignments.slotsChanged forwards quickLayoutSlotsChanged().
        QSignalSpy slotsSpy(f.session.get(), &SettingsSession::quickLayoutSlotsChanged);
        server.assignments.emitSlotsChanged();
        QTRY_COMPARE(slotsSpy.count(), 1);

        // 4. settings.applied with refused/changed errors emits settingsApplyFailed,
        // deduplicates identical hash+errors, and clears on clean apply.
        const QJsonArray keyErrors{
            QJsonObject{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                        {QStringLiteral("reason"), QStringLiteral("refused")}},
            QJsonObject{{QStringLiteral("key"), QStringLiteral("adjacentThreshold")},
                        {QStringLiteral("reason"), QStringLiteral("changed")}},
        };
        server.settings.emitApplied(cfgName, QStringLiteral("hash-1"), keyErrors);
        QTRY_COMPARE(applyFailed.count(), 2);
        QCOMPARE(applyFailed.at(1).at(0).toString(), cfgName);
        QCOMPARE(applyFailed.at(1).at(1).toList().size(), 2);

        // Same hash and errors must not duplicate.
        server.settings.emitApplied(cfgName, QStringLiteral("hash-1"), keyErrors);
        fenced = false;
        ipc.call(PhosphorPlacementIpc::Target::Settings, QLatin1StringView("status"), {}, this,
                 [&fenced](const PhosphorIpc::IpcReply&) {
                     fenced = true;
                 });
        QTRY_VERIFY(fenced);
        QCOMPARE(applyFailed.count(), 2);

        // Clean apply clears deduplication so a subsequent identical error fires again.
        server.settings.emitApplied(cfgName, QStringLiteral("hash-clean"), QJsonArray{});
        fenced = false;
        ipc.call(PhosphorPlacementIpc::Target::Settings, QLatin1StringView("status"), {}, this,
                 [&fenced](const PhosphorIpc::IpcReply&) {
                     fenced = true;
                 });
        QTRY_VERIFY(fenced);
        server.settings.emitApplied(cfgName, QStringLiteral("hash-1"), keyErrors);
        QTRY_COMPARE(applyFailed.count(), 3);

        // Unreadable settings.applied sets configUnreadable when file is broken.
        {
            QFile bad(f.settings.configFilePath());
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(bad.write("{ corrupt json") > 0);
        }
        const QJsonArray unreadableErr{
            QJsonObject{{QStringLiteral("key"), QString()}, {QStringLiteral("reason"), QStringLiteral("unreadable")}}};
        server.settings.emitApplied(cfgName, QStringLiteral("hash-bad"), unreadableErr);
        QTRY_COMPARE(applyFailed.count(), 4);
        QTRY_VERIFY(f.session->configUnreadable());

        // Repairing config.json to valid JSON clears configUnreadable even when
        // settings.applied reports a refused key.
        {
            QFile repaired(f.settings.configFilePath());
            QVERIFY(repaired.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(repaired.write("{}") > 0);
        }
        server.settings.emitApplied(cfgName, QStringLiteral("hash-repaired-refused"), preExistingErrors);
        QTRY_COMPARE(applyFailed.count(), 5);
        QTRY_VERIFY(!f.session->configUnreadable());
    }

    /// An unreadable foreign host config does not invoke quarantineCopies
    /// during SettingsSession construction, unreadable flips, or recovery.
    void foreignHostUnreadableConfig_skipsMigrationHostQuarantineCopies()
    {
        static int s_quarantineCalls = 0;
        static QString s_alphaPath;

        QTemporaryDir root;
        QVERIFY(root.isValid());
        s_alphaPath = root.filePath(QStringLiteral("alpha/config.json"));
        const QString foreignPath = root.filePath(QStringLiteral("beta/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(s_alphaPath).absolutePath()));
        QVERIFY(QDir().mkpath(QFileInfo(foreignPath).absolutePath()));

        const auto savedHost = PhosphorEngineRuntime::configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            if (PhosphorEngineRuntime::configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            PhosphorEngineRuntime::setConfigMigrationHost(savedHost);
        });

        s_quarantineCalls = 0;
        (void)PhosphorEngineRuntime::configSchemaVersion();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the schema version")));
        PhosphorEngineRuntime::ConfigMigrationHost host = savedHost;
        host.schemaVersion = 12;
        host.configFilePath = []() {
            return s_alphaPath;
        };
        host.quarantineCopies = [](const QString& path) {
            ++s_quarantineCalls;
            return QStringList{path + QStringLiteral(".bak")};
        };
        PhosphorEngineRuntime::setConfigMigrationHost(host);

        // Start with an unreadable foreign config file so SettingsSession's constructor sees configUnreadable == true.
        {
            QFile bad(foreignPath);
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(bad.write("{ corrupt") > 0);
        }

        const auto backend = PhosphorEngineRuntime::createConfigBackend(foreignPath, 1);
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePathBeside(foreignPath));
        Settings settings(backend.get(), nullptr, &rules, nullptr);
        QVERIFY(settings.configUnreadable());
        QVERIFY(!settings.usesConfigMigrationHost());

        PageRegistry pages;
        StagingService staging;
        ScreenHelper screens(&settings, nullptr);
        SettingsSession::Services services;
        services.settings = &settings;
        services.pages = &pages;
        services.staging = &staging;
        services.screens = &screens;
        services.localRuleStore = &rules;
        SettingsSession session(services);
        QVERIFY(session.configUnreadable());
        QCOMPARE(s_quarantineCalls, 0);

        // Repair the foreign config and trigger recovery via reload.
        {
            QFile good(foreignPath);
            QVERIFY(good.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(good.write(R"({"_version": 1})") > 0);
        }
        QSignalSpy quarantined(&session, &SettingsSession::configQuarantined);
        QVERIFY(QMetaObject::invokeMethod(&session, "onDaemonReady", Qt::DirectConnection));
        QVERIFY(!session.configUnreadable());
        QCOMPARE(quarantined.count(), 0);
        QCOMPARE(s_quarantineCalls, 0);

        // Break the file again to exercise refreshConfigUnreadable().
        {
            QFile bad(foreignPath);
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(bad.write("{ corrupt again") > 0);
        }
        settings.load();
        QVERIFY(session.configUnreadable());
        QCOMPARE(s_quarantineCalls, 0);
    }

    /// A failed flushQuickSlots() during save() keeps `shortcuts` dirty and
    /// needsSave() true across a subsequent reconcilePagesDirty(markedPages()).
    void saveFailure_quickSlotsFlushKeepsShortcutsDirtyAcrossReconcile()
    {
        Fixture f;
        // Recreate the session without a layout store so flushQuickSlots() fails.
        f.services.layoutStore = nullptr;
        f.session = std::make_unique<SettingsSession>(f.services);
        f.session->connectSettingsEdits();

        f.pages.setActivePage(QStringLiteral("shortcuts"));
        f.staging.stageQuickSlot(QuickSlotModeSnapping, 1, QStringLiteral("{11111111-1111-4111-8111-111111111111}"));
        f.session->setNeedsSave(true);
        QVERIFY(f.session->needsSave());
        QVERIFY(f.session->isPageDirty(QStringLiteral("shortcuts")));

        f.session->save();
        settle();

        QVERIFY(f.session->needsSave());
        QVERIFY(f.pages.isMarked(QStringLiteral("shortcuts")));
        QVERIFY(!f.pages.isMarked(QStringLiteral("screens")));

        f.session->reconcilePagesDirty(f.pages.markedPages());
        settle();
        QVERIFY(f.session->needsSave());
        QVERIFY(f.pages.isMarked(QStringLiteral("shortcuts")));
    }

    /// A failed config.json write while a PlacementOrder is staged keeps
    /// `priority` dirty and needsSave() true across reconcilePagesDirty().
    void saveFailure_placementOrderKeepsPriorityDirtyAcrossReconcile()
    {
        IsolatedConfigGuard guard;
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        Settings settings(&rules, nullptr);
        PageRegistry pages;
        StagingService staging;
        ScreenHelper screens(&settings, nullptr);
        VirtualScreenStaging virtualScreens;

        const PlacementOrder::Candidates snapCandidates = [](bool) {
            return QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("layout-a")},
                            {QStringLiteral("displayName"), QStringLiteral("Alpha")}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("layout-b")},
                            {QStringLiteral("displayName"), QStringLiteral("Beta")}},
            };
        };
        PlacementOrder snappingOrder(settings, PlacementOrder::Mode::Snapping, snapCandidates);
        PlacementOrder tilingOrder(settings, PlacementOrder::Mode::Tiling, Fixture::noCandidates());
        PlacementOrder scrollingOrder(settings, PlacementOrder::Mode::Scrolling, Fixture::noCandidates());

        SettingsSession::Services services;
        services.settings = &settings;
        services.pages = &pages;
        services.staging = &staging;
        services.screens = &screens;
        services.localRuleStore = &rules;
        services.virtualScreens = &virtualScreens;
        services.snappingOrder = &snappingOrder;
        services.tilingOrder = &tilingOrder;
        services.scrollingOrder = &scrollingOrder;
        SettingsSession session(services);
        session.connectSettingsEdits();

        pages.setActivePage(QStringLiteral("priority"));
        snappingOrder.move(0, 1);
        session.setNeedsSave(true);
        QVERIFY(snappingOrder.isDirty());
        QVERIFY(session.isPageDirty(QStringLiteral("priority")));

        // Corrupt config.json so Settings::save() refuses to overwrite it.
        {
            QFile bad(ConfigDefaults::configFilePath());
            QVERIFY(QDir().mkpath(QFileInfo(bad).path()));
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(bad.write("{ corrupt json") > 0);
        }

        QSignalSpy writeFailed(&session, &SettingsSession::configWriteFailed);
        session.save();
        settle();

        QCOMPARE(writeFailed.count(), 1);
        QVERIFY(snappingOrder.isDirty());
        QVERIFY(session.needsSave());
        QVERIFY(pages.isMarked(QStringLiteral("priority")));
        QVERIFY(!pages.isMarked(QStringLiteral("screens")));

        session.reconcilePagesDirty(pages.markedPages());
        settle();
        QVERIFY(session.needsSave());
        QVERIFY(pages.isMarked(QStringLiteral("priority")));
    }

    /// resetPage and discardPage on consolidated `priority` act across all
    /// three placement mode orders.
    void consolidatedPriority_resetAndDiscardActOnAllModes()
    {
        IsolatedConfigGuard guard;
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        Settings settings(&rules, nullptr);
        PageRegistry pages;
        StagingService staging;
        ScreenHelper screens(&settings, nullptr);
        VirtualScreenStaging virtualScreens;

        const PlacementOrder::Candidates snapCandidates = [](bool) {
            return QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("snap-a")},
                            {QStringLiteral("displayName"), QStringLiteral("A")}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("snap-b")},
                            {QStringLiteral("displayName"), QStringLiteral("B")}},
            };
        };
        const PlacementOrder::Candidates tileCandidates = [](bool) {
            return QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("tile-a")},
                            {QStringLiteral("name"), QStringLiteral("A")}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("tile-b")},
                            {QStringLiteral("name"), QStringLiteral("B")}},
            };
        };
        const PlacementOrder::Candidates scrollCandidates = [](bool) {
            return QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("scroll-a")},
                            {QStringLiteral("displayName"), QStringLiteral("A")},
                            {QStringLiteral("isScrollingTemplate"), true}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("scroll-b")},
                            {QStringLiteral("displayName"), QStringLiteral("B")},
                            {QStringLiteral("isScrollingTemplate"), true}},
            };
        };
        PlacementOrder snappingOrder(settings, PlacementOrder::Mode::Snapping, snapCandidates);
        PlacementOrder tilingOrder(settings, PlacementOrder::Mode::Tiling, tileCandidates);
        PlacementOrder scrollingOrder(settings, PlacementOrder::Mode::Scrolling, scrollCandidates);

        SettingsSession::Services services;
        services.settings = &settings;
        services.pages = &pages;
        services.staging = &staging;
        services.screens = &screens;
        services.localRuleStore = &rules;
        services.virtualScreens = &virtualScreens;
        services.snappingOrder = &snappingOrder;
        services.tilingOrder = &tilingOrder;
        services.scrollingOrder = &scrollingOrder;
        SettingsSession session(services);
        session.connectSettingsEdits();

        pages.setActivePage(QStringLiteral("priority"));
        snappingOrder.move(0, 1);
        tilingOrder.move(0, 1);
        scrollingOrder.move(0, 1);
        session.setNeedsSave(true);
        QVERIFY(session.isPageDirty(QStringLiteral("priority")));

        // Discard reverts all three staged orders back to saved state.
        session.discardPage(QStringLiteral("priority"));
        settle();
        QVERIFY(!snappingOrder.isDirty());
        QVERIFY(!tilingOrder.isDirty());
        QVERIFY(!scrollingOrder.isDirty());
        QVERIFY(!session.isPageDirty(QStringLiteral("priority")));
        QVERIFY(!session.needsSave());

        // Save custom orders for snapping & tiling, then resetPage("priority") stages default reset for all.
        snappingOrder.move(0, 1);
        tilingOrder.move(0, 1);
        session.setNeedsSave(true);
        session.save();
        settle();
        QVERIFY(snappingOrder.hasCustomOrder());
        QVERIFY(tilingOrder.hasCustomOrder());
        QVERIFY(!session.isPageDirty(QStringLiteral("priority")));

        session.resetPage(QStringLiteral("priority"));
        settle();
        QVERIFY(!snappingOrder.hasCustomOrder());
        QVERIFY(!tilingOrder.hasCustomOrder());
        QVERIFY(session.isPageDirty(QStringLiteral("priority")));
    }

    /// resetPage and discardPage on consolidated `shortcuts` cover both
    /// quick-layout slots across all modes and workspace shortcut keys.
    void consolidatedShortcuts_resetAndDiscardCoverQuickSlotsAndWorkspaceShortcuts()
    {
        Fixture f;
        f.pages.setActivePage(QStringLiteral("shortcuts"));

        // Stage quick slots across all three modes + edit a workspace shortcut key.
        f.staging.stageQuickSlot(QuickSlotModeSnapping, 1, QStringLiteral("{11111111-1111-4111-8111-111111111111}"));
        f.staging.stageQuickSlot(QuickSlotModeTiling, 2, QStringLiteral("autotile:bsp"));
        f.staging.stageQuickSlot(QuickSlotModeScrolling, 3, QStringLiteral("tpl-1"));
        const QString savedFocusUp = f.settings.workspaceFocusUpShortcut();
        const QString editedFocusUp = QStringLiteral("Meta+Alt+Shift+Up");
        f.settings.setWorkspaceFocusUpShortcut(editedFocusUp);
        QVERIFY(f.session->isPageDirty(QStringLiteral("shortcuts")));

        // Discard drops all staged quick slots and reverts workspace shortcut keys.
        QSignalSpy slotsChanged(f.session.get(), &SettingsSession::quickLayoutSlotsChanged);
        f.session->discardPage(QStringLiteral("shortcuts"));
        settle();
        QCOMPARE(slotsChanged.count(), 1);
        QVERIFY(!f.staging.hasAnyStagedQuickSlots());
        QCOMPARE(f.settings.workspaceFocusUpShortcut(), savedFocusUp);
        QVERIFY(!f.session->isPageDirty(QStringLiteral("shortcuts")));
        QVERIFY(!f.session->needsSave());

        // Persist a quick slot and a custom workspace shortcut, then resetPage("shortcuts").
        f.staging.stageQuickSlot(QuickSlotModeSnapping, 1, QStringLiteral("{11111111-1111-4111-8111-111111111111}"));
        f.settings.setWorkspaceFocusUpShortcut(editedFocusUp);
        f.session->save();
        settle();
        QVERIFY(!f.session->isPageDirty(QStringLiteral("shortcuts")));

        slotsChanged.clear();
        f.session->resetPage(QStringLiteral("shortcuts"));
        settle();
        QCOMPARE(slotsChanged.count(), 1);
        QString clearedSlot;
        QVERIFY(f.staging.stagedQuickSlot(QuickSlotModeSnapping, 1, clearedSlot));
        QVERIFY(clearedSlot.isEmpty());
        QCOMPARE(f.settings.workspaceFocusUpShortcut(), ConfigDefaults::workspaceFocusUpShortcut());
        QVERIFY(f.session->isPageDirty(QStringLiteral("shortcuts")));
    }

    /// discardPage("screens") clears both staged assignments and staged virtual
    /// screens, and emits no spurious dirtyPagesChanged when already clean.
    void consolidatedScreens_discardClearsBothTabsAndIsSilentWhenClean()
    {
        Fixture f;
        f.pages.setActivePage(QStringLiteral("screens"));

        // Clean discard emits no spurious dirtyPagesChanged.
        QSignalSpy dirtySpy(&f.pages, &PageRegistry::dirtyPagesChanged);
        f.session->discardPage(QStringLiteral("screens"));
        QCOMPARE(dirtySpy.count(), 0);
        QVERIFY(!f.session->needsSave());

        // Stage both a screen assignment and a virtual screen split.
        f.staging.stageAssignmentEntry(QStringLiteral("DP-1"), 0, QString(), 0,
                                       QStringLiteral("{11111111-1111-4111-8111-111111111111}"), QString());
        f.virtualScreens.stage(QStringLiteral("DP-1"),
                               QVariantList{QVariantMap{{QStringLiteral("x"), 0.0},
                                                        {QStringLiteral("y"), 0.0},
                                                        {QStringLiteral("width"), 0.5},
                                                        {QStringLiteral("height"), 1.0},
                                                        {QStringLiteral("displayName"), QStringLiteral("Left")}},
                                            QVariantMap{{QStringLiteral("x"), 0.5},
                                                        {QStringLiteral("y"), 0.0},
                                                        {QStringLiteral("width"), 0.5},
                                                        {QStringLiteral("height"), 1.0},
                                                        {QStringLiteral("displayName"), QStringLiteral("Right")}}});
        f.session->setNeedsSave(true);
        QVERIFY(f.session->isPageDirty(QStringLiteral("screens")));
        QVERIFY(f.staging.hasPendingAssignments());
        QVERIFY(f.virtualScreens.hasStaged());

        dirtySpy.clear();
        f.session->discardPage(QStringLiteral("screens"));
        settle();

        QCOMPARE(dirtySpy.count(), 1);
        QVERIFY(!f.staging.hasPendingAssignments());
        QVERIFY(!f.virtualScreens.hasStaged());
        QVERIFY(!f.session->isPageDirty(QStringLiteral("screens")));
        QVERIFY(!f.session->needsSave());
    }

    void pathAboveTheEvents_belongsToBothPages_data()
    {
        QTest::addColumn<QString>("path");
        QTest::newRow("global") << QStringLiteral("global");
        QTest::newRow("window") << QStringLiteral("window");
    }

    /// Only a file that the user wrote has values for "global" and "window". They change the events of Transitions and
    /// of Motion, and both pages mark, reset and discard them.
    void pathAboveTheEvents_belongsToBothPages()
    {
        QFETCH(QString, path);
        Fixture f;
        AnimationsPageController animations(nullptr, &f.settings);
        f.services.animations = &animations;
        f.session = std::make_unique<SettingsSession>(f.services);
        const QString transitions = QStringLiteral("animations-transitions");
        const QString motion = QStringLiteral("animations-motion");
        const QString drag = QStringLiteral("window.movement.placeIn");

        QVERIFY(animations.setOverride(path, {{QStringLiteral("duration"), 190}}));
        setShader(f.settings, path);
        QVERIFY(animations.setOverride(drag, {{QStringLiteral("duration"), 230}}));
        f.session->save();
        settle();
        QVERIFY(!f.session->isPageDirty(transitions));

        // The mark and the discard of each of the two trees.
        QVERIFY(animations.setOverride(path, {{QStringLiteral("duration"), 410}}));
        settle();
        QVERIFY(f.session->isPageDirty(transitions));
        QVERIFY(f.session->isPageDirty(motion));
        f.session->discardPage(transitions);
        settle();
        QCOMPARE(animations.rawProfile(path).value(QStringLiteral("duration")).toInt(), 190);
        QVERIFY(!f.session->isPageDirty(transitions));

        PhosphorAnimationShaders::ShaderProfileTree tree = f.settings.shaderProfileTree();
        QVERIFY(tree.clearOverride(path));
        f.settings.setShaderProfileTree(tree);
        settle();
        QVERIFY(f.session->isPageDirty(transitions));
        QVERIFY(f.session->isPageDirty(motion));
        f.session->discardPage(motion);
        settle();
        QVERIFY(f.settings.shaderProfileTree().hasOverride(path));
        QVERIFY(!f.session->isPageDirty(transitions));
        QVERIFY(!f.session->isPageDirty(motion));

        // A reset of each page removes it from both trees, and leaves the events of the other page.
        const QString open = QStringLiteral("window.appearance.open");
        QVERIFY(animations.setOverride(open, {{QStringLiteral("duration"), 250}}));
        f.session->save();
        settle();
        f.session->resetPage(motion);
        settle();
        QVERIFY(!animations.hasOverride(drag));
        QVERIFY(!animations.hasOverride(path));
        QVERIFY(!f.settings.shaderProfileTree().hasOverride(path));
        QVERIFY(animations.hasOverride(open));
        QVERIFY(f.session->isPageDirty(transitions));
        f.session->discardPage(motion);
        settle();
        QVERIFY(animations.hasOverride(path));
        QVERIFY(!f.session->isPageDirty(transitions));
        f.session->resetPage(transitions);
        settle();
        QVERIFY(!animations.hasOverride(path));
        QVERIFY(!f.settings.shaderProfileTree().hasOverride(path));
        QVERIFY(animations.hasOverride(drag));
        QVERIFY(f.session->isPageDirty(motion));
    }

    /// Consolidated animation pages (animations-transitions, animations-motion,
    /// animations-general) isolate dirty tracking, resetPage, and discardPage.
    void consolidatedAnimations_scopeDirtyResetAndDiscardIsolation()
    {
        Fixture f;
        AnimationsPageController animations(nullptr, &f.settings);
        f.services.animations = &animations;
        f.session = std::make_unique<SettingsSession>(f.services);

        const QString transitionsPage = QStringLiteral("animations-transitions");
        const QString motionPage = QStringLiteral("animations-motion");
        const QString generalPage = QStringLiteral("animations-general");

        const QString openPath = QStringLiteral("window.appearance.open");
        const QString osdPath = QStringLiteral("osd.show");
        const QString cursorHoverPath = QStringLiteral("cursor.hover");
        const QString dragMovePath = QStringLiteral("window.movement.move");

        const int savedDuration = ConfigDefaults::animationDuration() + 80;
        const int savedMinDistance = ConfigDefaults::animationMinDistance() + 12;

        // Seed and commit baseline overrides across Transitions, Motion, and General.
        QVERIFY(animations.setOverride(openPath, {{QStringLiteral("duration"), 190}}));
        QVERIFY(animations.setOverride(osdPath, {{QStringLiteral("duration"), 210}}));
        setShader(f.settings, openPath);
        setShader(f.settings, osdPath);

        QVERIFY(animations.setOverride(cursorHoverPath, {{QStringLiteral("duration"), 140}}));
        QVERIFY(animations.setOverride(dragMovePath, {{QStringLiteral("duration"), 230}}));
        setShader(f.settings, dragMovePath);

        f.settings.setAnimationDuration(savedDuration);
        f.settings.setAnimationMinDistance(savedMinDistance);

        f.session->save();
        settle();
        QVERIFY(!f.session->isPageDirty(transitionsPage));
        QVERIFY(!f.session->isPageDirty(motionPage));
        QVERIFY(!f.session->isPageDirty(generalPage));

        // (1) Editing cursor.hover and window.movement.move marks only animations-motion dirty.
        QVERIFY(animations.setOverride(cursorHoverPath, {{QStringLiteral("duration"), 290}}));
        QVERIFY(animations.setOverride(dragMovePath, {{QStringLiteral("duration"), 340}}));
        {
            PhosphorAnimationShaders::ShaderProfileTree tree = f.settings.shaderProfileTree();
            PhosphorAnimationShaders::ShaderProfile profile;
            profile.effectId = QStringLiteral("wobble");
            tree.setOverride(dragMovePath, profile);
            f.settings.setShaderProfileTree(tree);
        }
        settle();
        QVERIFY(f.session->isPageDirty(motionPage));
        QVERIFY(!f.session->isPageDirty(transitionsPage));
        QVERIFY(!f.session->isPageDirty(generalPage));

        // (2) resetPage("animations-transitions") clears window.appearance.* and osd.*
        // without disturbing animations-motion or animations-general.
        f.session->resetPage(transitionsPage);
        settle();
        QVERIFY(!animations.hasOverride(openPath));
        QVERIFY(!animations.hasOverride(osdPath));
        QVERIFY(!f.settings.shaderProfileTree().hasOverride(openPath));
        QVERIFY(!f.settings.shaderProfileTree().hasOverride(osdPath));
        QVERIFY(f.session->isPageDirty(transitionsPage));
        QCOMPARE(animations.rawProfile(cursorHoverPath).value(QStringLiteral("duration")).toInt(), 290);
        QCOMPARE(animations.rawProfile(dragMovePath).value(QStringLiteral("duration")).toInt(), 340);
        QCOMPARE(f.settings.shaderProfileTree().directOverride(dragMovePath).effectId,
                 std::optional<QString>(QStringLiteral("wobble")));
        QVERIFY(f.session->isPageDirty(motionPage));
        QCOMPARE(f.settings.animationDuration(), savedDuration);
        QCOMPARE(f.settings.animationMinDistance(), savedMinDistance);
        QVERIFY(!f.session->isPageDirty(generalPage));

        // (3) discardPage("animations-motion") restores cursor.hover and window.movement.move
        // to their committed baseline without disturbing Transitions or General.
        f.session->discardPage(motionPage);
        settle();
        QCOMPARE(animations.rawProfile(cursorHoverPath).value(QStringLiteral("duration")).toInt(), 140);
        QCOMPARE(animations.rawProfile(dragMovePath).value(QStringLiteral("duration")).toInt(), 230);
        QCOMPARE(f.settings.shaderProfileTree().directOverride(dragMovePath).effectId,
                 std::optional<QString>(QStringLiteral("genie")));
        QVERIFY(!f.session->isPageDirty(motionPage));
        QVERIFY(!animations.hasOverride(openPath));
        QVERIFY(!animations.hasOverride(osdPath));
        QVERIFY(f.session->isPageDirty(transitionsPage));
        QCOMPARE(f.settings.animationDuration(), savedDuration);
        QCOMPARE(f.settings.animationMinDistance(), savedMinDistance);
        QVERIFY(!f.session->isPageDirty(generalPage));

        // (4) resetPage("animations-general") resets AnimationProfile (including
        // animationMinDistance) without touching Transitions or Motion.
        f.session->resetPage(generalPage);
        settle();
        QCOMPARE(f.settings.animationDuration(), ConfigDefaults::animationDuration());
        QCOMPARE(f.settings.animationMinDistance(), ConfigDefaults::animationMinDistance());
        QVERIFY(f.session->isPageDirty(generalPage));
        QVERIFY(!animations.hasOverride(openPath));
        QVERIFY(!animations.hasOverride(osdPath));
        QVERIFY(f.session->isPageDirty(transitionsPage));
        QCOMPARE(animations.rawProfile(cursorHoverPath).value(QStringLiteral("duration")).toInt(), 140);
        QCOMPARE(animations.rawProfile(dragMovePath).value(QStringLiteral("duration")).toInt(), 230);
        QCOMPARE(f.settings.shaderProfileTree().directOverride(dragMovePath).effectId,
                 std::optional<QString>(QStringLiteral("genie")));
        QVERIFY(!f.session->isPageDirty(motionPage));
    }
};

QTEST_MAIN(TestSettingsSession)
#include "test_settings_session.moc"
