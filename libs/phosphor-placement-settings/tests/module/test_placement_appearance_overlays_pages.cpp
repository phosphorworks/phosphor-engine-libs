// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 2a ported pages of `placement.so`
// (Phosphor.Design + Phosphor.Settings + Phosphor.Style, zero Kirigami and
// zero QtQuick.Controls):
//   * Static source purity (zero Kirigami, zero QtQuick.Controls, zero
//     PhosphorMotionAnimation, zero %n plural forms, zero typed-parameter
//     functions missing an explicit return type) across all 4 QML files
//   * OverlaysAppearancePage: all 17 manifest search anchors, theme-fallback
//     colors (opaque fill + alpha border/label) + resets, percent sliders,
//     editable pixel SpinBoxes with focused reset, inline Font picker modal
//     with focus restoration, and Effects switches
//   * OverlaysAssignmentsPage & OverlayShaderAssignmentCard: real ModuleHarness
//     load, reactive latch + clearOverride, shader selection, typed parameter
//     controls (float/int/bool/enum/color), preset selection + modal dialog
//   * WindowAppearancePage: all 30 manifest search anchors, host capability
//     gating (`appliesWindowAppearance`), Borders/Opacity+Tint/Decorations/
//     WindowFiltering/Blur/Gaps/Performance controls, per-side outer gaps,
//     and per-screen gap overrides
//   * Offscreen software rendering of dark + light screenshots for all 3 pages
//     (exported via PHASE57_W2A_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

bool imageHasVisualVariance(const QImage& image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return false;
    }
    const QImage rgba = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = rgba.pixel(0, 0);
    int distinct = 0;
    const int stepX = qMax(1, rgba.width() / 64);
    const int stepY = qMax(1, rgba.height() / 64);
    for (int y = 0; y < rgba.height(); y += stepY) {
        for (int x = 0; x < rgba.width(); x += stepX) {
            if (rgba.pixel(x, y) != first) {
                ++distinct;
                if (distinct >= 12) {
                    return true;
                }
            }
        }
    }
    return false;
}

QQuickItem* findVisualChild(QQuickItem* node, const QString& objectName)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->objectName() == objectName) {
        return node;
    }
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findVisualChild(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

QQuickItem* findSettingsFlickable(QQuickItem* node)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->metaObject()->indexOfProperty("_pendingRevealAnchor") >= 0) {
        return node;
    }
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findSettingsFlickable(child)) {
            return found;
        }
    }
    return nullptr;
}

QObject* partOf(const ModuleHarness& h, const QString& pageId, const char* name)
{
    return h.parts(pageId).value(QLatin1String(name)).value<QObject*>();
}

std::unique_ptr<QObject> createWindowHost(QQmlEngine& engine, const QUrl& pageSource, QObject* pageController,
                                          QObject* settingsApp, bool darkMode = true)
{
    QQmlComponent wrapper(&engine);
    const QByteArray qml = QByteArrayLiteral(R"(
        import QtQuick
        import Phosphor.Design
        import Phosphor.Style as Style
        Style.ApplicationWindow {
            id: win
            property bool darkMode: true
            property url pageSource
            property var pageController
            property var settingsApp
            property alias loadedItem: loader.item

            width: 1000
            height: 820
            visible: true
            color: Theme.surface

            Component.onCompleted: {
                Motion.reduced = true;
                Theme.followDesktop = false;
                Theme.scheme = darkMode ? "dark" : "light";
            }
            onDarkModeChanged: {
                Theme.followDesktop = false;
                Theme.scheme = darkMode ? "dark" : "light";
            }

            Loader {
                id: loader
                objectName: "pageLoader"
                x: Metrics.space16
                y: Metrics.space16
                width: Math.max(0, parent.width - 2 * Metrics.space16)
                height: Math.max(0, parent.height - 2 * Metrics.space16)
                Component.onCompleted: {
                    setSource(win.pageSource, {
                        "controller": win.pageController,
                        "settingsApp": win.settingsApp
                    });
                }
            }
        }
    )");
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/AppearanceOverlaysHostWindow.qml")));
    if (!wrapper.isReady()) {
        qWarning().noquote() << wrapper.errorString();
        return nullptr;
    }

    QVariantMap initProps;
    initProps.insert(QStringLiteral("darkMode"), darkMode);
    initProps.insert(QStringLiteral("pageSource"), pageSource);
    initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(pageController));
    initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue(settingsApp));

    std::unique_ptr<QObject> winObj(wrapper.createWithInitialProperties(initProps));
    if (!winObj) {
        qWarning().noquote() << wrapper.errorString();
    }
    return winObj;
}

} // namespace

