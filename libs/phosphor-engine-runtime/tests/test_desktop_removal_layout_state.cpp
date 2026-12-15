// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A virtual desktop removed through a running EngineRuntime. The layout state
// of the desktops after it follows them to their new numbers, and the saved
// desktop ids go to disk with the moved state at once.

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDir>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

#include <memory>

using PhosphorEngineRuntime::EngineRuntime;

namespace {

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }
    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }
    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 1;
    }
    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

class FakeVirtualDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit FakeVirtualDesktopBackend(int count, QObject* parent = nullptr)
        : PhosphorWorkspaces::IVirtualDesktopBackend(parent)
    {
        for (int i = 0; i < count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{
                .position = i,
                .id = QStringLiteral("desktop-%1").arg(i + 1),
                .name = QStringLiteral("Desktop %1").arg(i + 1),
            });
        }
        m_snapshot.currentId = m_snapshot.desktops.first().id;
        m_snapshot.rows = 1;
    }

    bool connectToSource() override
    {
        return true;
    }
    bool isReachable() const override
    {
        return true;
    }
    void subscribe() override
    {
    }
    void unsubscribe() override
    {
    }
    std::optional<Snapshot> readSnapshot() override
    {
        return m_snapshot;
    }
    void readSnapshotAsync(SnapshotCallback done) override
    {
        if (done) {
            done(m_snapshot);
        }
    }
    void setCurrentDesktop(const QString& desktopId) override
    {
        m_snapshot.currentId = desktopId;
        Q_EMIT currentChanged(desktopId);
    }
    void createDesktop(uint, const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void removeDesktop(const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void setDesktopName(const QString&, const QString&) override
    {
    }

    /// Remove a desktop as a compositor does: the desktops after it move up
    /// one position, then desktopRemoved and countChanged go out.
    void removeDesktopNow(const QString& desktopId)
    {
        auto& desktops = m_snapshot.desktops;
        desktops.removeIf([&desktopId](const PhosphorWorkspaces::DesktopEntry& entry) {
            return entry.id == desktopId;
        });
        for (int i = 0; i < desktops.size(); ++i) {
            desktops[i].position = i;
        }
        if (m_snapshot.currentId == desktopId && !desktops.isEmpty()) {
            m_snapshot.currentId = desktops.first().id;
        }
        Q_EMIT desktopRemoved(desktopId);
        Q_EMIT countChanged(static_cast<int>(desktops.size()));
    }

private:
    Snapshot m_snapshot;
};

} // namespace

class TestDesktopRemovalLayoutState : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-desktop-removal-layout-state"));
        QStandardPaths::setTestModeEnabled(true);
        // Each run starts from no saved state. The test home outlives a run.
        for (const auto location : {QStandardPaths::GenericConfigLocation, QStandardPaths::GenericDataLocation,
                                    QStandardPaths::GenericStateLocation}) {
            QDir(QStandardPaths::writableLocation(location)).removeRecursively();
        }
    }

    /// Desktop 1 of 4 goes, so desktop 3 is desktop 2 now. The layout state of
    /// desktop 3 follows it: the session layout switch and the allowed
    /// desktops of the layout. The known desktop ids are saved at once with
    /// the moved state, not with the debounced save.
    void desktopRemovalMovesLayoutStateAndSavesAtOnce()
    {
        auto backend = std::make_unique<FakeVirtualDesktopBackend>(4);
        FakeVirtualDesktopBackend* desktops = backend.get();
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.desktops = std::move(backend);
        auto runtime = std::make_unique<EngineRuntime>(std::move(platform));
        QVERIFY(runtime->init());
        runtime->start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime->stop();
        });
        PhosphorWorkspaces::VirtualDesktopManager* manager = runtime->virtualDesktopManager();
        QVERIFY(manager != nullptr);
        QTRY_COMPARE(manager->desktopCount(), 4);
        // The layout state is keyed by the screen id alone. The headless
        // runtime has no screen, so any id names one.
        const QString screen = QStringLiteral("Acme:DisplayA:1001");

        PhosphorZones::LayoutRegistry* registry = runtime->layoutManager();
        auto* layout = new PhosphorZones::Layout(QStringLiteral("Two Halves"), registry);
        for (int i = 0; i < 2; ++i) {
            auto* zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(i + 1);
            zone->setRelativeGeometry(QRectF(0.5 * i, 0.0, 0.5, 1.0));
            layout->addZone(zone);
        }
        registry->addLayout(layout);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Snapping;
        entry.snappingLayout = layout->id().toString();
        registry->setAssignmentEntryDirect(screen, 0, QString(), entry);
        auto* other = new PhosphorZones::Layout(QStringLiteral("Other"), registry);
        registry->addLayout(other);
        runtime->settings()->setSessionOnlyLayoutSwitches(true);
        layout->setAllowedDesktops({3});
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope layoutSwitch(registry);
            registry->assignLayout(screen, 3, QString(), other);
        }
        QVERIFY(registry->hasSessionAssignment(screen, 3, QString()));

        QSignalSpy renumbered(manager, &PhosphorWorkspaces::VirtualDesktopManager::desktopsRenumbered);
        desktops->removeDesktopNow(QStringLiteral("desktop-1"));
        QTRY_COMPARE(renumbered.count(), 1);

        QVERIFY(registry->hasSessionAssignment(screen, 2, QString()));
        QCOMPARE(registry->layoutForScreen(screen, 2, QString()), other);
        // Desktop 3 is the old desktop 4 now, which had no switch.
        QVERIFY(!registry->hasSessionAssignment(screen, 3, QString()));
        QCOMPARE(layout->allowedDesktops(), QList<int>{2});
        PhosphorEngineRuntime::WindowTracker* tracker = runtime->windowTracker();
        QVERIFY(tracker != nullptr);
        QCOMPARE(tracker->knownDesktopIds(),
                 (QStringList{QStringLiteral("desktop-2"), QStringLiteral("desktop-3"), QStringLiteral("desktop-4")}));
        QVERIFY(tracker->service() != nullptr);
        using Service = PhosphorPlacement::WindowTrackingService;
        QCOMPARE(tracker->service()->peekDirty()
                     & (Service::DirtyKnownDesktops | Service::DirtyWindowPlacements | Service::DirtyScrollStrips),
                 0u);
    }
};

QTEST_MAIN(TestDesktopRemovalLayoutState)
#include "test_desktop_removal_layout_state.moc"
