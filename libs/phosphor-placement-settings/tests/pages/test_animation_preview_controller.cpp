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
#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorAnimation/AnimationUniformExtension.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorRendering/ShaderEffect.h>

#include <QDir>
#include <QFile>
#include <QObject>
#include <cmath>
#include <cstring>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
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
    void startLegKeepsTheSeedOnRequest();
    void legTimingFollowsTheCurve();
    void updatePreviewParamsTellsAnEditFromARepeatedWrite();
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

void TestAnimationPreviewController::startLegKeepsTheSeedOnRequest()
{
    AnimationPreviewController c;
    PhosphorRendering::ShaderEffect item;
    c.startLeg(&item, false);
    const qreal seed = item.legSeed();
    c.startLeg(&item, true, true);
    QCOMPARE(item.isReversed(), true);
    QCOMPARE(item.legSeed(), seed);
}

void TestAnimationPreviewController::legTimingFollowsTheCurve()
{
    AnimationPreviewController c;
    const QString ease = QStringLiteral("0.33,1.00,0.68,1.00");
    const QString spring = QStringLiteral("spring:12.00,0.40");

    QCOMPARE(c.legDurationMs(ease, 340), 340);
    QCOMPARE(c.legDurationMs(ease, 1), PhosphorAnimation::Limits::MinAnimationDurationMs);
    // A spring has no duration of its own: two nominal values give one length.
    QCOMPARE(c.legDurationMs(spring, 100), c.legDurationMs(spring, 900));

    QCOMPARE(c.legProgress(ease, 0.0), 0.0);
    QCOMPARE(c.legProgress(ease, 1.0), 1.0);
    QVERIFY2(c.legProgress(ease, 0.3) > 0.5, "an ease-out is fast at the start");
    qreal highest = 0.0;
    for (int i = 0; i <= 100; ++i) {
        highest = qMax(highest, c.legProgress(spring, i / 100.0));
    }
    QVERIFY2(highest > 1.0, "a soft spring overshoots");
    // This spring settles after the longest leg, so the leg shows its first 2 s at the real speed.
    const QString soft = QStringLiteral("spring:2.00,1.00");
    QCOMPARE(c.legDurationMs(soft, 340), PhosphorAnimation::Limits::MaxAnimationDurationMs);
    // After 1 s, a critically damped spring is at 1 - exp(-w) * (1 + w).
    QVERIFY(qAbs(c.legProgress(soft, 0.5) - (1.0 - std::exp(-2.0) * 3.0)) < 0.001);
    QVERIFY(c.legProgress(soft, 0.999) < 0.95);
    QCOMPARE(c.legProgress(soft, 1.0), 1.0);
    // A text that names no curve gives the linear time.
    QCOMPARE(c.legProgress(QStringLiteral("no-such-curve:1"), 0.3), 0.3);
}

void TestAnimationPreviewController::updatePreviewParamsTellsAnEditFromARepeatedWrite()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir(tmp.path()).mkdir(QStringLiteral("pack")));
    QFile metadata(tmp.filePath(QStringLiteral("pack/metadata.json")));
    QVERIFY(metadata.open(QIODevice::WriteOnly));
    metadata.write(R"({"id": "pack", "name": "Pack", "fragmentShader": "effect.frag", "parameters": [
        {"id": "amount", "name": "Amount", "type": "float", "slot": 0, "default": 1.0, "min": 0.0, "max": 10.0}]})");
    metadata.close();
    QFile fragment(tmp.filePath(QStringLiteral("pack/effect.frag")));
    QVERIFY(fragment.open(QIODevice::WriteOnly));
    fragment.write("// stub\n");
    fragment.close();
    PhosphorAnimationShaders::AnimationShaderRegistry registry;
    registry.addSearchPaths(QStringList{tmp.path()}, PhosphorFsLoader::LiveReload::Off);
    const QString pack = QStringLiteral("pack");
    QVERIFY(registry.hasEffect(pack));

    AnimationPreviewController c(&registry, nullptr);
    PhosphorRendering::ShaderEffect item;
    const QString amount = QStringLiteral("amount");
    QVERIFY(c.updatePreviewParams(&item, pack, {{amount, 2.0}}));
    const QVariantMap first = item.shaderParams();
    QVERIFY(!c.updatePreviewParams(&item, pack, {{amount, 2.0}}));
    QVERIFY(c.updatePreviewParams(&item, pack, {{amount, 3.0}}));
    QVERIFY(item.shaderParams() != first);
    QVERIFY(!c.updatePreviewParams(&item, pack, {{amount, 3}}));
    QVERIFY(!c.updatePreviewParams(&item, QStringLiteral("other"), {{amount, 4.0}}));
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