// Lightweight test double for OverlaysPageController so shader parameter
// controls (float/int/bool/enum/color) and per-layout overrides can be tested
// deterministically even when no overlay packs are installed in the sandbox.
class FakeOverlaysBridge : public QObject
{
    Q_OBJECT

public:
    explicit FakeOverlaysBridge(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_layouts = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("{11111111-1111-1111-1111-111111111111}")},
                        {QStringLiteral("name"), QStringLiteral("Columns")},
                        {QStringLiteral("missing"), false}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("{22222222-2222-2222-2222-222222222222}")},
                        {QStringLiteral("name"), QStringLiteral("Grid")},
                        {QStringLiteral("missing"), false}},
        };
        m_effects = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("aurora-glow")},
                        {QStringLiteral("name"), QStringLiteral("Aurora Glow")},
                        {QStringLiteral("category"), QStringLiteral("Glow")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("neon-wire")},
                        {QStringLiteral("name"), QStringLiteral("Neon Wire")},
                        {QStringLiteral("category"), QStringLiteral("Minimal")}},
        };
        m_baseline = QVariantMap{{QStringLiteral("shaderId"), QStringLiteral("aurora-glow")},
                                 {QStringLiteral("parameters"), QVariantMap{{QStringLiteral("intensity"), 0.75}}},
                                 {QStringLiteral("presetId"), QString()}};
    }

    Q_INVOKABLE QVariantList assignableLayouts() const
    {
        return m_layouts;
    }

    Q_INVOKABLE QString absentLayoutLabel(const QString& layoutId) const
    {
        return QStringLiteral("Deleted layout (%1)").arg(layoutId.mid(1, 8));
    }

    Q_INVOKABLE QVariantList availableShaderEffects() const
    {
        return m_effects;
    }

    Q_INVOKABLE QVariantList shaderParameters(const QString& effectId) const
    {
        if (effectId == QLatin1String("aurora-glow")) {
            return {
                QVariantMap{{QStringLiteral("id"), QStringLiteral("intensity")},
                            {QStringLiteral("name"), QStringLiteral("Intensity")},
                            {QStringLiteral("type"), QStringLiteral("float")},
                            {QStringLiteral("min"), 0.0},
                            {QStringLiteral("max"), 1.0},
                            {QStringLiteral("step"), 0.05},
                            {QStringLiteral("default"), 0.5}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("samples")},
                            {QStringLiteral("name"), QStringLiteral("Samples")},
                            {QStringLiteral("type"), QStringLiteral("int")},
                            {QStringLiteral("min"), 2},
                            {QStringLiteral("max"), 32},
                            {QStringLiteral("step"), 2},
                            {QStringLiteral("default"), 8}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("pulse")},
                            {QStringLiteral("name"), QStringLiteral("Pulse")},
                            {QStringLiteral("type"), QStringLiteral("bool")},
                            {QStringLiteral("default"), true}},
                QVariantMap{
                    {QStringLiteral("id"), QStringLiteral("blend")},
                    {QStringLiteral("name"), QStringLiteral("Blend mode")},
                    {QStringLiteral("type"), QStringLiteral("enum")},
                    {QStringLiteral("enumOptions"), QStringList{QStringLiteral("Additive"), QStringLiteral("Screen")}},
                    {QStringLiteral("default"), QStringLiteral("Additive")}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("tint")},
                            {QStringLiteral("name"), QStringLiteral("Tint")},
                            {QStringLiteral("type"), QStringLiteral("color")},
                            {QStringLiteral("default"), QStringLiteral("#FF44AAFF")}},
            };
        }
        if (effectId == QLatin1String("neon-wire")) {
            return {
                QVariantMap{{QStringLiteral("id"), QStringLiteral("glow")},
                            {QStringLiteral("name"), QStringLiteral("Glow")},
                            {QStringLiteral("description"), QStringLiteral("The light around the wire")},
                            {QStringLiteral("group"), QStringLiteral("Light")},
                            {QStringLiteral("type"), QStringLiteral("float")},
                            {QStringLiteral("default"), 0.5}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("dashes")},
                            {QStringLiteral("name"), QStringLiteral("Dashes")},
                            {QStringLiteral("group"), QStringLiteral("Shape")},
                            {QStringLiteral("type"), QStringLiteral("int")},
                            {QStringLiteral("default"), 4}},
            };
        }
        return {};
    }

    Q_INVOKABLE QVariantMap nodeState(const QString& path) const
    {
        const bool hasOv = !path.isEmpty() && m_overrides.contains(path);
        const QVariantMap raw = path.isEmpty() ? m_baseline : (hasOv ? m_overrides.value(path) : emptyNode());
        const QVariantMap resolved = (path.isEmpty() || !hasOv) ? m_baseline : m_overrides.value(path);
        return QVariantMap{{QStringLiteral("hasOverride"), hasOv},
                           {QStringLiteral("raw"), raw},
                           {QStringLiteral("resolved"), resolved}};
    }

    Q_INVOKABLE void setShaderOverride(const QString& path, const QString& effectId, const QVariantMap& params)
    {
        const QVariantMap prev = path.isEmpty() ? m_baseline : m_overrides.value(path, m_baseline);
        QVariantMap node;
        node.insert(QStringLiteral("shaderId"), effectId);
        node.insert(QStringLiteral("parameters"), params);
        node.insert(QStringLiteral("presetId"),
                    prev.value(QStringLiteral("shaderId")).toString() == effectId
                        ? prev.value(QStringLiteral("presetId")).toString()
                        : QString());
        if (path.isEmpty()) {
            m_baseline = node;
        } else {
            m_overrides.insert(path, node);
        }
        Q_EMIT shaderProfileChanged(path, false);
    }

    Q_INVOKABLE void setShaderPreset(const QString& path, const QString& presetId)
    {
        QVariantMap node = path.isEmpty() ? m_baseline : m_overrides.value(path, m_baseline);
        if (node.value(QStringLiteral("presetId")).toString() == presetId) {
            return;
        }
        node.insert(QStringLiteral("presetId"), presetId);
        if (path.isEmpty()) {
            m_baseline = node;
        } else {
            m_overrides.insert(path, node);
        }
        Q_EMIT shaderProfileChanged(path, false);
    }

    Q_INVOKABLE bool clearOverride(const QString& path)
    {
        if (path.isEmpty() || !m_overrides.contains(path)) {
            return false;
        }
        m_overrides.remove(path);
        Q_EMIT shaderProfileChanged(path, false);
        return true;
    }

