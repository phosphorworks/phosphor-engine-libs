// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3b ported Shared Shaders Browser & Shader
// Sets pages of `placement.so` (Phosphor.Design + Phosphor.Settings +
// Phosphor.Style, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components):
//   * Static source purity across ALL 19 QML files in qml/pages/shaders/
//     (confirming 100% of pages/shaders/ is now zero Kirigami)
//   * Real ModuleHarness load of DecorationShadersPage, DecorationSetsPage,
//     OverlaysLibraryPage, OverlaySetsPage, AnimationsShadersPage, and
//     AnimationsMotionSetsPage with zero QML warnings
//   * Interactive ShaderBrowserPage filtering/search/group/sort +
//     ShaderBrowserDetailDialog (live preview + PlacementShaderParamsEditor +
//     PresetRow + close focus restore) + ImportDropCard actions
//   * Interactive ShaderSetsPage create/replace/apply/edit/delete/import
//   * Offscreen dark + light screenshot rendering (PHASE57_W3B_SHOT_DIR) for
//     shader-browser, shader-sets, and shader-detail (6 PNGs total)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>

#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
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
#include <QSettings>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <utility>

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

QObject* findObjectChild(QObject* node, const QString& objectName)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->objectName() == objectName) {
        return node;
    }
    return node->findChild<QObject*>(objectName);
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/ShadersBrowserSetsHostWindow.qml")));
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

// Lightweight preview controller double for ShaderBrowserDetailDialog live
// preview checks in software offscreen rendering.
class FakePreviewController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int previewRevision READ previewRevision NOTIFY previewRevisionChanged)
    Q_PROPERTY(bool audioVisualizerEnabled READ audioVisualizerEnabled CONSTANT)
    Q_PROPERTY(QVariantList audioSpectrum READ audioSpectrum CONSTANT)

public:
    explicit FakePreviewController(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    int previewRevision() const
    {
        return m_revision;
    }

    bool audioVisualizerEnabled() const
    {
        return true;
    }

    QVariantList audioSpectrum() const
    {
        return {};
    }

    Q_INVOKABLE QVariantMap packInfo(const QString& packId) const
    {
        return QVariantMap{{QStringLiteral("id"), packId},
                           {QStringLiteral("valid"), true},
                           {QStringLiteral("audio"), false},
                           {QStringLiteral("needsBackdrop"), false}};
    }

    Q_INVOKABLE QString wallpaperPath() const
    {
        return {};
    }

    Q_INVOKABLE QVariantMap previewChain(const QString& packId, const QVariantMap& params) const
    {
        Q_UNUSED(packId);
        Q_UNUSED(params);
        return QVariantMap{{QStringLiteral("stages"), QVariantList{}}, {QStringLiteral("valid"), false}};
    }

    Q_INVOKABLE void startAudioCapture()
    {
        ++m_audioStarts;
    }

    Q_INVOKABLE void stopAudioCapture()
    {
        ++m_audioStops;
    }

    int m_revision = 1;
    int m_audioStarts = 0;
    int m_audioStops = 0;

Q_SIGNALS:
    void previewRevisionChanged();
};

// Deterministic ShaderBrowserPage bridge test double.
class FakeShaderBrowserBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject* previewController READ previewController CONSTANT)
    Q_PROPERTY(QString previewKind READ previewKind CONSTANT)

