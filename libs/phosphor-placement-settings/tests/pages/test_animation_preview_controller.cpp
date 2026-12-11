// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animation_preview_controller.cpp
 * @brief AnimationPreviewController's per-frame drive against a real
 *        PhosphorRendering::ShaderEffect item, off-window.
 *
 * The pane's frame tick hands driveFrameClock a wall-clock delta every ~16 ms
 * and the controller turns it into the two book-keeping uniforms the
 * compositor advances on every paint: iTimeDelta (seconds, capped) and iFrame
 * (post-incremented, so a leg's first push reports 0). These are the numbers
 * every dt-integrating pack adds its motion up from, so the contract is pinned
 * here rather than left to the eye: the cap, the 0-first counter, and the two
 * resets that start a fresh leg (a configure, and a different item).
 *
 * The controller is built with no registry, which is its documented degraded
 * construction: configurePreviewItem then returns false, and that is enough
 * to exercise the reset, which happens before the registry lookup.
 */

#include "pages/animationpreviewcontroller.h"
#include "helpers/TestHost.h"
#include <PhosphorAnimation/AnimationLimits.h>
#include <PhosphorAnimation/AnimationUniformExtension.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorRendering/ShaderEffect.h>

#include <QObject>
#include <cstring>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QVariantMap>
#include <QtTest/QtTest>

using namespace PhosphorPlacementSettings;

class TestAnimationPreviewController : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void frameClockStartsAtZeroAndCounts();
    void frameClockCapsTheDelta();
    void frameClockRestartsOnConfigure();
    void frameClockRestartsOnItemChange();
    void frameClockIgnoresNonShaderItems();
    void startLegSetsDirectionAndDrawsANewSeed();
    void startLegRestartsTheFrameClock();
    void startLegIgnoresNonShaderItems();
    void moveStateStepsTheHostLattice();
    void moveStateWithoutALatticeUploadsZeros();
};

void TestAnimationPreviewController::frameClockStartsAtZeroAndCounts()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;

    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 0);
    QCOMPARE(item.iTimeDelta(), 0.016);

    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 1);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 2);
}

void TestAnimationPreviewController::frameClockCapsTheDelta()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;

    // A stalled pane must not hand a dt-integrated pack one multi-second
    // step: the same cap as every other push site.
    c.driveFrameClock(&item, 5000.0);
    QCOMPARE(item.iTimeDelta(), static_cast<qreal>(PhosphorAnimation::Limits::MaxShaderTimeDeltaSeconds));

    // A negative delta (clock going backwards) is floored at zero, not
    // passed through as a reverse step.
    c.driveFrameClock(&item, -40.0);
    QCOMPARE(item.iTimeDelta(), 0.0);
}

void TestAnimationPreviewController::frameClockRestartsOnConfigure()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;

    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 2);

    // The SAME item, reconfigured: a leg boundary, so the counter restarts
    // even though the item pointer never changed. (No registry, so the
    // configure itself reports failure; the reset precedes the lookup.)
    QVERIFY(!c.configurePreviewItem(&item, QStringLiteral("no-such-pack"), QVariantMap{}));
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 0);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 1);
}

void TestAnimationPreviewController::frameClockRestartsOnItemChange()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect first;
    PhosphorRendering::ShaderEffect second;

    c.driveFrameClock(&first, 16.0);
    c.driveFrameClock(&first, 16.0);
    QCOMPARE(first.iFrame(), 1);

    c.driveFrameClock(&second, 16.0);
    QCOMPARE(second.iFrame(), 0);
    // The first item is left where it was: the clock is one-item-at-a-time.
    QCOMPARE(first.iFrame(), 1);
}

void TestAnimationPreviewController::frameClockIgnoresNonShaderItems()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;
    QQuickItem plain;

    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 1);

    // A non-shader item is a no-op that does not disturb the running leg.
    c.driveFrameClock(&plain, 16.0);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 2);
}

void TestAnimationPreviewController::startLegSetsDirectionAndDrawsANewSeed()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;

    // Each leg start sets the direction and draws a seed in [0, 1). Two legs
    // with the same seed would mean that a leg start kept the old seed; two
    // draws match by chance with a probability near 2^-24.
    c.startLeg(&item, true);
    QCOMPARE(item.isReversed(), true);
    const qreal first = item.legSeed();
    QVERIFY(first >= 0.0 && first < 1.0);

    c.startLeg(&item, false);
    QCOMPARE(item.isReversed(), false);
    const qreal second = item.legSeed();
    QVERIFY(second >= 0.0 && second < 1.0);
    QVERIFY2(second != first, "a new leg must draw a new seed");
}

void TestAnimationPreviewController::startLegRestartsTheFrameClock()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;

    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 2);

    // A leg start on the same item is a leg boundary, as on the compositor.
    c.startLeg(&item, false);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 0);
}

void TestAnimationPreviewController::startLegIgnoresNonShaderItems()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;
    QQuickItem plain;
    c.driveFrameClock(&item, 16.0);
    c.driveFrameClock(&item, 16.0);
    // A non-shader item is a no-op that does not disturb the running leg.
    c.startLeg(&plain, true);
    c.startLeg(nullptr, true);
    c.driveFrameClock(&item, 16.0);
    QCOMPARE(item.iFrame(), 2);
}

