// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for the ported Overview (`MonitorStatePage`) and
// Virtual Screens (`VirtualScreensPage`) pages and their subcomponents in
// `placement.so` (Phosphor.Design + Phosphor.Settings + Phosphor.Style, zero
// Kirigami, zero QtQuick.Controls, zero PhosphorMotionAnimation):
//   * Static source contract across all ported screens QML files
//   * MonitorOverview + MonitorOverviewTile singular/plural rule labels & toggle
//   * MonitorStatePage multi-monitor DisplayMap selection, mode switching,
//     snapping/tiling/scrolling selector binding preservation, live strip
//     preview, discard reload, and daemon-offline warning
//   * VirtualScreensPage multi-monitor DisplayMap selection, preset grid,
//     draggable/keyboard dividers, SpinBox non-numeric + focused-reset sync,
//     per-region renaming, equalize, remove subdivisions, and portrait geometry
//   * Offscreen software rendering of dark + light screenshots for Overview and
//     Virtual Screens (exported via PHASE57_W1C_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "helpers/PluralFormsTranslator.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>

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
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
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

QObject* partOf(const ModuleHarness& h, const QString& pageId, const char* name)
{
    return h.parts(pageId).value(QLatin1String(name)).value<QObject*>();
}

QVariantList sampleScreens()
{
    return {
        QVariantMap{
            {QStringLiteral("name"), QStringLiteral("DP-1")},
            {QStringLiteral("connectorName"), QStringLiteral("DP-1")},
            {QStringLiteral("displayLabel"), QStringLiteral("Dell U2723QE (2560\u00d71440) \u00b7 DP-1")},
            {QStringLiteral("resolution"), QStringLiteral("2560\u00d71440")},
            {QStringLiteral("x"), 0},
            {QStringLiteral("y"), 0},
            {QStringLiteral("width"), 2560},
            {QStringLiteral("height"), 1440},
            {QStringLiteral("isPrimary"), true},
        },
        QVariantMap{
            {QStringLiteral("name"), QStringLiteral("HDMI-A-1")},
            {QStringLiteral("connectorName"), QStringLiteral("HDMI-A-1")},
            {QStringLiteral("displayLabel"), QStringLiteral("LG 24GN600 (1920\u00d71080) \u00b7 HDMI-A-1")},
            {QStringLiteral("resolution"), QStringLiteral("1920\u00d71080")},
            {QStringLiteral("x"), 2560},
            {QStringLiteral("y"), 180},
            {QStringLiteral("width"), 1920},
            {QStringLiteral("height"), 1080},
            {QStringLiteral("isPrimary"), false},
        },
        QVariantMap{
            {QStringLiteral("name"), QStringLiteral("DP-2")},
            {QStringLiteral("connectorName"), QStringLiteral("DP-2")},
            {QStringLiteral("displayLabel"), QStringLiteral("ASUS PA248 (1080\u00d71920) \u00b7 DP-2")},
            {QStringLiteral("resolution"), QStringLiteral("1080\u00d71920")},
            {QStringLiteral("x"), -1080},
            {QStringLiteral("y"), 0},
            {QStringLiteral("width"), 1080},
            {QStringLiteral("height"), 1920},
            {QStringLiteral("isPrimary"), false},
        },
    };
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/ScreensPagesHostWindow.qml")));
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

class FakeCatalog : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList layouts READ layouts NOTIFY layoutsChanged)

public:
    explicit FakeCatalog(QVariantList layouts, QObject* parent = nullptr)
        : QObject(parent)
        , m_layouts(std::move(layouts))
    {
    }

    QVariantList layouts() const
    {
        return m_layouts;
    }

    void setLayouts(QVariantList layouts)
    {
        m_layouts = std::move(layouts);
        Q_EMIT layoutsChanged();
    }

Q_SIGNALS:
    void layoutsChanged();
    void virtualDesktopsChanged();
    void activitiesChanged();

private:
    QVariantList m_layouts;
};

class FakeScope : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString scopeScreenName READ scopeScreenName WRITE setScopeScreenName NOTIFY scopeScreenNameChanged)

public:
    explicit FakeScope(QVariantList screens, QObject* parent = nullptr)
        : QObject(parent)
        , m_screens(std::move(screens))
    {
    }

    QVariantList screens() const
    {
        return m_screens;
    }

    void setScreens(QVariantList screens)
    {
        m_screens = std::move(screens);
        Q_EMIT screensChanged();
    }

    QString scopeScreenName() const
    {
        return m_scopeScreenName;
    }

    void setScopeScreenName(const QString& name)
    {
        if (m_scopeScreenName == name) {
            return;
        }
        m_scopeScreenName = name;
        Q_EMIT scopeScreenNameChanged();
    }

    Q_INVOKABLE QString physicalScreenId(const QString& name) const
    {
        const int idx = name.indexOf(QLatin1String("/vs:"));
        return idx >= 0 ? name.left(idx) : name;
    }

    Q_INVOKABLE QVariantMap physicalScreenResolution(const QString& physId) const
    {
        for (const QVariant& entry : m_screens) {
            const QVariantMap map = entry.toMap();
            if (map.value(QStringLiteral("name")).toString() == physId) {
                return {{QStringLiteral("width"), map.value(QStringLiteral("width")).toInt()},
                        {QStringLiteral("height"), map.value(QStringLiteral("height")).toInt()}};
            }
        }
        return {};
    }

Q_SIGNALS:
    void screensChanged();
    void scopeScreenNameChanged();

private:
    QVariantList m_screens;
    QString m_scopeScreenName;
};

class FakeAssignments : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool daemonRunning READ daemonRunning NOTIFY daemonRunningChanged)
    Q_PROPERTY(QVariantList screenStates READ screenStates NOTIFY screenStatesChanged)

