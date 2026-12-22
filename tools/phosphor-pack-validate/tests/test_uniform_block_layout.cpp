// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The GLSL uniform blocks of the animation and pointer families against the
// C++ struct that the daemon uploads. Both blocks open with the base region,
// PhosphorShaders::BaseUniforms, byte for byte. The static_asserts in
// BaseUniforms.h pin the C++ offsets only, and a pack bake proves only that a
// pack compiles. So a GLSL member that moves, or that one side adds or removes,
// passes both and makes every pack read the wrong bytes with no error.
//
// Each slot bakes the family's shared header through ShaderCompiler, the same
// baker the daemon uses, and compares the offset that the compiler gives each
// base member with offsetof(BaseUniforms, member). The first tail member must
// start at sizeof(BaseUniforms). The headers come from the phosphor-shader-packs
// commit that cmake/PhosphorEngineLibsDependencies.cmake pins.

#include <PhosphorAnimation/AnimationUniformExtension.h>
#include <PhosphorPointer/PointerShaderUniforms.h>
#include <PhosphorRendering/ShaderCompiler.h>
#include <PhosphorShaders/BaseUniforms.h>

#include <QHash>
#include <QList>
#include <QPair>
#include <QtTest>

#include <cstddef>

namespace {

using PhosphorShaders::BaseUniforms;

/// The base members that both families declare, with their C++ offsets.
/// _appField0 and _appField1 are left out: the families name them differently.
QList<QPair<QByteArray, int>> baseMembers()
{
    return {
        {"qt_Matrix", int(offsetof(BaseUniforms, qt_Matrix))},
        {"qt_Opacity", int(offsetof(BaseUniforms, qt_Opacity))},
        {"iTime", int(offsetof(BaseUniforms, iTime))},
        {"iTimeDelta", int(offsetof(BaseUniforms, iTimeDelta))},
        {"iFrame", int(offsetof(BaseUniforms, iFrame))},
        {"iResolution", int(offsetof(BaseUniforms, iResolution))},
        {"iMouse", int(offsetof(BaseUniforms, iMouse))},
        {"iDate", int(offsetof(BaseUniforms, iDate))},
        {"customParams", int(offsetof(BaseUniforms, customParams))},
        {"customColors", int(offsetof(BaseUniforms, customColors))},
        {"iChannelResolution", int(offsetof(BaseUniforms, iChannelResolution))},
        {"iAudioSpectrumSize", int(offsetof(BaseUniforms, iAudioSpectrumSize))},
        {"iFlipBufferY", int(offsetof(BaseUniforms, iFlipBufferY))},
        {"iTextureResolution", int(offsetof(BaseUniforms, iTextureResolution))},
        {"iTimeHi", int(offsetof(BaseUniforms, iTimeHi))},
        {"iIsReversed", int(offsetof(BaseUniforms, iIsReversed))},
    };
}

/// Bake a fragment stage that includes @p header from @p sharedDir and reads
/// @p expression, and return the member offsets of its one uniform block.
/// @p blockSize receives the block size.
bool bakeBlock(const QString& sharedDir, const QString& header, const QString& expression,
               QHash<QByteArray, int>& offsets, int& blockSize)
{
    const QString source = QStringLiteral(
                               "#version 450\n#include <%1>\n"
                               "layout(location = 0) out vec4 fragColor;\n"
                               "void main() { fragColor = vec4(%2); }\n")
                               .arg(header, expression);
    QString err;
    const QString expanded = PhosphorRendering::ShaderCompiler::expandSource(source, sharedDir, {sharedDir}, &err);
    if (expanded.isEmpty()) {
        qWarning() << "include expand failed:" << err;
        return false;
    }
    const auto result = PhosphorRendering::ShaderCompiler::compile(expanded.toUtf8(), QShader::FragmentStage);
    if (!result.success) {
        qWarning() << "bake failed:" << result.error;
        return false;
    }
    const auto blocks = result.shader.description().uniformBlocks();
    if (blocks.size() != 1) {
        qWarning() << "expected one uniform block, got" << blocks.size();
        return false;
    }
    blockSize = blocks.first().size;
    for (const auto& member : blocks.first().members) {
        offsets.insert(member.name, member.offset);
    }
    return true;
}

} // namespace

class TestUniformBlockLayout : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void animationBlockMatchesBaseUniforms()
    {
        QHash<QByteArray, int> offsets;
        int blockSize = 0;
        QVERIFY(bakeBlock(QStringLiteral(PHOSPHOR_ANIMATION_PACKS_DIR "/shared"),
                          QStringLiteral("animation_uniforms.glsl"),
                          QStringLiteral("iLegSeed, float(iIsReversed), iTime, 1.0"), offsets, blockSize));
        QCOMPARE(blockSize, int(sizeof(BaseUniforms) + PhosphorAnimation::AnimationUniformExtension().extensionSize()));
        for (const auto& [name, offset] : baseMembers()) {
            QVERIFY2(offsets.contains(name), name.constData());
            QCOMPARE(offsets.value(name), offset);
        }
        QVERIFY(offsets.contains("iLegSeed"));
        QCOMPARE(offsets.value("iLegSeed"), int(offsetof(BaseUniforms, iLegSeed)));
        QCOMPARE(offsets.value("iSurfaceScreenPos"), int(sizeof(BaseUniforms)));
        // Golden bytes of the two fields in the pad after iTimeHi.
        QCOMPARE(offsets.value("iIsReversed"), 660);
        QCOMPARE(offsets.value("iLegSeed"), 664);
        // Compositor tail fields after iMoveMesh[16].
        QCOMPARE(offsets.value("iLayerRectInTexture"), 1344);
        QCOMPARE(offsets.value("iWindowOpacity"), 1360);
        QCOMPARE(offsets.value("iHasSurfaceLayer"), 1364);
        QCOMPARE(offsets.value("iOutputLinearColor"), 1368);
        // The old-content anchor that oldColor() reads, after the std140 pad.
        QVERIFY(offsets.contains("iOldAnchorRectInTexture"));
        QCOMPARE(offsets.value("iOldAnchorRectInTexture"), 1376);
    }

    void pointerBlockMatchesBaseUniforms()
    {
        QHash<QByteArray, int> offsets;
        int blockSize = 0;
        QVERIFY(bakeBlock(QStringLiteral(PHOSPHOR_POINTER_PACKS_DIR "/shared"), QStringLiteral("pointer_uniforms.glsl"),
                          QStringLiteral("uPointerVelocity.x, float(iIsReversed), iTime, 1.0"), offsets, blockSize));
        QCOMPARE(blockSize, int(sizeof(BaseUniforms) + sizeof(PhosphorPointerShaders::PointerUniformsTail)));
        for (const auto& [name, offset] : baseMembers()) {
            QVERIFY2(offsets.contains(name), name.constData());
            QCOMPARE(offsets.value(name), offset);
        }
        // The pointer family does not declare iLegSeed. Its base region keeps
        // the bytes as pad, and the tail starts after them.
        QVERIFY(!offsets.contains("iLegSeed"));
        QCOMPARE(offsets.value("uPointerVelocity"), int(sizeof(BaseUniforms)));
    }
};

QTEST_GUILESS_MAIN(TestUniformBlockLayout)
#include "test_uniform_block_layout.moc"