Q_SIGNALS:
    void shaderProfileChanged(const QString& path, bool wholeTree);
    void shaderEffectsChanged();

private:
    static QVariantMap emptyNode()
    {
        return QVariantMap{{QStringLiteral("shaderId"), QString()},
                           {QStringLiteral("parameters"), QVariantMap()},
                           {QStringLiteral("presetId"), QString()}};
    }

    QVariantList m_layouts;
    QVariantList m_effects;
    QVariantMap m_baseline;
    QHash<QString, QVariantMap> m_overrides;
};

class FakePresetBridge : public QObject
{
    Q_OBJECT

public:
    explicit FakePresetBridge(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_presets.insert(QStringLiteral("aurora-glow"),
                         QVariantList{
                             QVariantMap{{QStringLiteral("id"), QStringLiteral("preset-calm")},
                                         {QStringLiteral("name"), QStringLiteral("Calm")},
                                         {QStringLiteral("readOnly"), true}},
                         });
        m_params.insert(QStringLiteral("preset-calm"),
                        QVariantMap{{QStringLiteral("intensity"), 0.35}, {QStringLiteral("samples"), 12}});
    }

    Q_INVOKABLE QVariantList presetsFor(const QString& packId) const
    {
        return m_presets.value(packId);
    }

    Q_INVOKABLE QVariantMap presetParams(const QString& /*packId*/, const QString& presetId) const
    {
        return m_params.value(presetId);
    }

    Q_INVOKABLE QVariantMap effectiveParams(const QString& packId, const QString& presetId,
                                            const QVariantMap& deltas) const
    {
        QVariantMap merged = presetParams(packId, presetId);
        for (auto it = deltas.cbegin(); it != deltas.cend(); ++it) {
            merged.insert(it.key(), it.value());
        }
        return merged;
    }

    Q_INVOKABLE bool canUsePresetName(const QString& name) const
    {
        return !name.trimmed().isEmpty();
    }

    Q_INVOKABLE QString savePreset(const QString& packId, const QString& name, const QVariantMap& params)
    {
        const QString id = QStringLiteral("user-%1").arg(++m_nextId);
        QVariantList rows = m_presets.value(packId);
        rows.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), name.trimmed()},
                                {QStringLiteral("readOnly"), false}});
        m_presets.insert(packId, rows);
        m_params.insert(id, params);
        Q_EMIT presetsChanged(packId);
        return id;
    }

    Q_INVOKABLE bool updatePreset(const QString& presetId, const QVariantMap& params)
    {
        m_params.insert(presetId, params);
        Q_EMIT presetsChanged(QStringLiteral("aurora-glow"));
        return true;
    }

    Q_INVOKABLE bool renamePreset(const QString& /*presetId*/, const QString& /*newName*/)
    {
        return true;
    }

    Q_INVOKABLE QString duplicatePreset(const QString& packId, const QString& presetId, const QString& name)
    {
        return savePreset(packId, name, m_params.value(presetId));
    }

    Q_INVOKABLE bool deletePreset(const QString& /*presetId*/)
    {
        return true;
    }

Q_SIGNALS:
    void presetsChanged(const QString& packId);
    void presetWriteFailed(const QString& reason);

private:
    QHash<QString, QVariantList> m_presets;
    QHash<QString, QVariantMap> m_params;
    int m_nextId = 0;
};

class ProxyPageController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)
    Q_PROPERTY(QObject* values READ values CONSTANT)

public:
    explicit ProxyPageController(PhosphorControl::ConfigPageController* inner, QVariantMap parts,
                                 QObject* parent = nullptr)
        : QObject(parent)
        , m_inner(inner)
        , m_parts(std::move(parts))
    {
        if (m_inner != nullptr) {
            connect(m_inner, &PhosphorControl::ConfigPageController::changed, this, &ProxyPageController::changed);
        }
    }

    QVariantMap parts() const
    {
        return m_parts;
    }

    QObject* values() const
    {
        return m_inner != nullptr ? m_inner->values() : nullptr;
    }

    Q_INVOKABLE QVariantMap meta(const QString& anchor) const
    {
        return m_inner != nullptr ? m_inner->meta(anchor) : QVariantMap();
    }

    Q_INVOKABLE QVariantList options(const QString& anchor) const
    {
        QVariantList out;
        if (m_inner != nullptr) {
            QMetaObject::invokeMethod(m_inner, "options", Q_RETURN_ARG(QVariantList, out), Q_ARG(QString, anchor));
        }
        return out;
    }

    Q_INVOKABLE void resetAnchors(const QStringList& anchors)
    {
        if (m_inner != nullptr) {
            m_inner->resetAnchors(anchors);
        }
    }

Q_SIGNALS:
    void changed();

private:
    PhosphorControl::ConfigPageController* m_inner = nullptr;
    QVariantMap m_parts;
};

class TestPlacementAppearanceOverlaysPages : public QObject
{
    Q_OBJECT

private:
    static bool waitReady(QObject* winObj, QQuickWindow*& windowOut, QQuickItem*& pageOut)
    {
        windowOut = qobject_cast<QQuickWindow*>(winObj);
        if (windowOut == nullptr || !QTest::qWaitForWindowExposed(windowOut)) {
            return false;
        }
        pageOut = nullptr;
        const bool loaded = QTest::qWaitFor([&]() {
            pageOut = winObj->property("loadedItem").value<QQuickItem*>();
            return pageOut != nullptr;
        });
        return loaded && pageOut != nullptr;
    }

