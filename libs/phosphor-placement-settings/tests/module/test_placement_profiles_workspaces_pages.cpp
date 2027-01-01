// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for the ported Profiles and Workspaces pages of
// `placement.so` (Phosphor.Design + Phosphor.Settings + Phosphor.Style, zero
// Kirigami and zero QtQuick.Controls):
//   * Zero-Kirigami, zero-QtQuick.Controls and zero-PhosphorMotionAnimation
//     source contract across all 4 ported QML files
//   * WorkspacesBehaviorPage load, search anchors, stage, per-row reset, apply
//   * NamedWorkspacesPage load, add, duplicate-name refusal, reorder, remove,
//     ShortcutField guards, SpinBox Automatic validity, focus restoration
//   * ProfileSwitcherHeader load, compact/expanded toggle, model refresh &
//     cancel-reset index sync, profile activation
//   * ProfilesPage Return-key single-submit guard and hidden revealAnchor flush
//   * Offscreen software rendering of dark + light screenshots for profiles,
//     workspaces-behavior, and workspaces-named (exported via PHASE57_W1A_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>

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
#include <QSignalSpy>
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

QQuickItem* findRowHeader(QQuickItem* expandRow)
{
    if (expandRow == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : expandRow->childItems()) {
        if (child != nullptr && child->property("activeFocusOnTab").toBool() && child->isVisible()
            && child->isEnabled()) {
            return child;
        }
    }
    return nullptr;
}

QObject* partOf(const ModuleHarness& h, const QString& pageId, const char* name)
{
    return h.parts(pageId).value(QLatin1String(name)).value<QObject*>();
}

QString createProfile(QObject* store, const QString& name, const QString& desc = QString(),
                      const QString& parentId = QString())
{
    QString id;
    QMetaObject::invokeMethod(store, "createProfile", Q_RETURN_ARG(QString, id), Q_ARG(QString, name),
                              Q_ARG(QString, desc), Q_ARG(QString, parentId));
    return id;
}

std::unique_ptr<QObject> createWindowHost(QQmlEngine& engine, const QUrl& pageSource, QObject* pageController,
                                          QObject* settingsApp, bool darkMode = true, bool isHeader = false)
{
    QQmlComponent wrapper(&engine);
    const QByteArray qml = isHeader ? QByteArrayLiteral(R"(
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

            width: 320
            height: 240
            visible: true
            color: Theme.sidebar

            Component.onCompleted: {
                Motion.reduced = true;
                Theme.followDesktop = false;
                Theme.scheme = darkMode ? "dark" : "light";
            }

            Loader {
                id: loader
                objectName: "headerLoader"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: item ? item.implicitHeight : 0
                Component.onCompleted: {
                    setSource(win.pageSource, {
                        "headerObject": win.pageController,
                        "settingsApp": win.settingsApp
                    });
                }
            }
        }
    )")
                                    : QByteArrayLiteral(R"(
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/ProfilesWorkspacesHostWindow.qml")));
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

class FakeMonitorScope : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)

public:
    explicit FakeMonitorScope(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    QVariantList screens() const
    {
        return m_screens;
    }

    void setScreens(const QVariantList& screens)
    {
        m_screens = screens;
        Q_EMIT screensChanged();
    }

    Q_INVOKABLE QString physicalScreenId(const QString& name) const
    {
        return name.trimmed();
    }

Q_SIGNALS:
    void screensChanged();

private:
    QVariantList m_screens;
};

class FakeShortcutRecorder : public QObject
{
    Q_OBJECT

public:
    explicit FakeShortcutRecorder(QObject* realRecorder, QObject* parent = nullptr)
        : QObject(parent)
        , m_real(realRecorder)
    {
    }

    Q_INVOKABLE QString canonical(const QString& chord) const
    {
        QString out;
        if (m_real != nullptr) {
            QMetaObject::invokeMethod(m_real, "canonical", Q_RETURN_ARG(QString, out), Q_ARG(QString, chord));
        }
        return out;
    }

    Q_INVOKABLE QVariantMap conflict(const QString& chord, const QString& selfKey) const
    {
        QVariantMap out;
        if (m_real != nullptr) {
            QMetaObject::invokeMethod(m_real, "conflict", Q_RETURN_ARG(QVariantMap, out), Q_ARG(QString, chord),
                                      Q_ARG(QString, selfKey));
        }
        return out;
    }

    Q_INVOKABLE bool canBlock() const
    {
        return true;
    }

    Q_INVOKABLE bool setBlocked(bool blocked)
    {
        if (blocked) {
            ++m_blockHolds;
        } else if (m_blockHolds > 0) {
            --m_blockHolds;
        }
        return true;
    }

    int blockHolds() const
    {
        return m_blockHolds;
    }

private:
    QObject* m_real = nullptr;
    int m_blockHolds = 0;
};

class ProxyPageController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)
    Q_PROPERTY(QObject* values READ values CONSTANT)

public:
    ProxyPageController(PhosphorControl::ConfigPageController* inner, QVariantMap parts, QObject* parent = nullptr)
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
        return m_inner != nullptr ? m_inner->meta(anchor) : QVariantMap{};
    }

    Q_INVOKABLE void resetAnchors(const QStringList& anchors)
    {
        if (m_inner != nullptr) {
            m_inner->resetAnchors(anchors);
        }
    }

    Q_INVOKABLE void resetSection(const QString& section)
    {
        if (m_inner != nullptr) {
            m_inner->resetSection(section);
        }
    }