public:
    explicit FakeShaderBrowserBridge(QObject* parent = nullptr)
        : QObject(parent)
        , m_preview(new FakePreviewController(this))
    {
        const QVariantList neonParams{
            QVariantMap{{QStringLiteral("id"), QStringLiteral("intensity")},
                        {QStringLiteral("name"), QStringLiteral("Intensity")},
                        {QStringLiteral("type"), QStringLiteral("float")},
                        {QStringLiteral("min"), 0.0},
                        {QStringLiteral("max"), 1.0},
                        {QStringLiteral("step"), 0.05},
                        {QStringLiteral("default"), 0.65}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("radius")},
                        {QStringLiteral("name"), QStringLiteral("Corner radius")},
                        {QStringLiteral("type"), QStringLiteral("int")},
                        {QStringLiteral("min"), 0},
                        {QStringLiteral("max"), 32},
                        {QStringLiteral("step"), 1},
                        {QStringLiteral("default"), 12}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("glow")},
                        {QStringLiteral("name"), QStringLiteral("Outer glow")},
                        {QStringLiteral("type"), QStringLiteral("bool")},
                        {QStringLiteral("default"), true}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("tint")},
                        {QStringLiteral("name"), QStringLiteral("Border tint")},
                        {QStringLiteral("type"), QStringLiteral("color")},
                        {QStringLiteral("default"), QStringLiteral("#FF3B82F6")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("spread")},
                        {QStringLiteral("name"), QStringLiteral("Glow spread")},
                        {QStringLiteral("type"), QStringLiteral("float")},
                        {QStringLiteral("min"), 0.298},
                        {QStringLiteral("max"), 0.303},
                        {QStringLiteral("default"), 0.3}},
        };

        m_effects = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("border-neon")},
                        {QStringLiteral("name"), QStringLiteral("Neon Border")},
                        {QStringLiteral("category"), QStringLiteral("Borders")},
                        {QStringLiteral("description"),
                         QStringLiteral("Draws a crisp luminous outline around active surfaces.")},
                        {QStringLiteral("author"), QStringLiteral("Phosphor Team")},
                        {QStringLiteral("version"), QStringLiteral("1.2")},
                        {QStringLiteral("isUserEffect"), false},
                        {QStringLiteral("appliesTo"), QStringList{QStringLiteral("surface")}},
                        {QStringLiteral("parameters"), neonParams}},
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("shadow-soft")},
                {QStringLiteral("name"), QStringLiteral("Soft Shadow")},
                {QStringLiteral("category"), QStringLiteral("Shadows")},
                {QStringLiteral("description"), QStringLiteral("Adds a diffuse ambient shadow beneath windows.")},
                {QStringLiteral("author"), QStringLiteral("Phosphor Team")},
                {QStringLiteral("version"), QStringLiteral("1.0")},
                {QStringLiteral("isUserEffect"), false},
                {QStringLiteral("appliesTo"), QStringList{QStringLiteral("surface")}},
                {QStringLiteral("parameters"),
                 QVariantList{QVariantMap{{QStringLiteral("id"), QStringLiteral("spread")},
                                          {QStringLiteral("name"), QStringLiteral("Spread")},
                                          {QStringLiteral("type"), QStringLiteral("int")},
                                          {QStringLiteral("min"), 0},
                                          {QStringLiteral("max"), 64},
                                          {QStringLiteral("step"), 2},
                                          {QStringLiteral("default"), 18}}}}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("cursor-halo")},
                        {QStringLiteral("name"), QStringLiteral("Cursor Halo")},
                        {QStringLiteral("category"), QStringLiteral("Halos")},
                        {QStringLiteral("description"), QStringLiteral("Soft luminous ring following the pointer.")},
                        {QStringLiteral("author"), QStringLiteral("Community")},
                        {QStringLiteral("version"), QStringLiteral("0.9")},
                        {QStringLiteral("isUserEffect"), true},
                        {QStringLiteral("appliesTo"), QStringList{QStringLiteral("pointer")}},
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

    void setHasPreview(bool hasPreview)
    {
        m_hasPreview = hasPreview;
    }

    QObject* previewController() const
    {
        return m_hasPreview ? m_preview : nullptr;
    }

    QString previewKind() const
    {
        return QStringLiteral("decoration");
    }

    Q_INVOKABLE QObject* previewControllerFor(const QString& packId) const
    {
        Q_UNUSED(packId);
        return m_hasPreview ? m_preview : nullptr;
    }

    Q_INVOKABLE QString previewKindFor(const QString& packId) const
    {
        return packId == QLatin1String("cursor-halo") ? QStringLiteral("pointer") : QStringLiteral("decoration");
    }

    Q_INVOKABLE QVariantList availableShaderEffects() const
    {
        return m_effects;
    }

    Q_INVOKABLE bool installShaderPack(const QString& url)
    {
        m_lastInstalledUrl = url;
        return !url.contains(QLatin1String("invalid"));
    }

    Q_INVOKABLE void openUserShaderDirectory()
    {
        ++m_openDirCalls;
    }

    Q_INVOKABLE QVariantList shaderEffectUsages(const QString& effectId) const
    {
        if (effectId == QLatin1String("border-neon")) {
            return {QVariantMap{{QStringLiteral("path"), QStringLiteral("window")},
                                {QStringLiteral("label"), QStringLiteral("Windows")}},
                    QVariantMap{{QStringLiteral("path"), QStringLiteral("window.tiled")},
                                {QStringLiteral("label"), QStringLiteral("Tiled windows")}}};
        }
        if (effectId == QLatin1String("cursor-halo")) {
            return {QVariantMap{{QStringLiteral("path"), QStringLiteral("pointer")},
                                {QStringLiteral("label"), QStringLiteral("Pointer")}}};
        }
        return {};
    }

    FakePreviewController* m_preview = nullptr;
    bool m_hasPreview = true;
    QVariantList m_effects;
    QString m_lastInstalledUrl;
    int m_openDirCalls = 0;

Q_SIGNALS:
    void shaderEffectsChanged();
    void shaderProfileChanged(const QString& path);
};

// Deterministic ShaderPresetBridge test double.
class FakeShaderPresetBridge : public QObject
{
    Q_OBJECT

public:
    explicit FakeShaderPresetBridge(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_presets[QStringLiteral("border-neon")].append(Preset{
            QStringLiteral("preset-calm"),
            QStringLiteral("Calm Glow"),
            true,
            QVariantMap{{QStringLiteral("intensity"), 0.25}, {QStringLiteral("radius"), 16}},
        });
    }

    struct Preset
    {
        QString id;
        QString name;
        bool readOnly = false;
        QVariantMap params;
    };

    Q_INVOKABLE QVariantList presetsFor(const QString& packId) const
    {
        QVariantList out;
        for (const Preset& p : m_presets.value(packId)) {
            out.append(QVariantMap{{QStringLiteral("id"), p.id},
                                   {QStringLiteral("name"), p.name},
                                   {QStringLiteral("readOnly"), p.readOnly}});
        }
        return out;
    }

    Q_INVOKABLE QVariantMap presetParams(const QString& packId, const QString& presetId) const
    {
        for (const Preset& p : m_presets.value(packId)) {
            if (p.id == presetId) {
                return p.params;
            }
        }
        return {};
    }

    Q_INVOKABLE QVariantMap effectiveParams(const QString& packId, const QString& presetId,
                                            const QVariantMap& deltas) const
    {
        QVariantMap merged = presetParams(packId, presetId);
        for (auto it = deltas.constBegin(); it != deltas.constEnd(); ++it) {
            merged.insert(it.key(), it.value());
        }
        return merged;
    }

    Q_INVOKABLE bool canUsePresetName(const QString& name) const
    {
        return !name.trimmed().isEmpty();
    }

    Q_INVOKABLE QString savePreset(const QString& packId, const QString& name, const QVariantMap& values)
    {
        if (!canUsePresetName(name)) {
            Q_EMIT presetWriteFailed(QStringLiteral("Preset name cannot be empty."));
            return {};
        }
        const QString id = QStringLiteral("user-preset-%1").arg(++m_nextId);
        m_presets[packId].append(Preset{id, name.trimmed(), false, values});
        Q_EMIT presetsChanged(packId);
        return id;
    }

