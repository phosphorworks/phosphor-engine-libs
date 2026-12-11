// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_editor_config_page.cpp
 * @brief The Editor settings page: a ConfigPage over Settings, bound to its
 *        page data.
 *
 * These cases pin what EditorPage.qml relies on: each setting of the data
 * reads and writes its Editor.* key, a change made under the page (a reload,
 * another writer) reaches `values` and the changed() that drives dirty
 * tracking, the ranges are the schema's, the Keyboard Shortcuts section reset
 * touches only shortcuts, and every anchor of the data is an anchor of the
 * page QML.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/IsolatedConfigGuard.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

/// The Editor page as the composition root builds it. Not in an anonymous
/// namespace: the test class (with external linkage) captures it in lambdas.
struct EditorPage
{
    explicit EditorPage(Settings& settings)
        : source(settings)
        , page(QStringLiteral("editor"), source, editorPageEntries())
    {
    }
    QVariant value(const char* anchor) const
    {
        return page.values()->value(QLatin1String(anchor));
    }

    SettingsValueSource source;
    ConfigPage page;
};

class TestEditorConfigPage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Every entry of the data is a declared key, so none is left out.
    void data_everyKeyIsDeclared()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        QCOMPARE(editor.page.anchors().size(), editorPageEntries().size());
        QCOMPARE(editor.page.keys(), PhosphorControl::configKeys(editorPageEntries()));
    }

    /// Each value is the one Settings holds for its key.
    void values_readTheEditorSettings()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        QCOMPARE(editor.value("editorDuplicateShortcut").toString(), settings.editorDuplicateShortcut());
        QCOMPARE(editor.value("editorGridSnapping").toBool(), settings.editorGridSnappingEnabled());
        QCOMPARE(editor.value("editorSnapIntervalX").toDouble(), settings.editorSnapIntervalX());
        QCOMPARE(editor.value("editorSnapOverrideModifier").toInt(), settings.editorSnapOverrideModifier());
        QCOMPARE(editor.value("editorFillOnDrop").toBool(), settings.fillOnDropEnabled());
        QCOMPARE(editor.value("editorFillOnDropModifier").toInt(), settings.fillOnDropModifier());
        QCOMPARE(editor.value("editorBackgroundOpacity").toDouble(), settings.editorBackgroundOpacity());
    }

    /// A Settings-side change reaches the page's values and changed().
    void settingsChange_reachesThePage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        QSignalSpy changedSpy(&editor.page, &ConfigPage::changed);

        settings.setEditorBackgroundOpacity(0.4);

        QCOMPARE(editor.value("editorBackgroundOpacity").toDouble(), 0.4);
        QCOMPARE(changedSpy.count(), 1);
    }

    /// A write from QML goes to Settings through its generic setValue, clamped
    /// by the schema, and fires the key's own signal and settingsChanged, as
    /// the hand-written setter did.
    void qmlWrite_writesThroughClamped()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        QSignalSpy opacitySpy(&settings, &Settings::editorBackgroundOpacityChanged);
        QSignalSpy settingsSpy(&settings, &Settings::settingsChanged);
        QSignalSpy changedSpy(&editor.page, &ConfigPage::changed);

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&editor.page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&editor.page));
        engine.evaluate(QStringLiteral("page.values.editorBackgroundOpacity = 1.7"));

        QCOMPARE(settings.editorBackgroundOpacity(), ConfigDefaults::editorBackgroundOpacityMax());
        QCOMPARE(editor.value("editorBackgroundOpacity").toDouble(), ConfigDefaults::editorBackgroundOpacityMax());
        QCOMPARE(opacitySpy.count(), 1);
        QCOMPARE(settingsSpy.count(), 1);
        QCOMPARE(changedSpy.count(), 1);

        engine.evaluate(QStringLiteral("page.values.editorGridSnapping = !page.values.editorGridSnapping"));
        QCOMPARE(settings.editorGridSnappingEnabled(), !ConfigDefaults::editorGridSnappingEnabled());
    }

    /// The slider ranges that the page reads from meta() are the ranges the
    /// schema clamps to.
    void meta_rangesAreTheSchemaClamp()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        const QVariantMap opacity = editor.page.meta(QStringLiteral("editorBackgroundOpacity"));
        QCOMPARE(opacity.value(QStringLiteral("minimum")).toDouble(), ConfigDefaults::editorBackgroundOpacityMin());
        QCOMPARE(opacity.value(QStringLiteral("maximum")).toDouble(), ConfigDefaults::editorBackgroundOpacityMax());
        for (const char* anchor : {"editorSnapIntervalX", "editorSnapIntervalY"}) {
            const QVariantMap interval = editor.page.meta(QLatin1String(anchor));
            QCOMPARE(interval.value(QStringLiteral("minimum")).toDouble(), ConfigDefaults::editorSnapIntervalMin());
            QCOMPARE(interval.value(QStringLiteral("maximum")).toDouble(), ConfigDefaults::editorSnapIntervalMax());
        }
    }

    /// The placeholder of each shortcut field is its own default.
    void meta_shortcutDefaultsAreConfigDefaults()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        const auto def = [&editor](const char* anchor) {
            return editor.page.meta(QLatin1String(anchor)).value(QStringLiteral("defaultValue")).toString();
        };
        QCOMPARE(def("editorDuplicateShortcut"), ConfigDefaults::editorDuplicateShortcut());
        QCOMPARE(def("editorSplitHorizontalShortcut"), ConfigDefaults::editorSplitHorizontalShortcut());
        QCOMPARE(def("editorSplitVerticalShortcut"), ConfigDefaults::editorSplitVerticalShortcut());
        QCOMPARE(def("editorFillShortcut"), ConfigDefaults::editorFillShortcut());
    }

    /// "Reset shortcuts" (the Keyboard Shortcuts section) restores the four
    /// shortcuts and nothing else.
    void resetShortcutsSection_touchesOnlyShortcuts()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        settings.setEditorDuplicateShortcut(QStringLiteral("Ctrl+Alt+1"));
        settings.setEditorSplitHorizontalShortcut(QStringLiteral("Ctrl+Alt+2"));
        settings.setEditorSplitVerticalShortcut(QStringLiteral("Ctrl+Alt+3"));
        settings.setEditorFillShortcut(QStringLiteral("Ctrl+Alt+4"));
        settings.setEditorBackgroundOpacity(0.3);
        settings.setEditorGridSnappingEnabled(!ConfigDefaults::editorGridSnappingEnabled());

        editor.page.resetSection(QStringLiteral("editorShortcuts"));

        QCOMPARE(settings.editorDuplicateShortcut(), ConfigDefaults::editorDuplicateShortcut());
        QCOMPARE(settings.editorSplitHorizontalShortcut(), ConfigDefaults::editorSplitHorizontalShortcut());
        QCOMPARE(settings.editorSplitVerticalShortcut(), ConfigDefaults::editorSplitVerticalShortcut());
        QCOMPARE(settings.editorFillShortcut(), ConfigDefaults::editorFillShortcut());
        QCOMPARE(editor.value("editorFillShortcut").toString(), ConfigDefaults::editorFillShortcut());
        QCOMPARE(settings.editorBackgroundOpacity(), 0.3);
        QCOMPARE(settings.editorGridSnappingEnabled(), !ConfigDefaults::editorGridSnappingEnabled());
    }

    /// The page reports clean, as every page of the app does: the dirty mark
    /// of the Editor page is SettingsSession's, from the same data.
    void staging_isTheApps()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditorPage editor(settings);
        settings.setEditorBackgroundOpacity(0.4);
        QVERIFY(editor.page.isModified(QStringLiteral("editorBackgroundOpacity")));
        QVERIFY(!editor.page.isDirty());
    }

    /// Every anchor of the data is bound in EditorPage.qml, and every section
    /// of the data is a card there, so the data and the page name the same
    /// places.
    void data_anchorsAreThePageAnchors()
    {
        QFile qml(QStringLiteral(P_MODULE_QML_DIR "/EditorPage.qml"));
        QVERIFY(qml.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(qml.readAll());
        int checked = 0;
        for (const PhosphorControl::ConfigEntry& entry : editorPageEntries()) {
            const bool bound = text.contains(QStringLiteral("anchor: \"%1\"").arg(entry.anchor))
                || PlacementTest::readsValue(text, entry.anchor);
            QVERIFY2(bound, qPrintable(entry.anchor));
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"%1\"").arg(entry.section)),
                     qPrintable(entry.section));
            ++checked;
        }
        QVERIFY(checked > 0);
    }
};

QTEST_MAIN(TestEditorConfigPage)
#include "test_editor_config_page.moc"