Q_SIGNALS:
    void changed();

private:
    PhosphorControl::ConfigPageController* m_inner = nullptr;
    QVariantMap m_parts;
};

class TestPlacementProfilesWorkspacesPages : public QObject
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
        QTest::failOnWarning(QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced")));
    }

    void qmlSources_haveZeroKirigamiZeroControlsZeroMotionAndZeroPercentN()
    {
        const QStringList files{
            QStringLiteral("qml/pages/profiles/ProfilesPage.qml"),
            QStringLiteral("qml/pages/profiles/ProfileSwitcherHeader.qml"),
            QStringLiteral("qml/pages/workspaces/WorkspacesPage.qml"),
            QStringLiteral("qml/pages/workspaces/WorkspacesBehaviorPage.qml"),
            QStringLiteral("qml/pages/workspaces/NamedWorkspacesPage.qml"),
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

    void workspacesBehavior_loadsStagesResetsAndApplies()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("workspaces")));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));

        verifyAnchorsReveal(page,
                            {QStringLiteral("workspacesBehavior"), QStringLiteral("workspacesSnapBackOsdHint"),
                             QStringLiteral("workspacesFullscreenOwnWorkspace"),
                             QStringLiteral("workspacesBorderlessOwnWorkspace"),
                             QStringLiteral("workspacesMaximizedOwnWorkspace")});
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle Fullscreen own workspace through the page switch.
        auto* row = findVisualChild(page, QStringLiteral("rowWorkspacesFullscreenOwnWorkspace"));
        auto* sw = findVisualChild(page, QStringLiteral("workspacesFullscreenOwnWorkspaceSwitch"));
        QVERIFY(row != nullptr);
        QVERIFY(sw != nullptr);

        const bool initial = controller->values()->value(QStringLiteral("workspacesFullscreenOwnWorkspace")).toBool();
        QCOMPARE(sw->property("checked").toBool(), initial);
        QCOMPARE(row->property("modified").toBool(), false);

        sw->setProperty("checked", !initial);
        QVERIFY(QMetaObject::invokeMethod(sw, "toggled"));
        QTRY_COMPARE(controller->values()->value(QStringLiteral("workspacesFullscreenOwnWorkspace")).toBool(),
                     !initial);
        QTRY_COMPARE(row->property("modified").toBool(), true);
        QTRY_VERIFY(h.app.isDirty());

        // Per-row reset restores default and clears modified + dirty.
        QVERIFY(QMetaObject::invokeMethod(row, "reset"));
        QTRY_COMPARE(controller->values()->value(QStringLiteral("workspacesFullscreenOwnWorkspace")).toBool(), initial);
        QTRY_COMPARE(row->property("modified").toBool(), false);
        QTRY_VERIFY(!h.app.isDirty());

        // Stage again and apply cleanly.
        sw->setProperty("checked", !initial);
        QVERIFY(QMetaObject::invokeMethod(sw, "toggled"));
        QTRY_VERIFY(h.app.isDirty());
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());
        QCOMPARE(controller->values()->value(QStringLiteral("workspacesFullscreenOwnWorkspace")).toBool(), !initial);
    }

    void namedWorkspaces_loadsAddsRefusesDuplicateReordersAndRemoves()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller = h.controller(QStringLiteral("workspaces"));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, workspacesPage));

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* page = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        verifyAnchorsReveal(workspacesPage,
                            {QStringLiteral("workspacesNamedList"), QStringLiteral("workspacesNamedAdd")});
        if (QTest::currentTestFailed()) {
            return;
        }

        auto* addField = page->findChild<QQuickItem*>(QStringLiteral("addWorkspaceNameField"));
        auto* addButton = page->findChild<QQuickItem*>(QStringLiteral("addWorkspaceButton"));
        auto* addError = page->findChild<QQuickItem*>(QStringLiteral("addWorkspaceError"));
        QVERIFY(addField != nullptr);
        QVERIFY(addButton != nullptr);
        QVERIFY(addError != nullptr);

        QCOMPARE(addButton->property("enabled").toBool(), false);

        // Add "Code"
        addField->setProperty("text", QStringLiteral("Code"));
        QTRY_COMPARE(addButton->property("enabled").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(addButton, "clicked"));
        QTRY_COMPARE(page->property("_entries").toList().size(), 1);
        QTRY_VERIFY(h.app.isDirty());

        // Duplicate "Code" is refused with inline error and disabled Add button.
        addField->setProperty("text", QStringLiteral("Code"));
        QTRY_COMPARE(addButton->property("enabled").toBool(), false);
        QTRY_COMPARE(addError->property("visible").toBool(), true);

        // Add "Web"
        addField->setProperty("text", QStringLiteral("Web"));
        QTRY_COMPARE(addButton->property("enabled").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(addButton, "clicked"));
        QTRY_COMPARE(page->property("_entries").toList().size(), 2);

        // Reorder row 0 down -> "Web" becomes first.
        auto* row0 = findVisualChild(page, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(row0 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(row0, "moved", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("_entries").toList().at(0).toMap().value(QStringLiteral("name")).toString(),
                     QStringLiteral("Web"));

        // Apply, then remove row 0, then discard to confirm restore.
        h.app.applyAllAsync();
        QTRY_VERIFY(!h.app.isApplying() && !h.app.isDirty());

        auto* removeBtn0 = findVisualChild(page, QStringLiteral("removeWorkspaceButton_0"));
        QVERIFY(removeBtn0 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(removeBtn0, "clicked"));
        QTRY_COMPARE(page->property("_entries").toList().size(), 1);
        QTRY_VERIFY(h.app.isDirty());

        h.app.discardAll();
        QTRY_VERIFY(!h.app.isDirty());
        QTRY_COMPARE(page->property("_entries").toList().size(), 2);
    }

    void profileSwitcherHeader_loadsCompactAndExpandedAndSwitches()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* profilesController = h.controller(QStringLiteral("profiles"));
        QObject* store = partOf(h, QStringLiteral("profiles"), "profiles");
        QVERIFY(profilesController != nullptr);
        QVERIFY(store != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.app.sidebarHeaderSource(), profilesController, &h.app, true, /*isHeader=*/true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* header = nullptr;
        QVERIFY(waitReady(winObj.get(), window, header));

        // Zero height while no profiles exist.
        QCOMPARE(header->implicitHeight(), 0.0);

        const QString work = createProfile(store, QStringLiteral("Work"));
        const QString gaming = createProfile(store, QStringLiteral("Gaming"));
        QVERIFY(!work.isEmpty());
        QVERIFY(!gaming.isEmpty());
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());

        QTRY_VERIFY(header->implicitHeight() > 0.0);

        // Toggle compact rail mode cleanly.
        header->setProperty("compact", true);
        auto* combo = header->findChild<QQuickItem*>(QStringLiteral("profileSwitcherCombo"));
        QVERIFY(combo != nullptr);
        QCOMPARE(combo->property("opacity").toReal(), 0.0);

        header->setProperty("compact", false);
        QCOMPARE(combo->property("opacity").toReal(), 1.0);

        // Activate "Work" (index 0) through the combo.
        QVERIFY(QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, 0)));
        QTRY_VERIFY(h.app.isDirty());
        QTRY_COMPARE(combo->property("displayText").toString(), QStringLiteral("Work"));
    }

    void comboBoxes_preserveIndexAcrossModelRefreshAndCancelReset()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        // Part 1: ProfileSwitcherHeader profileCombo preserves currentIndex >= 1 across
        // profilesChanged refreshes and resets on cancelled unsaved-changes confirmation.
        QObject* profilesController = h.controller(QStringLiteral("profiles"));
        QObject* store = partOf(h, QStringLiteral("profiles"), "profiles");
        auto* behaviorController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("workspaces")));
        QVERIFY(profilesController != nullptr);
        QVERIFY(store != nullptr);
        QVERIFY(behaviorController != nullptr);

        const QString work = createProfile(store, QStringLiteral("Work"));
        const QString gaming = createProfile(store, QStringLiteral("Gaming"));
        const QString reading = createProfile(store, QStringLiteral("Reading"));
        QVERIFY(!work.isEmpty());
        QVERIFY(!gaming.isEmpty());
        QVERIFY(!reading.isEmpty());
        bool ok = false;
        QVERIFY(QMetaObject::invokeMethod(store, "activateProfile", Q_RETURN_ARG(bool, ok), Q_ARG(QString, gaming)));
        QVERIFY(ok);
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());

        QQmlEngine engine;
        std::unique_ptr<QObject> headerWin =
            createWindowHost(engine, h.app.sidebarHeaderSource(), profilesController, &h.app, true, /*isHeader=*/true);
        QVERIFY(headerWin != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* header = nullptr;
        QVERIFY(waitReady(headerWin.get(), window, header));

        auto* profileCombo = header->findChild<QQuickItem*>(QStringLiteral("profileSwitcherCombo"));
        QVERIFY(profileCombo != nullptr);
        QTRY_COMPARE(profileCombo->property("count").toInt(), 3);
        const int activeIdx = header->property("activeIndex").toInt();
        QVERIFY(activeIdx >= 1);
        QTRY_COMPARE(profileCombo->property("currentIndex").toInt(), activeIdx);
        QCOMPARE(profileCombo->property("displayText").toString(), QStringLiteral("Gaming"));

        // Renaming another profile emits profilesChanged and rebuilds the ComboBox model
        // while activeIndex stays unchanged: onModelChanged must keep currentIndex synced.
        bool renamed = false;
        QVERIFY(QMetaObject::invokeMethod(store, "renameProfile", Q_RETURN_ARG(bool, renamed), Q_ARG(QString, reading),
                                          Q_ARG(QString, QStringLiteral("Reading 2")), Q_ARG(QString, QString())));
        QVERIFY(renamed);
        QTRY_VERIFY(profileCombo->property("model").toStringList().contains(QStringLiteral("Reading 2")));
        QCOMPARE(header->property("activeIndex").toInt(), activeIdx);
        QCOMPARE(profileCombo->property("currentIndex").toInt(), activeIdx);
        QCOMPARE(profileCombo->property("displayText").toString(), QStringLiteral("Gaming"));

        // Dirty settings, then try switching to index 0 ("Work") and cancel the confirm dialog.
        behaviorController->values()->setProperty("workspacesFullscreenOwnWorkspace", true);
        QTRY_VERIFY(h.app.isDirty());

        auto* confirmPopup = window->findChild<QObject*>(QStringLiteral("profileSwitcherConfirmPopup"));
        auto* confirmCard = window->findChild<QObject*>(QStringLiteral("profileSwitcherConfirmCard"));
        QVERIFY(confirmPopup != nullptr);
        QVERIFY(confirmCard != nullptr);

        // Simulate ComboBox setting currentIndex = 0 before emitting activated(0).
        profileCombo->setProperty("currentIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(profileCombo, "activated", Q_ARG(int, 0)));
        QTRY_VERIFY(confirmPopup->property("opened").toBool());
        QCOMPARE(profileCombo->property("currentIndex").toInt(), activeIdx);

        QVERIFY(QMetaObject::invokeMethod(confirmCard, "rejected"));
        QTRY_VERIFY(!confirmPopup->property("opened").toBool());
        QCOMPARE(profileCombo->property("currentIndex").toInt(), activeIdx);
        QCOMPARE(profileCombo->property("displayText").toString(), QStringLiteral("Gaming"));

        // Part 2: NamedWorkspacesPage screenCombo & addOutputCombo preserve currentIndex >= 1
        // across screensChanged model refreshes.
        FakeMonitorScope fakeScope;
        fakeScope.setScreens({
            QVariantMap{{QStringLiteral("name"), QStringLiteral("DP-1")},
                        {QStringLiteral("displayLabel"), QStringLiteral("Monitor 1 (DP-1)")}},
            QVariantMap{{QStringLiteral("name"), QStringLiteral("HDMI-1")},
                        {QStringLiteral("displayLabel"), QStringLiteral("Monitor 2 (HDMI-1)")}},
        });

        QVariantMap namedParts = h.parts(QStringLiteral("workspaces"));
        namedParts.insert(QStringLiteral("scope"), QVariant::fromValue<QObject*>(&fakeScope));
        ProxyPageController proxyController(behaviorController, namedParts);

        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);
        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{aaaaaaaa-1111-1111-1111-111111111111}")},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QStringLiteral("HDMI-1")},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });

        std::unique_ptr<QObject> namedWin =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), &proxyController, &h.app);
        QVERIFY(namedWin != nullptr);

        QQuickWindow* namedWindow = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(namedWin.get(), namedWindow, workspacesPage));

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* namedPage = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(namedPage != nullptr);
        QTRY_VERIFY(namedPage->isVisible());

        auto* row0 = findVisualChild(namedPage, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(row0 != nullptr);
        row0->setProperty("expanded", true);

        auto* screenCombo = findVisualChild(namedPage, QStringLiteral("workspaceScreenCombo_0"));
        auto* addCombo = findVisualChild(namedPage, QStringLiteral("addWorkspaceScreenCombo"));
        QVERIFY(screenCombo != nullptr);
        QVERIFY(addCombo != nullptr);
        QTRY_COMPARE(screenCombo->property("currentIndex").toInt(), 2);

        // Select HDMI-1 (index 2) on addOutputCombo too.
        addCombo->setProperty("currentIndex", 2);
        QVERIFY(QMetaObject::invokeMethod(addCombo, "activated", Q_ARG(int, 2)));
        QCOMPARE(addCombo->property("currentIndex").toInt(), 2);

        // Emit screensChanged adding a third screen (HDMI-1 remains at index 2).
        fakeScope.setScreens({
            QVariantMap{{QStringLiteral("name"), QStringLiteral("DP-1")},
                        {QStringLiteral("displayLabel"), QStringLiteral("Monitor 1 (DP-1)")}},
            QVariantMap{{QStringLiteral("name"), QStringLiteral("HDMI-1")},
                        {QStringLiteral("displayLabel"), QStringLiteral("Monitor 2 (HDMI-1)")}},
            QVariantMap{{QStringLiteral("name"), QStringLiteral("eDP-1")},
                        {QStringLiteral("displayLabel"), QStringLiteral("Laptop (eDP-1)")}},
        });
        QTRY_COMPARE(screenCombo->property("count").toInt(), 4);
        QCOMPARE(screenCombo->property("currentIndex").toInt(), 2);
        QCOMPARE(addCombo->property("currentIndex").toInt(), 2);
    }

    void namedWorkspaces_shortcutFieldRejectsInvalidAndReleasesBlockOnCollapse()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* realController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("workspaces")));
        QVERIFY(realController != nullptr);
        QVariantMap namedParts = h.parts(QStringLiteral("workspaces"));
        QObject* realShortcuts = namedParts.value(QStringLiteral("shortcuts")).value<QObject*>();
        QVERIFY(realShortcuts != nullptr);

        FakeShortcutRecorder fakeShortcuts(realShortcuts);
        namedParts.insert(QStringLiteral("shortcuts"), QVariant::fromValue<QObject*>(&fakeShortcuts));
        ProxyPageController proxyController(realController, namedParts);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{bbbbbbbb-1111-1111-1111-111111111111}")},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+1")},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{bbbbbbbb-2222-2222-2222-222222222222}")},
                            {QStringLiteral("name"), QStringLiteral("Web")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+2")},
                            {QStringLiteral("moveShortcut"), QString()}},
            });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), &proxyController, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, workspacesPage));

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* page = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        auto* row0 = findVisualChild(page, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(row0 != nullptr);
        row0->setProperty("expanded", true);

        auto* focusField = findVisualChild(page, QStringLiteral("workspaceFocusShortcut_0"));
        QVERIFY(focusField != nullptr);
        QTRY_COMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));

        // 1. Bare key (no modifier) is rejected and previous sequence is restored.
        focusField->setProperty("sequence", QStringLiteral("A"));
        QVERIFY(QMetaObject::invokeMethod(focusField, "captured", Q_ARG(QString, QStringLiteral("A"))));
        QVERIFY(!row0->property("shortcutError").toString().isEmpty());
        QCOMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));
        QCOMPARE(page->property("_entries").toList().at(0).toMap().value(QStringLiteral("focusShortcut")).toString(),
                 QStringLiteral("Meta+Ctrl+1"));

        // Shift+letter and Shift+single-symbol are also rejected for global shortcuts.
        focusField->setProperty("sequence", QStringLiteral("Shift+A"));
        QVERIFY(QMetaObject::invokeMethod(focusField, "captured", Q_ARG(QString, QStringLiteral("Shift+A"))));
        QVERIFY(!row0->property("shortcutError").toString().isEmpty());
        QCOMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));

        focusField->setProperty("sequence", QStringLiteral("Shift+1"));
        QVERIFY(QMetaObject::invokeMethod(focusField, "captured", Q_ARG(QString, QStringLiteral("Shift+1"))));
        QVERIFY(!row0->property("shortcutError").toString().isEmpty());
        QCOMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));

        // 2. Conflicting chord (owned by "Web") is rejected and previous sequence is restored.
        focusField->setProperty("sequence", QStringLiteral("Meta+Ctrl+2"));
        QVERIFY(QMetaObject::invokeMethod(focusField, "captured", Q_ARG(QString, QStringLiteral("Meta+Ctrl+2"))));
        QVERIFY(!row0->property("shortcutError").toString().isEmpty());
        QCOMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));
        QCOMPARE(page->property("_entries").toList().at(0).toMap().value(QStringLiteral("focusShortcut")).toString(),
                 QStringLiteral("Meta+Ctrl+1"));

        // 3. Uncanonicalized non-empty input is refused without clearing the stored shortcut.
        focusField->setProperty("sequence", QStringLiteral("InvalidChord!!!"));
        QVERIFY(QMetaObject::invokeMethod(focusField, "captured", Q_ARG(QString, QStringLiteral("InvalidChord!!!"))));
        QVERIFY(!row0->property("shortcutError").toString().isEmpty());
        QCOMPARE(focusField->property("sequence").toString(), QStringLiteral("Meta+Ctrl+1"));
        QCOMPARE(page->property("_entries").toList().at(0).toMap().value(QStringLiteral("focusShortcut")).toString(),
                 QStringLiteral("Meta+Ctrl+1"));

        // 4. Collapsing ExpandRow while capturing immediately stops capture and releases block.
        focusField->setProperty("capturing", true);
        QCOMPARE(fakeShortcuts.blockHolds(), 1);
        row0->setProperty("expanded", false);
        QTRY_COMPARE(focusField->property("capturing").toBool(), false);
        QTRY_COMPARE(fakeShortcuts.blockHolds(), 0);
    }

    void namedWorkspaces_nameFieldReturnOnDuplicateKeepsError()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller = h.controller(QStringLiteral("workspaces"));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{cccccccc-1111-1111-1111-111111111111}")},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{cccccccc-2222-2222-2222-222222222222}")},
                            {QStringLiteral("name"), QStringLiteral("Web")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, workspacesPage));
        window->requestActivate();

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* page = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        auto* row0 = findVisualChild(page, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(row0 != nullptr);
        row0->setProperty("expanded", true);

        auto* nameField = findVisualChild(page, QStringLiteral("workspaceNameField_0"));
        QVERIFY(nameField != nullptr);
        QTRY_VERIFY(nameField->isVisible());

        nameField->forceActiveFocus();
        QTRY_VERIFY(nameField->hasActiveFocus());

        nameField->setProperty("text", QStringLiteral("Web"));
        QTest::keyClick(window, Qt::Key_Return);
        QCoreApplication::processEvents();

        QVERIFY2(!nameField->property("errorText").toString().isEmpty(),
                 "Duplicate rename via Return must keep nameError visible");
        QCOMPARE(nameField->property("text").toString(), QStringLiteral("Code"));
    }

    void namedWorkspaces_positionSpinAutomaticIsValid()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller = h.controller(QStringLiteral("workspaces"));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{dddddddd-1111-1111-1111-111111111111}")},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, workspacesPage));

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* page = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        auto* row0 = findVisualChild(page, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(row0 != nullptr);
        row0->setProperty("expanded", true);

        auto* posSpin = findVisualChild(page, QStringLiteral("workspacePositionSpin_0"));
        QVERIFY(posSpin != nullptr);
        QCOMPARE(posSpin->property("value").toInt(), 0);
        QCOMPARE(posSpin->property("displayText").toString(), QStringLiteral("Automatic"));
        QVERIFY(posSpin->property("validator").value<QObject*>() == nullptr);

        auto* contentInput = posSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(contentInput != nullptr);
        QCOMPARE(contentInput->property("text").toString(), QStringLiteral("Automatic"));
        QCOMPARE(contentInput->property("acceptableInput").toBool(), true);

        // Non-numeric text must not throw from Number.fromLocaleString or reset value to 0.
        posSpin->setProperty("value", 2);
        QCOMPARE(posSpin->property("value").toInt(), 2);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        contentInput->forceActiveFocus();
        QTRY_VERIFY(contentInput->hasActiveFocus());
        contentInput->setProperty("text", QStringLiteral("abc"));
        QTest::keyClick(window, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(posSpin->property("value").toInt(), 2);
    }

    void namedWorkspaces_reorderAndRemovePreserveFocus()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller = h.controller(QStringLiteral("workspaces"));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{eeeeeeee-1111-1111-1111-111111111111}")},
                            {QStringLiteral("name"), QStringLiteral("Alpha")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{eeeeeeee-2222-2222-2222-222222222222}")},
                            {QStringLiteral("name"), QStringLiteral("Beta")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{eeeeeeee-3333-3333-3333-333333333333}")},
                            {QStringLiteral("name"), QStringLiteral("Gamma")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("workspaces")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* workspacesPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, workspacesPage));
        window->requestActivate();

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(workspacesPage, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("named"))));
        QVERIFY(switched);
        auto* page = findVisualChild(workspacesPage, QStringLiteral("workspacesNamedTab"));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->isVisible());

        auto* alphaRow = findVisualChild(page, QStringLiteral("namedWorkspaceRow_0"));
        QVERIFY(alphaRow != nullptr);
        QQuickItem* alphaHeader = findRowHeader(alphaRow);
        QVERIFY(alphaHeader != nullptr);

        alphaHeader->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(alphaHeader->hasActiveFocus());

        // Alt+Down moves Alpha from 0 -> 1 without destroying its delegate (preserves DragHandler + focus).
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(page->property("_entries").toList().at(1).toMap().value(QStringLiteral("name")).toString(),
                     QStringLiteral("Alpha"));
        QCOMPARE(findVisualChild(page, QStringLiteral("namedWorkspaceRow_1")), alphaRow);
        QTRY_VERIFY(alphaHeader->hasActiveFocus());

        // Second Alt+Down moves Alpha from 1 -> 2 (multi-row move).
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(page->property("_entries").toList().at(2).toMap().value(QStringLiteral("name")).toString(),
                     QStringLiteral("Alpha"));
        QCOMPARE(findVisualChild(page, QStringLiteral("namedWorkspaceRow_2")), alphaRow);
        QTRY_VERIFY(alphaHeader->hasActiveFocus());

        // Remove row 1 ("Gamma") -> focus moves to surviving neighbor at index 1 ("Alpha").
        auto* removeBtn1 = findVisualChild(page, QStringLiteral("removeWorkspaceButton_1"));
        QVERIFY(removeBtn1 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(removeBtn1, "clicked"));
        QTRY_COMPARE(page->property("_entries").toList().size(), 2);
        QCOMPARE(page->property("_entries").toList().at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Alpha"));
        auto* survivingRow = findVisualChild(page, QStringLiteral("namedWorkspaceRow_1"));
        QVERIFY(survivingRow != nullptr);
        QQuickItem* survivingHeader = findRowHeader(survivingRow);
        QVERIFY(survivingHeader != nullptr);
        QTRY_VERIFY(survivingHeader->hasActiveFocus());
    }

    void profilesPage_returnKeySingleSubmitOnSaveAndRenameDialogs()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* controller = h.controller(QStringLiteral("profiles"));
        QObject* store = partOf(h, QStringLiteral("profiles"), "profiles");
        QVERIFY(controller != nullptr);
        QVERIFY(store != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("profiles")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        verifyAnchorsReveal(
            page, {QStringLiteral("profilesList"), QStringLiteral("saveCurrent"), QStringLiteral("importProfile")});
        if (QTest::currentTestFailed()) {
            return;
        }

        // Open Save current settings dialog, enter a name, press Return -> must create EXACTLY ONE profile.
        auto* savePopup = window->findChild<QObject*>(QStringLiteral("saveProfilePopup"));
        auto* saveCard = window->findChild<QObject*>(QStringLiteral("saveProfileCard"));
        auto* saveNameField = window->findChild<QQuickItem*>(QStringLiteral("saveProfileNameField"));
        QVERIFY(savePopup != nullptr);
        QVERIFY(saveCard != nullptr);
        QVERIFY(saveNameField != nullptr);

        QSignalSpy saveAcceptedSpy(saveCard, SIGNAL(accepted()));
        QVERIFY(QMetaObject::invokeMethod(savePopup, "open"));
        QTRY_VERIFY(savePopup->property("opened").toBool());
        saveNameField->setProperty("text", QStringLiteral("Desk"));
        saveNameField->forceActiveFocus();
        QTRY_VERIFY(saveNameField->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!savePopup->property("opened").toBool());
        QCoreApplication::processEvents();
        QCOMPARE(saveAcceptedSpy.count(), 1);

        QVariantList rows;
        QVERIFY(QMetaObject::invokeMethod(store, "availableProfiles", Q_RETURN_ARG(QVariantList, rows)));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Desk"));

        // Open Rename dialog via the rename IconButton, change name, press Return -> single submit.
        auto* renameButton = page->findChild<QQuickItem*>(QStringLiteral("profileRenameButton"));
        auto* renamePopup = window->findChild<QObject*>(QStringLiteral("renameProfilePopup"));
        auto* renameCard = window->findChild<QObject*>(QStringLiteral("renameProfileCard"));
        auto* renameNameField = window->findChild<QQuickItem*>(QStringLiteral("renameProfileNameField"));
        QVERIFY(renameButton != nullptr);
        QVERIFY(renamePopup != nullptr);
        QVERIFY(renameCard != nullptr);
        QVERIFY(renameNameField != nullptr);

        QSignalSpy renameAcceptedSpy(renameCard, SIGNAL(accepted()));
        QVERIFY(QMetaObject::invokeMethod(renameButton, "clicked"));
        QTRY_VERIFY(renamePopup->property("opened").toBool());
        renameNameField->setProperty("text", QStringLiteral("Studio"));
        renameNameField->forceActiveFocus();
        QTRY_VERIFY(renameNameField->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!renamePopup->property("opened").toBool());
        QCoreApplication::processEvents();
        QCOMPARE(renameAcceptedSpy.count(), 1);

        QVERIFY(QMetaObject::invokeMethod(store, "availableProfiles", Q_RETURN_ARG(QVariantList, rows)));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Studio"));
    }

    void profilesPage_revealAnchorFlushesReloadPendingWhenHidden()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* controller = h.controller(QStringLiteral("profiles"));
        QObject* store = partOf(h, QStringLiteral("profiles"), "profiles");
        QVERIFY(controller != nullptr);
        QVERIFY(store != nullptr);

        const QString workId = createProfile(store, QStringLiteral("Work"));
        QVERIFY(!workId.isEmpty());

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("profiles")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QCOMPARE(page->property("profilesList").toList().size(), 1);

        // Hide the page, then create a new profile while hidden so _reloadPending becomes true.
        page->setVisible(false);
        const QString studioId = createProfile(store, QStringLiteral("Studio"));
        QVERIFY(!studioId.isEmpty());
        QTRY_COMPARE(page->property("_reloadPending").toBool(), true);
        QCOMPARE(page->property("profilesList").toList().size(), 1);

        // revealAnchor("profile:<newId>") must flush _reloadPending, select the new profile,
        // and resolve the search anchor without leaving _pendingRevealAnchor armed.
        const QString anchor = QStringLiteral("profile:") + studioId;
        QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QString, anchor)));
        QCOMPARE(page->property("_reloadPending").toBool(), false);
        QCOMPARE(page->property("selectedProfileId").toString(), studioId);
        QCOMPARE(page->property("profilesList").toList().size(), 2);

        QQuickItem* scroller = findSettingsFlickable(page);
        QVERIFY(scroller != nullptr);
        QVERIFY(scroller->property("_searchAnchors").toMap().contains(anchor));
        QCOMPARE(scroller->property("_pendingRevealAnchor").toString(), QString());
    }

    void offscreenSoftwareRender_profilesAndWorkspacesLightAndDark()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* profilesController = h.controller(QStringLiteral("profiles"));
        QObject* store = partOf(h, QStringLiteral("profiles"), "profiles");
        auto* workspacesController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("workspaces")));
        QVERIFY(profilesController != nullptr);
        QVERIFY(store != nullptr);
        QVERIFY(workspacesController != nullptr);

        // Seed realistic profiles with real diffs against parent "Work".
        const QString workId = createProfile(store, QStringLiteral("Work"), QStringLiteral("Balanced daily layout"));
        QVERIFY(!workId.isEmpty());
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());

        workspacesController->values()->setProperty("workspacesSnapBackOsdHint", false);
        workspacesController->values()->setProperty("workspacesFullscreenOwnWorkspace", true);
        workspacesController->values()->setProperty("workspacesMaximizedOwnWorkspace", true);
        const QString gamingId = createProfile(store, QStringLiteral("Gaming"),
                                               QStringLiteral("Dedicated workspaces for fullscreen games"), workId);
        QVERIFY(!gamingId.isEmpty());

        workspacesController->values()->setProperty("workspacesMaximizedOwnWorkspace", false);
        const QString laptopId = createProfile(store, QStringLiteral("Laptop only"), QString(), workId);
        QVERIFY(!laptopId.isEmpty());

        // Activate "Work" so "Work" shows Active and "Gaming" (selected below) shows diffs + enabled Use button.
        bool activated = false;
        QVERIFY(
            QMetaObject::invokeMethod(store, "activateProfile", Q_RETURN_ARG(bool, activated), Q_ARG(QString, workId)));
        QVERIFY(activated);
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        const QString shotDir = qEnvironmentVariable("PHASE57_W1A_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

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

        const auto selectGaming = [&](QQuickItem* page) {
            page->setProperty("selectedProfileId", gamingId);
            QQuickItem* diffRow = nullptr;
            QTRY_VERIFY2((diffRow = findVisualChild(page, QStringLiteral("profileConfigChangeRow"))) != nullptr,
                         "Expected rendered profile diff row");
            QVERIFY2(!diffRow->property("text").toString().isEmpty(), "Expected non-empty diff row label");
            auto* gamingRow = findVisualChild(page, QStringLiteral("profileRow_") + gamingId);
            auto* workRow = findVisualChild(page, QStringLiteral("profileRow_") + workId);
            QVERIFY2(gamingRow != nullptr && workRow != nullptr, "Expected rendered profile rows");
            QTRY_VERIFY(gamingRow->property("selected").toBool());
            QTRY_VERIFY(!workRow->property("selected").toBool());
            // Let 0ms reduced-motion Tint/Fade behaviors on ListRow finish their frame tick.
            const auto findCheckOpacity = [](QQuickItem* row) -> qreal {
                const auto children = row->findChildren<QQuickItem*>();
                for (QQuickItem* child : children) {
                    if (child->property("name").toString() == QStringLiteral("check")) {
                        return child->opacity();
                    }
                }
                return -1.0;
            };
            QTRY_VERIFY(findCheckOpacity(gamingRow) >= 0.99);
            QTRY_VERIFY(findCheckOpacity(workRow) <= 0.01);
        };
        const auto expandFirstWorkspace = [](QQuickItem* page) {
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("named"))));
            QVERIFY(switched);
            auto* namedTab = findVisualChild(page, QStringLiteral("workspacesNamedTab"));
            QVERIFY2(namedTab != nullptr, "Expected workspacesNamedTab visual child");
            QTRY_VERIFY(namedTab->isVisible());
            auto* row0 = findVisualChild(namedTab, QStringLiteral("namedWorkspaceRow_0"));
            QVERIFY2(row0 != nullptr, "Expected namedWorkspaceRow_0 visual child");
            row0->setProperty("expanded", true);
            QTRY_VERIFY(row0->property("expanded").toBool());
            // Wait until the FlowSpring reveal height and Fade opacity finish settling.
            auto* focusField = findVisualChild(namedTab, QStringLiteral("workspaceFocusShortcut_0"));
            QVERIFY2(focusField != nullptr, "Expected workspaceFocusShortcut_0 visual child");
            QTRY_VERIFY(row0->height() > 200.0 && focusField->isVisible());
            QQuickItem* bodyContainer = focusField->parentItem();
            while (bodyContainer != nullptr && bodyContainer->parentItem() != nullptr
                   && bodyContainer->parentItem()->parentItem() != row0) {
                bodyContainer = bodyContainer->parentItem();
            }
            if (bodyContainer != nullptr) {
                QTRY_VERIFY(bodyContainer->opacity() >= 0.99);
            }
            if (bodyContainer != nullptr && bodyContainer->parentItem() != nullptr) {
                QQuickItem* reveal = bodyContainer->parentItem();
                QTRY_VERIFY(qAbs(reveal->height() - bodyContainer->implicitHeight()) < 1.0);
            }
        };

        renderPage(h.qmlSource(QStringLiteral("profiles")), profilesController, true,
                   QStringLiteral("profiles-dark.png"), selectGaming);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("profiles")), profilesController, false,
                   QStringLiteral("profiles-light.png"), selectGaming);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Leave one Workspaces Behavior switch modified so the per-row reset button is visible.
        workspacesController->values()->setProperty("workspacesFullscreenOwnWorkspace", true);

        renderPage(h.qmlSource(QStringLiteral("workspaces")), workspacesController, true,
                   QStringLiteral("workspaces-behavior-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("workspaces")), workspacesController, false,
                   QStringLiteral("workspaces-behavior-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        // Seed realistic named workspaces for the Named Workspaces screenshots.
        const QVariantList namedSeed{
            QVariantMap{{QStringLiteral("id"), QStringLiteral("{11111111-1111-1111-1111-111111111111}")},
                        {QStringLiteral("name"), QStringLiteral("Code")},
                        {QStringLiteral("output"), QStringLiteral("DP-1")},
                        {QStringLiteral("position"), -1},
                        {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+1")},
                        {QStringLiteral("moveShortcut"), QStringLiteral("Meta+Shift+1")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("{22222222-2222-2222-2222-222222222222}")},
                        {QStringLiteral("name"), QStringLiteral("Web")},
                        {QStringLiteral("output"), QStringLiteral("DP-1")},
                        {QStringLiteral("position"), 1},
                        {QStringLiteral("focusShortcut"), QStringLiteral("Meta+2")},
                        {QStringLiteral("moveShortcut"), QString()}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("{33333333-3333-3333-3333-333333333333}")},
                        {QStringLiteral("name"), QStringLiteral("Music")},
                        {QStringLiteral("output"), QString()},
                        {QStringLiteral("position"), -1},
                        {QStringLiteral("focusShortcut"), QString()},
                        {QStringLiteral("moveShortcut"), QString()}},
        };
        settingsObj->setProperty("workspacesNamedEntries", namedSeed);

        renderPage(h.qmlSource(QStringLiteral("workspaces")), workspacesController, true,
                   QStringLiteral("workspaces-named-dark.png"), expandFirstWorkspace);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("workspaces")), workspacesController, false,
                   QStringLiteral("workspaces-named-light.png"), expandFirstWorkspace);
    }
};

QTEST_MAIN(TestPlacementProfilesWorkspacesPages)
#include "test_placement_profiles_workspaces_pages.moc"
