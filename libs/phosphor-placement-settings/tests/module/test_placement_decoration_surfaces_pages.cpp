// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 2b ported decoration surface pages and
// shared Pack/Chain/Preset/Preview editor components of `placement.so`
// (Phosphor.Design + Phosphor.Settings + Phosphor.Style, zero Kirigami, zero
// QtQuick.Controls, zero Phosphor.Components):
//   * Static source purity across all 12 ported QML files, 3 helper files, and
//     the 5 decoration surface page files
//   * Real ModuleHarness load of DecorationWindowsPage, DecorationOsdsPage,
//     DecorationPopupsPage, DecorationShellPage, and DecorationPointerPage
//     with zero QML warnings
//   * Interactive DecorationSurfaceCard + ChainEditor + PackEditorBody +
//     PresetRow workflows: latch without writing, add/reorder/toggle/remove
//     pack, param edit & delegate survival, lock/lock-all, focused slider and
//     spinbox reset, preset save/rename/duplicate/revert/delete modal, and
//     shadowing children warning clear
//   * Offscreen dark + light screenshot rendering (PHASE57_W2B_SHOT_DIR) for
//     decoration-windows, decoration-pointer, and decoration-shell (6 PNGs)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/DecorationSurfacesHostWindow.qml")));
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

// Deterministic test double for DecorationPageController covering chain edits,
// per-pack parameters, presets, layer enable toggles, inheritance, and
// shadowing descendant counts without depending on installed shader packs.
class FakeDecorationBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject* previewController READ previewController CONSTANT)
    Q_PROPERTY(QObject* pointerPreviewController READ pointerPreviewController CONSTANT)