    Q_INVOKABLE bool updatePreset(const QString& presetId, const QVariantMap& values)
    {
        for (auto it = m_presets.begin(); it != m_presets.end(); ++it) {
            for (Preset& p : it.value()) {
                if (p.id == presetId && !p.readOnly) {
                    p.params = values;
                    Q_EMIT presetsChanged(it.key());
                    return true;
                }
            }
        }
        return false;
    }

    Q_INVOKABLE bool renamePreset(const QString& presetId, const QString& newName)
    {
        if (!canUsePresetName(newName)) {
            return false;
        }
        for (auto it = m_presets.begin(); it != m_presets.end(); ++it) {
            for (Preset& p : it.value()) {
                if (p.id == presetId && !p.readOnly) {
                    p.name = newName.trimmed();
                    Q_EMIT presetsChanged(it.key());
                    return true;
                }
            }
        }
        return false;
    }

    Q_INVOKABLE QString duplicatePreset(const QString& packId, const QString& presetId, const QString& newName)
    {
        return savePreset(packId, newName, presetParams(packId, presetId));
    }

    Q_INVOKABLE bool deletePreset(const QString& presetId)
    {
        for (auto it = m_presets.begin(); it != m_presets.end(); ++it) {
            auto& list = it.value();
            for (int i = 0; i < list.size(); ++i) {
                if (list[i].id == presetId && !list[i].readOnly) {
                    list.removeAt(i);
                    Q_EMIT presetsChanged(it.key());
                    return true;
                }
            }
        }
        return false;
    }

Q_SIGNALS:
    void presetsChanged(const QString& packId);
    void presetWriteFailed(const QString& reason);

private:
    QHash<QString, QList<Preset>> m_presets;
    int m_nextId = 0;
};

// Deterministic ShaderSetStore test double for ShaderSetsPage tests.
class FakeShaderSetStore : public QObject
{
    Q_OBJECT

public:
    explicit FakeShaderSetStore(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_sets = {
            SetRow{QStringLiteral("Midnight Glow"), QStringLiteral("Soft cyan edges with subtle ambient shadows."),
                   QStringList{QStringLiteral("window"), QStringLiteral("osd"), QStringLiteral("pointer")}, 4, true,
                   QDateTime(QDate(2026, 12, 15), QTime(18, 30))},
            SetRow{QStringLiteral("Minimal Crisp"), QStringLiteral("Clean 1px borders for focused coding sessions."),
                   QStringList{QStringLiteral("window"), QStringLiteral("shell")}, 2, false,
                   QDateTime(QDate(2026, 12, 20), QTime(9, 15))},
        };
    }

    struct SetRow
    {
        QString name;
        QString description;
        QStringList coverage;
        int coverageCount = 0;
        bool active = false;
        QDateTime modified;
    };

    Q_INVOKABLE QVariantList availableSets() const
    {
        QVariantList out;
        for (const SetRow& s : m_sets) {
            out.append(QVariantMap{{QStringLiteral("name"), s.name},
                                   {QStringLiteral("description"), s.description},
                                   {QStringLiteral("coverage"), s.coverage},
                                   {QStringLiteral("coverageCount"), s.coverageCount},
                                   {QStringLiteral("active"), s.active},
                                   {QStringLiteral("modified"), s.modified}});
        }
        return out;
    }

    Q_INVOKABLE QString existingSetName(const QString& name) const
    {
        const QString lowered = name.trimmed().toLower();
        for (const SetRow& s : m_sets) {
            if (s.name.toLower() == lowered) {
                return s.name;
            }
        }
        return {};
    }

    Q_INVOKABLE bool applySet(const QString& name)
    {
        bool found = false;
        for (SetRow& s : m_sets) {
            s.active = (s.name == name);
            if (s.active) {
                found = true;
            }
        }
        if (found) {
            Q_EMIT setsChanged();
        }
        return found;
    }