public:
    struct StagedEntry
    {
        int mode = 0;
        QString snappingLayoutId;
        QString tilingAlgorithmId;
        bool hasEntry = false;
        QString scrollingTemplateId;
        bool hasTemplate = false;
    };

    explicit FakeAssignments(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    bool daemonRunning() const
    {
        return m_daemonRunning;
    }

    void setDaemonRunning(bool running)
    {
        if (m_daemonRunning == running) {
            return;
        }
        m_daemonRunning = running;
        Q_EMIT daemonRunningChanged();
    }

    QVariantList screenStates() const
    {
        return m_states;
    }

    void setScreenStates(QVariantList states)
    {
        m_states = std::move(states);
        Q_EMIT screenStatesChanged();
    }

    void setStripZones(const QString& screenId, QVariantList zones)
    {
        m_stripZones.insert(screenId, std::move(zones));
    }

    void setBlueprint(const QString& screenId, int used, int total)
    {
        m_blueprints.insert(screenId, {{QStringLiteral("used"), used}, {QStringLiteral("total"), total}});
    }

    void clearStaged()
    {
        m_staged.clear();
        Q_EMIT stagingChanged();
    }

    int stageEntryCalls() const
    {
        return m_stageEntryCalls;
    }

    int stageTemplateCalls() const
    {
        return m_stageTemplateCalls;
    }

    Q_INVOKABLE QVariantList readScreenStates()
    {
        return m_states;
    }

    Q_INVOKABLE QVariantList stripPreview(const QString& screenId)
    {
        return m_stripZones.value(screenId);
    }

    Q_INVOKABLE QVariantMap blueprintProgress(const QString& screenId)
    {
        return m_blueprints.value(screenId);
    }

    Q_INVOKABLE bool stripVertical(const QString& screenId) const
    {
        return screenId == QLatin1String("DP-2");
    }

    Q_INVOKABLE QVariantMap stagedAssignment(const QString& screenName, int virtualDesktop,
                                             const QString& activityId) const
    {
        const QString key = contextKey(screenName, virtualDesktop, activityId);
        if (!m_staged.contains(key)) {
            return {};
        }
        const StagedEntry& entry = m_staged[key];
        QVariantMap out;
        if (entry.hasEntry) {
            out.insert(QStringLiteral("mode"), entry.mode);
            if (!entry.snappingLayoutId.isEmpty()) {
                out.insert(QStringLiteral("layoutId"), entry.snappingLayoutId);
            }
            if (!entry.tilingAlgorithmId.isEmpty()) {
                const QString prefix = QStringLiteral("autotile:");
                out.insert(QStringLiteral("algorithmId"),
                           entry.tilingAlgorithmId.startsWith(prefix) ? entry.tilingAlgorithmId.mid(prefix.size())
                                                                      : entry.tilingAlgorithmId);
            }
        }
        if (entry.hasTemplate) {
            out.insert(QStringLiteral("scrollingTemplateId"), entry.scrollingTemplateId);
        }
        return out;
    }

    Q_INVOKABLE void stageEntry(const QString& screenName, int virtualDesktop, const QString& activityId, int mode,
                                const QString& snappingLayoutId, const QString& tilingAlgorithmId)
    {
        ++m_stageEntryCalls;
        StagedEntry& entry = m_staged[contextKey(screenName, virtualDesktop, activityId)];
        entry.hasEntry = true;
        entry.mode = mode;
        entry.snappingLayoutId = snappingLayoutId;
        entry.tilingAlgorithmId = tilingAlgorithmId;
    }

    Q_INVOKABLE void stageTemplate(const QString& screenName, int virtualDesktop, const QString& activityId,
                                   const QString& templateId)
    {
        ++m_stageTemplateCalls;
        StagedEntry& entry = m_staged[contextKey(screenName, virtualDesktop, activityId)];
        entry.hasTemplate = true;
        entry.scrollingTemplateId = templateId;
    }

Q_SIGNALS:
    void daemonRunningChanged();
    void screenStatesChanged();
    void screenLayoutChanged();
    void stagingChanged();
    void stripAxisChanged();
    void scrollingStripChanged(const QString& screenId);

private:
    static QString contextKey(const QString& screenName, int virtualDesktop, const QString& activityId)
    {
        return screenName + QLatin1Char('|') + QString::number(virtualDesktop) + QLatin1Char('|') + activityId;
    }

    bool m_daemonRunning = true;
    QVariantList m_states;
    QHash<QString, QVariantList> m_stripZones;
    QHash<QString, QVariantMap> m_blueprints;
    QHash<QString, StagedEntry> m_staged;
    int m_stageEntryCalls = 0;
    int m_stageTemplateCalls = 0;
};

class ProxyController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)

public:
    explicit ProxyController(QVariantMap parts, QObject* parent = nullptr)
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