namespace {

/// The 16 iMoveMesh nodes (x, y) that the extension of @p item uploads. The
/// block starts at byte 416 of the extension (AnimationUniformExtension.h),
/// one vec4 for each node.
QVector<QVector2D> uploadedMesh(const PhosphorRendering::ShaderEffect& item)
{
    const auto ext = std::dynamic_pointer_cast<PhosphorAnimation::AnimationUniformExtension>(item.uniformExtension());
    if (!ext || ext->extensionSize() < 416 + 16 * 16) {
        return {};
    }
    QByteArray buffer(ext->extensionSize(), '\0');
    ext->write(buffer.data(), 0);
    QVector<QVector2D> mesh;
    for (int i = 0; i < 16; ++i) {
        float node[4];
        std::memcpy(node, buffer.constData() + 416 + i * 16, sizeof(node));
        mesh.append(QVector2D(node[0], node[1]));
    }
    return mesh;
}

} // namespace

/// The host's lattice is made once, reset when the subject starts or jumps,
/// and stepped on each frame with the frame delta, never a negative one. Its
/// offsets are what the extension uploads.
void TestAnimationPreviewController::moveStateStepsTheHostLattice()
{
    TestHost::clearMoveLatticeCalls();
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;
    item.setUniformExtension(std::make_shared<PhosphorAnimation::AnimationUniformExtension>());

    c.driveMoveState(&item, 0, 0, 100, 80, 16.0);
    QCOMPARE(TestHost::moveLatticeCalls().created, 1);
    QCOMPARE(TestHost::moveLatticeCalls().resets, 1);
    // The grip is at the center of the titlebar, where a drag holds a window.
    QCOMPARE(TestHost::moveLatticeCalls().lastGrip, QPointF(50.0, 80.0 * 0.06));
    QCOMPARE(TestHost::moveLatticeCalls().steps, 1);
    QCOMPARE(TestHost::moveLatticeCalls().lastDeltaMs, 16.0);
    const QVector<QVector2D> mesh = uploadedMesh(item);
    QCOMPARE(mesh.size(), 16);
    QCOMPARE(mesh.at(3), QVector2D(3.0f, -3.0f));
    QCOMPARE(mesh.at(15), QVector2D(15.0f, -15.0f));

    // A small move steps the lattice and does not reset it.
    c.driveMoveState(&item, 5, 0, 100, 80, -4.0);
    QCOMPARE(TestHost::moveLatticeCalls().resets, 1);
    QCOMPARE(TestHost::moveLatticeCalls().steps, 2);
    QCOMPARE(TestHost::moveLatticeCalls().lastDeltaMs, 0.0);

    // A jump larger than the frame resets it.
    c.driveMoveState(&item, 500, 0, 100, 80, 16.0);
    QCOMPARE(TestHost::moveLatticeCalls().resets, 2);
    QCOMPARE(TestHost::moveLatticeCalls().steps, 3);

    // Another item resets the same lattice: the controller makes it once.
    PhosphorRendering::ShaderEffect other;
    other.setUniformExtension(std::make_shared<PhosphorAnimation::AnimationUniformExtension>());
    c.driveMoveState(&other, 500, 0, 100, 80, 16.0);
    QCOMPARE(TestHost::moveLatticeCalls().resets, 3);
    QCOMPARE(TestHost::moveLatticeCalls().created, 1);
}

/// Without a lattice from the host, the nodes stay at rest: every offset
/// that the extension uploads is zero.
void TestAnimationPreviewController::moveStateWithoutALatticeUploadsZeros()
{
    const PhosphorEngineRuntime::PlacementSettingsHost installed = PhosphorEngineRuntime::placementSettingsHost();
    PhosphorEngineRuntime::PlacementSettingsHost withoutLattice = installed;
    withoutLattice.createMoveLattice = nullptr;
    const QRegularExpression lateInstall(QStringLiteral("installed after the module read it"));
    QTest::ignoreMessage(QtWarningMsg, lateInstall);
    PhosphorEngineRuntime::setPlacementSettingsHost(withoutLattice);
    const auto restore = qScopeGuard([&installed, &lateInstall] {
        QTest::ignoreMessage(QtWarningMsg, lateInstall);
        PhosphorEngineRuntime::setPlacementSettingsHost(installed);
    });
    TestHost::clearMoveLatticeCalls();

    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;
    item.setUniformExtension(std::make_shared<PhosphorAnimation::AnimationUniformExtension>());
    c.driveMoveState(&item, 0, 0, 100, 80, 16.0);
    c.driveMoveState(&item, 5, 0, 100, 80, 16.0);

    QCOMPARE(TestHost::moveLatticeCalls().steps, 0);
    const QVector<QVector2D> mesh = uploadedMesh(item);
    QCOMPARE(mesh.size(), 16);
    for (const QVector2D& node : mesh) {
        QCOMPARE(node, QVector2D());
    }
}

QTEST_MAIN(TestAnimationPreviewController)
#include "test_animation_preview_controller.moc"
