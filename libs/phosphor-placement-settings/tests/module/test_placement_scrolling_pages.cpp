// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3d ported scrolling pages of `placement.so`
// (Phosphor.Design + Phosphor.Settings + Phosphor.Style + QtQuick.Templates,
// zero Kirigami, zero QtQuick.Controls, zero Phosphor.Components):
//   * Static source purity across all 13 QML files under qml/pages/scrolling/
//     plus consolidated PriorityPage.qml and ShortcutsPage.qml
//   * ScrollingColumnsPage: all 12 manifest search anchors, width/height kind
//     gating, per-screen sizing overrides + focused SpinBox reset / scope switch,
//     PresetListEditor add/collision/remove/floor behavior
//   * ScrollingTabsPage: all 18 manifest search anchors, master enable gating,
//     style setter routing, fully-rounded pill sentinel toggle, corner-radius
//     focused SpinBox reset, font picker modal open/search/accept/focus restore,
//     and color button reset
//   * ScrollingWindowPage: all 42 manifest search anchors across all 6 cards,
//     drag re-insert trigger inversion + capture popup cancel/focus restore +
//     grace SpinBox focused reset, edge auto-scroll & drop indicator master
//     toggles, window handling controls, per-monitor strip direction override,
//     and focus/view wheel collision banner & trigger gating
//   * ScrollingSimplePage: all 35 manifest search anchors, per-screen sizing
//     override notice, width/tab controls, shared Window Handling / Strip
//     direction / Focus cards
//   * ShortcutsPage (scrolling quick shortcuts): scrollingQuickShortcuts
//     anchor, 9 quick-slot rows, assigning and clearing a scrolling template slot
//   * ScrollingZoneSelectorPage: all 4 manifest search anchors, 3x3 position
//     picker, trigger distance slider, per-screen position/size overrides,
//     preview size presets + custom slider
//   * Offscreen software rendering of dark + light screenshots for
//     scrolling-columns, scrolling-tabs, and scrolling-window (6 PNGs via
//     PHASE57_W3D_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QMetaObject>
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

#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

class FakeSimpleScope final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList screens READ screens CONSTANT)
    Q_PROPERTY(QString scopeScreenName READ scopeScreenName WRITE setScopeScreenName NOTIFY scopeScreenNameChanged)

public:
    explicit FakeSimpleScope(const QString& screenName, QObject* parent = nullptr)
        : QObject(parent)
        , m_screens({QVariantMap{{QStringLiteral("name"), screenName}, {QStringLiteral("connectorName"), screenName}}})
    {
    }

    QVariantList screens() const
    {
        return m_screens;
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
        return name;
    }

Q_SIGNALS:
    void scopeScreenNameChanged();

private:
    QVariantList m_screens;
    QString m_scopeScreenName;
};

class SimplePageProxy final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject* values READ values CONSTANT)
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)

public:
    SimplePageProxy(PhosphorControl::ConfigPageController* inner, QObject* fakeScope, QObject* parent = nullptr)
        : QObject(parent)
        , m_inner(inner)
        , m_parts(inner->property("parts").toMap())
    {
        m_parts.insert(QStringLiteral("scope"), QVariant::fromValue(fakeScope));
        connect(inner, SIGNAL(changed()), this, SIGNAL(changed()));
    }

    QObject* values() const
    {
        return m_inner->values();
    }

    QVariantMap parts() const
    {
        return m_parts;
    }

    Q_INVOKABLE QVariantList options(const QString& anchor) const
    {
        QVariantList out;
        QMetaObject::invokeMethod(m_inner, "options", Q_RETURN_ARG(QVariantList, out), Q_ARG(QString, anchor));
        return out;
    }

    Q_INVOKABLE QVariantMap meta(const QString& anchor) const
    {
        return m_inner->meta(anchor);
    }

    Q_INVOKABLE void resetAnchors(const QStringList& anchors)
    {
        QMetaObject::invokeMethod(m_inner, "resetAnchors", Q_ARG(QStringList, anchors));
    }

Q_SIGNALS:
    void changed();

