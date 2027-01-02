// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The Library page of `placement.so`: the tabs of the packs, the curves and the
// sets, the dialog of a pack, and the addresses inside the page. The page runs
// with the real controllers, and with test doubles for the lists that a test
// must know. LIBRARY_SHOT_DIR gets a picture of each state, dark and light.

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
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
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/LibraryHostWindow.qml")));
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

} // namespace

// Lightweight preview controller double for the live
// preview checks in software offscreen rendering.
class FakePreviewController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int previewRevision READ previewRevision NOTIFY previewRevisionChanged)
    Q_PROPERTY(bool audioVisualizerEnabled READ audioVisualizerEnabled CONSTANT)
    Q_PROPERTY(QVariantList audioSpectrum READ audioSpectrum CONSTANT)
    Q_PROPERTY(int decorationReloadGeneration READ previewRevision NOTIFY previewRevisionChanged)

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

    Q_INVOKABLE double previewOuterPadding(const QString& packId, const QVariantMap& params) const
    {
        Q_UNUSED(packId);
        Q_UNUSED(params);
        return 0;
    }

    Q_INVOKABLE void resetPointer(QQuickItem* item)
    {
        Q_UNUSED(item);
    }

    Q_INVOKABLE bool configurePreviewItem(QQuickItem* item, const QString& packId, const QVariantMap& params)
    {
        Q_UNUSED(item);
        Q_UNUSED(packId);
        Q_UNUSED(params);
        return false;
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

// A page controller of one kind of packs, with three packs and two curves.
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

    Q_INVOKABLE QVariantList userPresets() const
    {
        return m_curves;
    }

    Q_INVOKABLE bool removeUserPreset(const QString& name)
    {
        const qsizetype before = m_curves.size();
        m_curves.removeIf([&name](const QVariant& curve) {
            return curve.toMap().value(QStringLiteral("name")).toString() == name;
        });
        if (m_curves.size() == before) {
            return false;
        }
        Q_EMIT userPresetsChanged();
        return true;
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
    QVariantList m_curves{
        QVariantMap{{QStringLiteral("name"), QStringLiteral("Slow start")},
                    {QStringLiteral("curve"), QStringLiteral("0.62,0.05,0.21,1.00")}},
        QVariantMap{{QStringLiteral("name"), QStringLiteral("Hop")},
                    {QStringLiteral("curve"), QStringLiteral("spring:15.00,0.75")}},
    };

Q_SIGNALS:
    void shaderEffectsChanged();
    void userPresetsChanged();
    void shaderProfileChanged(const QString& path);
};

// The delete of a pack. The test chooses the question and the result.
class FakePackRemoval : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE QString question(QObject* bridge, const QVariantMap& effect)
    {
        m_bridge = bridge;
        m_asked.append(effect.value(QStringLiteral("id")).toString());
        return m_question;
    }

    Q_INVOKABLE bool remove(QObject* bridge, const QVariantMap& effect)
    {
        m_bridge = bridge;
        m_removed.append(effect.value(QStringLiteral("id")).toString());
        if (m_succeeds && m_rescan) {
            m_rescan();
        }
        return m_succeeds;
    }

    QObject* m_bridge = nullptr;
    QString m_question = QStringLiteral("The pack goes to the trash. Pointer goes on with “None”.");
    bool m_succeeds = true;
    /// The real delete reads the pack folders again before it returns.
    std::function<void()> m_rescan;
    QStringList m_asked;
    QStringList m_removed;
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

// The sets of the page, as LibrarySets gives them.
class FakeLibrarySets : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    struct Set
    {
        QString id;
        QString name;
        bool active = false;
        bool animations = true;
        int surfaces = 0;
        int overlays = 0;
    };

    Q_INVOKABLE QVariantList availableSets() const
    {
        QVariantList rows;
        for (const Set& set : m_sets) {
            rows.append(QVariantMap{{QStringLiteral("id"), set.id},
                                    {QStringLiteral("name"), set.name},
                                    {QStringLiteral("active"), set.active},
                                    {QStringLiteral("animations"), set.animations},
                                    {QStringLiteral("surfaces"), set.surfaces},
                                    {QStringLiteral("overlays"), set.overlays}});
        }
        return rows;
    }

    Q_INVOKABLE bool applySet(const QString& id)
    {
        for (Set& set : m_sets) {
            set.active = set.id == id;
        }
        m_applied.append(id);
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE QString existingSetName(const QString& name) const
    {
        for (const Set& set : m_sets) {
            if (set.name.compare(name, Qt::CaseInsensitive) == 0) {
                return set.name;
            }
        }
        return {};
    }

    Q_INVOKABLE bool saveCurrentAsSet(const QString& name, bool overwrite)
    {
        m_saved.append(name + (overwrite ? QStringLiteral(" (replace)") : QString()));
        if (!overwrite) {
            m_sets.append(Set{QStringLiteral("sets/") + name, name, true, true, 1, 1});
        }
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE bool removeSet(const QString& id)
    {
        m_sets.removeIf([&id](const Set& set) {
            return set.id == id;
        });
        // The signal of a set with one part comes in the next turn, as from LibrarySets.
        if (!id.startsWith(QLatin1String("sets/"))) {
            QMetaObject::invokeMethod(this, &FakeLibrarySets::setsChanged, Qt::QueuedConnection);
            return true;
        }
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE bool canRenameSet(const QString& id, const QString& name) const
    {
        return !name.isEmpty() && std::ranges::none_of(m_sets, [&](const Set& set) {
            return set.id != id && set.name == name;
        });
    }

    Q_INVOKABLE bool renameSet(const QString& id, const QString& name)
    {
        for (Set& set : m_sets) {
            if (set.id == id) {
                set.name = name;
            }
        }
        Q_EMIT setsChanged();
        return true;
    }

    Q_INVOKABLE bool exportSet(const QString&, const QString&)
    {
        return true;
    }

    Q_INVOKABLE bool importSet(const QString& url)
    {
        m_imported.append(url);
        return true;
    }

    QList<Set> m_sets{
        {QStringLiteral("sets/evening"), QStringLiteral("Evening"), true, true, 3, 1},
        {QStringLiteral("decorations/focus"), QStringLiteral("Focus"), false, false, 1, 0},
        {QStringLiteral("sets/plain"), QStringLiteral("Plain"), false, true, 0, 0},
    };
    QStringList m_applied;
    QStringList m_saved;
    QStringList m_imported;

Q_SIGNALS:
    void setsChanged();
    void toastRequested(const QString& text);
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

// The page in a window, with the doubles as its parts.
struct LibraryWindow
{
    ModuleHarness harness;
    FakeShaderBrowserBridge packs;
    FakeShaderPresetBridge presets;
    FakeShaderPresetBridge pointerPresets;
    FakeLibrarySets sets;
    FakePackRemoval removal;
    std::unique_ptr<ProxyPageController> controller;
    QStringList warnings;
    QQmlEngine engine;
    std::unique_ptr<QObject> host;
    QQuickWindow* window = nullptr;
    QQuickItem* page = nullptr;

    explicit LibraryWindow(bool dark = true)
    {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError>& list) {
            for (const QQmlError& error : list) {
                warnings.append(error.toString());
            }
        });
        const auto object = [](QObject* part) {
            return QVariant::fromValue(part);
        };
        controller = std::make_unique<ProxyPageController>(
            QVariantMap{{QStringLiteral("animations"), object(&packs)},
                        {QStringLiteral("decorations"), object(&packs)},
                        {QStringLiteral("overlays"), object(&packs)},
                        {QStringLiteral("sets"), object(&sets)},
                        {QStringLiteral("packRemoval"), object(&removal)},
                        {QStringLiteral("animationPresets"), object(&presets)},
                        {QStringLiteral("surfacePresets"), object(&presets)},
                        {QStringLiteral("pointerPresets"), object(&pointerPresets)},
                        {QStringLiteral("overlayPresets"), object(&presets)}});
        host = createWindowHost(engine, harness.qmlSource(QStringLiteral("library")), controller.get(), &harness.app,
                                dark);
        window = qobject_cast<QQuickWindow*>(host.get());
    }

    [[nodiscard]] bool load()
    {
        if (!harness.loaded || window == nullptr || !QTest::qWaitForWindowExposed(window)) {
            return false;
        }
        const bool loaded = QTest::qWaitFor([this] {
            page = host->property("loadedItem").value<QQuickItem*>();
            return page != nullptr && page->width() > 0;
        });
        window->requestActivate();
        return loaded && QTest::qWaitForWindowActive(window);
    }

    QQuickItem* item(const char* name, QQuickItem* from = nullptr) const
    {
        return findVisualChild(from ? from : page, QString::fromLatin1(name));
    }

    QObject* popup(const char* name) const
    {
        return page->findChild<QObject*>(QString::fromLatin1(name));
    }

    static QQuickItem* card(const QObject* popup)
    {
        return popup->property("contentItem").value<QQuickItem*>();
    }

    /// Open the tab @p id and return its content.
    QQuickItem* openTab(const QString& id, const char* content)
    {
        bool opened = false;
        QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, opened), Q_ARG(QString, id));
        QQuickItem* const tab = item(content);
        return tab && QTest::qWaitFor([tab] {
                   return tab->isVisible() && tab->height() > 0;
               })
            ? tab
            : nullptr;
    }

    static bool click(QObject* button)
    {
        return button != nullptr && QMetaObject::invokeMethod(button, "clicked");
    }

    /// The names of the packs that show, in their order.
    static QStringList packsIn(QQuickItem* tab)
    {
        QStringList names;
        collect(tab, &names);
        return names;
    }

private:
    static void collect(QQuickItem* node, QStringList* names)
    {
        if (node->isVisible() && node->objectName().startsWith(QLatin1String("libraryPackCard_"))) {
            names->append(node->objectName().section(QLatin1Char('_'), 1));
        }
        for (QQuickItem* child : node->childItems()) {
            collect(child, names);
        }
    }
};