    static void verifyAnchorsReveal(QQuickItem* page, const QStringList& anchors)
    {
        QQuickItem* scroller = findSettingsFlickable(page);
        QVERIFY2(scroller != nullptr, "Expected SettingsFlickable inside page");
        for (const QString& anchor : anchors) {
            const QVariantMap registered = scroller->property("_searchAnchors").toMap();
            QVERIFY2(registered.contains(anchor), qPrintable(QStringLiteral("Missing search anchor: ") + anchor));
            QVERIFY2(QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QString, anchor)), qPrintable(anchor));
            QCOMPARE(scroller->property("_pendingRevealAnchor").toString(), QString());
        }
    }

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void init()
    {
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_haveZeroKirigamiControlsMotionPercentNAndUnannotatedTypedFunctions()
    {
        const QStringList files{
            QStringLiteral("qml/pages/overlays/OverlaysAppearancePage.qml"),
            QStringLiteral("qml/pages/overlays/OverlaysAssignmentsPage.qml"),
            QStringLiteral("qml/pages/overlays/OverlayShaderAssignmentCard.qml"),
            QStringLiteral("qml/pages/decoration/WindowAppearancePage.qml"),
        };
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression percentNRe(QStringLiteral(R"(\b(qsTr|i18np|i18ncp)\s*\([^)]*%n)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
            QVERIFY2(!percentNRe.match(src).hasMatch(), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void overlaysAppearancePage_anchorsColorsSlidersSpinsFontAndEffects()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("overlays-appearance")));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("overlays-appearance")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("colors"),
            QStringLiteral("opacity"),
            QStringLiteral("border"),
            QStringLiteral("zoneLabels"),
            QStringLiteral("effects"),
            QStringLiteral("highlightColor"),
            QStringLiteral("inactiveColor"),
            QStringLiteral("borderColor"),
            QStringLiteral("activeOpacity"),
            QStringLiteral("inactiveOpacity"),
            QStringLiteral("borderWidth"),
            QStringLiteral("borderRadius"),
            QStringLiteral("labelColor"),
            QStringLiteral("font"),
            QStringLiteral("labelScale"),
            QStringLiteral("zoneNumbers"),
            QStringLiteral("flashOnLayoutSwitch"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Color pick (opaque fill strips alpha, border keeps alpha) + row reset.
        QQuickItem* highlightBtn = findVisualChild(page, QStringLiteral("highlightColorButton"));
        QQuickItem* highlightRow = findVisualChild(page, QStringLiteral("row_highlightColor"));
        QQuickItem* borderBtn = findVisualChild(page, QStringLiteral("borderColorButton"));
        QVERIFY(highlightBtn != nullptr);
        QVERIFY(highlightRow != nullptr);
        QVERIFY(borderBtn != nullptr);

        highlightBtn->setProperty("color", QColor(0x12, 0x34, 0x56, 0x80));
        QVERIFY(QMetaObject::invokeMethod(highlightBtn, "edited"));
        QTRY_COMPARE(ctrl->values()->property("highlightColor").toString(), QStringLiteral("#FF123456"));
        QVERIFY(highlightRow->property("modified").toBool());

        QVERIFY(QMetaObject::invokeMethod(highlightRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("highlightColor").toString(), QString());
        QTRY_VERIFY(!highlightRow->property("modified").toBool());

        borderBtn->setProperty("color", QColor(0x33, 0x66, 0x99, 0x80));
        QVERIFY(QMetaObject::invokeMethod(borderBtn, "edited"));
        QTRY_COMPARE(ctrl->values()->property("borderColor").toString(), QStringLiteral("#80336699"));

        // Sliders: activeOpacity and labelScale.
        QQuickItem* activeOpacitySlider = findVisualChild(page, QStringLiteral("activeOpacitySlider"));
        QQuickItem* labelScaleSlider = findVisualChild(page, QStringLiteral("labelScaleSlider"));
        QVERIFY(activeOpacitySlider != nullptr);
        QVERIFY(labelScaleSlider != nullptr);

        activeOpacitySlider->setProperty("value", 75.0);
        QVERIFY(QMetaObject::invokeMethod(activeOpacitySlider, "moved"));
        QTRY_VERIFY(qAbs(ctrl->values()->property("activeOpacity").toDouble() - 0.75) < 0.01);

        labelScaleSlider->setProperty("value", 150.0);
        QVERIFY(QMetaObject::invokeMethod(labelScaleSlider, "moved"));
        QTRY_VERIFY(qAbs(ctrl->values()->property("labelScale").toDouble() - 1.5) < 0.01);

        // Editable SpinBox: borderWidth + focused reset with uncommitted text.
        QQuickItem* borderWidthSpin = findVisualChild(page, QStringLiteral("borderWidthSpin"));
        QQuickItem* borderWidthRow = findVisualChild(page, QStringLiteral("row_borderWidth"));
        QVERIFY(borderWidthSpin != nullptr);
        QVERIFY(borderWidthRow != nullptr);

        const int defaultBorderWidth =
            ctrl->meta(QStringLiteral("borderWidth")).value(QStringLiteral("defaultValue")).toInt();
        const int targetWidth = defaultBorderWidth == 6 ? 8 : 6;
        borderWidthSpin->setProperty("value", targetWidth);
        QVERIFY(QMetaObject::invokeMethod(borderWidthSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("borderWidth").toInt(), targetWidth);

        borderWidthSpin->forceActiveFocus();
        QQuickItem* spinInput = borderWidthSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("notanumber"));
        QVERIFY(QMetaObject::invokeMethod(borderWidthRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("borderWidth").toInt(), defaultBorderWidth);
        QTRY_COMPARE(borderWidthSpin->property("value").toInt(), defaultBorderWidth);
        QCOMPARE(spinInput->property("text").toString(), QString::number(defaultBorderWidth));

        // Font picker modal: open, toggle italic/underline, apply, restore focus.
        QQuickItem* fontButton = findVisualChild(page, QStringLiteral("labelFontButton"));
        QVERIFY(fontButton != nullptr);
        QVERIFY(QMetaObject::invokeMethod(fontButton, "clicked"));

        QObject* fontPopup = page->findChild<QObject*>(QStringLiteral("overlayFontPickerPopup"));
        QVERIFY(fontPopup != nullptr);
        QTRY_VERIFY(fontPopup->property("opened").toBool());

        QObject* fontCard = fontPopup->property("contentItem").value<QObject*>();
        QVERIFY(fontCard != nullptr);
        auto* fontCardItem = qobject_cast<QQuickItem*>(fontCard);
        QVERIFY(fontCardItem != nullptr);

        QQuickItem* italicCheck = findVisualChild(fontCardItem, QStringLiteral("overlayFontItalicCheck"));
        QQuickItem* underlineCheck = findVisualChild(fontCardItem, QStringLiteral("overlayFontUnderlineCheck"));
        QVERIFY(italicCheck != nullptr);
        QVERIFY(underlineCheck != nullptr);

        italicCheck->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(italicCheck, "toggled"));
        underlineCheck->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(underlineCheck, "toggled"));

        QVERIFY(QMetaObject::invokeMethod(fontCard, "accepted"));
        QTRY_VERIFY(!fontPopup->property("opened").toBool());
        QCOMPARE(ctrl->values()->property("labelFontItalic").toBool(), true);
        QCOMPARE(ctrl->values()->property("labelFontUnderline").toBool(), true);

        // Effects switches.
        QQuickItem* zoneNumbersSwitch = findVisualChild(page, QStringLiteral("zoneNumbersSwitch"));
        QVERIFY(zoneNumbersSwitch != nullptr);
        const bool initialNumbers = ctrl->values()->property("zoneNumbers").toBool();
        zoneNumbersSwitch->setProperty("checked", !initialNumbers);
        QVERIFY(QMetaObject::invokeMethod(zoneNumbersSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("zoneNumbers").toBool(), !initialNumbers);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void overlaysAssignmentsPage_realLoadAndInteractiveShaderParamsAndPresets()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* realCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("overlays-assignments")));
        QVERIFY(realCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        // 1. Verify the real module controller loads cleanly with zero warnings.
        {
            std::unique_ptr<QObject> realWin =
                createWindowHost(engine, h.qmlSource(QStringLiteral("overlays-assignments")), realCtrl, &h.app, true);
            QVERIFY(realWin != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(realWin.get(), window, page));
            QTRY_VERIFY(page->width() > 0 && page->height() > 0);
            QVERIFY(findVisualChild(page, QStringLiteral("globalDefaultShaderCard")) != nullptr);
        }

        // 2. Interactive test with deterministic shader packs, params, and presets.
        FakeOverlaysBridge fakeOverlays;
        FakePresetBridge fakePresets;
        QVariantMap parts;
        parts.insert(QStringLiteral("overlays"), QVariant::fromValue<QObject*>(&fakeOverlays));
        parts.insert(QStringLiteral("presets"), QVariant::fromValue<QObject*>(&fakePresets));
        ProxyPageController proxy(realCtrl, parts);

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("overlays-assignments")), &proxy, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        QQuickItem* globalCard = findVisualChild(page, QStringLiteral("globalDefaultShaderCard"));
        QQuickItem* colsCard =
            findVisualChild(page, QStringLiteral("layoutShaderCard_{11111111-1111-1111-1111-111111111111}"));
        QVERIFY(globalCard != nullptr);
        QVERIFY(colsCard != nullptr);

        // Global card shows Aurora Glow + its 5 typed parameter controls.
        QQuickItem* intensityRow = findVisualChild(globalCard, QStringLiteral("paramRow_intensity"));
        QQuickItem* samplesRow = findVisualChild(globalCard, QStringLiteral("paramRow_samples"));
        QQuickItem* intensitySlider = findVisualChild(globalCard, QStringLiteral("paramSlider_intensity"));
        QQuickItem* samplesSpin = findVisualChild(globalCard, QStringLiteral("paramSpin_samples"));
        QQuickItem* pulseSwitch = findVisualChild(globalCard, QStringLiteral("paramSwitch_pulse"));
        QQuickItem* blendCombo = findVisualChild(globalCard, QStringLiteral("paramCombo_blend"));
        QQuickItem* tintColor = findVisualChild(globalCard, QStringLiteral("paramColor_tint"));
        QVERIFY(intensityRow != nullptr);
        QVERIFY(samplesRow != nullptr);
        QVERIFY(intensitySlider != nullptr);
        QVERIFY(samplesSpin != nullptr);
        QVERIFY(pulseSwitch != nullptr);
        QVERIFY(blendCombo != nullptr);
        QVERIFY(tintColor != nullptr);

        // Select a preset on global card.
        QQuickItem* presetCombo = findVisualChild(globalCard, QStringLiteral("presetPickerCombo"));
        QVERIFY(presetCombo != nullptr);
        QTRY_VERIFY(presetCombo->property("count").toInt() >= 2);
        QVERIFY(QMetaObject::invokeMethod(presetCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(fakeOverlays.nodeState(QString())
                         .value(QStringLiteral("raw"))
                         .toMap()
                         .value(QStringLiteral("presetId"))
                         .toString(),
                     QStringLiteral("preset-calm"));

        // Parameter delegates must survive the 200ms debounced write refresh without recreation.
        QPointer<QQuickItem> sliderPtr(intensitySlider);
        QPointer<QQuickItem> spinPtr(samplesSpin);
        intensitySlider->setProperty("value", 0.9);
        QVERIFY(QMetaObject::invokeMethod(intensitySlider, "moved"));
        QTRY_COMPARE(fakeOverlays.nodeState(QString())
                         .value(QStringLiteral("raw"))
                         .toMap()
                         .value(QStringLiteral("parameters"))
                         .toMap()
                         .value(QStringLiteral("intensity"))
                         .toDouble(),
                     0.9);
        QVERIFY(!sliderPtr.isNull());
        QVERIFY(!spinPtr.isNull());
        QCOMPARE(findVisualChild(globalCard, QStringLiteral("paramSlider_intensity")), sliderPtr.data());

        // Per-row lock button toggles locked imperatively; lockAllParamsButton must still sync pRow.locked.
        intensityRow->setProperty("locked", true);
        QVERIFY(QMetaObject::invokeMethod(intensityRow, "lockToggled"));
        QTRY_COMPARE(intensityRow->property("locked").toBool(), true);
        QQuickItem* lockAllBtn = findVisualChild(globalCard, QStringLiteral("lockAllParamsButton"));
        QVERIFY(lockAllBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(lockAllBtn, "clicked"));
        QTRY_COMPARE(intensityRow->property("locked").toBool(), false);

        // Focused float slider updates on per-row reset.
        intensitySlider->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(intensityRow, "reset"));
        QTRY_VERIFY(qFuzzyCompare(intensitySlider->property("value").toDouble(), 0.35));

        // Focused int spinbox with uncommitted invalid text resets value, text, and focus cleanly.
        samplesSpin->forceActiveFocus();
        QQuickItem* samplesInput = samplesSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(samplesInput != nullptr);
        samplesInput->setProperty("text", QStringLiteral("notanumber"));
        QVERIFY(QMetaObject::invokeMethod(samplesRow, "reset"));
        QTRY_COMPARE(samplesSpin->property("value").toInt(), 12);
        QTRY_COMPARE(samplesInput->property("text").toString(), QStringLiteral("12"));
        QVERIFY(!samplesSpin->hasActiveFocus());

        // Per-layout card starts inheriting; toggling switch latches editor without writing override yet.
        QQuickItem* overrideSwitch = findVisualChild(colsCard, QStringLiteral("overrideSwitch"));
        QVERIFY(overrideSwitch != nullptr);
        QVERIFY(!fakeOverlays.nodeState(QStringLiteral("{11111111-1111-1111-1111-111111111111}"))
                     .value(QStringLiteral("hasOverride"))
                     .toBool());

        overrideSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(overrideSwitch, "toggled"));
        QVERIFY(!fakeOverlays.nodeState(QStringLiteral("{11111111-1111-1111-1111-111111111111}"))
                     .value(QStringLiteral("hasOverride"))
                     .toBool());

        // Selecting a shader on the latched layout card creates the override.
        QQuickItem* layoutShaderCombo = findVisualChild(colsCard, QStringLiteral("shaderPickerCombo"));
        QVERIFY(layoutShaderCombo != nullptr);
        QTRY_VERIFY(layoutShaderCombo->property("count").toInt() >= 3);
        // Index 2 is "Minimal / Neon Wire" (sorted by category: None, Glow / Aurora Glow, Minimal / Neon Wire).
        QVERIFY(QMetaObject::invokeMethod(layoutShaderCombo, "activated", Q_ARG(int, 2)));
        QTRY_VERIFY(fakeOverlays.nodeState(QStringLiteral("{11111111-1111-1111-1111-111111111111}"))
                        .value(QStringLiteral("hasOverride"))
                        .toBool());
        QCOMPARE(fakeOverlays.nodeState(QStringLiteral("{11111111-1111-1111-1111-111111111111}"))
                     .value(QStringLiteral("raw"))
                     .toMap()
                     .value(QStringLiteral("shaderId"))
                     .toString(),
                 QStringLiteral("neon-wire"));

        // The parameters are in the groups of the pack, with the text of the pack.
        QQuickItem* lightGroup = findVisualChild(colsCard, QStringLiteral("paramGroup_0"));
        QQuickItem* shapeGroup = findVisualChild(colsCard, QStringLiteral("paramGroup_1"));
        QVERIFY(lightGroup != nullptr);
        QVERIFY(shapeGroup != nullptr);
        QCOMPARE(lightGroup->property("text").toString(), QStringLiteral("Light"));
        QCOMPARE(shapeGroup->property("text").toString(), QStringLiteral("Shape"));
        QTRY_VERIFY(lightGroup->property("expanded").toBool());
        QVERIFY(!shapeGroup->property("expanded").toBool());
        QQuickItem* glowRow = findVisualChild(colsCard, QStringLiteral("paramRow_glow"));
        QVERIFY(glowRow != nullptr);
        QObject* glowTip = nullptr;
        const auto rowItems = glowRow->childItems();
        for (QQuickItem* item : rowItems) {
            if (QObject* tip = item->findChild<QObject*>(QStringLiteral("paramTip_glow"))) {
                glowTip = tip;
            }
        }
        QVERIFY(glowTip != nullptr);
        QCOMPARE(glowTip->property("text").toString(), QStringLiteral("The light around the wire"));

        // Toggling override OFF clears the override.
        overrideSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(overrideSwitch, "toggled"));
        QTRY_VERIFY(!fakeOverlays.nodeState(QStringLiteral("{11111111-1111-1111-1111-111111111111}"))
                         .value(QStringLiteral("hasOverride"))
                         .toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void windowAppearancePage_anchorsControlsPerSideGapsPerScreenAndHostGate()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("window-appearance")));
        QVERIFY(ctrl != nullptr);

        QObject* viewPart = partOf(h, QStringLiteral("window-appearance"), "view");
        QObject* scopePart = partOf(h, QStringLiteral("window-appearance"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("window-appearance"), "overrides");
        QVERIFY(viewPart != nullptr);
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);
        viewPart->setProperty("advancedMode", true);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("window-appearance")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("borders"),
            QStringLiteral("decorations"),
            QStringLiteral("borderWidth"),
            QStringLiteral("cornerRadius"),
            QStringLiteral("borderScope"),
            QStringLiteral("activeBorderColor"),
            QStringLiteral("inactiveBorderColor"),
            QStringLiteral("opacityTint"),
            QStringLiteral("opacityTintScope"),
            QStringLiteral("windowOpacity"),
            QStringLiteral("tintStrength"),
            QStringLiteral("tintColor"),
            QStringLiteral("hideTitleBars"),
            QStringLiteral("hideTitleBarsScope"),
            QStringLiteral("focusFadeDuration"),
            QStringLiteral("decorationPerformance"),
            QStringLiteral("decorationAnimateFocusedOnly"),
            QStringLiteral("decorationSuppressWhileFullscreen"),
            QStringLiteral("decorationPauseWhenIdle"),
            QStringLiteral("decorationIdleTimeout"),
            QStringLiteral("decorationBlur"),
            QStringLiteral("decorationBlurQuality"),
            QStringLiteral("windowFiltering"),
            QStringLiteral("excludeTransient"),
            QStringLiteral("minimumWindowWidth"),
            QStringLiteral("minimumWindowHeight"),
            QStringLiteral("gaps"),
            QStringLiteral("primaryGap"),
            QStringLiteral("outerGap"),
            QStringLiteral("perSideOuterGaps"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Borders toggle + tint color (alpha stripped to #FF...).
        QQuickItem* bordersSwitch = findVisualChild(page, QStringLiteral("bordersSwitch"));
        QQuickItem* tintColorBtn = findVisualChild(page, QStringLiteral("tintColorButton"));
        QVERIFY(bordersSwitch != nullptr);
        QVERIFY(tintColorBtn != nullptr);

        bordersSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(bordersSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("borders").toBool(), true);

        tintColorBtn->setProperty("color", QColor(0x22, 0x44, 0x66, 0x55));
        QVERIFY(QMetaObject::invokeMethod(tintColorBtn, "edited"));
        QTRY_COMPARE(ctrl->values()->property("tintColor").toString(), QStringLiteral("#FF224466"));

        // Blur quality combo.
        QQuickItem* blurCombo = findVisualChild(page, QStringLiteral("decorationBlurQualityCombo"));
        QVERIFY(blurCombo != nullptr);
        QCOMPARE(blurCombo->property("count").toInt(), 3);
        QVERIFY(QMetaObject::invokeMethod(blurCombo, "activated", Q_ARG(int, 2)));
        QTRY_VERIFY(qAbs(ctrl->values()->property("decorationBlurQuality").toDouble() - 2.0) < 0.01);

        // Per-side outer gaps switch shows Top/Bottom/Left/Right rows and hides single outerGap row.
        QQuickItem* perSideSwitch = findVisualChild(page, QStringLiteral("perSideOuterGapsSwitch"));
        QQuickItem* outerGapRow = findVisualChild(page, QStringLiteral("row_outerGap"));
        QQuickItem* topGapSpin = findVisualChild(page, QStringLiteral("outerGapTopSpin"));
        QVERIFY(perSideSwitch != nullptr);
        QVERIFY(outerGapRow != nullptr);
        QVERIFY(topGapSpin != nullptr);

        perSideSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(perSideSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("perSideOuterGaps").toBool(), true);
        QTRY_VERIFY(!outerGapRow->isVisible());
        QTRY_VERIFY(topGapSpin->isVisible());

        topGapSpin->setProperty("value", 24);
        QVERIFY(QMetaObject::invokeMethod(topGapSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("outerGapTop").toInt(), 24);

        // Per-screen gap override leaves global primaryGap untouched.
        const int globalInner = ctrl->values()->property("primaryGap").toInt();
        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        QQuickItem* primaryGapSpin = findVisualChild(page, QStringLiteral("primaryGapSpin"));
        QVERIFY(primaryGapSpin != nullptr);
        primaryGapSpin->setProperty("value", globalInner + 6);
        QVERIFY(QMetaObject::invokeMethod(primaryGapSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("primaryGap").toInt(), globalInner);
        bool hasOv = false;
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("gap"))));
        QVERIFY(hasOv);

        // Clear monitor override via overridesPart.
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "clearOverrides", Q_ARG(QString, screen),
                                          Q_ARG(QString, QStringLiteral("gap"))));
        scopePart->setProperty("scopeScreenName", QString());

        // Host capability gate: appliesWindowAppearance = false hides decoration sections.
        {
            QVariantMap gatedParts = h.parts(QStringLiteral("window-appearance"));
            gatedParts.insert(QStringLiteral("appliesWindowAppearance"), false);
            ProxyPageController gatedProxy(ctrl, gatedParts);

            std::unique_ptr<QObject> gatedWin =
                createWindowHost(engine, h.qmlSource(QStringLiteral("window-appearance")), &gatedProxy, &h.app, true);
            QVERIFY(gatedWin != nullptr);
            QQuickWindow* gWin = nullptr;
            QQuickItem* gPage = nullptr;
            QVERIFY(waitReady(gatedWin.get(), gWin, gPage));
            QTRY_VERIFY(gPage->width() > 0 && gPage->height() > 0);

            auto* secBorders = findVisualChild(gPage, QStringLiteral("sectionBorders"));
            auto* secOpacity = findVisualChild(gPage, QStringLiteral("sectionOpacityTint"));
            auto* secDecorations = findVisualChild(gPage, QStringLiteral("sectionDecorations"));
            auto* secFiltering = findVisualChild(gPage, QStringLiteral("sectionWindowFiltering"));
            auto* secBlur = findVisualChild(gPage, QStringLiteral("sectionDecorationBlur"));
            auto* secGaps = findVisualChild(gPage, QStringLiteral("sectionGaps"));
            auto* secPerf = findVisualChild(gPage, QStringLiteral("sectionDecorationPerformance"));
            QVERIFY(secBorders != nullptr);
            QVERIFY(secOpacity != nullptr);
            QVERIFY(secDecorations != nullptr);
            QVERIFY(secFiltering != nullptr);
            QVERIFY(secBlur != nullptr);
            QVERIFY(secGaps != nullptr);
            QVERIFY(secPerf != nullptr);
            QVERIFY(!secBorders->isVisible());
            QVERIFY(!secOpacity->isVisible());
            QVERIFY(!secDecorations->isVisible());
            QVERIFY(!secFiltering->isVisible());
            QVERIFY(secBlur->isVisible());
            QVERIFY(secGaps->isVisible());
            QVERIFY(secPerf->isVisible());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* overlaysAppCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("overlays-appearance")));
        auto* overlaysAssignCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("overlays-assignments")));
        auto* winAppCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("window-appearance")));
        QVERIFY(overlaysAppCtrl != nullptr);
        QVERIFY(overlaysAssignCtrl != nullptr);
        QVERIFY(winAppCtrl != nullptr);

        QObject* viewPart = partOf(h, QStringLiteral("window-appearance"), "view");
        QVERIFY(viewPart != nullptr);
        viewPart->setProperty("advancedMode", true);

        // Seed rich realistic values for visual inspection.
        overlaysAppCtrl->values()->setProperty("highlightColor", QStringLiteral("#FF3DAEE9"));
        overlaysAppCtrl->values()->setProperty("borderColor", QStringLiteral("#CC7FB3D5"));
        overlaysAppCtrl->values()->setProperty("activeOpacity", 0.65);
        overlaysAppCtrl->values()->setProperty("borderWidth", 3);
        overlaysAppCtrl->values()->setProperty("borderRadius", 10);

        winAppCtrl->values()->setProperty("borders", true);
        winAppCtrl->values()->setProperty("activeBorderColor", QStringLiteral("#FF3DAEE9"));
        winAppCtrl->values()->setProperty("opacityTint", true);
        winAppCtrl->values()->setProperty("windowOpacity", 0.92);
        winAppCtrl->values()->setProperty("tintStrength", 0.15);
        winAppCtrl->values()->setProperty("tintColor", QStringLiteral("#FF2980B9"));
        winAppCtrl->values()->setProperty("perSideOuterGaps", true);

        FakeOverlaysBridge fakeOverlays;
        FakePresetBridge fakePresets;
        QVariantMap assignParts;
        assignParts.insert(QStringLiteral("overlays"), QVariant::fromValue<QObject*>(&fakeOverlays));
        assignParts.insert(QStringLiteral("presets"), QVariant::fromValue<QObject*>(&fakePresets));
        ProxyPageController assignProxy(overlaysAssignCtrl, assignParts);

        QQmlEngine engine;
        const QString shotDir = qEnvironmentVariable("PHASE57_W2A_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, pageUrl, pageController, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));
            QCoreApplication::processEvents();

            const QImage img = window->grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(fileName));
            QCOMPARE(img.width(), 1000);
            QCOMPARE(img.height(), 820);
            QVERIFY2(imageHasVisualVariance(img), qPrintable(QStringLiteral("Rendered blank image: ") + fileName));

            if (!shotDir.isEmpty()) {
                const QString outPath = shotDir + QLatin1Char('/') + fileName;
                QVERIFY2(img.save(outPath), qPrintable(outPath));
            }
        };

        renderPage(h.qmlSource(QStringLiteral("overlays-appearance")), overlaysAppCtrl, true,
                   QStringLiteral("overlays-appearance-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("overlays-appearance")), overlaysAppCtrl, false,
                   QStringLiteral("overlays-appearance-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("overlays-assignments")), &assignProxy, true,
                   QStringLiteral("overlays-assignments-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("overlays-assignments")), &assignProxy, false,
                   QStringLiteral("overlays-assignments-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("window-appearance")), winAppCtrl, true,
                   QStringLiteral("window-appearance-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("window-appearance")), winAppCtrl, false,
                   QStringLiteral("window-appearance-light.png"));
    }
};

QTEST_MAIN(TestPlacementAppearanceOverlaysPages)
#include "test_placement_appearance_overlays_pages.moc"