    Q_INVOKABLE bool saveCurrentAsSet(const QString& name, const QString& description, bool overwrite)
    {
        const QString trimmed = name.trimmed();
        if (trimmed.isEmpty()) {
            return false;
        }
        for (SetRow& s : m_sets) {
            if (s.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
                if (!overwrite) {
                    return false;
                }
                s.name = trimmed;
                s.description = description;
                s.modified = QDateTime(QDate(2026, 12, 30), QTime(12, 0));
                Q_EMIT setsChanged();
                return true;
            }
        }
        m_sets.append(SetRow{trimmed, description, QStringList{QStringLiteral("window")}, 1, false,
                             QDateTime(QDate(2026, 12, 30), QTime(12, 0))});
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE bool removeSet(const QString& name)
    {
        for (int i = 0; i < m_sets.size(); ++i) {
            if (m_sets[i].name == name) {
                m_sets.removeAt(i);
                Q_EMIT setsChanged();
                return true;
            }
        }
        return false;
    }

    Q_INVOKABLE bool canUseSetName(const QString& newName, const QString& currentName) const
    {
        const QString trimmed = newName.trimmed();
        if (trimmed.isEmpty()) {
            return false;
        }
        for (const SetRow& s : m_sets) {
            if (s.name.compare(trimmed, Qt::CaseInsensitive) == 0
                && s.name.compare(currentName, Qt::CaseInsensitive) != 0) {
                return false;
            }
        }
        return true;
    }

    Q_INVOKABLE bool updateSet(const QString& oldName, const QString& newName, const QString& description)
    {
        if (!canUseSetName(newName, oldName)) {
            return false;
        }
        for (SetRow& s : m_sets) {
            if (s.name == oldName) {
                s.name = newName.trimmed();
                s.description = description;
                Q_EMIT setsChanged();
                return true;
            }
        }
        return false;
    }

    Q_INVOKABLE bool exportSet(const QString& name, const QString& localPath)
    {
        m_lastExport = name + QLatin1Char(':') + localPath;
        return true;
    }

    Q_INVOKABLE bool importSet(const QString& pathOrUrl)
    {
        m_lastImport = pathOrUrl;
        if (pathOrUrl.contains(QLatin1String("invalid"))) {
            return false;
        }
        m_sets.append(SetRow{QStringLiteral("Imported Theme"), QStringLiteral("Imported from file."),
                             QStringList{QStringLiteral("window")}, 1, false,
                             QDateTime(QDate(2026, 12, 30), QTime(14, 0))});
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE void openSetsDirectory()
    {
        ++m_openDirCalls;
    }

    QList<SetRow> m_sets;
    QString m_lastExport;
    QString m_lastImport;
    int m_openDirCalls = 0;

Q_SIGNALS:
    void setsChanged();
    void toastRequested(const QString& text);
};

class FakeDirtyPart : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool needsSave READ needsSave WRITE setNeedsSave NOTIFY needsSaveChanged)

public:
    explicit FakeDirtyPart(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    bool needsSave() const
    {
        return m_needsSave;
    }

    void setNeedsSave(bool v)
    {
        if (m_needsSave == v) {
            return;
        }
        m_needsSave = v;
        Q_EMIT needsSaveChanged();
    }

Q_SIGNALS:
    void needsSaveChanged();

private:
    bool m_needsSave = false;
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

class TestPlacementShadersBrowserSetsPages : public QObject
{
    Q_OBJECT

private:
    static bool waitReady(QObject* winObj, QQuickWindow*& windowOut, QQuickItem*& pageOut)
    {
        windowOut = qobject_cast<QQuickWindow*>(winObj);
        if (windowOut == nullptr) {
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
        QCoreApplication::setOrganizationName(QStringLiteral("phosphor-works"));
        QCoreApplication::setOrganizationDomain(QStringLiteral("phosphor.works"));
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void init()
    {
        QSettings settings;
        settings.clear();
        settings.sync();
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_everyFileInPagesShadersIsZeroKirigamiAndPureDesign()
    {
        const QString shadersDir = QStringLiteral(P_MODULE_QML_DIR "/pages/shaders");
        QDirIterator it(shadersDir, QStringList{QStringLiteral("*.qml")}, QDir::Files);
        QStringList relFiles;
        while (it.hasNext()) {
            const QString fullPath = it.next();
            const QString fileName = QFileInfo(fullPath).fileName();
            relFiles.append(QStringLiteral("qml/pages/shaders/") + fileName);
        }
        relFiles.sort();

        // Confirm all 6 newly ported Wave 3b files are present alongside the previously ported files.
        const QStringList requiredWave3b{
            QStringLiteral("qml/pages/shaders/ImportDropCard.qml"),
            QStringLiteral("qml/pages/shaders/ShaderBrowserCard.qml"),
            QStringLiteral("qml/pages/shaders/ShaderBrowserDetailDialog.qml"),
            QStringLiteral("qml/pages/shaders/ShaderBrowserPage.qml"),
            QStringLiteral("qml/pages/shaders/ShaderSetCard.qml"),
            QStringLiteral("qml/pages/shaders/ShaderSetsPage.qml"),
        };
        for (const QString& req : requiredWave3b) {
            QVERIFY2(relFiles.contains(req), qPrintable(req));
        }
        QVERIFY2(relFiles.size() >= 19, qPrintable(QString::number(relFiles.size())));

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : relFiles) {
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

    void allBrowserAndSetsWrapperPages_loadCleanlyThroughModuleHarness()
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
            const char* expectedChild;
        };
        const PageCheck pages[] = {
            {"decorations-shaders", "shaderBrowserSearchField"}, {"decorations-sets", "saveSetSection"},
            {"overlays-shaders", "shaderBrowserSearchField"},    {"overlays-sets", "saveSetSection"},
            {"animations-shaders", "shaderBrowserSearchField"},  {"animations-motionsets", "saveSetSection"},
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
            QTRY_VERIFY2(findVisualChild(page, QString::fromLatin1(entry.expectedChild)) != nullptr,
                         entry.expectedChild);
            if (QTest::currentTestFailed()) {
                return;
            }
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void shaderBrowser_filterSearchGroupSortAndDetailDialogWorkflow()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeShaderBrowserBridge fakeBridge;
        FakeShaderPresetBridge fakePresets;
        FakeShaderPresetBridge fakePointerPresets;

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
            createWindowHost(engine, h.qmlSource(QStringLiteral("decorations-shaders")), &proxy, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // 1. All 3 seeded shader cards appear.
        QQuickItem* neonCard = nullptr;
        QQuickItem* shadowCard = nullptr;
        QQuickItem* haloCard = nullptr;
        QTRY_VERIFY((neonCard = findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon"))) != nullptr);
        QTRY_VERIFY((shadowCard = findVisualChild(page, QStringLiteral("shaderBrowserCard_shadow-soft"))) != nullptr);
        QTRY_VERIFY((haloCard = findVisualChild(page, QStringLiteral("shaderBrowserCard_cursor-halo"))) != nullptr);
        QVERIFY(neonCard != nullptr && shadowCard != nullptr && haloCard != nullptr);

        // 2. Search filters down to matching shader, and non-matching shows emptyFilterState + clear action.
        QQuickItem* searchField = findVisualChild(page, QStringLiteral("shaderBrowserSearchField"));
        QVERIFY(searchField != nullptr);
        // Ctrl+F goes to the search field and selects its text.
        searchField->setProperty("text", QStringLiteral("halo"));
        window->contentItem()->forceActiveFocus();
        QVERIFY(!searchField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(searchField->hasActiveFocus());
        QCOMPARE(searchField->property("selectedText").toString(), QStringLiteral("halo"));
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon")) == nullptr);
        QVERIFY(findVisualChild(page, QStringLiteral("shaderBrowserCard_cursor-halo")) != nullptr);

        searchField->setProperty("text", QStringLiteral("nonexistent-xyz"));
        QQuickItem* emptyFilter = findVisualChild(page, QStringLiteral("emptyFilterState"));
        QVERIFY(emptyFilter != nullptr);
        QTRY_VERIFY(emptyFilter->isVisible());

        QQuickItem* clearBtn = findVisualChild(page, QStringLiteral("clearFilterEmptyStateButton"));
        QVERIFY(clearBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(clearBtn, "clicked"));
        QTRY_VERIFY(!emptyFilter->isVisible());
        QTRY_VERIFY((neonCard = findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon"))) != nullptr);

        // 3. Filter popup toggles user-installed visibility and resets cleanly.
        QQuickItem* filterBtn = findVisualChild(page, QStringLiteral("shaderBrowserFilterButton"));
        QVERIFY(filterBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(filterBtn, "clicked"));
        QObject* filterPopup = findObjectChild(page, QStringLiteral("shaderBrowserFilterPopup"));
        QVERIFY(filterPopup != nullptr);
        QTRY_VERIFY(filterPopup->property("opened").toBool());

        QQuickItem* filterContent = filterPopup->property("contentItem").value<QQuickItem*>();
        QVERIFY(filterContent != nullptr);

        QQuickItem* userCheck = findVisualChild(filterContent, QStringLiteral("filterOption_src:user"));
        QVERIFY(userCheck != nullptr);
        userCheck->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(userCheck, "toggled"));
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("shaderBrowserCard_cursor-halo")) == nullptr);

        QQuickItem* resetFilterBtn = findVisualChild(filterContent, QStringLiteral("resetShaderFiltersButton"));
        QVERIFY(resetFilterBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(resetFilterBtn, "clicked"));
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("shaderBrowserCard_cursor-halo")) != nullptr);

        // 4. Group & Sort controls change grouping and sort direction without warnings.
        QQuickItem* groupCombo = findVisualChild(page, QStringLiteral("shaderBrowserGroupCombo"));
        QQuickItem* sortCombo = findVisualChild(page, QStringLiteral("shaderBrowserSortCombo"));
        QQuickItem* sortDirBtn = findVisualChild(page, QStringLiteral("shaderBrowserSortDirButton"));
        QVERIFY(groupCombo != nullptr && sortCombo != nullptr && sortDirBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(groupCombo, "activated", Q_ARG(int, 1)));
        QVERIFY(QMetaObject::invokeMethod(sortCombo, "activated", Q_ARG(int, 1)));
        QVERIFY(QMetaObject::invokeMethod(sortDirBtn, "clicked"));
        QCOMPARE(page->property("sortAscending").toBool(), false);
        QVERIFY(QMetaObject::invokeMethod(groupCombo, "activated", Q_ARG(int, 0)));

        // 5. Open Folder and ImportDropCard result banner work cleanly.
        QQuickItem* openFolderBtn = findVisualChild(page, QStringLiteral("openFolderButton"));
        QVERIFY(openFolderBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(openFolderBtn, "clicked"));
        QCOMPARE(fakeBridge.m_openDirCalls, 1);

        QQuickItem* importCard = findVisualChild(page, QStringLiteral("userShadersImportCard"));
        QVERIFY(importCard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(importCard, "showResult", Q_ARG(QVariant, true),
                                          Q_ARG(QVariant, QStringLiteral("file:///tmp/My%20Pack/"))));
        QQuickItem* resultBanner = findVisualChild(importCard, QStringLiteral("importResultBanner"));
        QVERIFY(resultBanner != nullptr);
        QTRY_VERIFY(resultBanner->isVisible());
        QVERIFY(resultBanner->property("text").toString().contains(QLatin1String("My Pack")));

        // 6. Click Neon Border card -> ShaderBrowserDetailDialog opens with PlacementShaderParamsEditor + PresetRow.
        QTRY_VERIFY((neonCard = findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon"))) != nullptr);
        neonCard->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(neonCard, "clicked"));

        QObject* detailDialog = findObjectChild(page, QStringLiteral("shaderBrowserDetailDialog"));
        QVERIFY(detailDialog != nullptr);
        QTRY_VERIFY(detailDialog->property("opened").toBool());

        QQuickItem* detailCard = detailDialog->property("contentItem").value<QQuickItem*>();
        QVERIFY(detailCard != nullptr);
        QQuickItem* paramsEditor = nullptr;
        QQuickItem* presetRow = nullptr;
        QTRY_VERIFY((paramsEditor = findVisualChild(detailCard, QStringLiteral("detailParamsEditor"))) != nullptr);
        QTRY_VERIFY((presetRow = findVisualChild(detailCard, QStringLiteral("detailPresetRow"))) != nullptr);
        QVERIFY(paramsEditor != nullptr && presetRow != nullptr);
        // The dialog is narrow, so its rows have more room for the names than those of the other editors.
        QCOMPARE(paramsEditor->property("reservesReset").toBool(), true);
        QCOMPARE(paramsEditor->property("trackWidth").toReal(), 130.0);

        // Select the bundled Calm Glow preset in PresetRow and verify liveParams + preset override reset.
        QQuickItem* presetCombo = findVisualChild(presetRow, QStringLiteral("presetPickerCombo"));
        QVERIFY(presetCombo != nullptr);
        QTRY_VERIFY(presetCombo->property("count").toInt() >= 2);
        QVERIFY(QMetaObject::invokeMethod(presetCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(detailDialog->property("_browsePresetId").toString(), QStringLiteral("preset-calm"));
        QTRY_COMPARE(detailDialog->property("_liveParams").toMap().value(QStringLiteral("radius")).toInt(), 16);
        QCOMPARE(paramsEditor->property("hasPreset").toBool(), true);
        QVERIFY(detailDialog->property("_presetOverrides").toMap().isEmpty());

        // Mutating a parameter marks it overridden relative to the preset; resetting reverts to preset value (16).
        QVERIFY(QMetaObject::invokeMethod(paramsEditor, "valueChanged", Q_ARG(QString, QStringLiteral("border-neon")),
                                          Q_ARG(QString, QStringLiteral("radius")), Q_ARG(QVariant, 20)));
        QTRY_COMPARE(detailDialog->property("_liveParams").toMap().value(QStringLiteral("radius")).toInt(), 20);
        QCOMPARE(detailDialog->property("_presetOverrides").toMap().value(QStringLiteral("radius")).toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(paramsEditor, "paramResetRequested",
                                          Q_ARG(QString, QStringLiteral("border-neon")),
                                          Q_ARG(QString, QStringLiteral("radius"))));
        QTRY_COMPARE(detailDialog->property("_liveParams").toMap().value(QStringLiteral("radius")).toInt(), 16);
        QVERIFY(detailDialog->property("_presetOverrides").toMap().isEmpty());

        // The preset does not name this parameter, so a new preset saves it only after a change. Its range is small, so
        // one step is 0.00005. The noise of a calculation is no change.
        const QString spread = QStringLiteral("spread");
        for (const auto& [value, isChange] : {std::pair(0.30005, true), std::pair(0.1 + 0.2, false)}) {
            QVERIFY(QMetaObject::invokeMethod(paramsEditor, "valueChanged",
                                              Q_ARG(QString, QStringLiteral("border-neon")), Q_ARG(QString, spread),
                                              Q_ARG(QVariant, value)));
            QCOMPARE(detailDialog->property("_liveParams").toMap().value(spread).toDouble(), value);
            QCOMPARE(detailDialog->property("_presetOverrides").toMap().contains(spread), isChange);
            QCOMPARE(detailDialog->property("_presetSaveValues").toMap().contains(spread), isChange);
        }

        // Close dialog and verify focus restores back to the card.
        QVERIFY(QMetaObject::invokeMethod(detailDialog, "close"));
        QTRY_VERIFY(!detailDialog->property("opened").toBool());
        QTRY_VERIFY(neonCard->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// The details have their full width when the window has the room, and else they keep the margins of the window.
    void shaderBrowser_theDetailsFitTheWindow_data()
    {
        QTest::addColumn<int>("windowWidth");
        QTest::addColumn<bool>("hasPreview");
        QTest::addColumn<double>("width");
        QTest::newRow("the usual window") << 1040 << true << 980.0;
        QTest::newRow("a smaller window") << 1000 << true << 952.0;
        QTest::newRow("no preview") << 1040 << false << 620.0;
    }

    void shaderBrowser_theDetailsFitTheWindow()
    {
        QFETCH(int, windowWidth);
        QFETCH(bool, hasPreview);
        QFETCH(double, width);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        FakeShaderBrowserBridge bridge;
        bridge.setHasPreview(hasPreview);
        FakeShaderPresetBridge presets;
        FakeShaderPresetBridge pointerPresets;
        ProxyPageController proxy(
            QVariantMap{{QStringLiteral("shaders"), QVariant::fromValue<QObject*>(&bridge)},
                        {QStringLiteral("presets"), QVariant::fromValue<QObject*>(&presets)},
                        {QStringLiteral("pointerPresets"), QVariant::fromValue<QObject*>(&pointerPresets)}});
        QQmlEngine engine;
        const std::unique_ptr<QObject> host =
            createWindowHost(engine, h.qmlSource(QStringLiteral("decorations-shaders")), &proxy, &h.app);
        QVERIFY(host != nullptr);
        host->setProperty("width", windowWidth);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(host.get(), window, page));
        QQuickItem* card = nullptr;
        QTRY_VERIFY((card = findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(card, "clicked"));
        QObject* const dialog = findObjectChild(page, QStringLiteral("shaderBrowserDetailDialog"));
        QVERIFY(dialog != nullptr);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(dialog->property("width").toDouble(), width);
    }

    void shaderSetsPage_createReplaceApplyEditDeleteAndImportWorkflow()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeShaderSetStore fakeStore;
        FakeDirtyPart fakeDirty;
        fakeDirty.setNeedsSave(true);

        QVariantMap parts;
        parts.insert(QStringLiteral("sets"), QVariant::fromValue<QObject*>(&fakeStore));
        parts.insert(QStringLiteral("dirty"), QVariant::fromValue<QObject*>(&fakeDirty));
        ProxyPageController proxy(parts);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("decorations-sets")), &proxy, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // 1. Seeded sets appear; active set shows Active chip and hides Apply button.
        QQuickItem* midnightCard = nullptr;
        QQuickItem* minimalCard = nullptr;
        QTRY_VERIFY((midnightCard = findVisualChild(page, QStringLiteral("shaderSetCard_Midnight Glow"))) != nullptr);
        QTRY_VERIFY((minimalCard = findVisualChild(page, QStringLiteral("shaderSetCard_Minimal Crisp"))) != nullptr);

        QQuickItem* activeChip = findVisualChild(midnightCard, QStringLiteral("setActiveChip"));
        QQuickItem* activeApplyBtn = findVisualChild(midnightCard, QStringLiteral("applySetButton"));
        QVERIFY(activeChip != nullptr && activeApplyBtn != nullptr);
        QVERIFY(activeChip->isVisible());
        QVERIFY(!activeApplyBtn->isVisible());

        QQuickItem* countLabel = findVisualChild(page, QStringLiteral("savedSetsCountLabel"));
        QVERIFY(countLabel != nullptr);
        QCOMPARE(countLabel->property("text").toString(), QStringLiteral("2 sets"));
        QVERIFY(!countLabel->property("text").toString().contains(QLatin1String("%n")));

        // 2. Expand Save section, verify unsaved-changes notice, create a new set.
        QQuickItem* saveToggle = findVisualChild(page, QStringLiteral("saveSectionToggleButton"));
        QVERIFY(saveToggle != nullptr);
        QVERIFY(QMetaObject::invokeMethod(saveToggle, "clicked"));

        QQuickItem* unsavedNotice = findVisualChild(page, QStringLiteral("unsavedChangesCaptureNotice"));
        QVERIFY(unsavedNotice != nullptr);
        QTRY_VERIFY(unsavedNotice->isVisible());

        QQuickItem* nameField = findVisualChild(page, QStringLiteral("saveSetNameField"));
        QQuickItem* descField = findVisualChild(page, QStringLiteral("saveSetDescField"));
        QQuickItem* saveBtn = findVisualChild(page, QStringLiteral("saveSetButton"));
        QVERIFY(nameField != nullptr && descField != nullptr && saveBtn != nullptr);

        nameField->setProperty("text", QStringLiteral("Evening Focus"));
        descField->setProperty("text", QStringLiteral("Warm evening accents."));
        QTRY_VERIFY(saveBtn->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(saveBtn, "clicked"));

        QTRY_COMPARE(fakeStore.m_sets.size(), 3);
        QTRY_COMPARE(countLabel->property("text").toString(), QStringLiteral("3 sets"));
        QCOMPARE(nameField->property("text").toString(), QString());

        // 3. Re-saving an existing name opens replace confirmation modal; confirming overwrites it.
        nameField->setProperty("text", QStringLiteral("Evening Focus"));
        descField->setProperty("text", QStringLiteral("Updated warm accents."));
        QVERIFY(QMetaObject::invokeMethod(saveBtn, "clicked"));

        QObject* replacePopup = findObjectChild(page, QStringLiteral("replaceSetConfirmPopup"));
        QVERIFY(replacePopup != nullptr);
        QTRY_VERIFY(replacePopup->property("opened").toBool());
        QQuickItem* replaceCard = replacePopup->property("contentItem").value<QQuickItem*>();
        QVERIFY(replaceCard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(replaceCard, "accepted"));
        QTRY_VERIFY(!replacePopup->property("opened").toBool());
        QCOMPARE(fakeStore.m_sets.last().description, QStringLiteral("Updated warm accents."));

        // 4. Apply an inactive set via confirmation modal.
        QTRY_VERIFY((minimalCard = findVisualChild(page, QStringLiteral("shaderSetCard_Minimal Crisp"))) != nullptr);
        QQuickItem* applyBtn = findVisualChild(minimalCard, QStringLiteral("applySetButton"));
        QVERIFY(applyBtn != nullptr && applyBtn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(applyBtn, "clicked"));

        QObject* applyPopup = findObjectChild(minimalCard, QStringLiteral("applySetConfirmPopup"));
        QVERIFY(applyPopup != nullptr);
        QTRY_VERIFY(applyPopup->property("opened").toBool());
        QQuickItem* applyCard = applyPopup->property("contentItem").value<QQuickItem*>();
        QVERIFY(applyCard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(applyCard, "accepted"));
        QTRY_VERIFY(!applyPopup->property("opened").toBool());

        // Minimal Crisp is now active.
        QTRY_VERIFY((minimalCard = findVisualChild(page, QStringLiteral("shaderSetCard_Minimal Crisp"))) != nullptr);
        QQuickItem* nowActiveChip = findVisualChild(minimalCard, QStringLiteral("setActiveChip"));
        QVERIFY(nowActiveChip != nullptr && nowActiveChip->isVisible());

        // 5. Edit Evening Focus: verify seeded fields, collision disables Save, rename + update description, focus
        // restores.
        QQuickItem* eveningCard = nullptr;
        QTRY_VERIFY((eveningCard = findVisualChild(page, QStringLiteral("shaderSetCard_Evening Focus"))) != nullptr);
        QQuickItem* editBtn = findVisualChild(eveningCard, QStringLiteral("editSetButton"));
        QVERIFY(editBtn != nullptr);
        editBtn->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(editBtn, "clicked"));

        QObject* editPopup = findObjectChild(eveningCard, QStringLiteral("editSetPopup"));
        QVERIFY(editPopup != nullptr);
        QTRY_VERIFY(editPopup->property("opened").toBool());
        QQuickItem* editCard = editPopup->property("contentItem").value<QQuickItem*>();
        QVERIFY(editCard != nullptr);
        QQuickItem* editNameField = findVisualChild(editCard, QStringLiteral("editSetNameField"));
        QQuickItem* editDescField = findVisualChild(editCard, QStringLiteral("editSetDescField"));
        QVERIFY(editNameField != nullptr && editDescField != nullptr);
        QCOMPARE(editNameField->property("text").toString(), QStringLiteral("Evening Focus"));
        QCOMPARE(editDescField->property("text").toString(), QStringLiteral("Updated warm accents."));
        QCOMPARE(editCard->property("acceptEnabled").toBool(), true);

        // Colliding with another set's name disables acceptEnabled.
        editNameField->setProperty("text", QStringLiteral("Minimal Crisp"));
        QTRY_COMPARE(editCard->property("acceptEnabled").toBool(), false);

        // Cancelling restores focus back to the edit button without mutating the set.
        QVERIFY(QMetaObject::invokeMethod(editCard, "rejected"));
        QTRY_VERIFY(!editPopup->property("opened").toBool());
        QTRY_VERIFY(editBtn->hasActiveFocus());
        QCOMPARE(fakeStore.m_sets.last().name, QStringLiteral("Evening Focus"));

        // Re-open, rename to a valid unique name + updated description, and accept.
        QVERIFY(QMetaObject::invokeMethod(editBtn, "clicked"));
        QTRY_VERIFY(editPopup->property("opened").toBool());
        editNameField->setProperty("text", QStringLiteral("Evening Amber"));
        editDescField->setProperty("text", QStringLiteral("Amber glow palette."));
        QTRY_COMPARE(editCard->property("acceptEnabled").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(editCard, "accepted"));
        QTRY_VERIFY(!editPopup->property("opened").toBool());

        QQuickItem* renamedCard = nullptr;
        QTRY_VERIFY((renamedCard = findVisualChild(page, QStringLiteral("shaderSetCard_Evening Amber"))) != nullptr);
        QCOMPARE(fakeStore.m_sets.last().name, QStringLiteral("Evening Amber"));
        QCOMPARE(fakeStore.m_sets.last().description, QStringLiteral("Amber glow palette."));

        // 6. Delete Evening Amber via confirmation modal.
        QQuickItem* delBtn = findVisualChild(renamedCard, QStringLiteral("deleteSetButton"));
        QVERIFY(delBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));

        QObject* delPopup = findObjectChild(renamedCard, QStringLiteral("deleteSetConfirmPopup"));
        QVERIFY(delPopup != nullptr);
        QTRY_VERIFY(delPopup->property("opened").toBool());
        QQuickItem* delCard = delPopup->property("contentItem").value<QQuickItem*>();
        QVERIFY(delCard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delCard, "accepted"));
        QTRY_COMPARE(fakeStore.m_sets.size(), 2);

        // 7. Import drop card shows result banner cleanly.
        QQuickItem* importCard = findVisualChild(page, QStringLiteral("importSetCard"));
        QVERIFY(importCard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(importCard, "showResult", Q_ARG(QVariant, true),
                                          Q_ARG(QVariant, QStringLiteral("file:///tmp/studio-set.json"))));
        QQuickItem* banner = findVisualChild(importCard, QStringLiteral("importResultBanner"));
        QVERIFY(banner != nullptr);
        QTRY_VERIFY(banner->isVisible());
        QVERIFY(banner->property("text").toString().contains(QLatin1String("studio-set.json")));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeShaderBrowserBridge fakeBrowserBridge;
        FakeShaderPresetBridge fakePresets;
        FakeShaderPresetBridge fakePointerPresets;
        FakeShaderSetStore fakeSetStore;
        FakeDirtyPart fakeDirty;
        fakeDirty.setNeedsSave(true);

        QVariantMap browserParts;
        browserParts.insert(QStringLiteral("shaders"), QVariant::fromValue<QObject*>(&fakeBrowserBridge));
        browserParts.insert(QStringLiteral("presets"), QVariant::fromValue<QObject*>(&fakePresets));
        browserParts.insert(QStringLiteral("pointerPresets"), QVariant::fromValue<QObject*>(&fakePointerPresets));
        ProxyPageController browserProxy(browserParts);

        QVariantMap setsParts;
        setsParts.insert(QStringLiteral("sets"), QVariant::fromValue<QObject*>(&fakeSetStore));
        setsParts.insert(QStringLiteral("dirty"), QVariant::fromValue<QObject*>(&fakeDirty));
        ProxyPageController setsProxy(setsParts);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W3B_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto captureShot = [&](const QString& pageId, QObject* proxy, bool dark, const QString& fileName,
                                     const std::function<bool(QQuickItem*)>& prepare) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(pageId), proxy, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));

            if (prepare) {
                QVERIFY2(prepare(page), qPrintable(fileName));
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

        // 1-2. ShaderBrowserPage (dark + light)
        const auto prepBrowser = [](QQuickItem* page) -> bool {
            return QTest::qWaitFor([&]() {
                return findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon")) != nullptr;
            });
        };
        captureShot(QStringLiteral("decorations-shaders"), &browserProxy, true,
                    QStringLiteral("shader-browser-dark.png"), prepBrowser);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureShot(QStringLiteral("decorations-shaders"), &browserProxy, false,
                    QStringLiteral("shader-browser-light.png"), prepBrowser);
        if (QTest::currentTestFailed()) {
            return;
        }

        // 3-4. ShaderSetsPage (dark + light)
        const auto prepSets = [](QQuickItem* page) -> bool {
            return QTest::qWaitFor([&]() {
                return findVisualChild(page, QStringLiteral("shaderSetCard_Midnight Glow")) != nullptr;
            });
        };
        captureShot(QStringLiteral("decorations-sets"), &setsProxy, true, QStringLiteral("shader-sets-dark.png"),
                    prepSets);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureShot(QStringLiteral("decorations-sets"), &setsProxy, false, QStringLiteral("shader-sets-light.png"),
                    prepSets);
        if (QTest::currentTestFailed()) {
            return;
        }

        // 5-6. ShaderBrowserDetailDialog open (dark + light)
        const auto prepDetail = [](QQuickItem* page) -> bool {
            QQuickItem* card = nullptr;
            if (!QTest::qWaitFor([&]() {
                    card = findVisualChild(page, QStringLiteral("shaderBrowserCard_border-neon"));
                    return card != nullptr;
                })) {
                return false;
            }
            if (!QMetaObject::invokeMethod(card, "clicked")) {
                return false;
            }
            QObject* dlg = findObjectChild(page, QStringLiteral("shaderBrowserDetailDialog"));
            if (dlg == nullptr) {
                return false;
            }
            if (!QTest::qWaitFor([&]() {
                    return dlg->property("opened").toBool();
                })) {
                return false;
            }
            QQuickItem* detailCard = dlg->property("contentItem").value<QQuickItem*>();
            if (detailCard == nullptr) {
                return false;
            }
            return QTest::qWaitFor([&]() {
                return findVisualChild(detailCard, QStringLiteral("detailParamsEditor")) != nullptr;
            });
        };
        captureShot(QStringLiteral("decorations-shaders"), &browserProxy, true,
                    QStringLiteral("shader-detail-dark.png"), prepDetail);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureShot(QStringLiteral("decorations-shaders"), &browserProxy, false,
                    QStringLiteral("shader-detail-light.png"), prepDetail);
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementShadersBrowserSetsPages)
#include "test_placement_shaders_browser_sets_pages.moc"
