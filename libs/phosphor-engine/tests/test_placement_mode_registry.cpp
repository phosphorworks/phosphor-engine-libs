// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/PlacementModeServices.h>

#include <QPointer>
#include <QSignalSpy>
#include <QTest>

#include <functional>
#include <memory>

using namespace PhosphorEngine;

namespace {

class StubEngine final : public PlacementEngineBase
{
    Q_OBJECT
public:
    explicit StubEngine(QString modeId, QString prefix, QObject* parent = nullptr, QStringList* destroyedLog = nullptr,
                        std::function<std::optional<QString>(const QString&)> customParser = {})
        : PlacementEngineBase(parent)
        , m_modeId(std::move(modeId))
        , m_prefix(std::move(prefix))
        , m_destroyedLog(destroyedLog)
        , m_customParser(std::move(customParser))
    {
    }

    ~StubEngine() override
    {
        if (m_destroyedLog) {
            m_destroyedLog->append(m_modeId);
        }
    }

    QString modeId() const override
    {
        return m_modeId;
    }

    QString engineId() const override
    {
        return m_modeId;
    }

    bool isActiveOnScreen(const QString& screenId) const override
    {
        return m_activeScreens.contains(screenId);
    }

    QSet<QString> activeScreens() const override
    {
        return m_activeScreens;
    }

    void setActiveScreens(const QSet<QString>& screens) override
    {
        m_activeScreens = screens;
    }

    QString formatActiveLayoutId(const QString& payload) const override
    {
        return m_prefix.isEmpty() ? payload : m_prefix + payload;
    }

    std::optional<QString> parseLayoutId(const QString& id) const override
    {
        if (m_customParser) {
            return m_customParser(id);
        }
        if (m_prefix.isEmpty()) {
            return std::nullopt;
        }
        if (id.startsWith(m_prefix)) {
            return id.mid(m_prefix.size());
        }
        return std::nullopt;
    }

    void windowOpened(const QString&, const QString&, int, int) override
    {
    }
    void windowClosed(const QString&) override
    {
    }
    void windowFocused(const QString&, const QString&) override
    {
    }
    void toggleWindowFloat(const QString&, const QString&) override
    {
    }
    void setWindowFloat(const QString&, bool, const QString&) override
    {
    }
    void focusInDirection(const QString&, const NavigationContext&) override
    {
    }
    void moveFocusedInDirection(const QString&, const NavigationContext&) override
    {
    }
    void swapFocusedInDirection(const QString&, const NavigationContext&) override
    {
    }
    void moveFocusedToPosition(int, const NavigationContext&) override
    {
    }
    void rotateWindows(bool, const NavigationContext&) override
    {
    }
    void reapplyLayout(const NavigationContext&) override
    {
    }
    void snapAllWindows(const NavigationContext&) override
    {
    }
    void cycleFocus(bool, const NavigationContext&) override
    {
    }
    void pushToEmptyZone(const NavigationContext&) override
    {
    }
    void restoreFocusedWindow(const NavigationContext&) override
    {
    }
    void toggleFocusedFloat(const NavigationContext&) override
    {
    }
    void saveState() override
    {
    }
    void loadState() override
    {
    }
    IPlacementState* stateForScreen(const QString&) override
    {
        return nullptr;
    }
    const IPlacementState* stateForScreen(const QString&) const override
    {
        return nullptr;
    }

private:
    QString m_modeId;
    QString m_prefix;
    QSet<QString> m_activeScreens;
    QStringList* m_destroyedLog = nullptr;
    std::function<std::optional<QString>(const QString&)> m_customParser;
};

class StubModePlugin final : public IPlacementModePlugin
{
public:
    using EngineFactory = std::function<std::unique_ptr<PlacementEngineBase>(const PlacementModeServices&, QObject*)>;