class TestPlacementScreensPages : public QObject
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

    static QVariantList sampleLayouts()
    {
        return {
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("{11111111-1111-1111-1111-111111111111}")},
                {QStringLiteral("displayName"), QStringLiteral("Priority Grid")},
                {QStringLiteral("category"), 0},
                {QStringLiteral("isAutotile"), false},
                {QStringLiteral("autoAssign"), false},
                {QStringLiteral("aspectRatioClass"), QStringLiteral("standard")},
                {QStringLiteral("zones"),
                 QVariantList{
                     QVariantMap{{QStringLiteral("x"), 0.0},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.55},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 1}},
                     QVariantMap{{QStringLiteral("x"), 0.55},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.45},
                                 {QStringLiteral("height"), 0.5},
                                 {QStringLiteral("zoneNumber"), 2}},
                     QVariantMap{{QStringLiteral("x"), 0.55},
                                 {QStringLiteral("y"), 0.5},
                                 {QStringLiteral("width"), 0.45},
                                 {QStringLiteral("height"), 0.5},
                                 {QStringLiteral("zoneNumber"), 3}},
                 }},
            },
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("{22222222-2222-2222-2222-222222222222}")},
                {QStringLiteral("displayName"), QStringLiteral("Three Columns")},
                {QStringLiteral("category"), 0},
                {QStringLiteral("isAutotile"), false},
                {QStringLiteral("autoAssign"), true},
                {QStringLiteral("aspectRatioClass"), QStringLiteral("standard")},
                {QStringLiteral("zones"),
                 QVariantList{
                     QVariantMap{{QStringLiteral("x"), 0.0},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.333},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 1}},
                     QVariantMap{{QStringLiteral("x"), 0.333},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.334},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 2}},
                     QVariantMap{{QStringLiteral("x"), 0.667},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.333},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 3}},
                 }},
            },
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("autotile:bsp")},
                {QStringLiteral("displayName"), QStringLiteral("BSP")},
                {QStringLiteral("category"), 1},
                {QStringLiteral("isAutotile"), true},
                {QStringLiteral("zones"),
                 QVariantList{
                     QVariantMap{{QStringLiteral("x"), 0.0},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 1}},
                     QVariantMap{{QStringLiteral("x"), 0.5},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 0.5},
                                 {QStringLiteral("zoneNumber"), 2}},
                     QVariantMap{{QStringLiteral("x"), 0.5},
                                 {QStringLiteral("y"), 0.5},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 0.5},
                                 {QStringLiteral("zoneNumber"), 3}},
                 }},
            },
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("autotile:master-stack")},
                {QStringLiteral("displayName"), QStringLiteral("Master Stack")},
                {QStringLiteral("category"), 1},
                {QStringLiteral("isAutotile"), true},
                {QStringLiteral("zones"),
                 QVariantList{
                     QVariantMap{{QStringLiteral("x"), 0.0},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.6},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 1}},
                     QVariantMap{{QStringLiteral("x"), 0.6},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.4},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 2}},
                 }},
            },
            QVariantMap{
                {QStringLiteral("id"), QStringLiteral("{33333333-3333-3333-3333-333333333333}")},
                {QStringLiteral("displayName"), QStringLiteral("Wide Strip")},
                {QStringLiteral("category"), 2},
                {QStringLiteral("isScrollingTemplate"), true},
                {QStringLiteral("zones"),
                 QVariantList{
                     QVariantMap{{QStringLiteral("x"), 0.0},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 1}},
                     QVariantMap{{QStringLiteral("x"), 0.5},
                                 {QStringLiteral("y"), 0.0},
                                 {QStringLiteral("width"), 0.5},
                                 {QStringLiteral("height"), 1.0},
                                 {QStringLiteral("zoneNumber"), 2}},
                 }},
            },
        };
    }

    static QString firstLayoutIdOfCategory(QObject* catalog, int category)
    {
        const QVariantList layouts = catalog->property("layouts").toList();
        for (const QVariant& item : layouts) {
            const QVariantMap map = item.toMap();
            int cat = 0;
            if (map.value(QStringLiteral("isScrollingTemplate")).toBool()) {
                cat = 2;
            } else if (map.contains(QStringLiteral("category"))) {
                cat = map.value(QStringLiteral("category")).toInt();
            } else if (map.value(QStringLiteral("isAutotile")).toBool()) {
                cat = 1;
            }
            if (cat == category) {
                return map.value(QStringLiteral("id")).toString();
            }
        }
        return {};
    }

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(
            QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop|invalid context")));
    }

    void qmlSources_haveZeroKirigamiZeroControlsZeroMotionAndZeroPercentN()
    {
        const QStringList files{
            QStringLiteral("qml/pages/screens/DisplayMap.qml"),
            QStringLiteral("qml/pages/screens/MonitorOverview.qml"),
            QStringLiteral("qml/pages/screens/MonitorOverviewTile.qml"),
            QStringLiteral("qml/pages/screens/MonitorModePreviews.qml"),
            QStringLiteral("qml/pages/screens/MonitorStatePage.qml"),
            QStringLiteral("qml/pages/screens/PerScreenOverrideHelper.qml"),
            QStringLiteral("qml/pages/screens/VirtualScreenPreview.qml"),
            QStringLiteral("qml/pages/screens/VirtualScreensPage.qml"),
        };
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
        }
    }

    void monitorOverview_tilesRenderSelectAndClearFilter()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QQmlEngine engine;
        QQmlComponent comp(&engine);
        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var screensData: []
                property var tilesData: []
                property string pickedScreen: ""
                property alias overviewItem: overview
                width: 860
                height: 240
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }
                MonitorOverview {
                    id: overview
                    width: parent.width
                    y: Metrics.space16
                    screens: win.screensData
                    tiles: win.tilesData
                    selectedScreenId: win.pickedScreen
                    onMonitorSelected: screenId => win.pickedScreen = screenId
                }
            }
        )");
        comp.setData(qml, QUrl(QStringLiteral("qrc:/test/MonitorOverviewHost.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));

        const QVariantList tiles{
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("DP-1")},
                        {QStringLiteral("layoutName"), QStringLiteral("Columns")},
                        {QStringLiteral("engineEnabled"), true},
                        {QStringLiteral("ruleCount"), 1},
                        {QStringLiteral("assigned"), true},
                        {QStringLiteral("locked"), false}},
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("HDMI-A-1")},
                        {QStringLiteral("layoutName"), QStringLiteral("Priority Grid")},
                        {QStringLiteral("engineEnabled"), true},
                        {QStringLiteral("ruleCount"), 3},
                        {QStringLiteral("assigned"), true},
                        {QStringLiteral("locked"), true}},
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("DP-2")},
                        {QStringLiteral("layoutName"), QString()},
                        {QStringLiteral("engineEnabled"), false},
                        {QStringLiteral("ruleCount"), 0},
                        {QStringLiteral("assigned"), false},
                        {QStringLiteral("locked"), false}},
        };

        std::unique_ptr<QObject> winObj(comp.createWithInitialProperties({
            {QStringLiteral("screensData"), sampleScreens()},
            {QStringLiteral("tilesData"), tiles},
        }));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* overview = winObj->property("overviewItem").value<QQuickItem*>();
        QVERIFY(overview != nullptr);
        auto* tile0 = findVisualChild(overview, QStringLiteral("monitorOverviewTile_0"));
        auto* tile1 = findVisualChild(overview, QStringLiteral("monitorOverviewTile_1"));
        auto* tile2 = findVisualChild(overview, QStringLiteral("monitorOverviewTile_2"));
        QVERIFY(tile0 != nullptr);
        QVERIFY(tile1 != nullptr);
        QVERIFY(tile2 != nullptr);

        QVERIFY(QMetaObject::invokeMethod(tile0, "clicked"));
        QTRY_COMPARE(winObj->property("pickedScreen").toString(), QStringLiteral("DP-1"));
        QCOMPARE(tile0->property("selected").toBool(), true);

        // Clicking active tile again clears the monitor filter.
        QVERIFY(QMetaObject::invokeMethod(tile0, "clicked"));
        QTRY_COMPARE(winObj->property("pickedScreen").toString(), QString());
        QCOMPARE(tile0->property("selected").toBool(), false);

        // Return and Enter keys toggle monitor selection as well.
        window->requestActivate();
        tile0->forceActiveFocus();
        QTRY_VERIFY(tile0->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(winObj->property("pickedScreen").toString(), QStringLiteral("DP-1"));
        QCOMPARE(tile0->property("selected").toBool(), true);
        QTest::keyClick(window, Qt::Key_Enter);
        QTRY_COMPARE(winObj->property("pickedScreen").toString(), QString());
        QCOMPARE(tile0->property("selected").toBool(), false);

        // A nameless output (empty name and screenId) must not appear selected when no filter is active.
        QVariantList screensWithNameless = sampleScreens();
        screensWithNameless.append(QVariantMap{
            {QStringLiteral("name"), QString()},
            {QStringLiteral("screenId"), QString()},
            {QStringLiteral("displayLabel"), QString()},
        });
        winObj->setProperty("screensData", screensWithNameless);
        QQuickItem* namelessTile = nullptr;
        QTRY_VERIFY((namelessTile = findVisualChild(overview, QStringLiteral("monitorOverviewTile_3"))) != nullptr);
        QCOMPARE(winObj->property("pickedScreen").toString(), QString());
        QCOMPARE(namelessTile->property("selected").toBool(), false);
    }

    void monitorStatePage_multiMonitorModeLayoutAlgorithmTemplateAndReload()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        FakeCatalog fakeCatalog(sampleLayouts());
        const QString snapLayoutId = firstLayoutIdOfCategory(&fakeCatalog, 0);
        const QString tilingFullId = firstLayoutIdOfCategory(&fakeCatalog, 1);
        const QString templateId = firstLayoutIdOfCategory(&fakeCatalog, 2);
        QVERIFY2(!snapLayoutId.isEmpty(), "Expected at least one snapping layout");
        QVERIFY2(!tilingFullId.isEmpty(), "Expected at least one tiling algorithm");
        const QString tilingBareId = tilingFullId.mid(QStringLiteral("autotile:").size());

        FakeScope fakeScope(sampleScreens());
        FakeAssignments fakeAssignments;
        fakeAssignments.setScreenStates({
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("DP-1")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 0},
                {QStringLiteral("layoutId"), snapLayoutId},
                {QStringLiteral("layoutName"), QStringLiteral("Bundled Snap")},
                {QStringLiteral("layoutIdExplicit"), true},
                {QStringLiteral("algorithmId"), tilingBareId},
                {QStringLiteral("algorithmName"), tilingBareId},
                {QStringLiteral("algorithmIdExplicit"), false},
                {QStringLiteral("scrollingTemplateId"), QString()},
                {QStringLiteral("scrollingTemplateName"), QString()},
            },
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("HDMI-A-1")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 1},
                {QStringLiteral("layoutId"), snapLayoutId},
                {QStringLiteral("layoutIdExplicit"), false},
                {QStringLiteral("algorithmId"), tilingBareId},
                {QStringLiteral("algorithmName"), tilingBareId},
                {QStringLiteral("algorithmIdExplicit"), true},
                {QStringLiteral("scrollingTemplateId"), QString()},
                {QStringLiteral("scrollingTemplateName"), QString()},
            },
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("DP-2")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 2},
                {QStringLiteral("layoutId"), QString()},
                {QStringLiteral("layoutIdExplicit"), false},
                {QStringLiteral("algorithmId"), QString()},
                {QStringLiteral("algorithmIdExplicit"), false},
                {QStringLiteral("scrollingTemplateId"), templateId},
                {QStringLiteral("scrollingTemplateName"), QStringLiteral("Wide Strip")},
            },
        });
        fakeAssignments.setStripZones(QStringLiteral("DP-2"),
                                      {
                                          QVariantMap{
                                              {QStringLiteral("zoneNumber"), 1},
                                              {QStringLiteral("relativeGeometry"),
                                               QVariantMap{{QStringLiteral("x"), 0.0},
                                                           {QStringLiteral("y"), 0.0},
                                                           {QStringLiteral("width"), 1.0},
                                                           {QStringLiteral("height"), 0.5}}},
                                          },
                                          QVariantMap{
                                              {QStringLiteral("zoneNumber"), 2},
                                              {QStringLiteral("relativeGeometry"),
                                               QVariantMap{{QStringLiteral("x"), 0.0},
                                                           {QStringLiteral("y"), 0.5},
                                                           {QStringLiteral("width"), 1.0},
                                                           {QStringLiteral("height"), 0.5}}},
                                          },
                                      });
        fakeAssignments.setBlueprint(QStringLiteral("DP-2"), 1, 3);

        QObject* virtualScreensPart = partOf(h, QStringLiteral("screens"), "virtualScreens");
        QVERIFY(virtualScreensPart != nullptr);

        ProxyController proxyController({
            {QStringLiteral("scope"), QVariant::fromValue<QObject*>(&fakeScope)},
            {QStringLiteral("catalog"), QVariant::fromValue<QObject*>(&fakeCatalog)},
            {QStringLiteral("assignments"), QVariant::fromValue<QObject*>(&fakeAssignments)},
            {QStringLiteral("virtualScreens"), QVariant::fromValue<QObject*>(virtualScreensPart)},
        });

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("screens")), &proxyController, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* screensPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, screensPage));

        auto* page = findVisualChild(screensPage, QStringLiteral("screensOverviewTab"));
        QVERIFY(page != nullptr);

        // Primary monitor DP-1 is auto-selected and renders 3 tiles in DisplayMap.
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-1"));
        auto* tile0 = findVisualChild(page, QStringLiteral("displayMapTile_0"));
        auto* tile1 = findVisualChild(page, QStringLiteral("displayMapTile_1"));
        auto* tile2 = findVisualChild(page, QStringLiteral("displayMapTile_2"));
        QVERIFY(tile0 != nullptr);
        QVERIFY(tile1 != nullptr);
        QVERIFY(tile2 != nullptr);

        // DisplayMap tile T.ToolTip must compute positive implicit dimensions without Phosphor.Style.
        QObject* tip0 = tile0->findChild<QObject*>(QStringLiteral("displayMapTileToolTip_0"));
        QVERIFY(tip0 != nullptr);
        QTRY_VERIFY(tip0->property("implicitWidth").toReal() > 0.0 && tip0->property("implicitHeight").toReal() > 0.0);
        QVERIFY(tip0->property("closePolicy").toInt() != 0);

        // Keyboard Return on a DisplayMap tile picks that monitor.
        window->requestActivate();
        tile1->forceActiveFocus();
        QTRY_VERIFY(tile1->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("HDMI-A-1"));
        tile0->forceActiveFocus();
        QTRY_VERIFY(tile0->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Enter);
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-1"));

        auto* previewCanvas = findVisualChild(page, QStringLiteral("monitorModePreviewCanvas"));
        QVERIFY(previewCanvas != nullptr);
        QTRY_VERIFY(previewCanvas->width() > 0 && previewCanvas->height() > 0);
        QTRY_VERIFY(!previewCanvas->property("windows").toList().isEmpty());

        auto* modeSegmented = findVisualChild(page, QStringLiteral("modeSegmented"));
        auto* snapCombo = findVisualChild(page, QStringLiteral("snappingLayoutCombo"));
        auto* tileCombo = findVisualChild(page, QStringLiteral("tilingAlgorithmCombo"));
        auto* tmplCombo = findVisualChild(page, QStringLiteral("scrollingTemplateCombo"));
        QVERIFY(modeSegmented != nullptr);
        QVERIFY(snapCombo != nullptr);
        QVERIFY(tileCombo != nullptr);
        QVERIFY(tmplCombo != nullptr);

        QCOMPARE(modeSegmented->property("value").toInt(), 0);
        QVERIFY(snapCombo->property("count").toInt() > 2);
        QVERIFY(snapCombo->property("currentIndex").toInt() >= 2);

        // Pick "None" (index 1) in snapping combo -> stages explicit "none".
        snapCombo->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(snapCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(fakeAssignments.stagedAssignment(QStringLiteral("DP-1"), 1, QString())
                         .value(QStringLiteral("layoutId"))
                         .toString(),
                     QStringLiteral("none"));

        // Switch mode to Tiling via Segmented -> stages mode 1 while preserving sibling snapping layout.
        QVERIFY(QMetaObject::invokeMethod(modeSegmented, "picked", Q_ARG(QVariant, 1)));
        QTRY_COMPARE(modeSegmented->property("value").toInt(), 1);
        QCOMPARE(fakeAssignments.stagedAssignment(QStringLiteral("DP-1"), 1, QString())
                     .value(QStringLiteral("mode"))
                     .toInt(),
                 1);
        QCOMPARE(fakeAssignments.stagedAssignment(QStringLiteral("DP-1"), 1, QString())
                     .value(QStringLiteral("layoutId"))
                     .toString(),
                 QStringLiteral("none"));

        // Pick a tiling algorithm in tilingAlgorithmCombo.
        QVERIFY(tileCombo->property("count").toInt() > 2);
        tileCombo->setProperty("currentIndex", 2);
        QVERIFY(QMetaObject::invokeMethod(tileCombo, "activated", Q_ARG(int, 2)));
        QVERIFY(!fakeAssignments.stagedAssignment(QStringLiteral("DP-1"), 1, QString())
                     .value(QStringLiteral("algorithmId"))
                     .toString()
                     .isEmpty());

        // Discard staged edits -> local mode re-syncs back to Snapping (0) cleanly.
        fakeAssignments.clearStaged();
        QTRY_COMPARE(modeSegmented->property("value").toInt(), 0);

        // Switch to DP-2 (Scrolling mode, vertical strip) via DisplayMap tile click.
        QVERIFY(QMetaObject::invokeMethod(tile2, "clicked"));
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-2"));
        QTRY_COMPARE(modeSegmented->property("value").toInt(), 2);
        QTRY_COMPARE(previewCanvas->property("axis").toString(), QStringLiteral("vertical"));
        QTRY_COMPARE(previewCanvas->property("windows").toList().size(), 2);

        auto* scrollingBanner = findVisualChild(page, QStringLiteral("scrollingModeExplainerBanner"));
        QVERIFY(scrollingBanner != nullptr);
        QVERIFY(scrollingBanner->isVisible());
        QVERIFY(scrollingBanner->property("text").toString().contains(QLatin1String("Wide Strip")));

        // Pick explicit "None" template (index 1) -> calls stageTemplate.
        const int beforeTemplateCalls = fakeAssignments.stageTemplateCalls();
        tmplCombo->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(tmplCombo, "activated", Q_ARG(int, 1)));
        QCOMPARE(fakeAssignments.stageTemplateCalls(), beforeTemplateCalls + 1);
        QCOMPARE(fakeAssignments.stagedAssignment(QStringLiteral("DP-2"), 1, QString())
                     .value(QStringLiteral("scrollingTemplateId"))
                     .toString(),
                 QStringLiteral("none"));

        // Daemon going offline shows the warning banner.
        auto* offlineBanner = findVisualChild(page, QStringLiteral("daemonOfflineBanner"));
        QVERIFY(offlineBanner != nullptr);
        QCOMPARE(offlineBanner->isVisible(), false);
        fakeAssignments.setDaemonRunning(false);
        QTRY_COMPARE(offlineBanner->isVisible(), true);
    }

    void virtualScreensPage_presetsSpinBoxesDividersRenameAndRemove()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* virtualScreensPart = partOf(h, QStringLiteral("screens"), "virtualScreens");
        QVERIFY(virtualScreensPart != nullptr);

        FakeScope fakeScope(sampleScreens());
        QVariantMap screenParts = h.parts(QStringLiteral("screens"));
        screenParts.insert(QStringLiteral("scope"), QVariant::fromValue<QObject*>(&fakeScope));
        ProxyController proxyController(screenParts);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("screens")), &proxyController, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* screensPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, screensPage));
        window->requestActivate();

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(screensPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("virtualscreens"))));
        QVERIFY(switched);
        auto* page = findVisualChild(screensPage, QStringLiteral("screensVirtualScreensTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        // Primary monitor DP-1 (2560x1440) is auto-selected.
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-1"));
        QCOMPARE(page->property("_screenWidth").toInt(), 2560);
        QCOMPARE(page->property("_screenHeight").toInt(), 1440);

        auto* preview = findVisualChild(page, QStringLiteral("virtualScreenPreview"));
        auto* colsSpin = findVisualChild(page, QStringLiteral("columnsSpinBox"));
        auto* rowsSpin = findVisualChild(page, QStringLiteral("rowsSpinBox"));
        auto* equalizeBtn = findVisualChild(page, QStringLiteral("equalizeButton"));
        auto* removeBtn = findVisualChild(page, QStringLiteral("removeSubdivisionsButton"));
        auto* preset0 = findVisualChild(page, QStringLiteral("presetCard_0"));
        auto* preset5 = findVisualChild(page, QStringLiteral("presetCard_5"));
        QVERIFY(preview != nullptr);
        QVERIFY(colsSpin != nullptr);
        QVERIFY(rowsSpin != nullptr);
        QVERIFY(equalizeBtn != nullptr);
        QVERIFY(removeBtn != nullptr);
        QVERIFY(preset0 != nullptr);
        QVERIFY(preset5 != nullptr);

        QCOMPARE(colsSpin->property("value").toInt(), 1);
        QCOMPARE(rowsSpin->property("value").toInt(), 1);
        QCOMPARE(equalizeBtn->property("enabled").toBool(), false);
        QCOMPARE(removeBtn->property("enabled").toBool(), false);

        // Apply preset 0 (50% / 50% Horizontal).
        QVERIFY(QMetaObject::invokeMethod(preset0, "clicked"));
        QTRY_COMPARE(colsSpin->property("value").toInt(), 2);
        QCOMPARE(rowsSpin->property("value").toInt(), 1);
        QCOMPARE(equalizeBtn->property("enabled").toBool(), true);
        QCOMPARE(removeBtn->property("enabled").toBool(), true);
        QVERIFY(findVisualChild(preview, QStringLiteral("virtualScreenRegion_0")) != nullptr);
        QVERIFY(findVisualChild(preview, QStringLiteral("virtualScreenRegion_1")) != nullptr);
        auto* regionTitle0 = findVisualChild(preview, QStringLiteral("virtualScreenRegionTitle_0"));
        auto* regionDetail0 = findVisualChild(preview, QStringLiteral("virtualScreenRegionDetail_0"));
        QVERIFY(regionTitle0 != nullptr);
        QVERIFY(regionDetail0 != nullptr);
        QTRY_VERIFY(regionTitle0->width() > 20 && regionTitle0->height() > 0);
        QTRY_VERIFY(regionDetail0->width() > 20 && regionDetail0->height() > 0);
        QVERIFY(findVisualChild(preview, QStringLiteral("columnDivider_0")) != nullptr);

        // Move column divider to 0.65 -> updates staged regions.
        QVERIFY(QMetaObject::invokeMethod(preview, "columnDividerMoved", Q_ARG(int, 0), Q_ARG(double, 0.65)));
        const QVariantList afterDrag = page->property("_pendingScreens").toList();
        QCOMPARE(afterDrag.size(), 2);
        QVERIFY(std::abs(afterDrag.at(0).toMap().value(QStringLiteral("width")).toDouble() - 0.65) < 0.01);
        QVERIFY(std::abs(afterDrag.at(1).toMap().value(QStringLiteral("width")).toDouble() - 0.35) < 0.01);

        // Equalize resets splits back to 50% / 50%.
        QVERIFY(QMetaObject::invokeMethod(equalizeBtn, "clicked"));
        const QVariantList afterEq = page->property("_pendingScreens").toList();
        QCOMPARE(afterEq.size(), 2);
        QVERIFY(std::abs(afterEq.at(0).toMap().value(QStringLiteral("width")).toDouble() - 0.5) < 0.01);

        // Rename region 0 via regionNameField_0.
        auto* nameField0 = findVisualChild(page, QStringLiteral("regionNameField_0"));
        QVERIFY(nameField0 != nullptr);
        nameField0->setProperty("text", QStringLiteral("Primary Half"));
        QVERIFY(QMetaObject::invokeMethod(nameField0, "editingFinished"));
        QTRY_COMPARE(
            page->property("_pendingScreens").toList().at(0).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Primary Half"));

        // Apply 2x2 Grid preset (presetCard_5) while columnsSpinBox has focus -> focused SpinBox syncs cleanly.
        colsSpin->forceActiveFocus();
        auto* spinInput = colsSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("garbage"));
        // Verify non-numeric parsing via _parseCountSpin returns fallback with zero warnings.
        int parsedFallback = 0;
        QVERIFY(QMetaObject::invokeMethod(page, "_parseCountSpin", Q_RETURN_ARG(int, parsedFallback),
                                          Q_ARG(QString, QStringLiteral("not-a-number")), Q_ARG(QVariant, QLocale::c()),
                                          Q_ARG(int, 2), Q_ARG(int, 1), Q_ARG(int, 10)));
        QCOMPARE(parsedFallback, 2);

        QVERIFY(QMetaObject::invokeMethod(preset5, "clicked"));
        QTRY_COMPARE(colsSpin->property("value").toInt(), 2);
        QTRY_COMPARE(rowsSpin->property("value").toInt(), 2);
        QTRY_COMPARE(spinInput->property("text").toString(), QStringLiteral("2"));
        QVERIFY(findVisualChild(preview, QStringLiteral("columnDivider_0")) != nullptr);
        QVERIFY(findVisualChild(preview, QStringLiteral("rowDivider_0")) != nullptr);

        // Move row divider to 0.40 -> updates top/bottom row heights.
        QVERIFY(QMetaObject::invokeMethod(preview, "rowDividerMoved", Q_ARG(int, 0), Q_ARG(double, 0.40)));
        const QVariantList afterRowDrag = page->property("_pendingScreens").toList();
        QCOMPARE(afterRowDrag.size(), 4);
        QVERIFY(std::abs(afterRowDrag.at(0).toMap().value(QStringLiteral("height")).toDouble() - 0.40) < 0.01);
        QVERIFY(std::abs(afterRowDrag.at(2).toMap().value(QStringLiteral("height")).toDouble() - 0.60) < 0.01);

        // Remove Subdivisions clears pending screens and resets spinboxes to 1x1.
        colsSpin->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(removeBtn, "clicked"));
        QTRY_VERIFY(page->property("_pendingScreens").toList().isEmpty());
        QTRY_COMPARE(colsSpin->property("value").toInt(), 1);
        QTRY_COMPARE(rowsSpin->property("value").toInt(), 1);
        QTRY_COMPARE(spinInput->property("text").toString(), QStringLiteral("1"));

        // Switch to portrait monitor DP-2 (1080x1920) -> preview becomes portrait.
        auto* tile2 = findVisualChild(page, QStringLiteral("displayMapTile_2"));
        QVERIFY(tile2 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(tile2, "clicked"));
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-2"));
        QTRY_COMPARE(page->property("_screenWidth").toInt(), 1080);
        QCOMPARE(page->property("_screenHeight").toInt(), 1920);
        QTRY_VERIFY(preview->height() > preview->width());
        auto* summary = findVisualChild(page, QStringLiteral("virtualScreensSummaryText"));
        QVERIFY(summary != nullptr);
        QVERIFY(summary->property("text").toString().contains(QLatin1String("Portrait")));

        // The count of the screens goes to the catalog, which has more than one plural form.
        const auto gridText = [page, summary](int columns, int rows) {
            const bool called = QMetaObject::invokeMethod(page, "_redistributeGrid", Q_ARG(QVariant, QVariant(columns)),
                                                          Q_ARG(QVariant, QVariant(rows)));
            return called ? summary->property("text").toString().section(QStringLiteral(" \u00b7 "), -1)
                          : QStringLiteral("not called");
        };
        QCOMPARE(gridText(2, 2), QStringLiteral("2\u00d72 Grid (4 screens)"));
        PluralFormsTranslator translator("PhosphorPlacementSettings");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto removeTranslator = qScopeGuard([&translator] {
            QCoreApplication::removeTranslator(&translator);
        });
        QCOMPARE(gridText(3, 2), QStringLiteral("many: 3\u00d72 Grid (6 screen)"));
        QCOMPARE(gridText(2, 2), QStringLiteral("few: 2\u00d72 Grid (4 screen)"));
    }

    void virtualScreensPage_focusedSpinBoxAndRegionFieldRegressions()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* virtualScreensPart = partOf(h, QStringLiteral("screens"), "virtualScreens");
        QVERIFY(virtualScreensPart != nullptr);

        FakeScope fakeScope(sampleScreens());
        QVariantMap screenParts = h.parts(QStringLiteral("screens"));
        screenParts.insert(QStringLiteral("scope"), QVariant::fromValue<QObject*>(&fakeScope));
        ProxyController proxyController(screenParts);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("screens")), &proxyController, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* screensPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, screensPage));
        window->requestActivate();

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(screensPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("virtualscreens"))));
        QVERIFY(switched);
        auto* page = findVisualChild(screensPage, QStringLiteral("screensVirtualScreensTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-1"));

        auto* colsSpin = findVisualChild(page, QStringLiteral("columnsSpinBox"));
        auto* rowsSpin = findVisualChild(page, QStringLiteral("rowsSpinBox"));
        auto* removeBtn = findVisualChild(page, QStringLiteral("removeSubdivisionsButton"));
        auto* preset0 = findVisualChild(page, QStringLiteral("presetCard_0"));
        auto* preset5 = findVisualChild(page, QStringLiteral("presetCard_5"));
        auto* tile0 = findVisualChild(page, QStringLiteral("displayMapTile_0"));
        auto* tile1 = findVisualChild(page, QStringLiteral("displayMapTile_1"));
        QVERIFY(colsSpin != nullptr);
        QVERIFY(rowsSpin != nullptr);
        QVERIFY(removeBtn != nullptr);
        QVERIFY(preset0 != nullptr);
        QVERIFY(preset5 != nullptr);
        QVERIFY(tile0 != nullptr);
        QVERIFY(tile1 != nullptr);

        auto* spinInput = colsSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(spinInput != nullptr);

        auto hasStaged = [&](const QString& screenId) {
            bool res = false;
            QMetaObject::invokeMethod(virtualScreensPart, "hasStagedConfig", Q_RETURN_ARG(bool, res),
                                      Q_ARG(QString, screenId));
            return res;
        };
        auto stagedFor = [&](const QString& screenId) {
            QVariantList res;
            QMetaObject::invokeMethod(virtualScreensPart, "stagedConfig", Q_RETURN_ARG(QVariantList, res),
                                      Q_ARG(QString, screenId));
            return res;
        };
        auto typeInto = [&](QQuickItem* inputItem, const QString& text) {
            inputItem->forceActiveFocus();
            QVERIFY(QTest::qWaitFor([&]() {
                return inputItem->hasActiveFocus();
            }));
            inputItem->setProperty("text", QString());
            for (const QChar ch : text) {
                QTest::keyClick(window, ch.toLatin1());
            }
            QCOMPARE(inputItem->property("text").toString(), text);
        };

        // (b.1) Focused columnsSpinBox with valid uncommitted "4" must not clobber Preset click.
        QVERIFY(QMetaObject::invokeMethod(preset0, "clicked"));
        QTRY_COMPARE(colsSpin->property("value").toInt(), 2);
        QCOMPARE(page->property("_pendingScreens").toList().size(), 2);

        typeInto(spinInput, QStringLiteral("4"));
        QVERIFY(colsSpin->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(preset5, "clicked"));
        QTRY_COMPARE(colsSpin->property("value").toInt(), 2);
        QCOMPARE(rowsSpin->property("value").toInt(), 2);
        QCOMPARE(spinInput->property("text").toString(), QStringLiteral("2"));
        QCOMPARE(page->property("_pendingScreens").toList().size(), 4);
        QCOMPARE(stagedFor(QStringLiteral("DP-1")).size(), 4);

        // (b.2) Focused columnsSpinBox with valid uncommitted "4" must not re-stage on Remove Subdivisions.
        typeInto(spinInput, QStringLiteral("4"));
        QVERIFY(colsSpin->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(removeBtn, "clicked"));
        QTRY_VERIFY(page->property("_pendingScreens").toList().isEmpty());
        QVERIFY(stagedFor(QStringLiteral("DP-1")).isEmpty());
        QCOMPARE(colsSpin->property("value").toInt(), 1);
        QCOMPARE(rowsSpin->property("value").toInt(), 1);
        QCOMPARE(spinInput->property("text").toString(), QStringLiteral("1"));

        // (b.3) Focused columnsSpinBox with valid uncommitted "4" must not re-stage on Discard.
        QVERIFY(QMetaObject::invokeMethod(preset0, "clicked"));
        QTRY_COMPARE(page->property("_pendingScreens").toList().size(), 2);
        QVERIFY(hasStaged(QStringLiteral("DP-1")));

        typeInto(spinInput, QStringLiteral("4"));
        QVERIFY(colsSpin->hasActiveFocus());
        h.app.discardAll();
        QTRY_VERIFY(!hasStaged(QStringLiteral("DP-1")));
        QVERIFY(page->property("_pendingScreens").toList().isEmpty());
        QCOMPARE(colsSpin->property("value").toInt(), 1);
        QCOMPARE(rowsSpin->property("value").toInt(), 1);
        QCOMPARE(spinInput->property("text").toString(), QStringLiteral("1"));

        // (c.1) In-place rename retains regionNameField_0 delegate instead of destroying it.
        QVERIFY(QMetaObject::invokeMethod(preset0, "clicked"));
        QTRY_COMPARE(page->property("_pendingScreens").toList().size(), 2);
        QPointer<QQuickItem> nameField0 = findVisualChild(page, QStringLiteral("regionNameField_0"));
        QVERIFY(nameField0 != nullptr);

        typeInto(nameField0, QStringLiteral("Primary Half"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(
            page->property("_pendingScreens").toList().at(0).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Primary Half"));
        QVERIFY(!nameField0.isNull());
        QCOMPARE(findVisualChild(page, QStringLiteral("regionNameField_0")), nameField0.data());

        // (c.2) Focused regionNameField_0 with uncommitted text must not corrupt a newly-selected monitor.
        typeInto(nameField0, QStringLiteral("Uncommitted DP1"));
        QVERIFY(QMetaObject::invokeMethod(tile1, "clicked"));
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("HDMI-A-1"));
        QVERIFY(!hasStaged(QStringLiteral("HDMI-A-1")));
        QVERIFY(page->property("_pendingScreens").toList().isEmpty());
        QCOMPARE(stagedFor(QStringLiteral("DP-1")).at(0).toMap().value(QStringLiteral("displayName")).toString(),
                 QStringLiteral("Primary Half"));

        // (c.3) Focused regionNameField_0 with uncommitted text must not corrupt a preset click.
        QVERIFY(QMetaObject::invokeMethod(tile0, "clicked"));
        QTRY_COMPARE(page->property("_selectedScreen").toString(), QStringLiteral("DP-1"));
        QTRY_COMPARE(page->property("_pendingScreens").toList().size(), 2);

        QQuickItem* dp1Field0 = findVisualChild(page, QStringLiteral("regionNameField_0"));
        QVERIFY(dp1Field0 != nullptr);
        typeInto(dp1Field0, QStringLiteral("Uncommitted Preset"));
        QVERIFY(QMetaObject::invokeMethod(preset5, "clicked"));
        QTRY_COMPARE(page->property("_pendingScreens").toList().size(), 4);
        QCOMPARE(
            page->property("_pendingScreens").toList().at(0).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Top-Left"));
        QCOMPARE(stagedFor(QStringLiteral("DP-1")).at(0).toMap().value(QStringLiteral("displayName")).toString(),
                 QStringLiteral("Top-Left"));
        QTRY_COMPARE(findVisualChild(page, QStringLiteral("regionNameField_0"))->property("text").toString(),
                     QStringLiteral("Top-Left"));

        // (c.4) Shrinking region count (4 -> 2) with focused last region emits zero warnings and does not corrupt.
        QQuickItem* dp1Field3 = findVisualChild(page, QStringLiteral("regionNameField_3"));
        QVERIFY(dp1Field3 != nullptr);
        typeInto(dp1Field3, QStringLiteral("Uncommitted Last"));
        QVERIFY(QMetaObject::invokeMethod(preset0, "clicked"));
        QTRY_COMPARE(page->property("_pendingScreens").toList().size(), 2);
        QCOMPARE(
            page->property("_pendingScreens").toList().at(0).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Left"));
        QCOMPARE(
            page->property("_pendingScreens").toList().at(1).toMap().value(QStringLiteral("displayName")).toString(),
            QStringLiteral("Right"));

        // (c.5) Focused regionNameField_0 with uncommitted text must not corrupt post-discard state.
        QQuickItem* discardField0 = findVisualChild(page, QStringLiteral("regionNameField_0"));
        QVERIFY(discardField0 != nullptr);
        typeInto(discardField0, QStringLiteral("Uncommitted Discard"));
        h.app.discardAll();
        QTRY_VERIFY(!hasStaged(QStringLiteral("DP-1")));
        QVERIFY(page->property("_pendingScreens").toList().isEmpty());
        QCOMPARE(colsSpin->property("value").toInt(), 1);
        QCOMPARE(rowsSpin->property("value").toInt(), 1);
    }

    void offscreenSoftwareRender_overviewAndVirtualScreensLightAndDark()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* virtualScreensPart = partOf(h, QStringLiteral("screens"), "virtualScreens");
        QVERIFY(virtualScreensPart != nullptr);

        FakeCatalog fakeCatalog(sampleLayouts());
        const QString snapLayoutId = firstLayoutIdOfCategory(&fakeCatalog, 0);
        const QString tilingFullId = firstLayoutIdOfCategory(&fakeCatalog, 1);
        QVERIFY(!snapLayoutId.isEmpty());
        QVERIFY(!tilingFullId.isEmpty());
        const QString tilingBareId = tilingFullId.mid(QStringLiteral("autotile:").size());

        FakeScope fakeScope(sampleScreens());
        FakeAssignments fakeAssignments;
        fakeAssignments.setScreenStates({
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("DP-1")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 0},
                {QStringLiteral("layoutId"), snapLayoutId},
                {QStringLiteral("layoutIdExplicit"), true},
                {QStringLiteral("algorithmId"), tilingBareId},
                {QStringLiteral("algorithmIdExplicit"), false},
                {QStringLiteral("scrollingTemplateId"), QString()},
                {QStringLiteral("scrollingTemplateName"), QString()},
            },
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("HDMI-A-1")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 1},
                {QStringLiteral("layoutId"), snapLayoutId},
                {QStringLiteral("layoutIdExplicit"), false},
                {QStringLiteral("algorithmId"), tilingBareId},
                {QStringLiteral("algorithmIdExplicit"), true},
                {QStringLiteral("scrollingTemplateId"), QString()},
                {QStringLiteral("scrollingTemplateName"), QString()},
            },
            QVariantMap{
                {QStringLiteral("screenId"), QStringLiteral("DP-2")},
                {QStringLiteral("virtualDesktop"), 1},
                {QStringLiteral("activity"), QString()},
                {QStringLiteral("mode"), 2},
                {QStringLiteral("layoutId"), QString()},
                {QStringLiteral("layoutIdExplicit"), false},
                {QStringLiteral("algorithmId"), QString()},
                {QStringLiteral("algorithmIdExplicit"), false},
                {QStringLiteral("scrollingTemplateId"), QString()},
                {QStringLiteral("scrollingTemplateName"), QString()},
            },
        });

        // Pre-stage a clean 60% / 40% split on DP-1 so Virtual Screens renders populated regions + divider.
        const QVariantList initialSplit{
            QVariantMap{{QStringLiteral("x"), 0.0},
                        {QStringLiteral("y"), 0.0},
                        {QStringLiteral("width"), 0.6},
                        {QStringLiteral("height"), 1.0},
                        {QStringLiteral("displayName"), QStringLiteral("Main")}},
            QVariantMap{{QStringLiteral("x"), 0.6},
                        {QStringLiteral("y"), 0.0},
                        {QStringLiteral("width"), 0.4},
                        {QStringLiteral("height"), 1.0},
                        {QStringLiteral("displayName"), QStringLiteral("Side")}},
        };
        QVERIFY(QMetaObject::invokeMethod(virtualScreensPart, "stage", Q_ARG(QString, QStringLiteral("DP-1")),
                                          Q_ARG(QVariantList, initialSplit)));

        ProxyController screensProxy({
            {QStringLiteral("scope"), QVariant::fromValue<QObject*>(&fakeScope)},
            {QStringLiteral("catalog"), QVariant::fromValue<QObject*>(&fakeCatalog)},
            {QStringLiteral("assignments"), QVariant::fromValue<QObject*>(&fakeAssignments)},
            {QStringLiteral("virtualScreens"), QVariant::fromValue<QObject*>(virtualScreensPart)},
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W1C_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        QQmlEngine engine;
        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName,
                                    const std::function<void(QQuickItem*)>& prepare = {}) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, pageUrl, pageController, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));

            if (prepare) {
                prepare(page);
                if (QTest::currentTestFailed()) {
                    return;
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

        const auto waitOverviewSettled = [](QQuickItem* page) {
            auto* overviewTab = findVisualChild(page, QStringLiteral("screensOverviewTab"));
            QVERIFY(overviewTab != nullptr);
            auto* canvas = findVisualChild(overviewTab, QStringLiteral("monitorModePreviewCanvas"));
            QVERIFY(canvas != nullptr);
            QTRY_VERIFY(canvas->width() > 0 && canvas->height() > 0);
            QTRY_VERIFY(!canvas->property("windows").toList().isEmpty());
        };

        const auto waitVirtualScreensSettled = [](QQuickItem* page) {
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("virtualscreens"))));
            QVERIFY(switched);
            auto* vsTab = findVisualChild(page, QStringLiteral("screensVirtualScreensTab"));
            QVERIFY(vsTab != nullptr);
            QTRY_VERIFY(vsTab->isVisible());
            auto* preview = findVisualChild(vsTab, QStringLiteral("virtualScreenPreview"));
            QVERIFY(preview != nullptr);
            QTRY_VERIFY(preview->width() > 0 && preview->height() > 0);
            QTRY_VERIFY(findVisualChild(preview, QStringLiteral("virtualScreenRegion_0")) != nullptr);
            QTRY_VERIFY(findVisualChild(preview, QStringLiteral("columnDivider_0")) != nullptr);
        };

        renderPage(h.qmlSource(QStringLiteral("screens")), &screensProxy, true, QStringLiteral("overview-dark.png"),
                   waitOverviewSettled);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("screens")), &screensProxy, false, QStringLiteral("overview-light.png"),
                   waitOverviewSettled);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("screens")), &screensProxy, true,
                   QStringLiteral("virtual-screens-dark.png"), waitVirtualScreensSettled);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("screens")), &screensProxy, false,
                   QStringLiteral("virtual-screens-light.png"), waitVirtualScreensSettled);
    }

    /// Destroying the five SettingsFlickable-rooted consolidated pages (via Loader
    /// deactivation as PageHost does when switching pages, or direct window
    /// teardown) must not call unregisterSearchAnchor() into a closing
    /// SettingsFlickable context ("invalid context").
    void consolidatedPages_teardownHasNoInvalidContextWarnings()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("invalid context")));

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        struct Case
        {
            QString pageId;
            QStringList expectedAnchors;
        };
        const QList<Case> cases{
            {QStringLiteral("screens"), {QStringLiteral("overview"), QStringLiteral("virtualScreens")}},
            {QStringLiteral("workspaces"),
             {QStringLiteral("workspacesBehavior"), QStringLiteral("workspacesNamedList"),
              QStringLiteral("workspacesNamedAdd")}},
            {QStringLiteral("shortcuts"),
             {QStringLiteral("snappingQuickShortcuts"), QStringLiteral("tilingQuickShortcuts"),
              QStringLiteral("scrollingQuickShortcuts"), QStringLiteral("workspaceVerbShortcuts"),
              QStringLiteral("workspaceQuickShortcuts")}},
            {QStringLiteral("gestures"),
             {QStringLiteral("gesturesGeneral"), QStringLiteral("gesturesEnabled"),
              QStringLiteral("gesturesPinchThreshold"), QStringLiteral("gesturesScrolling"),
              QStringLiteral("gesturesAutotiling"), QStringLiteral("gesturesSnapping")}},
            {QStringLiteral("compatibility"), {QStringLiteral("resetDefaults")}},
        };

        QQmlEngine engine;
        for (const Case& entry : cases) {
            auto* controller = h.controller(entry.pageId);
            QVERIFY2(controller != nullptr, qPrintable(entry.pageId));

            for (const bool deactivateViaLoader : {true, false}) {
                std::unique_ptr<QObject> winObj =
                    createWindowHost(engine, h.qmlSource(entry.pageId), controller, &h.app);
                QVERIFY2(winObj != nullptr, qPrintable(entry.pageId));

                QQuickWindow* window = nullptr;
                QQuickItem* page = nullptr;
                QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(entry.pageId));

                // Wait until all expected search anchors have registered on the SettingsFlickable.
                for (const QString& anchor : entry.expectedAnchors) {
                    QTRY_VERIFY2(page->property("_searchAnchors").toMap().contains(anchor),
                                 qPrintable(entry.pageId + QLatin1Char(':') + anchor));
                }

                const QPointer<QQuickItem> pageGuard(page);
                if (deactivateViaLoader) {
                    auto* loader = window->findChild<QQuickItem*>(QStringLiteral("pageLoader"));
                    QVERIFY2(loader != nullptr, qPrintable(entry.pageId));
                    QVERIFY2(loader->setProperty("active", false), qPrintable(entry.pageId));
                    QTRY_VERIFY2(pageGuard.isNull(), qPrintable(entry.pageId));
                }

                winObj.reset();
                QCoreApplication::processEvents();
                QTRY_VERIFY2(pageGuard.isNull(), qPrintable(entry.pageId));
            }
        }
    }
};

QTEST_MAIN(TestPlacementScreensPages)
#include "test_placement_screens_pages.moc"
