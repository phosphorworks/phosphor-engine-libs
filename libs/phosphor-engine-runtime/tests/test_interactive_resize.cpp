// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QRect>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace PhosphorEngine;
using namespace PhosphorTiles;

namespace {

class TestPhysicalScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    explicit TestPhysicalScreenSource(const QString& screenId, const QRect& geometry, QObject* parent = nullptr)
        : PhosphorScreens::IPhysicalScreenSource(parent)
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = screenId;
        s.identifier = screenId;
        s.geometry = geometry;
        s.qscreen = nullptr;
        m_screens.append(s);
    }

    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhosphorScreens::PhysicalScreen{} : m_screens.first();
    }

private:
    QVector<PhosphorScreens::PhysicalScreen> m_screens;
};

/// Minimal PlacementEngineBase stub implementing interactive resize sessions on
/// top of SplitTree so WindowTracker session routing and keyboard steps stay
/// covered without linking an out-of-tree tiling engine.
class StubResizeEngine final : public PlacementEngineBase
{
    Q_OBJECT

public:
    StubResizeEngine(QString id, QString screenId, QRect area, QObject* parent = nullptr)
        : PlacementEngineBase(parent)
        , m_id(std::move(id))
        , m_screenId(std::move(screenId))
        , m_area(area)
    {
    }

    QString engineId() const override
    {
        return m_id;
    }

    bool isEnabled() const noexcept override
    {
        return true;
    }

    bool isActiveOnScreen(const QString& screenId) const override
    {
        return screenId == m_screenId;
    }

    QSet<QString> activeScreens() const override
    {
        return {m_screenId};
    }

    void setActiveScreens(const QSet<QString>&) override
    {
    }

    void windowOpened(const QString& windowId, const QString& screenId, int = 0, int = 0) override
    {
        if (screenId != m_screenId) {
            return;
        }
        m_tree.insertAtEnd(windowId, 0.5);
        m_windows.insert(windowId);
    }

    void windowClosed(const QString& windowId) override
    {
        m_windows.remove(windowId);
    }

    void windowFocused(const QString&, const QString&) override
    {
    }

    bool isWindowTracked(const QString& windowId) const override
    {
        return m_windows.contains(windowId);
    }

    bool isWindowTiled(const QString& windowId) const override
    {
        return m_windows.contains(windowId);
    }

    QString heldScreenForWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) ? m_screenId : QString();
    }

    QString screenForTrackedWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) ? m_screenId : QString();
    }

    bool isWindowFloating(const QString&) const override
    {
        return false;
    }

    QStringList floatingWindows() const override
    {
        return {};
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

    std::optional<ResizeSessionHandle> beginInteractiveResize(const QString& windowId, ResizeEdges edges,
                                                              const QString& screenId) override
    {
        if (screenId != m_screenId || !m_windows.contains(windowId) || edges != ResizeEdge::Right) {
            return std::nullopt;
        }
        const FlatSplitTree flat = FlatSplitTree::fromTree(m_tree);
        const int32_t splitIdx = flat.splitOwningEdge(windowId, SplitTree::Edge::Right);
        if (splitIdx < 0) {
            return std::nullopt;
        }
        ResizeSessionHandle handle;
        handle.index = ++m_nextSessionId;
        handle.generation = 1;
        m_sessions.insert(handle.index,
                          Session{
                              .flat = flat,
                              .baseRects = m_tree.applyGeometry(m_area, 0),
                              .splitIdx = splitIdx,
                              .windowId = windowId,
                              .lastRatio = m_tree.root()->splitRatio,
                          });
        return handle;
    }

    LayoutProposal updateInteractiveResize(ResizeSessionHandle handle, const QPoint& totalDelta) override
    {
        auto it = m_sessions.find(handle.index);
        if (it == m_sessions.end()) {
            return {};
        }
        Session& session = it.value();
        const QRect splitRect = session.flat.subtreeBoundingRect(session.splitIdx, session.baseRects);
        const int idx = session.flat.leafWindowIds.indexOf(session.windowId);
        if (idx < 0 || idx >= session.baseRects.size()) {
            return {};
        }
        const int targetEdge = session.baseRects[idx].right() + totalDelta.x();
        const auto ratio = computeSplitRatioForEdgePosition(splitRect, 0, SplitTree::Edge::Right, targetEdge);
        if (!ratio.has_value()) {
            return {};
        }
        session.lastRatio = *ratio;
        const QVector<QRect> rects = applyFlatGeometry(session.flat, m_area, 0, {{session.splitIdx, *ratio}});
        LayoutProposal proposal;
        proposal.valid = (rects.size() == session.flat.leafWindowIds.size());
        for (int i = 0; i < rects.size(); ++i) {
            proposal.frames.append({session.flat.leafWindowIds[i], rects[i]});
        }
        return proposal;
    }

    bool commitInteractiveResize(ResizeSessionHandle handle, const QHash<QString, QRect>& = {}) override
    {
        auto it = m_sessions.find(handle.index);
        if (it == m_sessions.end()) {
            return false;
        }
        const Session session = it.value();
        m_sessions.erase(it);
        return applyFlatRatiosToTree(m_tree, {{session.splitIdx, session.lastRatio}});
    }

    void cancelInteractiveResize(ResizeSessionHandle handle) override
    {
        m_sessions.remove(handle.index);
    }

    qreal rootSplitRatio() const
    {
        return m_tree.root() ? m_tree.root()->splitRatio : 0.0;
    }

private:
    struct Session
    {
        FlatSplitTree flat;
        QVector<QRect> baseRects;
        int32_t splitIdx = -1;
        QString windowId;
        qreal lastRatio = 0.5;
    };

    QString m_id;
    QString m_screenId;
    QRect m_area;
    SplitTree m_tree;
    QSet<QString> m_windows;
    uint32_t m_nextSessionId = 0;
    QHash<uint32_t, Session> m_sessions;
};

} // namespace