public:
    explicit FakeDecorationBridge(QObject* parent = nullptr)
        : QObject(parent)
    {
        const QVariantList borderParams{
            QVariantMap{{QStringLiteral("id"), QStringLiteral("intensity")},
                        {QStringLiteral("name"), QStringLiteral("Intensity")},
                        {QStringLiteral("type"), QStringLiteral("float")},
                        {QStringLiteral("min"), 0.0},
                        {QStringLiteral("max"), 1.0},
                        {QStringLiteral("step"), 0.05},
                        {QStringLiteral("default"), 0.5}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("radius")},
                        {QStringLiteral("name"), QStringLiteral("Corner radius")},
                        {QStringLiteral("type"), QStringLiteral("int")},
                        {QStringLiteral("min"), 0},
                        {QStringLiteral("max"), 32},
                        {QStringLiteral("step"), 1},
                        {QStringLiteral("default"), 10}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("glow")},
                        {QStringLiteral("name"), QStringLiteral("Outer glow")},
                        {QStringLiteral("type"), QStringLiteral("bool")},
                        {QStringLiteral("default"), true}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("style")},
                        {QStringLiteral("name"), QStringLiteral("Edge style")},
                        {QStringLiteral("type"), QStringLiteral("enum")},
                        {QStringLiteral("enumOptions"), QStringList{QStringLiteral("Crisp"), QStringLiteral("Soft")}},
                        {QStringLiteral("default"), QStringLiteral("Crisp")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("tint")},
                        {QStringLiteral("name"), QStringLiteral("Border tint")},
                        {QStringLiteral("type"), QStringLiteral("color")},
                        {QStringLiteral("default"), QStringLiteral("#FF3B82F6")}},
        };

        m_surfaceEffects = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("border-neon")},
                        {QStringLiteral("name"), QStringLiteral("Neon Border")},
                        {QStringLiteral("category"), QStringLiteral("Borders")},
                        {QStringLiteral("description"), QStringLiteral("Draws a crisp luminous outline.")},
                        {QStringLiteral("parameters"), borderParams}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("shadow-soft")},
                        {QStringLiteral("name"), QStringLiteral("Soft Shadow")},
                        {QStringLiteral("category"), QStringLiteral("Shadows")},
                        {QStringLiteral("description"), QStringLiteral("Adds a diffuse ambient shadow.")},
                        {QStringLiteral("parameters"),
                         QVariantList{QVariantMap{{QStringLiteral("id"), QStringLiteral("spread")},
                                                  {QStringLiteral("name"), QStringLiteral("Spread")},
                                                  {QStringLiteral("type"), QStringLiteral("int")},
                                                  {QStringLiteral("min"), 0},
                                                  {QStringLiteral("max"), 64},
                                                  {QStringLiteral("step"), 2},
                                                  {QStringLiteral("default"), 18}}}}},
        };

        m_pointerEffects = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("cursor-halo")},
                        {QStringLiteral("name"), QStringLiteral("Cursor Halo")},
                        {QStringLiteral("category"), QStringLiteral("Halos")},
                        {QStringLiteral("description"), QStringLiteral("Soft luminous ring around the cursor.")},
                        {QStringLiteral("parameters"),
                         QVariantList{QVariantMap{{QStringLiteral("id"), QStringLiteral("reach")},
                                                  {QStringLiteral("name"), QStringLiteral("Reach")},
                                                  {QStringLiteral("type"), QStringLiteral("int")},
                                                  {QStringLiteral("min"), 12},
                                                  {QStringLiteral("max"), 96},
                                                  {QStringLiteral("step"), 4},
                                                  {QStringLiteral("default"), 36}}}}},
        };
    }

    QObject* previewController() const
    {
        return nullptr;
    }

    QObject* pointerPreviewController() const
    {
        return nullptr;
    }

    Q_INVOKABLE QVariantList availableShaderEffectsForPath(const QString& path) const
    {
        return path == QLatin1String("pointer") ? m_pointerEffects : m_surfaceEffects;
    }

    Q_INVOKABLE bool isBaselineIsolated(const QString& path) const
    {
        return path == QLatin1String("pointer") || path == QLatin1String("shell")
            || path.startsWith(QLatin1String("shell."));
    }

    Q_INVOKABLE QStringList parentChain(const QString& path) const
    {
        QStringList out;
        QString cur = path;
        while (!cur.isEmpty()) {
            out.append(cur);
            const int dot = cur.lastIndexOf(QLatin1Char('.'));
            if (dot < 0) {
                break;
            }
            cur = cur.left(dot);
        }
        return out;
    }

    Q_INVOKABLE bool hasOverride(const QString& path) const
    {
        return m_overrides.contains(path);
    }

    Q_INVOKABLE bool isExplicitlyUndecorated(const QString& path) const
    {
        return m_undecorated.contains(path);
    }

    Q_INVOKABLE bool clearUndecorated(const QString& path)
    {
        if (!m_undecorated.remove(path)) {
            return false;
        }
        Q_EMIT profilesChanged();
        return true;
    }

    Q_INVOKABLE bool engageOverride(const QString& path)
    {
        if (m_undecorated.remove(path)) {
            Q_EMIT profilesChanged();
            return true;
        }
        if (!m_overrides.contains(path)) {
            m_overrides.insert(path, QVariantMap());
            Q_EMIT profilesChanged();
        }
        return true;
    }

    Q_INVOKABLE QVariantMap rawProfile(const QString& path) const
    {
        return m_overrides.value(path);
    }

    Q_INVOKABLE QVariantMap resolvedProfile(const QString& path) const
    {
        QVariantMap out{{QStringLiteral("chain"), QStringList()},
                        {QStringLiteral("parameters"), QVariantMap()},
                        {QStringLiteral("presetIds"), QVariantMap()},
                        {QStringLiteral("disabledPacks"), QStringList()}};
        const QStringList ancestors = parentChain(path);
        for (int i = ancestors.size() - 1; i >= 0; --i) {
            const QString& candidate = ancestors.at(i);
            if (!m_overrides.contains(candidate)) {
                continue;
            }
            const QVariantMap ov = m_overrides.value(candidate);
            for (auto it = ov.cbegin(); it != ov.cend(); ++it) {
                out.insert(it.key(), it.value());
            }
        }
        return out;
    }

    Q_INVOKABLE QStringList chainAt(const QString& path) const
    {
        return resolvedProfile(path).value(QStringLiteral("chain")).toStringList();
    }

    Q_INVOKABLE QStringList disabledPacksAt(const QString& path) const
    {
        return resolvedProfile(path).value(QStringLiteral("disabledPacks")).toStringList();
    }

    Q_INVOKABLE int overrideDescendantCount(const QString& path) const
    {
        const QString prefix = path + QLatin1Char('.');
        int count = 0;
        for (auto it = m_overrides.cbegin(); it != m_overrides.cend(); ++it) {
            if (it.key().startsWith(prefix)) {
                ++count;
            }
        }
        return count;
    }

    Q_INVOKABLE int clearOverrideDescendants(const QString& path)
    {
        const QString prefix = path + QLatin1Char('.');
        QStringList toRemove;
        for (auto it = m_overrides.cbegin(); it != m_overrides.cend(); ++it) {
            if (it.key().startsWith(prefix)) {
                toRemove.append(it.key());
            }
        }
        for (const QString& key : toRemove) {
            m_overrides.remove(key);
        }
        if (!toRemove.isEmpty()) {
            Q_EMIT profilesChanged();
        }
        return toRemove.size();
    }

    Q_INVOKABLE void setChain(const QString& path, const QStringList& chain)
    {
        QVariantMap node = m_overrides.contains(path) ? m_overrides.value(path) : resolvedProfile(path);
        node.insert(QStringLiteral("chain"), chain);
        m_overrides.insert(path, node);
        m_undecorated.remove(path);
        Q_EMIT profilesChanged();
    }

    Q_INVOKABLE void setChainLayerEnabled(const QString& path, const QString& packId, bool enabled)
    {
        QVariantMap node = m_overrides.contains(path) ? m_overrides.value(path) : resolvedProfile(path);
        QStringList disabled = node.value(QStringLiteral("disabledPacks")).toStringList();
        if (enabled) {
            disabled.removeAll(packId);
        } else if (!disabled.contains(packId)) {
            disabled.append(packId);
        }
        node.insert(QStringLiteral("disabledPacks"), disabled);
        m_overrides.insert(path, node);
        Q_EMIT profilesChanged();
    }

    Q_INVOKABLE void setChainParam(const QString& path, const QString& packId, const QString& paramId,
                                   const QVariant& value)
    {
        QVariantMap node = m_overrides.contains(path) ? m_overrides.value(path) : resolvedProfile(path);
        QVariantMap allParams = node.value(QStringLiteral("parameters")).toMap();
        QVariantMap packParams = allParams.value(packId).toMap();
        packParams.insert(paramId, value);
        allParams.insert(packId, packParams);
        node.insert(QStringLiteral("parameters"), allParams);
        m_overrides.insert(path, node);
        Q_EMIT profilesChanged();
    }

    Q_INVOKABLE void setChainParams(const QString& path, const QString& packId, const QVariantMap& params)
    {
        QVariantMap node = m_overrides.contains(path) ? m_overrides.value(path) : resolvedProfile(path);
        QVariantMap allParams = node.value(QStringLiteral("parameters")).toMap();
        if (params.isEmpty()) {
            allParams.remove(packId);
        } else {
            allParams.insert(packId, params);
        }
        node.insert(QStringLiteral("parameters"), allParams);
        m_overrides.insert(path, node);
        Q_EMIT profilesChanged();
    }

    Q_INVOKABLE void setChainPreset(const QString& path, const QString& packId, const QString& presetId)
    {
        QVariantMap node = m_overrides.contains(path) ? m_overrides.value(path) : resolvedProfile(path);
        QVariantMap presets = node.value(QStringLiteral("presetIds")).toMap();
        if (presetId.isEmpty()) {
            presets.remove(packId);
        } else {
            presets.insert(packId, presetId);
        }
        node.insert(QStringLiteral("presetIds"), presets);
        m_overrides.insert(path, node);
        Q_EMIT profilesChanged();
    }

    Q_INVOKABLE bool clearOverride(const QString& path)
    {
        if (!m_overrides.remove(path)) {
            return false;
        }
        Q_EMIT profilesChanged();
        return true;
    }