    explicit StubModePlugin(PlacementModeDescriptor desc, QList<PlacementModeShortcutSpec> shortcuts = {},
                            EngineFactory factory = {})
        : m_descriptor(std::move(desc))
        , m_shortcuts(std::move(shortcuts))
        , m_factory(std::move(factory))
    {
    }

    PlacementModeDescriptor descriptor() const override
    {
        return m_descriptor;
    }

    void registerShortcuts(ShortcutCatalogBuilder& builder) const override
    {
        for (const auto& spec : m_shortcuts) {
            builder.addShortcut(spec);
        }
    }

    std::unique_ptr<PlacementEngineBase> createEngine(const PlacementModeServices& services,
                                                      QObject* parent = nullptr) const override
    {
        if (m_factory) {
            return m_factory(services, parent);
        }
        return std::make_unique<StubEngine>(m_descriptor.id, m_descriptor.layoutIdPrefix, parent);
    }

private:
    PlacementModeDescriptor m_descriptor;
    QList<PlacementModeShortcutSpec> m_shortcuts;
    EngineFactory m_factory;
};

PlacementModeDescriptor makeDescriptor(const QString& id, int order, bool fallback = false)
{
    PlacementModeDescriptor desc;
    desc.id = id;
    desc.apiVersion = PlacementModeDescriptor::CurrentApiVersion;
    desc.name = id;
    desc.order = order;
    desc.layoutIdPrefix = fallback ? QString() : (id + QLatin1Char(':'));
    desc.supportsLayouts = true;
    desc.fallbackEligible = fallback;
    desc.shortcutScope = id + QStringLiteral("-scope");
    desc.overviewActions = {
        PlacementModeOverviewAction{
            .id = id + QStringLiteral("-action"),
            .icon = QStringLiteral("view-grid"),
            .label = QStringLiteral("Action for ") + id,
        },
    };
    return desc;
}

} // namespace