class TestPlacementLibraryPage : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_data;

    static bool writeFile(const QString& path, const QByteArray& text)
    {
        QFile file(path);
        return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
            && file.write(text) == text.size();
    }

    /// Write the overlay pack "aurora" of the user, with @p name.
    static bool writeOverlayPack(const QByteArray& name)
    {
        const QString pack = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + PhosphorEngineRuntime::ConfigDefaults::userOverlayShadersSubdir() + QStringLiteral("/aurora/");
        return writeFile(pack + QStringLiteral("effect.frag"), "void main() {}\n")
            && writeFile(pack + QStringLiteral("metadata.json"),
                         R"({"id": "aurora", "name": ")" + name + R"(", "fragmentShader": "effect.frag"})");
    }

    /// The registry of the overlays makes the id of a pack from the id in its file.
    static QString overlayPackId(const ModuleHarness& h)
    {
        QVariantList packs;
        QMetaObject::invokeMethod(
            h.parts(QStringLiteral("library")).value(QStringLiteral("overlays")).value<QObject*>(),
            "availableShaderEffects", Q_RETURN_ARG(QVariantList, packs));
        for (const QVariant& pack : std::as_const(packs)) {
            if (pack.toMap().value(QStringLiteral("name")).toString() == QLatin1String("Aurora")) {
                return pack.toMap().value(QStringLiteral("id")).toString();
            }
        }
        return {};
    }

    static void verifyAnchorsReveal(QQuickItem* page, const QStringList& anchors)
    {
        QQuickItem* scroller = findSettingsFlickable(page);
        QVERIFY2(scroller != nullptr, "Expected SettingsFlickable inside page");
        for (const QString& anchor : anchors) {
            QTRY_VERIFY2(scroller->property("_searchAnchors").toMap().contains(anchor),
                         qPrintable(QStringLiteral("Missing search anchor: ") + anchor));
            QVERIFY2(QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QVariant, QVariant(anchor))),
                     qPrintable(anchor));
            QCOMPARE(scroller->property("_pendingRevealAnchor").toString(), QString());
        }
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
        // Each test has its own sets and packs, never those of the user.
        m_data = std::make_unique<QTemporaryDir>();
        QVERIFY(m_data->isValid());
        QVERIFY(qputenv("XDG_DATA_HOME", m_data->path().toUtf8()));
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_useTheDesignOnly()
    {
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));
        int checked = 0;
        for (const QString& folder : {QStringLiteral("shaders"), QStringLiteral("library")}) {
            QDirIterator it(QStringLiteral(P_MODULE_QML_DIR "/pages/") + folder, {QStringLiteral("*.qml")},
                            QDir::Files);
            while (it.hasNext()) {
                const QString rel = QStringLiteral("qml/pages/%1/%2").arg(folder, QFileInfo(it.next()).fileName());
                const QString src = PlacementTest::readModuleFile(rel);
                QVERIFY2(!src.isEmpty(), qPrintable(rel));
                for (const char* word :
                     {"org.kde.kirigami", "Kirigami.", "Phosphor.Components", "PhosphorMotionAnimation"}) {
                    QVERIFY2(!src.contains(QLatin1String(word)), qPrintable(rel));
                }
                QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
                const auto match = unannotatedTypedFnRe.match(PlacementTest::stripComments(src));
                QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
                ++checked;
            }
        }
        QVERIFY2(checked >= 15, qPrintable(QString::number(checked)));
    }

    /// Each address inside the page opens its tab, with the real controllers.
    void theAddressesOpenTheirTabs()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* const controller = h.controller(QStringLiteral("library"));
        QVERIFY(controller != nullptr);
        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&warnings](const QList<QQmlError>& list) {
            for (const QQmlError& error : list) {
                warnings.append(error.toString());
            }
        });
        const std::unique_ptr<QObject> host =
            createWindowHost(engine, h.qmlSource(QStringLiteral("library")), controller, &h.app);
        QVERIFY(host != nullptr);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = host->property("loadedItem").value<QQuickItem*>()) != nullptr);
        QTRY_VERIFY(page->height() > 0);
        QQuickItem* slot = nullptr;
        QTRY_VERIFY((slot = findVisualChild(page, QStringLiteral("libraryTabSlot"))) != nullptr);
        QTRY_COMPARE(slot->property("currentTabId").toString(), QStringLiteral("effects"));
        const QList<QPair<QString, QString>> tabs{
            {QStringLiteral("curves"), QStringLiteral("curves")},
            {QStringLiteral("springs"), QStringLiteral("curves")},
            {QStringLiteral("decorationPacks"), QStringLiteral("decorations")},
            {QStringLiteral("saveSet"), QStringLiteral("sets")},
            {QStringLiteral("overlayPacks"), QStringLiteral("overlays")},
            {QStringLiteral("importSet"), QStringLiteral("sets")},
            {QStringLiteral("effectPacks"), QStringLiteral("effects")},
            {QStringLiteral("sets"), QStringLiteral("sets")},
        };
        for (const auto& [anchor, tab] : tabs) {
            verifyAnchorsReveal(page, {anchor});
            if (QTest::currentTestFailed()) {
                return;
            }
            QTRY_COMPARE(slot->property("currentTabId").toString(), tab);
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void thePacksHaveASearchAndASource()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        const QStringList all{QStringLiteral("border-neon"), QStringLiteral("cursor-halo"),
                              QStringLiteral("shadow-soft")};
        QTRY_COMPARE(LibraryWindow::packsIn(tab), all);

        QQuickItem* const search = w.item("librarySearchField", tab);
        QVERIFY(search != nullptr);
        // Ctrl+F goes to the field of the open tab.
        QTest::keyClick(w.window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasActiveFocus());
        search->setProperty("text", QStringLiteral("HALO"));
        QTRY_COMPARE(LibraryWindow::packsIn(tab), QStringList{QStringLiteral("cursor-halo")});
        QQuickItem* const nothing = w.item("libraryNoPack", tab);
        QVERIFY(nothing != nullptr && !nothing->isVisible());
        search->setProperty("text", QStringLiteral("nonexistent"));
        QTRY_VERIFY(nothing->isVisible());
        QVERIFY(LibraryWindow::packsIn(tab).isEmpty());
        search->setProperty("text", QString());
        QTRY_COMPARE(LibraryWindow::packsIn(tab), all);

        QQuickItem* const source = w.item("librarySourceChoice", tab);
        QVERIFY(source != nullptr);
        const auto pick = [source](const QString& value) {
            return QMetaObject::invokeMethod(source, "picked", Q_ARG(QVariant, value));
        };
        QVERIFY(pick(QStringLiteral("user")));
        QTRY_COMPARE(LibraryWindow::packsIn(tab), QStringList{QStringLiteral("cursor-halo")});
        QVERIFY(pick(QStringLiteral("included")));
        QTRY_COMPARE(LibraryWindow::packsIn(tab),
                     (QStringList{QStringLiteral("border-neon"), QStringLiteral("shadow-soft")}));
        QVERIFY(pick(QStringLiteral("all")));
        QTRY_COMPARE(LibraryWindow::packsIn(tab), all);

        // A new pack shows without a new start of the page.
        w.packs.m_effects.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("zz-new")},
                                             {QStringLiteral("name"), QStringLiteral("New")}});
        Q_EMIT w.packs.shaderEffectsChanged();
        // It has no category, so it is in the last group.
        QTRY_COMPARE(LibraryWindow::packsIn(tab), all + QStringList{QStringLiteral("zz-new")});
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    void aCardTellsTheUseAndTheOwner()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QCOMPARE(w.item("libraryPackCard_border-neon", tab)->property("inUse").toBool(), true);
        QCOMPARE(w.item("libraryPackCard_shadow-soft", tab)->property("inUse").toBool(), false);
        QCOMPARE(w.item("libraryPackCard_cursor-halo", tab)->property("inUse").toBool(), true);
        QCOMPARE(w.item("libraryPackCard_cursor-halo", tab)->property("_mine").toBool(), true);
        QCOMPARE(w.item("libraryPackCard_border-neon", tab)->property("_mine").toBool(), false);
    }

    void theDialogTestsAPackAndSavesAPreset()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QQuickItem* const neon = w.item("libraryPackCard_border-neon", tab);
        neon->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(neon));
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QVERIFY(dialog != nullptr);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem* const card = LibraryWindow::card(dialog);
        QCOMPARE(card->property("title").toString(), QStringLiteral("Neon Border"));
        QCOMPARE(w.item("libraryPackSource", card)->property("text").toString(),
                 QStringLiteral("Phosphor Team, version 1.2. Used by Windows, Tiled windows."));
        for (const char* chip : {"libraryPackCategory", "libraryPackInUse"}) {
            QVERIFY2(w.item(chip, card) != nullptr && w.item(chip, card)->isVisible(), chip);
        }
        // The dialog listens to the sound only while it is open.
        QCOMPARE(w.packs.m_preview->m_audioStarts, 1);

        const auto value = [dialog](const QString& name) {
            return dialog->property("_values").toMap().value(name);
        };
        const auto changed = [dialog](const QString& name) {
            return dialog->property("_changed").toMap().contains(name);
        };
        const QString pack = QStringLiteral("border-neon");
        const QString radius = QStringLiteral("radius");
        const QString spread = QStringLiteral("spread");
        QQuickItem* const editor = w.item("libraryPackParameters", card);
        QQuickItem* const preset = w.item("libraryPresetChoice", card);
        QVERIFY(editor != nullptr && preset != nullptr);
        QCOMPARE(value(radius).toInt(), 12);
        QCOMPARE(preset->property("count").toInt(), 2);
        QCOMPARE(preset->property("currentIndex").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(preset, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(value(radius).toInt(), 16);
        QTRY_COMPARE(preset->property("currentIndex").toInt(), 1);
        QVERIFY(!changed(radius));

        const auto edit = [&](const QString& name, const QVariant& number) {
            return QMetaObject::invokeMethod(editor, "valueChanged", Q_ARG(QString, pack), Q_ARG(QString, name),
                                             Q_ARG(QVariant, number));
        };
        QVERIFY(edit(radius, 20));
        QCOMPARE(value(radius).toInt(), 20);
        QVERIFY(changed(radius));
        QVERIFY(QMetaObject::invokeMethod(editor, "paramResetRequested", Q_ARG(QString, pack), Q_ARG(QString, radius)));
        QCOMPARE(value(radius).toInt(), 16);
        QVERIFY(!changed(radius));
        // The range of this parameter is small, so one step is 0.00005. The noise of a calculation is no change.
        QVERIFY(edit(spread, 0.1 + 0.2));
        QVERIFY(!changed(spread));
        QVERIFY(edit(spread, 0.30005));
        QVERIFY(changed(spread));

        // The new preset holds the values of the preset before it and the changed ones, and no default.
        w.item("librarySavePreset", card)->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(w.item("librarySavePreset", card)));
        QObject* question = nullptr;
        const QObjectList popups = dialog->findChildren<QObject*>();
        for (QObject* object : popups) {
            if (object->inherits("QQuickPopup") && object->property("asksName").toBool()) {
                question = object;
            }
        }
        QVERIFY(question != nullptr);
        QTRY_VERIFY(question->property("opened").toBool());
        QQuickItem* const name = w.item("libraryQuestionName", LibraryWindow::card(question));
        QTRY_VERIFY(name->hasActiveFocus());
        QCOMPARE(LibraryWindow::card(question)->property("acceptEnabled").toBool(), false);
        name->setProperty("text", QStringLiteral(" Wide "));
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!question->property("opened").toBool());
        const QVariantList rows = w.presets.presetsFor(pack);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.last().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Wide"));
        const QVariantMap saved =
            w.presets.presetParams(pack, rows.last().toMap().value(QStringLiteral("id")).toString());
        QCOMPARE(saved.keys(), (QStringList{QStringLiteral("intensity"), radius, spread}));
        QTRY_COMPARE(preset->property("currentIndex").toInt(), 2);
        QVERIFY(!changed(spread));

        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(neon->hasActiveFocus());
        QVERIFY(neon->property("visualFocus").toBool());
        QCOMPARE(w.packs.m_preview->m_audioStops, 1);

        // A user of the pointer gets no focus ring from the dialog.
        w.item("librarySearchField", tab)->forceActiveFocus(Qt::MouseFocusReason);
        neon->forceActiveFocus(Qt::MouseFocusReason);
        QVERIFY(LibraryWindow::click(neon));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(neon->hasActiveFocus());
        QVERIFY(!neon->property("visualFocus").toBool());

        // The next opening starts with the values of the pack.
        QVERIFY(LibraryWindow::click(neon));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(value(radius).toInt(), 12);

        // A change of another pack makes all cards again. The test of the user continues.
        QVERIFY(QMetaObject::invokeMethod(preset, "activated", Q_ARG(int, 1)));
        QVERIFY(edit(spread, 0.30005));
        Q_EMIT w.packs.shaderEffectsChanged();
        QVERIFY(dialog->property("opened").toBool());
        QCOMPARE(value(radius).toInt(), 16);
        QCOMPARE(value(spread).toDouble(), 0.30005);
        QVERIFY(changed(spread));
        QTRY_COMPARE(preset->property("currentIndex").toInt(), 1);

        // A new version of the pack has another range for one parameter. Only this parameter starts again.
        QVERIFY(edit(radius, 20));
        QVariantMap effect = w.packs.m_effects.first().toMap();
        QCOMPARE(effect.value(QStringLiteral("id")).toString(), pack);
        QVariantList parameters = effect.value(QStringLiteral("parameters")).toList();
        QVariantMap last = parameters.last().toMap();
        QCOMPARE(last.value(QStringLiteral("id")).toString(), spread);
        last.insert(QStringLiteral("max"), 0.3);
        parameters.last() = last;
        effect.insert(QStringLiteral("parameters"), parameters);
        w.packs.m_effects.first() = effect;
        Q_EMIT w.packs.shaderEffectsChanged();
        QCOMPARE(value(radius).toInt(), 20);
        QVERIFY(changed(radius));
        QVERIFY(!changed(spread));
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(w.item("librarySearchField", tab)->hasActiveFocus());

        // The pack goes away while the question for a name is open: both dialogs close.
        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_border-neon", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(LibraryWindow::click(w.item("librarySavePreset", card)));
        QTRY_VERIFY(question->property("opened").toBool());
        w.packs.m_effects.removeFirst();
        Q_EMIT w.packs.shaderEffectsChanged();
        QTRY_VERIFY(!question->property("visible").toBool());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(w.item("librarySearchField", tab)->hasActiveFocus());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    /// A pointer pack is between the decorations, and has its own presets.
    void aPointerPackUsesThePointerPresets()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QVERIFY(!w.pointerPresets
                     .savePreset(QStringLiteral("cursor-halo"), QStringLiteral("Far"), {{QStringLiteral("reach"), 80}})
                     .isEmpty());
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_cursor-halo", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem* const preset = w.item("libraryPresetChoice", LibraryWindow::card(dialog));
        QCOMPARE(preset->property("count").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(preset, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(dialog->property("_values").toMap().value(QStringLiteral("reach")).toInt(), 80);

        // A pack that goes away closes its dialog.
        w.packs.m_effects.removeLast();
        Q_EMIT w.packs.shaderEffectsChanged();
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(w.item("librarySearchField", tab)->hasActiveFocus());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    /// The preview of an overlay, with the real controllers. A change of the files of the pack gives a new preview.
    void anOverlayPackShowsItsZones()
    {
        QVERIFY(writeOverlayPack("Aurora"));
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&warnings](const QList<QQmlError>& list) {
            for (const QQmlError& error : list) {
                warnings.append(error.toString());
            }
        });
        const std::unique_ptr<QObject> host = createWindowHost(engine, h.qmlSource(QStringLiteral("library")),
                                                               h.controller(QStringLiteral("library")), &h.app);
        QVERIFY(host != nullptr);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = host->property("loadedItem").value<QQuickItem*>()) != nullptr);
        QTRY_VERIFY(page->height() > 0);
        bool opened = false;
        QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, opened),
                                          Q_ARG(QString, QStringLiteral("overlays"))));
        QVERIFY(opened);
        const QString pack = overlayPackId(h);
        QVERIFY(!pack.isEmpty());
        QQuickItem* card = nullptr;
        QTRY_VERIFY((card = findVisualChild(page, QStringLiteral("libraryPackCard_") + pack)) != nullptr);
        QVERIFY(LibraryWindow::click(card));
        QObject* const dialog = findVisualChild(page, QStringLiteral("libraryOverlaysTab"))
                                    ->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QVERIFY(dialog != nullptr);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem* const frame = findVisualChild(LibraryWindow::card(dialog), QStringLiteral("libraryPackPreview"));
        QVERIFY(frame != nullptr);
        const auto preview = [frame] {
            return findVisualChild(frame, QStringLiteral("libraryZonePreview"));
        };
        QPointer<QQuickItem> first;
        QTRY_VERIFY((first = preview()) != nullptr);

        QVERIFY(writeOverlayPack("Borealis"));
        QTRY_COMPARE_WITH_TIMEOUT(LibraryWindow::card(dialog)->property("title").toString(), QStringLiteral("Borealis"),
                                  15000);
        QTRY_VERIFY(first.isNull());
        QTRY_VERIFY(preview() != nullptr);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void onlyAPackOfTheUserHasADelete_data()
    {
        QTest::addColumn<QString>("tabId");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("effects") << QStringLiteral("effects") << QByteArray("libraryEffectsTab");
        QTest::newRow("decorations") << QStringLiteral("decorations") << QByteArray("libraryDecorationsTab");
        QTest::newRow("overlays") << QStringLiteral("overlays") << QByteArray("libraryOverlaysTab");
    }

    void onlyAPackOfTheUserHasADelete()
    {
        QFETCH(QString, tabId);
        QFETCH(QByteArray, content);
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(tabId, content.constData());
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryDeletePack"));
        QVERIFY(dialog != nullptr && question != nullptr);
        QQuickItem* const card = LibraryWindow::card(dialog);

        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_border-neon", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(card->property("acceptText").toString(), QString());
        QCOMPARE(card->property("rejectText").toString(), QStringLiteral("Close"));
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());

        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_cursor-halo", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(card->property("acceptText").toString(), QStringLiteral("Delete pack"));
        QCOMPARE(card->property("rejectText").toString(), QStringLiteral("Close"));
        // Return takes "Close", and never the delete.
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!question->property("visible").toBool());
        QVERIFY(w.removal.m_asked.isEmpty());
        QVERIFY(w.removal.m_removed.isEmpty());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    void theUserDeletesAPack()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryDeletePack"));
        QVERIFY(dialog != nullptr && question != nullptr);
        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_cursor-halo", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem* const card = LibraryWindow::card(dialog);
        QQuickItem* const answer = LibraryWindow::card(question);
        const auto askDelete = [card] {
            return QMetaObject::invokeMethod(card, "accepted");
        };

        // The pack is gone from its folder: there is nothing to ask.
        const QString text = std::exchange(w.removal.m_question, QString());
        QVERIFY(askDelete());
        QCOMPARE(w.removal.m_asked.size(), 1);
        QVERIFY(!question->property("visible").toBool());

        w.removal.m_question = text;
        QVERIFY(askDelete());
        QTRY_VERIFY(question->property("opened").toBool());
        QCOMPARE(w.removal.m_bridge, &w.packs);
        QCOMPARE(w.removal.m_asked.last(), QStringLiteral("cursor-halo"));
        QCOMPARE(answer->property("title").toString(),
                 QStringLiteral("Delete %1?").arg(card->property("title").toString()));
        QCOMPARE(answer->property("text").toString(), text);
        QCOMPARE(answer->property("acceptText").toString(), QStringLiteral("Delete"));
        QCOMPARE(answer->property("rejectText").toString(), QStringLiteral("Cancel"));
        // Return takes the safe answer, and the dialog of the pack stays.
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!question->property("visible").toBool());
        QVERIFY(w.removal.m_removed.isEmpty());
        QVERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(card->hasActiveFocus() || card->isAncestorOf(w.window->activeFocusItem()));

        // After a failure both dialogs close, so that the toast with the reason shows.
        w.removal.m_succeeds = false;
        QVERIFY(askDelete());
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(answer, "accepted"));
        QTRY_VERIFY(!question->property("visible").toBool());
        QCOMPARE(w.removal.m_removed, QStringList{QStringLiteral("cursor-halo")});
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(w.item("libraryPackCard_cursor-halo", tab)->hasActiveFocus());
        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_cursor-halo", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());

        w.removal.m_succeeds = true;
        w.removal.m_rescan = [&w] {
            w.packs.m_effects.removeLast();
            Q_EMIT w.packs.shaderEffectsChanged();
        };
        QVERIFY(askDelete());
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(answer, "accepted"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(w.removal.m_removed.size(), 2);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 2);
        QTRY_VERIFY(w.item("librarySearchField", tab)->hasActiveFocus());

        // The pack goes away while the question is open: both dialogs close.
        w.packs.m_effects.last() = [effect = w.packs.m_effects.last().toMap()]() mutable {
            effect.insert(QStringLiteral("isUserEffect"), true);
            return effect;
        }();
        Q_EMIT w.packs.shaderEffectsChanged();
        const QString last = w.packs.m_effects.last().toMap().value(QStringLiteral("id")).toString();
        QQuickItem* lastCard = nullptr;
        QTRY_VERIFY((lastCard = findVisualChild(tab, QStringLiteral("libraryPackCard_") + last)) != nullptr);
        QVERIFY(LibraryWindow::click(lastCard));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(askDelete());
        QTRY_VERIFY(question->property("opened").toBool());
        w.packs.m_effects.removeLast();
        Q_EMIT w.packs.shaderEffectsChanged();
        QTRY_VERIFY(!question->property("visible").toBool());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(w.removal.m_removed.size(), 2);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    /// A scan while the question is open can put another pack in the place of the open one.
    void theQuestionFollowsThePack()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        const auto halo = w.packs.m_effects.last().toMap();
        const auto with = [&halo](const QString& key, const QVariant& value) {
            QVariantMap row = halo;
            row.insert(key, value);
            return row;
        };
        const QString type = QStringLiteral("type");
        w.packs.m_effects.last() = with(type, QStringLiteral("surface"));
        Q_EMIT w.packs.shaderEffectsChanged();
        QQuickItem* const tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryDeletePack"));
        QQuickItem* const card = LibraryWindow::card(dialog);
        QVERIFY(LibraryWindow::click(w.item("libraryPackCard_cursor-halo", tab)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(card, "accepted"));
        QTRY_VERIFY(question->property("opened").toBool());

        // A pointer pack with the same id comes first in the list: the dialog keeps its pack.
        w.packs.m_effects.prepend(with(type, QStringLiteral("pointer")));
        w.removal.m_question = QStringLiteral("Another text.");
        Q_EMIT w.packs.shaderEffectsChanged();
        QCOMPARE(dialog->property("effect").toMap().value(type).toString(), QStringLiteral("surface"));
        QVERIFY(question->property("opened").toBool());
        QCOMPARE(LibraryWindow::card(question)->property("text").toString(), QStringLiteral("Another text."));

        // An included pack takes the place: there is nothing to delete.
        QVariantMap included = with(type, QStringLiteral("surface"));
        included.insert(QStringLiteral("isUserEffect"), false);
        w.packs.m_effects.last() = included;
        w.removal.m_question.clear();
        Q_EMIT w.packs.shaderEffectsChanged();
        QTRY_VERIFY(!question->property("visible").toBool());
        QVERIFY(dialog->property("opened").toBool());
        QCOMPARE(card->property("acceptText").toString(), QString());
        QTRY_VERIFY(card->hasActiveFocus() || card->isAncestorOf(w.window->activeFocusItem()));
        QVERIFY(w.removal.m_removed.isEmpty());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    /// The whole way, with the real controllers: the folder goes to the trash in the data folder of the test.
    void aDeletedOverlayPackGoesToTheTrash()
    {
        QVERIFY(writeOverlayPack("Aurora"));
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pack = overlayPackId(h);
        QVERIFY(!pack.isEmpty());
        const QVariantMap parts = h.parts(QStringLiteral("library"));
        QObject* const overlays = parts.value(QStringLiteral("overlays")).value<QObject*>();
        QObject* const removal = parts.value(QStringLiteral("packRemoval")).value<QObject*>();
        QVERIFY(overlays != nullptr && removal != nullptr);
        QVERIFY(QMetaObject::invokeMethod(overlays, "setShaderOverride", Q_ARG(QString, QString()),
                                          Q_ARG(QString, pack), Q_ARG(QVariantMap, QVariantMap())));
        const QVariantMap effect{{QStringLiteral("id"), pack}};
        QString question;
        QVERIFY(QMetaObject::invokeMethod(removal, "question", Q_RETURN_ARG(QString, question),
                                          Q_ARG(QObject*, overlays), Q_ARG(QVariantMap, effect)));
        QCOMPARE(question, QStringLiteral("The pack goes to the trash. Global default goes on with “None”."));
        bool removed = false;
        QVERIFY(QMetaObject::invokeMethod(removal, "remove", Q_RETURN_ARG(bool, removed), Q_ARG(QObject*, overlays),
                                          Q_ARG(QVariantMap, effect)));
        QVERIFY(removed);
        QVERIFY(QFileInfo::exists(m_data->path() + QStringLiteral("/Trash/files/aurora/metadata.json")));
        QVariantList usages{1};
        QVERIFY(QMetaObject::invokeMethod(overlays, "shaderEffectUsages", Q_RETURN_ARG(QVariantList, usages),
                                          Q_ARG(QString, pack)));
        QVERIFY(usages.isEmpty());
        // The page sees that the folder is gone.
        QTRY_VERIFY_WITH_TIMEOUT(overlayPackId(h).isEmpty(), 15000);
    }

    void theUserDeletesACurve()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("curves"), "libraryCurvesTab");
        QVERIFY(tab != nullptr);
        QQuickItem* const mine = w.item("libraryUserCurves", tab);
        QVERIFY(mine != nullptr && mine->isVisible());
        QQuickItem* row = w.item("libraryUserCurve_Slow start", tab);
        QVERIFY(row != nullptr);
        QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryDeleteCurve"));
        QVERIFY(question != nullptr);
        QCOMPARE(LibraryWindow::card(question)->property("defaultAnswer").toString(), QStringLiteral("reject"));

        QPointer<QQuickItem> remove = row->property("deleteButton").value<QQuickItem*>();
        remove->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(remove));
        QTRY_VERIFY(question->property("opened").toBool());
        // Return takes the safe answer.
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!question->property("opened").toBool());
        QCOMPARE(w.packs.m_curves.size(), 2);
        QTRY_VERIFY(remove && remove->hasActiveFocus());
        QVERIFY(remove->property("visualFocus").toBool());

        QVERIFY(LibraryWindow::click(remove));
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(question), "accepted"));
        QTRY_COMPARE(w.packs.m_curves.size(), 1);
        // The answer of a closed question does nothing.
        QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(question), "accepted"));
        QCOMPARE(w.packs.m_curves.size(), 1);
        QTRY_VERIFY((row = w.item("libraryUserCurve_Hop", tab)) != nullptr);
        QTRY_VERIFY(row->property("deleteButton").value<QQuickItem*>()->hasActiveFocus());
        QPointer<QQuickItem> before = row->property("deleteButton").value<QQuickItem*>()->nextItemInFocusChain(false);
        QVERIFY(before != nullptr);
        QVERIFY(w.packs.removeUserPreset(QStringLiteral("Hop")));
        QTRY_VERIFY(!mine->isVisible());
        // The control before the list has the focus.
        QTRY_VERIFY(before && before->hasActiveFocus());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    void theUserSavesAndUsesSets()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("sets"), "librarySetsTab");
        QVERIFY(tab != nullptr);
        const auto row = [&](const char* id) {
            return w.item(id, tab);
        };
        const auto text = [tab](const QVariantMap& set) {
            QString result;
            QMetaObject::invokeMethod(tab, "_partsText", Q_RETURN_ARG(QString, result),
                                      Q_ARG(QVariant, QVariant::fromValue(set)));
            return result;
        };
        const QVariantList sets = w.sets.availableSets();
        QCOMPARE(text(sets.at(0).toMap()), QStringLiteral("Animations, 3 surfaces, overlay"));
        QCOMPARE(text(sets.at(1).toMap()), QStringLiteral("1 surface"));
        QCOMPARE(text(sets.at(2).toMap()), QStringLiteral("Animations"));
        QVERIFY(!w.item("librarySetUse", row("librarySet_sets/evening"))->isVisible());

        // "Use" is an edit that "Discard" takes back, so it has no question.
        QQuickItem* const use = w.item("librarySetUse", row("librarySet_decorations/focus"));
        use->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(use));
        // The active set has no button "Use", so the next button of the row has the focus.
        QTRY_VERIFY(w.item("librarySetMore", row("librarySet_decorations/focus"))->hasActiveFocus());
        QCOMPARE(w.sets.m_applied, QStringList{QStringLiteral("decorations/focus")});

        QQuickItem* const name = w.item("librarySetName", tab);
        QQuickItem* const save = w.item("librarySaveSet", tab);
        QVERIFY(name != nullptr && save != nullptr && !save->isEnabled());
        name->setProperty("text", QStringLiteral(" Night "));
        name->forceActiveFocus();
        QTest::keyClick(w.window, Qt::Key_Return);
        QCOMPARE(w.sets.m_saved, QStringList{QStringLiteral("Night")});
        QTRY_COMPARE(name->property("text").toString(), QString());

        // A name that exists asks first.
        name->setProperty("text", QStringLiteral("evening"));
        QVERIFY(LibraryWindow::click(save));
        QObject* const replace = tab->findChild<QObject*>(QStringLiteral("libraryReplaceSet"));
        QTRY_VERIFY(replace->property("opened").toBool());
        QVERIFY(LibraryWindow::card(replace)->property("text").toString().contains(QStringLiteral("“Evening”")));
        QCOMPARE(w.sets.m_saved.size(), 1);
        QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(replace), "accepted"));
        QTRY_COMPARE(w.sets.m_saved.size(), 2);
        QCOMPARE(w.sets.m_saved.last(), QStringLiteral("evening (replace)"));
        QTRY_VERIFY(!save->isEnabled());
        QVERIFY(name->hasActiveFocus());

        QQuickItem* const drop = w.item("libraryDropSet", tab);
        const QVariantList urls{QUrl(QStringLiteral("file:///tmp/a.json")), QUrl(QStringLiteral("file:///tmp/b.json"))};
        QVERIFY(QMetaObject::invokeMethod(drop, "dropped", Q_ARG(QVariant, QVariant(urls))));
        QCOMPARE(w.sets.m_imported.size(), 2);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    /// "Use" stages the values of a set. The pages that show them are dirty, the Library is not, and "Discard"
    /// takes all of it back.
    void aUsedSetMarksThePagesOfItsValues_data()
    {
        QTest::addColumn<QList<QByteArray>>("files");
        QTest::newRow("a set with three parts") << QList<QByteArray>{R"({"name": "All", "version": 1, "overrides": [
            {"path": "animations.osd", "profile": {"duration": 321}},
            {"path": "animations.editor.snapIn", "profile": {"duration": 321}},
            {"path": "decorations.osd", "profile": {"chain": ["glow"]}},
            {"path": "overlays.overlay:global", "profile": {"shaderId": "PACK"}}]})"};
        QTest::newRow("sets of earlier versions") << QList<QByteArray>{
            R"({"name": "Motion", "version": 2, "overrides": [
                {"path": "osd", "profile": {"duration": 321}},
                {"path": "editor.snapIn", "profile": {"duration": 321}}]})",
            R"({"name": "Surfaces", "version": 1, "overrides": [
                {"path": "osd", "profile": {"chain": ["glow"]}}]})",
            R"({"name": "Overlay", "version": 1, "overrides": [
                {"path": "overlay:global", "profile": {"shaderId": "PACK"}}]})",
        };
    }

    void aUsedSetMarksThePagesOfItsValues()
    {
        QFETCH(QList<QByteArray>, files);
        // The overlay of the set is on this computer.
        QVERIFY(writeOverlayPack("Aurora"));

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* const sets = h.parts(QStringLiteral("library")).value(QStringLiteral("sets")).value<QObject*>();
        QVERIFY(sets != nullptr);
        const QString pack = overlayPackId(h);
        QVERIFY(!pack.isEmpty());
        for (QByteArray text : std::as_const(files)) {
            text.replace("PACK", pack.toUtf8());
            const QString path = h.root.filePath(QStringLiteral("import.json"));
            QVERIFY(writeFile(path, text));
            bool imported = false;
            QVERIFY(QMetaObject::invokeMethod(sets, "importSet", Q_RETURN_ARG(bool, imported), Q_ARG(QString, path)));
            QVERIFY2(imported, text.constData());
        }
        QVERIFY(!h.app.isDirty());

        // The user is on the page, so an edit with no other page would mark it.
        h.app.setCurrentPageId(ModuleHarness::scoped(QStringLiteral("library")));
        QVariantList rows;
        QVERIFY(QMetaObject::invokeMethod(sets, "availableSets", Q_RETURN_ARG(QVariantList, rows)));
        QCOMPARE(rows.size(), files.size());
        for (const QVariant& row : std::as_const(rows)) {
            const QString id = row.toMap().value(QStringLiteral("id")).toString();
            bool used = false;
            QVERIFY(QMetaObject::invokeMethod(sets, "applySet", Q_RETURN_ARG(bool, used), Q_ARG(QString, id)));
            QVERIFY2(used, qPrintable(id));
        }
        for (const char* page :
             {"animations-transitions", "animations-motion", "decorations-osds", "overlays-assignments"}) {
            QTRY_VERIFY2(h.app.dirtyPageIds().contains(ModuleHarness::scoped(QLatin1String(page))), page);
        }
        for (const char* page : {"library", "animations-general"}) {
            QVERIFY2(!h.app.dirtyPageIds().contains(ModuleHarness::scoped(QLatin1String(page))), page);
        }

        h.app.discardAll();
        QTRY_VERIFY(!h.app.isDirty());
        QTRY_VERIFY(h.app.dirtyPageIds().isEmpty());
    }

    void theUserRenamesAndDeletesASet()
    {
        LibraryWindow w;
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        QQuickItem* const tab = w.openTab(QStringLiteral("sets"), "librarySetsTab");
        QVERIFY(tab != nullptr);
        QQuickItem* row = w.item("librarySet_sets/evening", tab);
        QVERIFY(row != nullptr);
        QQuickItem* const more = w.item("librarySetMore", row);
        more->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(more));
        QObject* const rename = more->findChild<QObject*>(QStringLiteral("librarySetRename"));
        QVERIFY(rename != nullptr);
        QVERIFY(more->findChild<QObject*>(QStringLiteral("librarySetExport")) != nullptr);
        QTRY_VERIFY(rename->property("visible").toBool());
        // Escape closes the menu, and the button shows the focus again.
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!rename->property("visible").toBool());
        QTRY_VERIFY(more->property("visualFocus").toBool());
        QVERIFY(LibraryWindow::click(more));
        QTRY_VERIFY(rename->property("visible").toBool());
        QTest::keyClick(w.window, Qt::Key_Down);
        QTRY_VERIFY(rename->property("highlighted").toBool());
        QTest::keyClick(w.window, Qt::Key_Return);
        QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryRenameSet"));
        QTRY_VERIFY(question->property("opened").toBool());
        QQuickItem* const card = LibraryWindow::card(question);
        QQuickItem* const name = w.item("libraryQuestionName", card);
        QCOMPARE(name->property("text").toString(), QStringLiteral("Evening"));
        QVERIFY(!rename->property("visible").toBool());
        QTRY_VERIFY(name->hasActiveFocus());
        QCOMPARE(name->property("focusReason").toInt(), int(Qt::TabFocusReason));
        name->setProperty("text", QStringLiteral("Focus"));
        QTRY_COMPARE(card->property("acceptEnabled").toBool(), false);
        name->setProperty("text", QStringLiteral("Dusk"));
        QTRY_COMPARE(card->property("acceptEnabled").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(card, "accepted"));
        QTRY_COMPARE(w.sets.m_sets.first().name, QStringLiteral("Dusk"));
        // The rows are new, and the same button has the focus.
        QTRY_VERIFY((row = w.item("librarySet_sets/evening", tab)) != nullptr);
        QTRY_VERIFY(w.item("librarySetMore", row)->hasActiveFocus());
        QVERIFY(w.item("librarySetMore", row)->property("visualFocus").toBool());

        QTRY_VERIFY((row = w.item("librarySet_sets/evening", tab)) != nullptr);
        QVERIFY(LibraryWindow::click(w.item("librarySetDelete", row)));
        QObject* const remove = tab->findChild<QObject*>(QStringLiteral("libraryDeleteSet"));
        QTRY_VERIFY(remove->property("opened").toBool());
        QCOMPARE(LibraryWindow::card(remove)->property("defaultAnswer").toString(), QStringLiteral("reject"));
        QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(remove), "accepted"));
        QTRY_COMPARE(w.sets.m_sets.size(), 2);
        QTRY_VERIFY((row = w.item("librarySet_decorations/focus", tab)) != nullptr);
        QTRY_VERIFY(w.item("librarySetDelete", row)->hasActiveFocus());

        // A set of an earlier version. The button that the keyboard used shows the focus again.
        QQuickItem* button = w.item("librarySetDelete", row);
        button->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(LibraryWindow::click(button));
        QTRY_VERIFY(remove->property("opened").toBool());
        QTest::keyClick(w.window, Qt::Key_Tab);
        QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(remove), "accepted"));
        QTRY_COMPARE(w.sets.m_sets.size(), 1);
        QTRY_VERIFY(w.item("librarySet_decorations/focus", tab) == nullptr);
        QTRY_VERIFY((row = w.item("librarySet_sets/plain", tab)) != nullptr);
        QTRY_VERIFY(w.item("librarySetDelete", row)->hasActiveFocus());
        QVERIFY(w.item("librarySetDelete", row)->property("visualFocus").toBool());

        // After the last set, the field for the name gets the focus.
        QVERIFY(w.sets.removeSet(QStringLiteral("sets/plain")));
        QTRY_VERIFY(w.item("librarySetName", tab)->hasActiveFocus());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }

    void pictures_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("dark") << true;
        QTest::newRow("light") << false;
    }

    void pictures()
    {
        QFETCH(bool, dark);
        LibraryWindow w(dark);
        QVERIFY2(w.load(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
        const QString folder = qEnvironmentVariable("LIBRARY_SHOT_DIR");
        if (!folder.isEmpty()) {
            QVERIFY(QDir().mkpath(folder));
        }
        const auto picture = [&](const char* name) {
            QTest::qWait(200);
            const QImage image = w.window->grabWindow();
            QVERIFY2(imageHasVisualVariance(image), name);
            if (!folder.isEmpty()) {
                const QString path =
                    QStringLiteral("%1/%2-%3.png")
                        .arg(folder, QLatin1String(name), dark ? QStringLiteral("dark") : QStringLiteral("light"));
                QVERIFY2(image.save(path), qPrintable(path));
            }
        };
        const auto closeAll = [&](QObject* popup) {
            QMetaObject::invokeMethod(popup, "close");
            QTRY_VERIFY(!popup->property("visible").toBool());
        };
        QQuickItem* tab = w.openTab(QStringLiteral("decorations"), "libraryDecorationsTab");
        QVERIFY(tab != nullptr);
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        picture("packs");
        QQuickItem* const search = w.item("librarySearchField", tab);
        search->setProperty("text", QStringLiteral("nonexistent"));
        picture("packs-nothing");
        search->setProperty("text", QString());
        QTRY_COMPARE(LibraryWindow::packsIn(tab).size(), 3);
        QObject* const dialog = tab->findChild<QObject*>(QStringLiteral("libraryPackDialog"));
        for (const auto& [card, name] : {std::pair("libraryPackCard_border-neon", "pack-decoration"),
                                         std::pair("libraryPackCard_cursor-halo", "pack-pointer")}) {
            QVERIFY(LibraryWindow::click(w.item(card, tab)));
            QTRY_VERIFY(dialog->property("opened").toBool());
            picture(name);
            if (qstrcmp(name, "pack-decoration") == 0) {
                QObject* const list =
                    w.item("libraryPresetChoice", LibraryWindow::card(dialog))->property("popup").value<QObject*>();
                QVERIFY(QMetaObject::invokeMethod(list, "open"));
                QTRY_VERIFY(list->property("opened").toBool());
                picture("pack-presets");
                closeAll(list);
            }
            if (qstrcmp(name, "pack-pointer") == 0) {
                QObject* const question = tab->findChild<QObject*>(QStringLiteral("libraryDeletePack"));
                const QString toTrash = QStringLiteral("The pack goes to the trash. ");
                const QList<std::pair<const char*, QString>> questions{
                    {"pack-delete", toTrash.trimmed()},
                    {"pack-delete-one", toTrash + QStringLiteral("Pointer goes on with “None”.")},
                    {"pack-delete-several",
                     toTrash + QStringLiteral("These places go on with “None”: Windows, Pop-ups, rule “Files”.")},
                    {"pack-delete-chain", toTrash + QStringLiteral("Tiled windows goes on without it.")},
                    {"pack-delete-both",
                     toTrash
                         + QStringLiteral("These places go on with “None”: Windows, rule “Files”. These places go on "
                                          "without it: Tiled windows, Pop-ups.")},
                    {"pack-delete-included", toTrash + QStringLiteral("The included pack “Halo” takes its place.")},
                };
                for (const auto& [shot, text] : questions) {
                    w.removal.m_question = text;
                    QVERIFY(QMetaObject::invokeMethod(LibraryWindow::card(dialog), "accepted"));
                    QTRY_VERIFY(question->property("opened").toBool());
                    picture(shot);
                    closeAll(question);
                }
            }
            closeAll(dialog);
        }

        tab = w.openTab(QStringLiteral("curves"), "libraryCurvesTab");
        QVERIFY(tab != nullptr);
        picture("curves");
        QVERIFY(
            QMetaObject::invokeMethod(w.page, "revealAnchor", Q_ARG(QVariant, QVariant(QStringLiteral("springs")))));
        picture("curves-springs");

        tab = w.openTab(QStringLiteral("sets"), "librarySetsTab");
        QVERIFY(tab != nullptr);
        picture("sets");
        QQuickItem* const more = w.item("librarySetMore", w.item("librarySet_decorations/focus", tab));
        QVERIFY(LibraryWindow::click(more));
        QTRY_VERIFY(more->findChild<QObject*>(QStringLiteral("librarySetRename"))->property("visible").toBool());
        picture("sets-menu");
        QTest::keyClick(w.window, Qt::Key_Escape);
        for (const auto& [name, title] :
             {std::pair("libraryRenameSet", "sets-rename"), std::pair("libraryReplaceSet", "sets-replace"),
              std::pair("libraryDeleteSet", "sets-delete")}) {
            QObject* const question = tab->findChild<QObject*>(QString::fromLatin1(name));
            question->setProperty("name", QStringLiteral("Focus"));
            question->setProperty("setId", QStringLiteral("decorations/focus"));
            QVERIFY(QMetaObject::invokeMethod(question, "ask", Q_ARG(QQuickItem*, more),
                                              Q_ARG(QVariant, QVariant(QStringLiteral("Focus"))),
                                              Q_ARG(QVariant, QVariant())));
            QTRY_VERIFY(question->property("opened").toBool());
            picture(title);
            closeAll(question);
        }
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementLibraryPage)
#include "test_placement_library_page.moc"