Q_SIGNALS:
    void profilesChanged();
    void shaderEffectsChanged();

private:
    QVariantList m_surfaceEffects;
    QVariantList m_pointerEffects;
    QHash<QString, QVariantMap> m_overrides;
    QSet<QString> m_undecorated;
};

class FakeDecorationPresetBridge : public QObject
{
    Q_OBJECT

public:
    explicit FakeDecorationPresetBridge(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_presets.insert(QStringLiteral("border-neon"),
                         QVariantList{
                             QVariantMap{{QStringLiteral("id"), QStringLiteral("preset-calm")},
                                         {QStringLiteral("name"), QStringLiteral("Calm")},
                                         {QStringLiteral("readOnly"), true}},
                         });
        m_presetParams.insert(QStringLiteral("preset-calm"),
                              QVariantMap{{QStringLiteral("intensity"), 0.35}, {QStringLiteral("radius"), 14}});
    }

    Q_INVOKABLE QVariantList presetsFor(const QString& packId) const
    {
        return m_presets.value(packId);
    }

    Q_INVOKABLE QVariantMap presetParams(const QString& /*packId*/, const QString& presetId) const
    {
        return m_presetParams.value(presetId);
    }

    Q_INVOKABLE QVariantMap effectiveParams(const QString& /*packId*/, const QString& presetId,
                                            const QVariantMap& deltas) const
    {
        QVariantMap out = m_presetParams.value(presetId);
        for (auto it = deltas.cbegin(); it != deltas.cend(); ++it) {
            out.insert(it.key(), it.value());
        }
        return out;
    }

    Q_INVOKABLE bool canUsePresetName(const QString& name) const
    {
        return !name.trimmed().isEmpty();
    }

    Q_INVOKABLE QString savePreset(const QString& packId, const QString& name, const QVariantMap& params)
    {
        const QString id = QStringLiteral("user-preset-%1").arg(++m_nextId);
        QVariantList rows = m_presets.value(packId);
        rows.prepend(QVariantMap{{QStringLiteral("id"), id},
                                 {QStringLiteral("name"), name.trimmed()},
                                 {QStringLiteral("readOnly"), false}});
        m_presets.insert(packId, rows);
        m_presetParams.insert(id, params);
        Q_EMIT presetsChanged(packId);
        return id;
    }

    Q_INVOKABLE bool updatePreset(const QString& presetId, const QVariantMap& params)
    {
        if (!m_presetParams.contains(presetId)) {
            return false;
        }
        m_presetParams.insert(presetId, params);
        const QString packId = packOf(presetId);
        if (!packId.isEmpty()) {
            Q_EMIT presetsChanged(packId);
        }
        return true;
    }

    Q_INVOKABLE bool renamePreset(const QString& presetId, const QString& name)
    {
        for (auto it = m_presets.begin(); it != m_presets.end(); ++it) {
            QVariantList rows = it.value();
            for (int i = 0; i < rows.size(); ++i) {
                QVariantMap row = rows[i].toMap();
                if (row.value(QStringLiteral("id")).toString() == presetId) {
                    row.insert(QStringLiteral("name"), name.trimmed());
                    rows[i] = row;
                    it.value() = rows;
                    Q_EMIT presetsChanged(it.key());
                    return true;
                }
            }
        }
        return false;
    }

    Q_INVOKABLE QString duplicatePreset(const QString& packId, const QString& presetId, const QString& name)
    {
        return savePreset(packId, name, m_presetParams.value(presetId));
    }