class TestPlacementModeRegistry final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void pluginInterfaceIid()
    {
        QCOMPARE(QString::fromLatin1(qobject_interface_iid<IPlacementModePlugin*>()),
                 QStringLiteral("org.phosphor_works.PlacementMode/1"));
    }

    void registerAndDeterministicOrdering()
    {
        PlacementModeRegistry registry;
        QSignalSpy registeredSpy(&registry, &PlacementModeRegistry::pluginRegistered);

        QVERIFY(
            registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("scrolling"), 30))));
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("beta"), 20))));
        QVERIFY(registry.registerPlugin(
            std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("snapping"), 10, true))));
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("alpha"), 20))));

        QCOMPARE(registeredSpy.count(), 4);
        QCOMPARE(registry.count(), 4);
        QVERIFY(!registry.isEmpty());

        const QStringList expectedOrder{
            QStringLiteral("snapping"),
            QStringLiteral("alpha"),
            QStringLiteral("beta"),
            QStringLiteral("scrolling"),
        };
        QCOMPARE(registry.modeIds(), expectedOrder);

        const auto descs = registry.descriptors();
        QCOMPARE(descs.size(), 4);
        for (int i = 0; i < expectedOrder.size(); ++i) {
            QCOMPARE(descs.at(i).id, expectedOrder.at(i));
        }

        QCOMPARE(registry.fallbackModeId(), QStringLiteral("snapping"));
    }

    void rejectsInvalidAndDuplicatePlugins()
    {
        PlacementModeRegistry registry;

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("null placement mode plugin")));
        QVERIFY(!registry.registerPlugin(nullptr));

        PlacementModeDescriptor badId = makeDescriptor(QStringLiteral("Invalid_ID"), 10);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("invalid ModeId")));
        QVERIFY(!registry.registerPlugin(std::make_unique<StubModePlugin>(badId)));

        PlacementModeDescriptor emptyName = makeDescriptor(QStringLiteral("valid-mode"), 10);
        emptyName.name.clear();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("empty name")));
        QVERIFY(!registry.registerPlugin(std::make_unique<StubModePlugin>(emptyName)));

        PlacementModeDescriptor badApi = makeDescriptor(QStringLiteral("valid-mode"), 10);
        badApi.apiVersion = 0;
        QVERIFY(!badApi.isValid());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("unsupported apiVersion")));
        QVERIFY(!registry.registerPlugin(std::make_unique<StubModePlugin>(badApi)));

        PlacementModeDescriptor futureApi = makeDescriptor(QStringLiteral("valid-mode"), 10);
        futureApi.apiVersion = PlacementModeDescriptor::CurrentApiVersion + 1;
        QVERIFY(!futureApi.isValid());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("unsupported apiVersion")));
        QVERIFY(!registry.registerPlugin(std::make_unique<StubModePlugin>(futureApi)));

        QCOMPARE(PlacementModeDescriptor::CurrentApiVersion, 1);

        QVERIFY(
            registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("monocle"), 40))));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("duplicate")));
        QVERIFY(
            !registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("monocle"), 50))));

        QCOMPARE(registry.count(), 1);
    }

    void metadataOverviewActionsAndLayoutPrefix()
    {
        PlacementModeRegistry registry;
        QVERIFY(registry.registerPlugin(
            std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("snapping"), 10, true))));
        QVERIFY(
            registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("monocle"), 40))));

        const auto desc = registry.descriptor(QStringLiteral("monocle"));
        QVERIFY(desc.has_value());
        QCOMPARE(desc->order, 40);
        QCOMPARE(desc->layoutIdPrefix, QStringLiteral("monocle:"));

        QCOMPARE(registry.shortcutScopeForMode(QStringLiteral("monocle")), QStringLiteral("monocle-scope"));
        QVERIFY(registry.shortcutScopeForMode(QStringLiteral("missing")).isEmpty());

        const auto actions = registry.overviewActionsForMode(QStringLiteral("monocle"));
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.first().id, QStringLiteral("monocle-action"));
        QVERIFY(registry.overviewActionsForMode(QStringLiteral("missing")).isEmpty());

        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("monocle:focus")), QStringLiteral("monocle"));
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("plain-uuid")), QStringLiteral("snapping"));
    }

    void instantiateEnginesActiveLookupShortcutsAndUnregister()
    {
        PlacementModeRegistry registry;
        QSignalSpy instantiatedSpy(&registry, &PlacementModeRegistry::engineInstantiated);
        QSignalSpy destroyedSpy(&registry, &PlacementModeRegistry::engineDestroyed);
        QSignalSpy unregisteredSpy(&registry, &PlacementModeRegistry::pluginUnregistered);

        const PlacementModeShortcutSpec monocleShortcut{
            .id = QStringLiteral("monocle_cycle"),
            .label = QStringLiteral("Cycle Monocle Window"),
            .category = QStringLiteral("Monocle"),
            .modeScope = QStringLiteral("monocle"),
            .description = QStringLiteral("Cycle top window"),
            .defaultSequence = QStringLiteral("Meta+M"),
            .actionId = QStringLiteral("cycleTop"),
        };
        QVERIFY(registry.registerPlugin(
            std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("snapping"), 10, true))));
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            makeDescriptor(QStringLiteral("monocle"), 40), QList<PlacementModeShortcutSpec>{monocleShortcut})));

        PlacementModeServices services;
        QVERIFY(registry.instantiateEngines(services));
        QCOMPARE(instantiatedSpy.count(), 2);
        QCOMPARE(registry.engines().size(), 2);
        QCOMPARE(registry.nonFallbackEngines().size(), 1);
        QCOMPARE(registry.nonFallbackEngines().first()->modeId(), QStringLiteral("monocle"));

        PlacementEngineBase* snapping = registry.engine(QStringLiteral("snapping"));
        PlacementEngineBase* monocle = registry.engine(QStringLiteral("monocle"));
        QVERIFY(snapping != nullptr);
        QVERIFY(monocle != nullptr);
        snapping->setActiveScreens({QStringLiteral("DP-1"), QStringLiteral("DP-2")});
        monocle->setActiveScreens({QStringLiteral("DP-1")});

        // Non-fallback mode wins over fallback on DP-1. Fallback handles DP-2, and unclaimed DP-3 returns nullptr.
        QCOMPARE(registry.activeEngineForScreen(QStringLiteral("DP-1")), monocle);
        QCOMPARE(registry.activeModeIdForScreen(QStringLiteral("DP-1")), QStringLiteral("monocle"));
        QCOMPARE(registry.activeEngineForScreen(QStringLiteral("DP-2")), snapping);
        QCOMPARE(registry.activeModeIdForScreen(QStringLiteral("DP-2")), QStringLiteral("snapping"));
        QCOMPARE(registry.activeEngineForScreen(QStringLiteral("DP-3")), nullptr);

        const auto shortcuts = registry.collectShortcuts();
        QCOMPARE(shortcuts.size(), 1);
        QCOMPARE(shortcuts.first().id, QStringLiteral("monocle_cycle"));

        QVERIFY(registry.unregisterPlugin(QStringLiteral("monocle")));
        QVERIFY(!registry.unregisterPlugin(QStringLiteral("monocle")));
        QCOMPARE(destroyedSpy.count(), 1);
        QCOMPARE(unregisteredSpy.count(), 1);
        QCOMPARE(registry.engine(QStringLiteral("monocle")), nullptr);
        QCOMPARE(registry.activeModeIdForScreen(QStringLiteral("DP-1")), QStringLiteral("snapping"));
        QCOMPARE(registry.count(), 1);

        QVERIFY(registry.unregisterPlugin(QStringLiteral("snapping")));
        QVERIFY(registry.isEmpty());
        QVERIFY(registry.fallbackModeId().isEmpty());
        QCOMPARE(registry.activeEngineForScreen(QStringLiteral("DP-1")), nullptr);
    }

    void clearEnginesReverseOrderAndReinstantiate()
    {
        QStringList destroyedLog;
        PlacementModeRegistry registry;
        QSignalSpy destroyedSpy(&registry, &PlacementModeRegistry::engineDestroyed);

        auto makeLoggingPlugin = [&destroyedLog](const QString& id, int order, bool fallback = false) {
            PlacementModeDescriptor desc = makeDescriptor(id, order, fallback);
            return std::make_unique<StubModePlugin>(
                desc, QList<PlacementModeShortcutSpec>{},
                [desc, &destroyedLog](const PlacementModeServices&, QObject* parent) {
                    return std::make_unique<StubEngine>(desc.id, desc.layoutIdPrefix, parent, &destroyedLog);
                });
        };

        QVERIFY(registry.registerPlugin(makeLoggingPlugin(QStringLiteral("scrolling"), 30)));
        QVERIFY(registry.registerPlugin(makeLoggingPlugin(QStringLiteral("beta"), 20)));
        QVERIFY(registry.registerPlugin(makeLoggingPlugin(QStringLiteral("snapping"), 10, true)));
        QVERIFY(registry.registerPlugin(makeLoggingPlugin(QStringLiteral("alpha"), 20)));

        PlacementModeServices services;
        QVERIFY(registry.instantiateEngines(services));
        QCOMPARE(registry.engines().size(), 4);

        registry.clearEngines();
        QVERIFY(registry.engines().isEmpty());
        QCOMPARE(destroyedSpy.count(), 4);
        const QStringList expectedReverse{
            QStringLiteral("scrolling"),
            QStringLiteral("beta"),
            QStringLiteral("alpha"),
            QStringLiteral("snapping"),
        };
        QCOMPARE(destroyedLog, expectedReverse);
        for (int i = 0; i < expectedReverse.size(); ++i) {
            QCOMPARE(destroyedSpy.at(i).at(0).toString(), expectedReverse.at(i));
        }

        // Re-instantiation after clearEngines() succeeds cleanly.
        QVERIFY(registry.instantiateEngines(services));
        QCOMPARE(registry.engines().size(), 4);
    }

    void instantiateEdgeCasesAutoInjectionAndOwnership()
    {
        PlacementModeRegistry registry;
        QSignalSpy instantiatedSpy(&registry, &PlacementModeRegistry::engineInstantiated);

        const PlacementModeRegistry* observedRegistry = nullptr;
        int alphaCreateCount = 0;
        auto externalParent = std::make_unique<QObject>();

        // Alpha inspects services.modeRegistry auto-injection and intentionally sets a Qt parent.
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            makeDescriptor(QStringLiteral("alpha"), 10), QList<PlacementModeShortcutSpec>{},
            [&observedRegistry, &alphaCreateCount, &externalParent](const PlacementModeServices& svc, QObject*) {
                ++alphaCreateCount;
                observedRegistry = svc.modeRegistry;
                return std::make_unique<StubEngine>(QStringLiteral("alpha"), QStringLiteral("alpha:"),
                                                    externalParent.get());
            })));

        // Null plugin returns nullptr from createEngine.
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            makeDescriptor(QStringLiteral("null-mode"), 20), QList<PlacementModeShortcutSpec>{},
            [](const PlacementModeServices&, QObject*) -> std::unique_ptr<PlacementEngineBase> {
                return nullptr;
            })));

        // Mismatch plugin creates an engine with a different modeId.
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            makeDescriptor(QStringLiteral("mismatch-mode"), 30), QList<PlacementModeShortcutSpec>{},
            [](const PlacementModeServices&, QObject* parent) {
                return std::make_unique<StubEngine>(QStringLiteral("wrong-id"), QStringLiteral("wrong:"), parent);
            })));

        PlacementModeServices services;
        QCOMPARE(services.modeRegistry, nullptr);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("returned null engine")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("mismatched modeId")));
        QVERIFY(!registry.instantiateEngines(services));

        // Alpha succeeded, received auto-injected modeRegistry, and had its Qt parent cleared.
        PlacementEngineBase* alpha = registry.engine(QStringLiteral("alpha"));
        QVERIFY(alpha != nullptr);
        QCOMPARE(observedRegistry, &registry);
        QCOMPARE(alpha->parent(), nullptr);
        QCOMPARE(alphaCreateCount, 1);
        QCOMPARE(instantiatedSpy.count(), 1);
        QCOMPARE(registry.engine(QStringLiteral("null-mode")), nullptr);
        QCOMPARE(registry.engine(QStringLiteral("mismatch-mode")), nullptr);

        // Destroying externalParent must not double-delete alpha.
        QPointer<PlacementEngineBase> alphaGuard(alpha);
        externalParent.reset();
        QVERIFY(!alphaGuard.isNull());

        // Instantiating alpha again returns the same pointer without invoking createEngine.
        QCOMPARE(registry.instantiateEngine(QStringLiteral("alpha"), services), alpha);
        QCOMPARE(alphaCreateCount, 1);
        QCOMPARE(instantiatedSpy.count(), 1);

        // Unregistered modeId returns nullptr.
        QCOMPARE(registry.instantiateEngine(QStringLiteral("unregistered"), services), nullptr);

        registry.clearEngines();
        QVERIFY(alphaGuard.isNull());
    }

    void multipleFallbacksPrecedenceAndPromotion()
    {
        PlacementModeRegistry registry;
        QVERIFY(registry.registerPlugin(
            std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("fb-second"), 20, true))));
        QVERIFY(registry.registerPlugin(
            std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("fb-first"), 10, true))));

        QCOMPARE(registry.fallbackModeId(), QStringLiteral("fb-first"));
        QVERIFY(registry.unregisterPlugin(QStringLiteral("fb-first")));
        QCOMPARE(registry.fallbackModeId(), QStringLiteral("fb-second"));
        QVERIFY(registry.unregisterPlugin(QStringLiteral("fb-second")));
        QVERIFY(registry.fallbackModeId().isEmpty());
    }

    void modeIdForLayoutIdAllBranchesAndGuards()
    {
        PlacementModeRegistry registry;

        // Branch 1: explicit layoutIdPrefix with longest-prefix tie-break.
        PlacementModeDescriptor tileDesc = makeDescriptor(QStringLiteral("tile"), 20);
        tileDesc.layoutIdPrefix = QStringLiteral("tile:");
        PlacementModeDescriptor tileGridDesc = makeDescriptor(QStringLiteral("tile-grid"), 25);
        tileGridDesc.layoutIdPrefix = QStringLiteral("tile:grid:");
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(tileDesc)));
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(tileGridDesc)));

        // Branch 2: non-fallback engine with empty prefix using parseLayoutId().
        PlacementModeDescriptor tokenDesc = makeDescriptor(QStringLiteral("token-mode"), 30);
        tokenDesc.layoutIdPrefix.clear();
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            tokenDesc, QList<PlacementModeShortcutSpec>{}, [](const PlacementModeServices&, QObject* parent) {
                return std::make_unique<StubEngine>(QStringLiteral("token-mode"), QString(), parent, nullptr,
                                                    [](const QString& id) -> std::optional<QString> {
                                                        if (id == QLatin1String("custom-token")) {
                                                            return id;
                                                        }
                                                        return std::nullopt;
                                                    });
            })));

        // Branch 3 & 4: fallback engine with empty prefix and parseLayoutId().
        PlacementModeDescriptor snapDesc = makeDescriptor(QStringLiteral("snapping"), 10, true);
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(
            snapDesc, QList<PlacementModeShortcutSpec>{}, [](const PlacementModeServices&, QObject* parent) {
                return std::make_unique<StubEngine>(QStringLiteral("snapping"), QString(), parent, nullptr,
                                                    [](const QString& id) -> std::optional<QString> {
                                                        if (id == QLatin1String("fallback-token")) {
                                                            return id;
                                                        }
                                                        return std::nullopt;
                                                    });
            })));

        PlacementModeServices services;
        QVERIFY(registry.instantiateEngines(services));

        // Empty layoutId returns empty.
        QVERIFY(registry.modeIdForLayoutId(QString()).isEmpty());

        // Branch 1: longest prefix wins.
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("tile:grid:2x2")), QStringLiteral("tile-grid"));
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("tile:bsp")), QStringLiteral("tile"));

        // Branch 2: non-fallback parseLayoutId().
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("custom-token")), QStringLiteral("token-mode"));

        // Branch 3: fallback parseLayoutId().
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("fallback-token")), QStringLiteral("snapping"));

        // Branch 4: unprefixed layout matches empty-prefix fallback, while foreign prefixes never fall back.
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("plain-uuid")), QStringLiteral("snapping"));
        QCOMPARE(registry.modeIdForLayoutId(QStringLiteral("snapping:plain-uuid")), QStringLiteral("snapping"));
        QVERIFY(registry.modeIdForLayoutId(QStringLiteral("unknown:foo")).isEmpty());
        QVERIFY(registry.modeIdForLayoutId(QStringLiteral("scrolling:1234")).isEmpty());
    }

    void reentrantRegisterAndUnregisterDuringSignals()
    {
        PlacementModeRegistry registry;
        QVERIFY(registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("first"), 10))));
        QVERIFY(
            registry.registerPlugin(std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("second"), 20))));

        // Re-entrantly register a new plugin inside engineInstantiated.
        bool registeredLate = false;
        bool registerLateOk = false;
        connect(&registry, &PlacementModeRegistry::engineInstantiated, this, [&](const QString& modeId) {
            if (modeId == QLatin1String("first") && !registeredLate) {
                registeredLate = true;
                registerLateOk = registry.registerPlugin(
                    std::make_unique<StubModePlugin>(makeDescriptor(QStringLiteral("late"), 15)));
            }
        });

        PlacementModeServices services;
        QVERIFY(registry.instantiateEngines(services));
        QVERIFY(registeredLate);
        QVERIFY(registerLateOk);
        QVERIFY(registry.contains(QStringLiteral("late")));
        QVERIFY(registry.engine(QStringLiteral("first")) != nullptr);
        QVERIFY(registry.engine(QStringLiteral("second")) != nullptr);

        // Re-entrantly unregister "first" while "second" is destroyed.
        bool unregisteredFirst = false;
        bool unregisterFirstOk = false;
        connect(&registry, &PlacementModeRegistry::engineDestroyed, this, [&](const QString& modeId) {
            if (modeId == QLatin1String("second") && !unregisteredFirst) {
                unregisteredFirst = true;
                unregisterFirstOk = registry.unregisterPlugin(QStringLiteral("first"));
            }
        });

        registry.clearEngines();
        QVERIFY(unregisteredFirst);
        QVERIFY(unregisterFirstOk);
        QVERIFY(!registry.contains(QStringLiteral("first")));
        QVERIFY(registry.engines().isEmpty());
    }

    void pluginAccessorsSharedRegistrationAndShortcutEmptyDrop()
    {
        PlacementModeRegistry registry;
        QSignalSpy changedSpy(&registry, &PlacementModeRegistry::registryChanged);

        const PlacementModeShortcutSpec emptyIdSpec{
            .id = QString(),
            .label = QStringLiteral("Ignored"),
            .category = QStringLiteral("Test"),
            .modeScope = QStringLiteral("monocle"),
            .description = QStringLiteral("Ignored empty id"),
            .defaultSequence = QStringLiteral("Meta+X"),
            .actionId = QStringLiteral("noop"),
        };
        const PlacementModeShortcutSpec validSpec{
            .id = QStringLiteral("monocle_focus"),
            .label = QStringLiteral("Focus Monocle"),
            .category = QStringLiteral("Monocle"),
            .modeScope = QStringLiteral("monocle"),
            .description = QStringLiteral("Focus top window"),
            .defaultSequence = QStringLiteral("Meta+F"),
            .actionId = QStringLiteral("cycleTop"),
        };

        auto shared = std::make_shared<StubModePlugin>(makeDescriptor(QStringLiteral("monocle"), 40),
                                                       QList<PlacementModeShortcutSpec>{emptyIdSpec, validSpec});
        QVERIFY(registry.registerSharedPlugin(shared));
        QCOMPARE(changedSpy.count(), 1);
        QVERIFY(registry.contains(QStringLiteral("monocle")));
        QVERIFY(!registry.contains(QStringLiteral("missing")));
        QCOMPARE(registry.plugin(QStringLiteral("monocle")), static_cast<const IPlacementModePlugin*>(shared.get()));
        QCOMPARE(registry.plugin(QStringLiteral("missing")), nullptr);
        QCOMPARE(registry.plugins().size(), 1);
        QCOMPARE(registry.plugins().first(), static_cast<const IPlacementModePlugin*>(shared.get()));
        QVERIFY(!registry.descriptor(QStringLiteral("missing")).has_value());

        const auto shortcuts = registry.collectShortcuts();
        QCOMPARE(shortcuts.size(), 1);
        QCOMPARE(shortcuts.first().id, QStringLiteral("monocle_focus"));

        QVERIFY(registry.unregisterPlugin(QStringLiteral("monocle")));
        QCOMPARE(changedSpy.count(), 2);
        QVERIFY(registry.plugins().isEmpty());
    }
};

QTEST_MAIN(TestPlacementModeRegistry)
#include "test_placement_mode_registry.moc"