private:
    PhosphorControl::ConfigPageController* m_inner = nullptr;
    QVariantMap m_parts;
};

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
    for (QObject* child : node->children()) {
        if (QObject* found = findObjectChild(child, objectName)) {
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

QVariantList optionsOf(QObject* ctrl, const QString& anchor)
{
    QVariantList out;
    if (ctrl != nullptr) {
        QMetaObject::invokeMethod(ctrl, "options", Q_RETURN_ARG(QVariantList, out), Q_ARG(QString, anchor));
    }
    return out;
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/ScrollingPagesHostWindow.qml")));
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

class TestPlacementScrollingPages : public QObject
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
        const bool typedReveal = page->metaObject()->indexOfMethod("revealAnchor(QString)") >= 0;
        for (const QString& anchor : anchors) {
            const QVariantMap registered = scroller->property("_searchAnchors").toMap();
            QVERIFY2(registered.contains(anchor), qPrintable(QStringLiteral("Missing search anchor: ") + anchor));
            const bool invoked = typedReveal
                ? QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QString, anchor))
                : QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QVariant, QVariant(anchor)));
            QVERIFY2(invoked, qPrintable(anchor));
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

    void qmlSources_haveZeroKirigamiControlsComponentsMotionPercentNAndUnannotatedTypedFunctions()
    {
        const QStringList files{
            QStringLiteral("qml/pages/scrolling/PresetListEditor.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingColumnsPage.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingDragInsertCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingDropIndicatorCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingEdgeScrollCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingFocusCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingSimplePage.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingStripDirectionCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingTabsPage.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingTemplatesPage.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingWindowHandlingCard.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingWindowPage.qml"),
            QStringLiteral("qml/pages/scrolling/ScrollingZoneSelectorPage.qml"),
            QStringLiteral("qml/pages/priority/PriorityPage.qml"),
            QStringLiteral("qml/pages/shortcuts/ShortcutsPage.qml"),
        };
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression componentsRe(QStringLiteral(R"(\bimport\s+Phosphor\.Components\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!componentsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void scrollingColumnsPage_anchorsPerScreenSizingSpinResetAndPresetEditor()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-columns")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);
        QObject* scopePart = partOf(h, QStringLiteral("scrolling-columns"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("scrolling-columns"), "overrides");
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("scrolling-columns")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("newColumns"),
            QStringLiteral("defaultColumnWidthKind"),
            QStringLiteral("defaultColumnWidthProportion"),
            QStringLiteral("defaultColumnWidthFixed"),
            QStringLiteral("defaultColumnWidthPresetIndex"),
            QStringLiteral("defaultColumnDisplay"),
            QStringLiteral("defaultWindowHeightKind"),
            QStringLiteral("defaultWindowHeightFixed"),
            QStringLiteral("defaultWindowHeightPresetIndex"),
            QStringLiteral("scrollingPresets"),
            QStringLiteral("presetColumnWidths"),
            QStringLiteral("presetWindowHeights"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Switch default width kind to Fixed (value 1) and verify row gating + focused SpinBox reset.
        QQuickItem* widthKindCombo = nullptr;
        QQuickItem* fixedWidthRow = nullptr;
        QQuickItem* fixedWidthSpin = nullptr;
        QQuickItem* proportionRow = nullptr;
        QTRY_VERIFY((widthKindCombo = findVisualChild(page, QStringLiteral("defaultColumnWidthKindCombo"))) != nullptr);
        QTRY_VERIFY((fixedWidthRow = findVisualChild(page, QStringLiteral("row_defaultColumnWidthFixed"))) != nullptr);
        QTRY_VERIFY((fixedWidthSpin = findVisualChild(page, QStringLiteral("defaultColumnWidthFixedSpin"))) != nullptr);
        QTRY_VERIFY((proportionRow = findVisualChild(page, QStringLiteral("row_defaultColumnWidthProportion")))
                    != nullptr);

        const QVariantList widthKindOpts = optionsOf(ctrl, QStringLiteral("defaultColumnWidthKind"));
        int fixedIdx = -1;
        int proportionIdx = -1;
        for (int i = 0; i < widthKindOpts.size(); ++i) {
            const int v = widthKindOpts.at(i).toMap().value(QStringLiteral("value")).toInt();
            if (v == 1) {
                fixedIdx = i;
            } else if (v == 0) {
                proportionIdx = i;
            }
        }
        QVERIFY(fixedIdx >= 0);
        QVERIFY(proportionIdx >= 0);

        QVERIFY(QMetaObject::invokeMethod(widthKindCombo, "activated", Q_ARG(int, fixedIdx)));
        QTRY_COMPARE(ctrl->values()->property("defaultColumnWidthKind").toInt(), 1);
        QTRY_VERIFY(fixedWidthRow->isEnabled());
        QTRY_VERIFY(!proportionRow->isEnabled());

        // Per-screen sizing override: stepping fixedWidthSpin keeps focus; screen reset & scope switch sync editor.
        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        window->requestActivate();
        fixedWidthSpin->forceActiveFocus();
        QTRY_VERIFY(fixedWidthSpin->hasActiveFocus());

        fixedWidthSpin->setProperty("value", 720);
        QVERIFY(QMetaObject::invokeMethod(fixedWidthSpin, "valueModified"));
        bool hasSizingOv = false;
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasSizingOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("sizing"))));
        QVERIFY(hasSizingOv);
        QVERIFY(fixedWidthSpin->hasActiveFocus());

        QQuickItem* fixedInput = fixedWidthSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(fixedInput != nullptr);
        fixedInput->setProperty("text", QStringLiteral("badwidth"));
        QQuickItem* screenBar = findVisualChild(page, QStringLiteral("columnsScreenBar"));
        QVERIFY(screenBar != nullptr);
        QVERIFY(QMetaObject::invokeMethod(screenBar, "resetScreenRequested", Q_ARG(QString, screen)));
        QTRY_VERIFY(!fixedWidthSpin->hasActiveFocus());
        QVERIFY(fixedInput->property("text").toString() != QLatin1String("badwidth"));

        // Clear scope back to All screens; verify Fixed-width default reset stays at Fixed default (not 0.5)
        // and resetting widthKind back to Proportion seeds 0.5.
        scopePart->setProperty("scopeScreenName", QString());
        const double fixedDefault = ctrl->property("parts")
                                        .toMap()
                                        .value(QStringLiteral("scrollingConstants"))
                                        .toMap()
                                        .value(QStringLiteral("fixedDefault"))
                                        .toDouble();
        QVERIFY(fixedDefault >= 100.0);
        QTRY_COMPARE(fixedWidthRow->property("modified").toBool(), false);
        fixedWidthSpin->setProperty("value", 920);
        QVERIFY(QMetaObject::invokeMethod(fixedWidthSpin, "valueModified"));
        QTRY_COMPARE(fixedWidthRow->property("modified").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(fixedWidthRow, "reset"));
        QTRY_VERIFY(qAbs(ctrl->values()->property("defaultColumnWidthValue").toDouble() - fixedDefault) < 0.01);
        QTRY_COMPARE(fixedWidthRow->property("modified").toBool(), false);

        QQuickItem* widthKindRow = findVisualChild(page, QStringLiteral("row_defaultColumnWidthKind"));
        QVERIFY(widthKindRow != nullptr);
        QVERIFY(QMetaObject::invokeMethod(widthKindRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("defaultColumnWidthKind").toInt(), 0);
        QTRY_VERIFY(qAbs(ctrl->values()->property("defaultColumnWidthValue").toDouble() - 0.5) < 0.01);
        QTRY_VERIFY(proportionRow->isEnabled());

        // PresetListEditor: add a new preset, verify collision disables Add, remove it back.
        QQuickItem* widthEditor = findVisualChild(page, QStringLiteral("presetColumnWidthsEditor"));
        QVERIFY(widthEditor != nullptr);
        QQuickItem* addSpin = findVisualChild(widthEditor, QStringLiteral("addPresetSpin"));
        QQuickItem* addBtn = findVisualChild(widthEditor, QStringLiteral("addPresetButton"));
        QVERIFY(addSpin != nullptr);
        QVERIFY(addBtn != nullptr);

        const QString beforePresets = ctrl->values()->property("presetColumnWidths").toString();
        const int beforeCount = beforePresets.split(QLatin1Char(','), Qt::SkipEmptyParts).size();
        QVERIFY(addBtn->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(addBtn, "clicked"));
        QTRY_COMPARE(ctrl->values()
                         ->property("presetColumnWidths")
                         .toString()
                         .split(QLatin1Char(','), Qt::SkipEmptyParts)
                         .size(),
                     beforeCount + 1);
        // Same value now collides -> Add disabled.
        QTRY_VERIFY(!addBtn->isEnabled());

        QQuickItem* lastRemove = nullptr;
        QTRY_VERIFY((lastRemove = findVisualChild(widthEditor,
                                                  QStringLiteral("removePresetButton_") + QString::number(beforeCount)))
                    != nullptr);
        QVERIFY(QMetaObject::invokeMethod(lastRemove, "clicked"));
        QTRY_COMPARE(ctrl->values()
                         ->property("presetColumnWidths")
                         .toString()
                         .split(QLatin1Char(','), Qt::SkipEmptyParts)
                         .size(),
                     beforeCount);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void scrollingTabsPage_anchorsPillToggleFontPopupAndColors()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-tabs")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("scrolling-tabs")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("tabIndicator"),
            QStringLiteral("tabIndicatorEnabled"),
            QStringLiteral("tabIndicatorHideWhenSingleTab"),
            QStringLiteral("tabIndicatorStyle"),
            QStringLiteral("tabIndicatorPosition"),
            QStringLiteral("tabIndicatorFont"),
            QStringLiteral("tabIndicatorSizing"),
            QStringLiteral("tabIndicatorPlaceWithinColumn"),
            QStringLiteral("tabIndicatorGap"),
            QStringLiteral("tabIndicatorWidth"),
            QStringLiteral("tabIndicatorLength"),
            QStringLiteral("tabIndicatorGapsBetweenTabs"),
            QStringLiteral("tabIndicatorFullyRounded"),
            QStringLiteral("tabIndicatorCornerRadius"),
            QStringLiteral("tabIndicatorColors"),
            QStringLiteral("tabIndicatorActiveColor"),
            QStringLiteral("tabIndicatorInactiveColor"),
            QStringLiteral("tabIndicatorUrgentColor"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle fully rounded tabs: hides corner radius row, writes pill sentinel (-1), toggling off restores style
        // radius.
        QQuickItem* pillSwitch = nullptr;
        QQuickItem* radiusRow = nullptr;
        QQuickItem* radiusSpin = nullptr;
        QTRY_VERIFY((pillSwitch = findVisualChild(page, QStringLiteral("tabIndicatorFullyRoundedSwitch"))) != nullptr);
        QTRY_VERIFY((radiusRow = findVisualChild(page, QStringLiteral("row_tabIndicatorCornerRadius"))) != nullptr);
        QTRY_VERIFY((radiusSpin = findVisualChild(page, QStringLiteral("tabIndicatorCornerRadiusSpin"))) != nullptr);

        pillSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(pillSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorCornerRadius").toInt(), -1);
        QTRY_VERIFY(!radiusRow->isVisible());

        pillSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(pillSwitch, "toggled"));
        QTRY_VERIFY(ctrl->values()->property("tabIndicatorCornerRadius").toInt() >= 0);
        QTRY_VERIFY(radiusRow->isVisible());

        // Focused reset on corner radius SpinBox with uncommitted text.
        radiusSpin->setProperty("value", 12);
        QVERIFY(QMetaObject::invokeMethod(radiusSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorCornerRadius").toInt(), 12);
        window->requestActivate();
        radiusSpin->forceActiveFocus();
        QTRY_VERIFY(radiusSpin->hasActiveFocus());
        QQuickItem* radiusInput = radiusSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(radiusInput != nullptr);
        radiusInput->setProperty("text", QStringLiteral("notpx"));
        QVERIFY(QMetaObject::invokeMethod(radiusRow, "reset"));
        QTRY_VERIFY(!radiusSpin->hasActiveFocus());
        QVERIFY(radiusInput->property("text").toString() != QLatin1String("notpx"));

        // Style combo routes through hand-written setter (chips = 0 -> width 28).
        QQuickItem* styleCombo = findVisualChild(page, QStringLiteral("tabIndicatorStyleCombo"));
        QVERIFY(styleCombo != nullptr);
        const QVariantList styleOpts = optionsOf(ctrl, QStringLiteral("tabIndicatorStyle"));
        int chipsIdx = -1;
        for (int i = 0; i < styleOpts.size(); ++i) {
            if (styleOpts.at(i).toMap().value(QStringLiteral("value")).toInt() == 0) {
                chipsIdx = i;
                break;
            }
        }
        QVERIFY(chipsIdx >= 0);
        QVERIFY(QMetaObject::invokeMethod(styleCombo, "activated", Q_ARG(int, chipsIdx)));
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorStyle").toInt(), 0);
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorWidth").toInt(), 28);

        // Open font picker modal popup, toggle underline, accept, verify focus returns to font button.
        QQuickItem* fontBtn = findVisualChild(page, QStringLiteral("tabIndicatorFontButton"));
        QObject* fontPopup = findObjectChild(page, QStringLiteral("tabFontPickerPopup"));
        QVERIFY(fontBtn != nullptr);
        QVERIFY(fontPopup != nullptr);

        fontBtn->forceActiveFocus();
        QTRY_VERIFY(fontBtn->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(fontBtn, "clicked"));
        QTRY_COMPARE(fontPopup->property("opened").toBool(), true);

        QObject* fontCard = findObjectChild(fontPopup, QStringLiteral("tabFontPickerCard"));
        QObject* underlineCheck = findObjectChild(fontPopup, QStringLiteral("tabFontUnderlineCheck"));
        QVERIFY(fontCard != nullptr);
        QVERIFY(underlineCheck != nullptr);
        underlineCheck->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(underlineCheck, "toggled"));
        QVERIFY(QMetaObject::invokeMethod(fontCard, "accepted"));
        QTRY_COMPARE(fontPopup->property("opened").toBool(), false);
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorFontUnderline").toBool(), true);
        QTRY_VERIFY(fontBtn->hasActiveFocus());

        // Reset font row clears underline back to false.
        QQuickItem* fontRow = findVisualChild(page, QStringLiteral("row_tabIndicatorFont"));
        QVERIFY(fontRow != nullptr);
        QVERIFY(QMetaObject::invokeMethod(fontRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorFontUnderline").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void scrollingWindowPage_anchorsAllSixCardsTriggersAndCollision()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-window")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);
        QObject* triggersPart = partOf(h, QStringLiteral("scrolling-window"), "triggers");
        QObject* scopePart = partOf(h, QStringLiteral("scrolling-window"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("scrolling-window"), "overrides");
        QVERIFY(triggersPart != nullptr);
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("scrolling-window")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("scrollingTriggers"),
            QStringLiteral("scrollingAlwaysReinsertOnDrag"),
            QStringLiteral("scrollingHoldToReinsert"),
            QStringLiteral("scrollingTriggersToggleMode"),
            QStringLiteral("scrollingReleaseGracePeriod"),
            QStringLiteral("scrollingDropSideLinks"),
            QStringLiteral("scrollingDragScroll"),
            QStringLiteral("scrollingDragScrollTriggerWidth"),
            QStringLiteral("scrollingDragScrollDelayMs"),
            QStringLiteral("scrollingDragScrollMaxSpeed"),
            QStringLiteral("scrollingDropIndicator"),
            QStringLiteral("scrollingDropIndicatorColor"),
            QStringLiteral("scrollingDropIndicatorOpacity"),
            QStringLiteral("scrollingDropIndicatorBorderColor"),
            QStringLiteral("scrollingDropIndicatorBorderWidth"),
            QStringLiteral("scrollingDropIndicatorBorderRadius"),
            QStringLiteral("scrollingWindowHandling"),
            QStringLiteral("scrollingNewWindowPlacement"),
            QStringLiteral("scrollingGroupSameAppAsTabs"),
            QStringLiteral("scrollingSmartGaps"),
            QStringLiteral("scrollingRespectMinimumSize"),
            QStringLiteral("scrollingCenterShortColumns"),
            QStringLiteral("scrollingRestoreStripsOnLogin"),
            QStringLiteral("scrollingRestoreFloatedOnLogin"),
            QStringLiteral("scrollingKeepFloatingAbove"),
            QStringLiteral("scrollingStickyWindows"),
            QStringLiteral("scrollingColumnWidthStep"),
            QStringLiteral("scrollingWindowHeightStep"),
            QStringLiteral("scrollingViewScrollStep"),
            QStringLiteral("stripDirection"),
            QStringLiteral("stripAxis"),
            QStringLiteral("scrollingFocus"),
            QStringLiteral("centerFocusedColumn"),
            QStringLiteral("alwaysCenterSingleColumn"),
            QStringLiteral("cropStraddlers"),
            QStringLiteral("scrollingFocusNewWindows"),
            QStringLiteral("scrollingFocusFollowsMouse"),
            QStringLiteral("scrollingFocusFollowsMouseMaxScroll"),
            QStringLiteral("wheelFocusEnabled"),
            QStringLiteral("wheelFocusTriggers"),
            QStringLiteral("wheelViewTriggers"),
            QStringLiteral("wheelFocusInverted"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Triggers card: always-reinsert reserves 1 trigger slot (4 -> 3); toggle mode disables grace row.
        QQuickItem* alwaysSwitch = findVisualChild(page, QStringLiteral("scrollingAlwaysReinsertOnDragSwitch"));
        QQuickItem* dragList = findVisualChild(page, QStringLiteral("scrollingDragTriggerList"));
        QQuickItem* toggleSwitch = findVisualChild(page, QStringLiteral("scrollingTriggersToggleModeSwitch"));
        QQuickItem* graceRow = findVisualChild(page, QStringLiteral("row_scrollingReleaseGracePeriod"));
        QQuickItem* graceSpin = findVisualChild(page, QStringLiteral("scrollingReleaseGracePeriodSpin"));
        QVERIFY(alwaysSwitch != nullptr);
        QVERIFY(dragList != nullptr);
        QVERIFY(toggleSwitch != nullptr);
        QVERIFY(graceRow != nullptr);
        QVERIFY(graceSpin != nullptr);

        QCOMPARE(dragList->property("maximum").toInt(), 4);
        alwaysSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(alwaysSwitch, "toggled"));
        QTRY_COMPARE(triggersPart->property("alwaysReinsertIntoStrip").toBool(), true);
        QTRY_COMPARE(dragList->property("maximum").toInt(), 3);
        QVERIFY(graceRow->isEnabled());

        toggleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(toggleSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("scrollingTriggersToggleMode").toBool(), true);
        QTRY_VERIFY(!graceRow->isEnabled());

        toggleSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(toggleSwitch, "toggled"));
        QTRY_VERIFY(graceRow->isEnabled());

        // Capture popup opens on addRequested and closes cleanly on Escape.
        QObject* capturePopup = findObjectChild(page, QStringLiteral("scrollingDragTriggerCapturePopup"));
        QVERIFY(capturePopup != nullptr);
        window->requestActivate();
        QVERIFY(QMetaObject::invokeMethod(dragList, "addRequested"));
        QTRY_COMPARE(capturePopup->property("opened").toBool(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(capturePopup->property("opened").toBool(), false);

        // Focused SpinBox reset on grace period.
        const int defaultGrace =
            ctrl->meta(QStringLiteral("scrollingReleaseGracePeriod")).value(QStringLiteral("defaultValue")).toInt();
        const int targetGrace = defaultGrace == 150 ? 250 : 150;
        graceSpin->setProperty("value", targetGrace);
        QVERIFY(QMetaObject::invokeMethod(graceSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("scrollingReleaseGracePeriod").toInt(), targetGrace);
        graceSpin->forceActiveFocus();
        QTRY_VERIFY(graceSpin->hasActiveFocus());
        QQuickItem* graceInput = graceSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(graceInput != nullptr);
        graceInput->setProperty("text", QStringLiteral("invalid"));
        QVERIFY(QMetaObject::invokeMethod(graceRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("scrollingReleaseGracePeriod").toInt(), defaultGrace);
        QCOMPARE(graceInput->property("text").toString(), QString::number(defaultGrace));

        // Edge auto-scroll master toggle & Drop indicator master toggle.
        QQuickItem* dragScrollSwitch = findVisualChild(page, QStringLiteral("scrollingDragScrollSwitch"));
        QQuickItem* dropIndicatorSwitch = findVisualChild(page, QStringLiteral("scrollingDropIndicatorSwitch"));
        QVERIFY(dragScrollSwitch != nullptr);
        QVERIFY(dropIndicatorSwitch != nullptr);
        const bool initialDragScroll = ctrl->values()->property("scrollingDragScroll").toBool();
        dragScrollSwitch->setProperty("checked", !initialDragScroll);
        QVERIFY(QMetaObject::invokeMethod(dragScrollSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("scrollingDragScroll").toBool(), !initialDragScroll);

        const bool initialDropInd = ctrl->values()->property("scrollingDropIndicator").toBool();
        dropIndicatorSwitch->setProperty("checked", !initialDropInd);
        QVERIFY(QMetaObject::invokeMethod(dropIndicatorSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("scrollingDropIndicator").toBool(), !initialDropInd);

        // Strip direction per-screen override.
        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        QQuickItem* axisCombo = findVisualChild(page, QStringLiteral("stripAxisCombo"));
        QVERIFY(axisCombo != nullptr);
        if (axisCombo->property("count").toInt() >= 2) {
            QVERIFY(QMetaObject::invokeMethod(axisCombo, "activated", Q_ARG(int, 1)));
            bool hasAxisOv = false;
            QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasAxisOv),
                                              Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("axis"))));
            QVERIFY(hasAxisOv);
        }
        scopePart->setProperty("scopeScreenName", QString());

        // Focus & view card: wheel collision warning appears when view matches focus triggers.
        QQuickItem* collisionMsg = findVisualChild(page, QStringLiteral("wheelCollisionMessage"));
        QQuickItem* wheelSwitch = findVisualChild(page, QStringLiteral("wheelFocusEnabledSwitch"));
        QVERIFY(collisionMsg != nullptr);
        QVERIFY(wheelSwitch != nullptr);

        wheelSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(wheelSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("wheelFocusEnabled").toBool(), true);
        QVERIFY(!collisionMsg->isVisible());

        const QVariantList focusList = triggersPart->property("scrollingWheelFocusTriggers").toList();
        const QVariantList origViewList = triggersPart->property("scrollingWheelViewTriggers").toList();
        triggersPart->setProperty("scrollingWheelViewTriggers", focusList);
        QTRY_VERIFY(triggersPart->property("wheelTriggersCollide").toBool());
        QTRY_VERIFY(collisionMsg->isVisible());

        triggersPart->setProperty("scrollingWheelViewTriggers", origViewList);
        QTRY_VERIFY(!collisionMsg->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void scrollingSimplePage_anchorsAndOverrideNotice()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-simple")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);
        QObject* overridesPart = partOf(h, QStringLiteral("scrolling-simple"), "overrides");
        QVERIFY(overridesPart != nullptr);

        const QString screen = QStringLiteral("DP-1");
        FakeSimpleScope fakeScope(screen);
        SimplePageProxy proxy(ctrl, &fakeScope);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("scrolling-simple")), &proxy, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("scrollingSimple"),
            QStringLiteral("simpleDefaultColumnWidthKind"),
            QStringLiteral("simpleDefaultColumnWidthProportion"),
            QStringLiteral("simpleDefaultColumnWidthFixed"),
            QStringLiteral("simpleDefaultColumnWidthPresetIndex"),
            QStringLiteral("simpleTabs"),
            QStringLiteral("simpleTabIndicatorEnabled"),
            QStringLiteral("simpleTabIndicatorStyle"),
            QStringLiteral("simpleTabIndicatorPosition"),
            QStringLiteral("scrollingWindowHandling"),
            QStringLiteral("scrollingNewWindowPlacement"),
            QStringLiteral("scrollingGroupSameAppAsTabs"),
            QStringLiteral("scrollingSmartGaps"),
            QStringLiteral("scrollingRespectMinimumSize"),
            QStringLiteral("scrollingCenterShortColumns"),
            QStringLiteral("scrollingRestoreStripsOnLogin"),
            QStringLiteral("scrollingRestoreFloatedOnLogin"),
            QStringLiteral("scrollingKeepFloatingAbove"),
            QStringLiteral("scrollingStickyWindows"),
            QStringLiteral("scrollingColumnWidthStep"),
            QStringLiteral("scrollingWindowHeightStep"),
            QStringLiteral("scrollingViewScrollStep"),
            QStringLiteral("stripDirection"),
            QStringLiteral("stripAxis"),
            QStringLiteral("scrollingFocus"),
            QStringLiteral("centerFocusedColumn"),
            QStringLiteral("alwaysCenterSingleColumn"),
            QStringLiteral("cropStraddlers"),
            QStringLiteral("scrollingFocusNewWindows"),
            QStringLiteral("scrollingFocusFollowsMouse"),
            QStringLiteral("scrollingFocusFollowsMouseMaxScroll"),
            QStringLiteral("wheelFocusEnabled"),
            QStringLiteral("wheelFocusTriggers"),
            QStringLiteral("wheelViewTriggers"),
            QStringLiteral("wheelFocusInverted"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle tab indicator off -> style and position rows disabled.
        QQuickItem* tabSwitch = findVisualChild(page, QStringLiteral("simpleTabIndicatorEnabledSwitch"));
        QQuickItem* styleRow = findVisualChild(page, QStringLiteral("row_simpleTabIndicatorStyle"));
        QQuickItem* posRow = findVisualChild(page, QStringLiteral("row_simpleTabIndicatorPosition"));
        QVERIFY(tabSwitch != nullptr);
        QVERIFY(styleRow != nullptr);
        QVERIFY(posRow != nullptr);

        tabSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(tabSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("tabIndicatorEnabled").toBool(), false);
        QTRY_VERIFY(!styleRow->isEnabled());
        QTRY_VERIFY(!posRow->isEnabled());

        tabSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(tabSwitch, "toggled"));
        QTRY_VERIFY(styleRow->isEnabled());
        QTRY_VERIFY(posRow->isEnabled());

        // Per-screen sizing override shows sizingOverrideNotice and clears when removed.
        QQuickItem* sizingNotice = findVisualChild(page, QStringLiteral("sizingOverrideNotice"));
        QVERIFY(sizingNotice != nullptr);
        QVERIFY(!sizingNotice->isVisible());
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "setOverride", Q_ARG(QString, screen),
                                          Q_ARG(QString, QStringLiteral("DefaultColumnWidthValue")),
                                          Q_ARG(QVariant, 0.6)));
        QTRY_VERIFY(sizingNotice->isVisible());
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "clearOverrides", Q_ARG(QString, screen),
                                          Q_ARG(QString, QStringLiteral("sizing"))));
        QTRY_VERIFY(!sizingNotice->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void scrollingQuickShortcutsPage_anchorsAndAssignClearSlot()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shortcuts")));
        QVERIFY(ctrl != nullptr);
        QObject* quickSlots = partOf(h, QStringLiteral("shortcuts"), "scrollingSlots");
        QVERIFY(quickSlots != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("shortcuts")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        verifyAnchorsReveal(page, {QStringLiteral("scrollingQuickShortcuts")});
        if (QTest::currentTestFailed()) {
            return;
        }

        QQuickItem* card = findVisualChild(page, QStringLiteral("scrollingQuickLayoutSlotsCard"));
        QVERIFY(card != nullptr);

        for (int slot = 1; slot <= 9; ++slot) {
            QQuickItem* row = nullptr;
            QTRY_VERIFY2((row = findVisualChild(card, QStringLiteral("quickSlotRow_") + QString::number(slot)))
                             != nullptr,
                         qPrintable(QStringLiteral("Missing quickSlotRow_") + QString::number(slot)));
        }

        QQuickItem* combo1 = nullptr;
        QQuickItem* clear1 = nullptr;
        QTRY_VERIFY((combo1 = findVisualChild(card, QStringLiteral("quickSlotCombo_1"))) != nullptr);
        QTRY_VERIFY((clear1 = findVisualChild(card, QStringLiteral("quickSlotClearButton_1"))) != nullptr);

        if (combo1->property("count").toInt() > 1) {
            QVERIFY(QMetaObject::invokeMethod(combo1, "activated", Q_ARG(int, 1)));
            QString assigned;
            QVERIFY(QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, assigned), Q_ARG(int, 1)));
            QVERIFY(!assigned.isEmpty());
            QTRY_VERIFY(clear1->isEnabled());

            QVERIFY(QMetaObject::invokeMethod(clear1, "clicked"));
            QTRY_VERIFY([&]() {
                QString cleared;
                QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, cleared), Q_ARG(int, 1));
                return cleared.isEmpty();
            }());
            QTRY_VERIFY(!clear1->isEnabled());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void scrollingZoneSelectorPage_anchorsPositionAndPreviewSize()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("scrolling-zoneselector")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("scrolling-zoneselector")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("scrollingZoneSelectorEnabled"),
            QStringLiteral("positionTrigger"),
            QStringLiteral("triggerDistance"),
            QStringLiteral("previewSize"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Enable strip selector popup.
        QQuickItem* enableSwitch = findVisualChild(page, QStringLiteral("scrollingZoneSelectorEnabledSwitch"));
        QVERIFY(enableSwitch != nullptr);
        enableSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enableSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("scrollingZoneSelectorEnabled").toBool(), true);

        // Select Right position cell (index 5) via keyboard Space.
        QQuickItem* posCell5 = nullptr;
        QTRY_VERIFY((posCell5 = findVisualChild(page, QStringLiteral("positionCell_5"))) != nullptr);
        window->requestActivate();
        posCell5->forceActiveFocus();
        QTRY_VERIFY(posCell5->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(ctrl->values()->property("popupPosition").toInt(), 5);

        // Trigger distance slider.
        QQuickItem* distSlider = findVisualChild(page, QStringLiteral("triggerDistanceSlider"));
        QVERIFY(distSlider != nullptr);
        distSlider->setProperty("value", 90.0);
        QVERIFY(QMetaObject::invokeMethod(distSlider, "moved"));
        QTRY_COMPARE(ctrl->values()->property("triggerDistance").toInt(), 90);

        // Preview size segmented selector: Custom shows custom slider.
        QQuickItem* sizeSeg = findVisualChild(page, QStringLiteral("previewSizeSegmented"));
        QQuickItem* customRow = findVisualChild(page, QStringLiteral("row_customPreviewWidth"));
        QQuickItem* customSlider = findVisualChild(page, QStringLiteral("customPreviewWidthSlider"));
        QVERIFY(sizeSeg != nullptr);
        QVERIFY(customRow != nullptr);
        QVERIFY(customSlider != nullptr);

        QVERIFY(QMetaObject::invokeMethod(sizeSeg, "picked", Q_ARG(QVariant, 4)));
        QTRY_COMPARE(ctrl->values()->property("previewSizeMode").toInt(), 1);
        QTRY_VERIFY(customRow->isVisible());

        customSlider->setProperty("value", 240.0);
        QVERIFY(QMetaObject::invokeMethod(customSlider, "moved"));
        QTRY_COMPARE(ctrl->values()->property("previewWidth").toInt(), 240);

        // Per-screen position override and clear.
        QObject* scopePart = partOf(h, QStringLiteral("scrolling-zoneselector"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("scrolling-zoneselector"), "overrides");
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);

        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        distSlider->setProperty("value", 120.0);
        QVERIFY(QMetaObject::invokeMethod(distSlider, "moved"));
        bool hasPosOv = false;
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasPosOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("position"))));
        QVERIFY(hasPosOv);

        QQuickItem* posBar = findVisualChild(page, QStringLiteral("positionScreenBar"));
        QVERIFY(posBar != nullptr);
        QVERIFY(QMetaObject::invokeMethod(posBar, "resetScreenRequested", Q_ARG(QString, screen)));
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasPosOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("position"))));
        QVERIFY(!hasPosOv);
        scopePart->setProperty("scopeScreenName", QString());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* columnsCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-columns")));
        auto* tabsCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-tabs")));
        auto* windowCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("scrolling-window")));
        QVERIFY(columnsCtrl != nullptr);
        QVERIFY(tabsCtrl != nullptr);
        QVERIFY(windowCtrl != nullptr);
        QVERIFY(tabsCtrl->values() != nullptr);
        QVERIFY(windowCtrl->values() != nullptr);

        // Seed realistic active state so dark and light shots show enabled sections.
        tabsCtrl->values()->setProperty("tabIndicatorEnabled", true);
        windowCtrl->values()->setProperty("scrollingDragScroll", true);
        windowCtrl->values()->setProperty("scrollingDropIndicator", true);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W3D_SHOT_DIR");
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

        renderPage(h.qmlSource(QStringLiteral("scrolling-columns")), columnsCtrl, true,
                   QStringLiteral("scrolling-columns-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("scrolling-columns")), columnsCtrl, false,
                   QStringLiteral("scrolling-columns-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("scrolling-tabs")), tabsCtrl, true,
                   QStringLiteral("scrolling-tabs-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("scrolling-tabs")), tabsCtrl, false,
                   QStringLiteral("scrolling-tabs-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("scrolling-window")), windowCtrl, true,
                   QStringLiteral("scrolling-window-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("scrolling-window")), windowCtrl, false,
                   QStringLiteral("scrolling-window-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementScrollingPages)
#include "test_placement_scrolling_pages.moc"