    Q_INVOKABLE bool deletePreset(const QString& presetId)
    {
        for (auto it = m_presets.begin(); it != m_presets.end(); ++it) {
            QVariantList rows = it.value();
            for (int i = 0; i < rows.size(); ++i) {
                if (rows[i].toMap().value(QStringLiteral("id")).toString() == presetId) {
                    rows.removeAt(i);
                    it.value() = rows;
                    m_presetParams.remove(presetId);
                    Q_EMIT presetsChanged(it.key());
                    return true;
                }
            }
        }
        return false;
    }

    QString nameOf(const QString& packId, const QString& presetId) const
    {
        const QVariantList rows = m_presets.value(packId);
        for (const QVariant& entry : rows) {
            const QVariantMap row = entry.toMap();
            if (row.value(QStringLiteral("id")).toString() == presetId) {
                return row.value(QStringLiteral("name")).toString();
            }
        }
        return {};
    }

Q_SIGNALS:
    void presetsChanged(const QString& packId);
    void presetWriteFailed(const QString& error);

private:
    QString packOf(const QString& presetId) const
    {
        for (auto it = m_presets.cbegin(); it != m_presets.cend(); ++it) {
            for (const QVariant& entry : it.value()) {
                if (entry.toMap().value(QStringLiteral("id")).toString() == presetId) {
                    return it.key();
                }
            }
        }
        return {};
    }

    int m_nextId = 0;
    QHash<QString, QVariantList> m_presets;
    QHash<QString, QVariantMap> m_presetParams;
};

class ProxyPageController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)

public:
    explicit ProxyPageController(QVariantMap parts, QObject* parent = nullptr)
        : QObject(parent)
        , m_parts(std::move(parts))
    {
    }

    QVariantMap parts() const
    {
        return m_parts;
    }

private:
    QVariantMap m_parts;
};