class TestInteractiveResize : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-interactive-resize"));
    }

    /// Each test has settings of its own. The settings write their file, and the next run would read it.
    void init()
    {
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        for (const char* variable : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString root = m_home->filePath(QString::fromLatin1(variable));
            QVERIFY(QDir().mkpath(root));
            qputenv(variable, QFile::encodeName(root));
        }
    }

    void cleanup()
    {
        m_home.reset();
    }

    void flatSplitTreePureMathAndClamping()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("w1"), 0.5);
        tree.insertAtEnd(QStringLiteral("w2"), 0.5);
        tree.insertAtEnd(QStringLiteral("w3"), 0.5);

        const QRect area(0, 0, 1200, 800);
        const int gap = 10;
        const QVector<QRect> expected = tree.applyGeometry(area, gap);

        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        QCOMPARE(flat.leafCount(), 3);
        QCOMPARE(flat.leafWindowIds, tree.leafOrder());
        QCOMPARE(applyFlatGeometry(flat, area, gap), expected);

        // Moving w1's right edge owns root split (node 0).
        const int32_t splitIdx = flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Right);
        QCOMPARE(splitIdx, 0);
        // Screen boundary edges return -1.
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Left), -1);
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Top), -1);
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Bottom), -1);

        // Temporary ratio override changes proposed geometry without mutating tree.
        const qreal ratioBefore = tree.root()->splitRatio;
        const QRect splitRect = flat.subtreeBoundingRect(splitIdx, expected);
        const auto rawRatio = computeSplitRatioForEdgePosition(splitRect, gap, SplitTree::Edge::Right, 800);
        QVERIFY(rawRatio.has_value());

        const QVector<QSize> minSizes{QSize(300, 200), QSize(500, 200), QSize(500, 200)};
        const qreal clamped = clampSplitRatioToMinSizes(flat, splitIdx, splitRect, gap, *rawRatio, minSizes);
        const QVector<QRect> proposed = applyFlatGeometry(flat, area, gap, {{splitIdx, clamped}});
        QCOMPARE(proposed.size(), 3);
        QVERIFY(proposed[0].width() >= 300);
        QVERIFY(proposed[1].width() >= 500);
        QVERIFY(proposed[2].width() >= 500);
        // Live SplitTree was never mutated.
        QCOMPARE(tree.root()->splitRatio, ratioBefore);

        // Applying flat ratios updates the live tree cleanly.
        QVERIFY(applyFlatRatiosToTree(tree, {{splitIdx, clamped}}));
        QCOMPARE(tree.applyGeometry(area, gap), proposed);
    }

    void windowTrackerRoutesSessionsAndKeyboardStep()
    {
        const QRect area(0, 0, 1200, 800);
        TestPhysicalScreenSource screenSource(QStringLiteral("S1"), area);
        PhosphorScreens::ScreenManager screenManager(PhosphorScreens::ScreenManager::Config{
            .physicalScreenSource = &screenSource,
            .useGeometrySensors = false,
        });
        screenManager.start();
        screenManager.setCompositorAvailableGeometry(QStringLiteral("S1"), area);

        StubResizeEngine tileEngine(QStringLiteral("autotile"), QStringLiteral("S1"), area);

        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry layoutRegistry(&ruleStore, QStringLiteral("layouts"));
        PhosphorZones::ZoneDetector zoneDetector;
        PhosphorEngineRuntime::Settings settings;

        PhosphorEngineRuntime::WindowTracker tracker(&layoutRegistry, &zoneDetector, &screenManager, &settings, nullptr,
                                                     nullptr);
        tracker.setEngines(nullptr, &tileEngine, nullptr);

        // Populate autotile screen S1.
        tileEngine.windowOpened(QStringLiteral("t1"), QStringLiteral("S1"));
        tileEngine.windowOpened(QStringLiteral("t2"), QStringLiteral("S1"));

        // Route autotile session through WindowTracker.
        auto th = tracker.beginInteractiveResize(QStringLiteral("t1"), ResizeEdge::Right);
        QVERIFY(th.has_value());
        QCOMPARE(th->tag(), ResizeEngineTag::Autotile);
        const LayoutProposal tp = tracker.updateInteractiveResize(*th, QPoint(100, 0));
        QVERIFY(tp.valid);
        QVERIFY(tp.frameFor(QStringLiteral("t1")).width() > 600);
        tracker.cancelInteractiveResize(*th);

        // Keyboard single-step helper runs begin -> update -> commit on the engine.
        const qreal ratioBefore = tileEngine.rootSplitRatio();
        QVERIFY(tracker.resizeWindowInteractiveStep(QStringLiteral("t1"), ResizeEdge::Right, QPoint(80, 0)));
        QVERIFY(tileEngine.rootSplitRatio() > ratioBefore);
    }

private:
    std::unique_ptr<QTemporaryDir> m_home;
};

QTEST_MAIN(TestInteractiveResize)
#include "test_interactive_resize.moc"