class TestPlacementDecorationSurfacesPages : public QObject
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

    void qmlSources_haveZeroKirigamiControlsComponentsMotionPercentNAndUnannotatedTypedFunctions()
    {
        const QStringList files{
            QStringLiteral("qml/pages/decoration/DecorationSurfaceCard.qml"),
            QStringLiteral("qml/pages/decoration/DecorationSurfaceCardList.qml"),
            QStringLiteral("qml/pages/decoration/DecorationWindowsPage.qml"),
            QStringLiteral("qml/pages/decoration/DecorationOsdsPage.qml"),
            QStringLiteral("qml/pages/decoration/DecorationPopupsPage.qml"),
            QStringLiteral("qml/pages/decoration/DecorationShellPage.qml"),
            QStringLiteral("qml/pages/decoration/DecorationPointerPage.qml"),
            QStringLiteral("qml/pages/tiling/ChainEditor.qml"),
            QStringLiteral("qml/pages/shaders/PackEditorBody.qml"),
            QStringLiteral("qml/pages/shaders/PresetRow.qml"),
            QStringLiteral("qml/pages/shaders/PackPreview.qml"),
            QStringLiteral("qml/pages/shaders/DecorationPreviewPane.qml"),
            QStringLiteral("qml/pages/shaders/DecorationChainPreview.qml"),
            QStringLiteral("qml/pages/shaders/PointerPreviewPane.qml"),
            QStringLiteral("qml/pages/shaders/PointerPreviewCanvas.qml"),
            QStringLiteral("qml/pages/shaders/PointerPackNotices.qml"),
            QStringLiteral("qml/pages/shaders/AnimationPreviewPane.qml"),
            QStringLiteral("qml/pages/shaders/PlacementPreviewCard.qml"),
            QStringLiteral("qml/pages/shaders/PlacementPreviewPlaceholder.qml"),
            QStringLiteral("qml/pages/shaders/PlacementShaderParamsEditor.qml"),
        };

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Phosphor.Components")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void allFiveDecorationSurfacePages_loadCleanlyThroughModuleHarness()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        struct PageCheck
        {
            const char* pageId;
            const char* expectedCard;
            // A card that inherits, and the visible name of its parent. Empty for a page without one.
            const char* child = "";
            const char* parentName = "";
        };
        const PageCheck pages[] = {
            {"decorations-windows", "decorationSurfaceCard_window", "decorationSurfaceCard_window.tiled",
             "All Windows"},
            {"decorations-osds", "decorationSurfaceCard_osd"},
            {"decorations-popups", "decorationSurfaceCard_popup", "decorationSurfaceCard_popup.snapAssist",
             "All Popups"},
            {"decorations-shell", "decorationSurfaceCard_shell"},
            {"decorations-pointer", "decorationSurfaceCard_pointer"},
        };

        for (const PageCheck& entry : pages) {
            const QString pageId = QString::fromLatin1(entry.pageId);
            QObject* ctrl = h.controller(pageId);
            QVERIFY2(ctrl != nullptr, entry.pageId);

            std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(pageId), ctrl, &h.app, true);
            QVERIFY2(winObj != nullptr, entry.pageId);

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), entry.pageId);
            QTRY_VERIFY2(findVisualChild(page, QString::fromLatin1(entry.expectedCard)) != nullptr, entry.expectedCard);
            if (*entry.child != '\0') {
                QQuickItem* child = nullptr;
                QTRY_VERIFY2((child = findVisualChild(page, QString::fromLatin1(entry.child))) != nullptr, entry.child);
                QQuickItem* banner = findVisualChild(child, QStringLiteral("inheritanceBanner"));
                QVERIFY2(banner != nullptr, entry.child);
                QCOMPARE(banner->property("text").toString(),
                         QStringLiteral("Inheriting from: ") + QString::fromLatin1(entry.parentName));
            }
            if (QTest::currentTestFailed()) {
                return;
            }
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void decorationSurfaceCard_latchChainParamsLocksResetPresetsAndShadowing()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeDecorationBridge fakeBridge;
        FakeDecorationPresetBridge fakePresets;
        FakeDecorationPresetBridge fakePointerPresets;

        QVariantMap parts;
        parts.insert(QStringLiteral("shaders"), QVariant::fromValue<QObject*>(&fakeBridge));
        parts.insert(QStringLiteral("presets"), QVariant::fromValue<QObject*>(&fakePresets));
        parts.insert(QStringLiteral("pointerPresets"), QVariant::fromValue<QObject*>(&fakePointerPresets));
        ProxyPageController proxy(parts);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("decorations-windows")), &proxy, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        QQuickItem* windowCard = nullptr;
        QQuickItem* tiledCard = nullptr;
        QTRY_VERIFY((windowCard = findVisualChild(page, QStringLiteral("decorationSurfaceCard_window"))) != nullptr);
        QTRY_VERIFY((tiledCard = findVisualChild(page, QStringLiteral("decorationSurfaceCard_window.tiled")))
                    != nullptr);

        // 1. Engaging override on "window.tiled" calls engageOverride(): persists an empty
        // direct profile while preserving inherited chain resolution.
        QQuickItem* tiledSwitch = findVisualChild(tiledCard, QStringLiteral("overrideSwitch"));
        QVERIFY(tiledSwitch != nullptr);
        QVERIFY(!fakeBridge.hasOverride(QStringLiteral("window.tiled")));

        tiledSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(tiledSwitch, "toggled"));
        QTRY_VERIFY(tiledCard->property("_editing").toBool());
        QVERIFY(fakeBridge.hasOverride(QStringLiteral("window.tiled")));
        QVERIFY(fakeBridge.rawProfile(QStringLiteral("window.tiled")).isEmpty());
        QCOMPARE(fakeBridge.chainAt(QStringLiteral("window.tiled")), fakeBridge.chainAt(QStringLiteral("window")));

        // 2. Add two packs via addPackCombo (sorted: Borders / Neon Border, Shadows / Soft Shadow).
        QQuickItem* addCombo = findVisualChild(tiledCard, QStringLiteral("addPackCombo"));
        QVERIFY(addCombo != nullptr);
        QTRY_VERIFY(addCombo->property("count").toInt() >= 3);
        QVERIFY(QMetaObject::invokeMethod(addCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(fakeBridge.chainAt(QStringLiteral("window.tiled")), QStringList{QStringLiteral("border-neon")});
        QVERIFY(fakeBridge.hasOverride(QStringLiteral("window.tiled")));

        QTRY_COMPARE(addCombo->property("count").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(addCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(fakeBridge.chainAt(QStringLiteral("window.tiled")),
                     (QStringList{QStringLiteral("border-neon"), QStringLiteral("shadow-soft")}));

        QQuickItem* neonRow = nullptr;
        QQuickItem* shadowRow = nullptr;
        QTRY_VERIFY((neonRow = findVisualChild(tiledCard, QStringLiteral("chainPackRow_border-neon"))) != nullptr);
        QTRY_VERIFY((shadowRow = findVisualChild(tiledCard, QStringLiteral("chainPackRow_shadow-soft"))) != nullptr);

        // 3. Reorder pack (move shadow-soft up by -1).
        QVERIFY(QMetaObject::invokeMethod(shadowRow, "moved", Q_ARG(int, -1)));
        QTRY_COMPARE(fakeBridge.chainAt(QStringLiteral("window.tiled")),
                     (QStringList{QStringLiteral("shadow-soft"), QStringLiteral("border-neon")}));

        // 4. Toggle layer enable OFF and back ON.
        QQuickItem* shadowToggle = findVisualChild(tiledCard, QStringLiteral("layerToggle_shadow-soft"));
        QVERIFY(shadowToggle != nullptr);
        shadowToggle->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(shadowToggle, "toggled"));
        QTRY_COMPARE(fakeBridge.disabledPacksAt(QStringLiteral("window.tiled")),
                     QStringList{QStringLiteral("shadow-soft")});
        QQuickItem* disabledChip = findVisualChild(tiledCard, QStringLiteral("layerDisabledChip_shadow-soft"));
        QVERIFY(disabledChip != nullptr);
        QTRY_VERIFY(disabledChip->isVisible());

        // 5. Expand border-neon row -> edit params -> verify delegate survival across profilesChanged.
        neonRow = findVisualChild(tiledCard, QStringLiteral("chainPackRow_border-neon"));
        QVERIFY(neonRow != nullptr);
        neonRow->setProperty("expanded", true);

        QQuickItem* intensityRow = nullptr;
        QQuickItem* radiusRow = nullptr;
        QQuickItem* intensitySlider = nullptr;
        QQuickItem* radiusSpin = nullptr;
        QQuickItem* glowSwitch = nullptr;
        QQuickItem* styleCombo = nullptr;
        QQuickItem* tintColor = nullptr;
        QTRY_VERIFY((intensityRow = findVisualChild(neonRow, QStringLiteral("paramRow_intensity"))) != nullptr);
        QTRY_VERIFY((radiusRow = findVisualChild(neonRow, QStringLiteral("paramRow_radius"))) != nullptr);
        QTRY_VERIFY((intensitySlider = findVisualChild(neonRow, QStringLiteral("paramSlider_intensity"))) != nullptr);
        QTRY_VERIFY((radiusSpin = findVisualChild(neonRow, QStringLiteral("paramSpin_radius"))) != nullptr);
        QTRY_VERIFY((glowSwitch = findVisualChild(neonRow, QStringLiteral("paramSwitch_glow"))) != nullptr);
        QTRY_VERIFY((styleCombo = findVisualChild(neonRow, QStringLiteral("paramCombo_style"))) != nullptr);
        QTRY_VERIFY((tintColor = findVisualChild(neonRow, QStringLiteral("paramColor_tint"))) != nullptr);

        QPointer<QQuickItem> rowPtr(neonRow);
        QPointer<QQuickItem> sliderPtr(intensitySlider);
        QPointer<QQuickItem> spinPtr(radiusSpin);

        intensitySlider->setProperty("value", 0.85);
        QVERIFY(QMetaObject::invokeMethod(intensitySlider, "moved"));
        QTRY_COMPARE(fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                         .value(QStringLiteral("parameters"))
                         .toMap()
                         .value(QStringLiteral("border-neon"))
                         .toMap()
                         .value(QStringLiteral("intensity"))
                         .toDouble(),
                     0.85);

        glowSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(glowSwitch, "toggled"));
        QVERIFY(QMetaObject::invokeMethod(styleCombo, "activated", Q_ARG(int, 1)));
        tintColor->setProperty("color", QColor(0x11, 0x22, 0x33, 0xFF));
        QVERIFY(QMetaObject::invokeMethod(tintColor, "edited"));

        // Delegates must survive param edits without destruction or collapse.
        QVERIFY(!rowPtr.isNull());
        QVERIFY(!sliderPtr.isNull());
        QVERIFY(!spinPtr.isNull());
        QVERIFY(rowPtr->property("expanded").toBool());
        QCOMPARE(findVisualChild(neonRow, QStringLiteral("paramSlider_intensity")), sliderPtr.data());

        // 6. Lock + Lock-all (verify ParamRow Binding survives imperative lock click).
        intensityRow->setProperty("locked", true);
        QVERIFY(QMetaObject::invokeMethod(intensityRow, "lockToggled"));
        QTRY_COMPARE(intensityRow->property("locked").toBool(), true);
        QQuickItem* lockAllBtn = findVisualChild(neonRow, QStringLiteral("lockAllParamsButton"));
        QVERIFY(lockAllBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(lockAllBtn, "clicked"));
        QTRY_COMPARE(intensityRow->property("locked").toBool(), false);

        // 7. Focused slider & spinbox reset (with modified indicator check without preset).
        QTRY_COMPARE(intensityRow->property("modified").toBool(), true);
        intensitySlider->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(intensityRow, "reset"));
        QTRY_VERIFY(qFuzzyCompare(intensitySlider->property("value").toDouble(), 0.5));
        QTRY_COMPARE(intensityRow->property("modified").toBool(), false);

        radiusSpin->setProperty("value", 24);
        QVERIFY(QMetaObject::invokeMethod(radiusSpin, "valueModified"));
        QTRY_COMPARE(fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                         .value(QStringLiteral("parameters"))
                         .toMap()
                         .value(QStringLiteral("border-neon"))
                         .toMap()
                         .value(QStringLiteral("radius"))
                         .toInt(),
                     24);

        radiusSpin->forceActiveFocus();
        QQuickItem* spinInput = radiusSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("notanumber"));
        QVERIFY(QMetaObject::invokeMethod(radiusRow, "reset"));
        QTRY_COMPARE(radiusSpin->property("value").toInt(), 10);
        QTRY_COMPARE(spinInput->property("text").toString(), QStringLiteral("10"));
        QVERIFY(!radiusSpin->hasActiveFocus());

        // 8. Preset workflows: select read-only -> single-param delta clear -> duplicate modal -> edit & revert -> save
        // new -> rename -> delete.
        QQuickItem* presetCombo = findVisualChild(neonRow, QStringLiteral("presetPickerCombo"));
        QVERIFY(presetCombo != nullptr);
        QTRY_VERIFY(presetCombo->property("count").toInt() >= 2);
        QVERIFY(QMetaObject::invokeMethod(presetCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                         .value(QStringLiteral("presetIds"))
                         .toMap()
                         .value(QStringLiteral("border-neon"))
                         .toString(),
                     QStringLiteral("preset-calm"));

        // Clear prior non-preset deltas first, then edit one param over the engaged preset and verify
        // per-row reset clears both ParamRow.modified and PresetRow's Modified chip.
        QQuickItem* revertPresetBtn = findVisualChild(neonRow, QStringLiteral("revertPresetButton"));
        QVERIFY(revertPresetBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(revertPresetBtn, "clicked"));

        QQuickItem* presetModChip = findVisualChild(neonRow, QStringLiteral("presetModifiedChip"));
        QVERIFY(presetModChip != nullptr);
        QTRY_COMPARE(presetModChip->isVisible(), false);
        QTRY_COMPARE(intensityRow->property("modified").toBool(), false);

        intensitySlider->setProperty("value", 0.9);
        QVERIFY(QMetaObject::invokeMethod(intensitySlider, "moved"));
        QTRY_COMPARE(intensityRow->property("modified").toBool(), true);
        QTRY_COMPARE(presetModChip->isVisible(), true);

        QVERIFY(QMetaObject::invokeMethod(intensityRow, "reset"));
        QTRY_COMPARE(intensityRow->property("modified").toBool(), false);
        QTRY_COMPARE(presetModChip->isVisible(), false);
        QTRY_VERIFY(qFuzzyCompare(intensitySlider->property("value").toDouble(), 0.35));

        // Duplicate read-only preset through modal dialog.
        QQuickItem* dupBtn = findVisualChild(neonRow, QStringLiteral("duplicatePresetButton"));
        QVERIFY(dupBtn != nullptr);
        QTRY_VERIFY(dupBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(dupBtn, "clicked"));

        QObject* popup = neonRow->findChild<QObject*>(QStringLiteral("presetNamePopup"));
        QVERIFY(popup != nullptr);
        QTRY_VERIFY(popup->property("opened").toBool());
        QObject* nameField = popup->findChild<QObject*>(QStringLiteral("presetNameField"));
        QObject* nameCard = popup->findChild<QObject*>(QStringLiteral("presetNameCard"));
        QVERIFY(nameField != nullptr);
        QVERIFY(nameCard != nullptr);
        nameField->setProperty("text", QStringLiteral("Calm Editable"));
        QVERIFY(QMetaObject::invokeMethod(nameCard, "accepted"));
        QTRY_VERIFY(!popup->property("opened").toBool());

        const QString dupId = fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                                  .value(QStringLiteral("presetIds"))
                                  .toMap()
                                  .value(QStringLiteral("border-neon"))
                                  .toString();
        QVERIFY(dupId.startsWith(QLatin1String("user-preset-")));

        // Create a local delta over the duplicated preset, then revert all local deltas to preset.
        intensitySlider->setProperty("value", 0.8);
        QVERIFY(QMetaObject::invokeMethod(intensitySlider, "moved"));
        QQuickItem* revertBtn = findVisualChild(neonRow, QStringLiteral("revertPresetButton"));
        QVERIFY(revertBtn != nullptr);
        QTRY_VERIFY(revertBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(revertBtn, "clicked"));
        QTRY_VERIFY(!revertBtn->isVisible());

        // Rename user preset through modal dialog.
        QQuickItem* renameBtn = findVisualChild(neonRow, QStringLiteral("renamePresetButton"));
        QVERIFY(renameBtn != nullptr);
        QTRY_VERIFY(renameBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(renameBtn, "clicked"));
        QTRY_VERIFY(popup->property("opened").toBool());
        nameField->setProperty("text", QStringLiteral("Renamed Preset"));
        QVERIFY(QMetaObject::invokeMethod(nameCard, "accepted"));
        QTRY_VERIFY(!popup->property("opened").toBool());
        QCOMPARE(fakePresets.nameOf(QStringLiteral("border-neon"), dupId), QStringLiteral("Renamed Preset"));

        // Save new preset through modal dialog.
        QQuickItem* saveBtn = findVisualChild(neonRow, QStringLiteral("savePresetButton"));
        QVERIFY(saveBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(saveBtn, "clicked"));
        QTRY_VERIFY(popup->property("opened").toBool());
        nameField->setProperty("text", QStringLiteral("Saved Fresh"));
        QVERIFY(QMetaObject::invokeMethod(nameCard, "accepted"));
        QTRY_VERIFY(!popup->property("opened").toBool());
        const QString savedId = fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                                    .value(QStringLiteral("presetIds"))
                                    .toMap()
                                    .value(QStringLiteral("border-neon"))
                                    .toString();
        QVERIFY(savedId != dupId && savedId.startsWith(QLatin1String("user-preset-")));

        // Delete active user preset.
        QQuickItem* delBtn = findVisualChild(neonRow, QStringLiteral("deletePresetButton"));
        QVERIFY(delBtn != nullptr);
        QTRY_VERIFY(delBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));
        QTRY_VERIFY(fakeBridge.rawProfile(QStringLiteral("window.tiled"))
                        .value(QStringLiteral("presetIds"))
                        .toMap()
                        .value(QStringLiteral("border-neon"))
                        .toString()
                        .isEmpty());

        // 9. Remove shadow-soft pack.
        QQuickItem* removeShadowBtn = findVisualChild(tiledCard, QStringLiteral("removePackButton_shadow-soft"));
        QVERIFY(removeShadowBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(removeShadowBtn, "clicked"));
        QTRY_COMPARE(fakeBridge.chainAt(QStringLiteral("window.tiled")), QStringList{QStringLiteral("border-neon")});

        // 10. Parent card shows shadowing-children warning (singular, no %n) and clears descendants.
        QQuickItem* shadowBanner = findVisualChild(windowCard, QStringLiteral("shadowingChildrenBanner"));
        QQuickItem* clearShadowBtn = findVisualChild(windowCard, QStringLiteral("clearShadowingButton"));
        QVERIFY(shadowBanner != nullptr);
        QVERIFY(clearShadowBtn != nullptr);
        QTRY_VERIFY(shadowBanner->isVisible());
        QVERIFY(shadowBanner->property("text").toString().startsWith(QLatin1String("1 descendant surface")));
        QVERIFY(!shadowBanner->property("text").toString().contains(QLatin1String("%n")));

        QVERIFY(QMetaObject::invokeMethod(clearShadowBtn, "clicked"));
        QTRY_VERIFY(!shadowBanner->isVisible());
        QVERIFY(!fakeBridge.hasOverride(QStringLiteral("window.tiled")));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeDecorationBridge fakeBridge;
        FakeDecorationPresetBridge fakePresets;
        FakeDecorationPresetBridge fakePointerPresets;

        // Seed realistic overrides across windows, pointer, and shell for visual review.
        fakeBridge.setChain(QStringLiteral("window"),
                            QStringList{QStringLiteral("border-neon"), QStringLiteral("shadow-soft")});
        fakeBridge.setChainParam(QStringLiteral("window"), QStringLiteral("border-neon"), QStringLiteral("intensity"),
                                 0.75);
        fakeBridge.setChainPreset(QStringLiteral("window"), QStringLiteral("border-neon"),
                                  QStringLiteral("preset-calm"));
        fakeBridge.setChain(QStringLiteral("window.tiled"), QStringList{QStringLiteral("border-neon")});

        fakeBridge.setChain(QStringLiteral("pointer"), QStringList{QStringLiteral("cursor-halo")});
        fakeBridge.setChain(QStringLiteral("shell"), QStringList{QStringLiteral("border-neon")});

        QVariantMap parts;
        parts.insert(QStringLiteral("shaders"), QVariant::fromValue<QObject*>(&fakeBridge));
        parts.insert(QStringLiteral("presets"), QVariant::fromValue<QObject*>(&fakePresets));
        parts.insert(QStringLiteral("pointerPresets"), QVariant::fromValue<QObject*>(&fakePointerPresets));
        ProxyPageController proxy(parts);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W2B_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QString& pageId, const QString& expandCardName, const QString& expandPackName,
                                    bool dark, const QString& fileName) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(pageId), &proxy, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));

            QQuickItem* card = nullptr;
            QTRY_VERIFY2((card = findVisualChild(page, expandCardName)) != nullptr, qPrintable(fileName));
            if (!expandPackName.isEmpty()) {
                QQuickItem* packRow = nullptr;
                QTRY_VERIFY2((packRow = findVisualChild(card, expandPackName)) != nullptr, qPrintable(fileName));
                packRow->setProperty("expanded", true);
                QTRY_VERIFY2(findVisualChild(packRow, QStringLiteral("presetRow")) != nullptr, qPrintable(fileName));
                QQuickItem* loaderItem = findVisualChild(packRow, QStringLiteral("chainPackExpansionLoader"));
                QVERIFY2(loaderItem != nullptr, qPrintable(fileName));
                QTRY_VERIFY2(loaderItem->height() > 120.0
                                 && qAbs(packRow->height() - (50.0 + loaderItem->height())) < 1.5,
                             qPrintable(fileName));
            }
            // Wait for reduced-motion springs on the header override switch to settle.
            if (QQuickItem* sw = findVisualChild(card, QStringLiteral("overrideSwitch"))) {
                QTRY_VERIFY2(sw->property("checked").toBool(), qPrintable(fileName));
                if (QQuickItem* ind = sw->property("indicator").value<QQuickItem*>()) {
                    const QList<QQuickItem*> indKids = ind->childItems();
                    if (indKids.size() >= 2) {
                        QQuickItem* knob = indKids.at(1);
                        QTRY_VERIFY2(qAbs(knob->x() - 21.0) < 0.5, qPrintable(fileName));
                    }
                }
            }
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

        renderPage(QStringLiteral("decorations-windows"), QStringLiteral("decorationSurfaceCard_window"),
                   QStringLiteral("chainPackRow_border-neon"), true, QStringLiteral("decoration-windows-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(QStringLiteral("decorations-windows"), QStringLiteral("decorationSurfaceCard_window"),
                   QStringLiteral("chainPackRow_border-neon"), false, QStringLiteral("decoration-windows-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(QStringLiteral("decorations-pointer"), QStringLiteral("decorationSurfaceCard_pointer"),
                   QStringLiteral("chainPackRow_cursor-halo"), true, QStringLiteral("decoration-pointer-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(QStringLiteral("decorations-pointer"), QStringLiteral("decorationSurfaceCard_pointer"),
                   QStringLiteral("chainPackRow_cursor-halo"), false, QStringLiteral("decoration-pointer-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(QStringLiteral("decorations-shell"), QStringLiteral("decorationSurfaceCard_shell"),
                   QStringLiteral("chainPackRow_border-neon"), true, QStringLiteral("decoration-shell-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(QStringLiteral("decorations-shell"), QStringLiteral("decorationSurfaceCard_shell"),
                   QStringLiteral("chainPackRow_border-neon"), false, QStringLiteral("decoration-shell-light.png"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementDecorationSurfacesPages)
#include "test_placement_decoration_surfaces_pages.moc"
