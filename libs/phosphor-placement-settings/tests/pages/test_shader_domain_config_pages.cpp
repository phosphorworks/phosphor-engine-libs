// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_shader_domain_config_pages.cpp
 * @brief The pages of the shader domains: Overlays > Layouts and the Sets
 *        and Shaders pages of the Animations, Decorations and Overlays
 *        libraries.
 *
 * Each of these pages is a ConfigPage that gets its domain controller, its
 * set store or the presets of its domain as a part. The Shaders pages give
 * their presets to the detail dialog of the shader browser. These cases pin that Overlays >
 * Layouts owns the same key as before it became data, and that each page
 * QML reads its parts from `controller` and no longer from
 * settingsController. SettingsSession keeps the dirty mark, Reset and
 * Discard of these pages (ConfigPage::isDirty is always false).
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QSet>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include "pages/pagedata.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

} // namespace

QString readQml(const QString& path)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/") + path);
}

class TestShaderDomainConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Overlays > Layouts owns the shader tree of the overlay and nothing
    /// else, as its hand-written manifest did, and no row shows the key.
    void assignments_ownTheShaderTree()
    {
        const QList<PhosphorControl::ConfigEntry>& entries = overlaysAssignmentsPageEntries();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().group, ConfigDefaults::overlaysGroup());
        QCOMPARE(entries.first().key, ConfigDefaults::overlayShaderTreeKey());
        QVERIFY(entries.first().section.isEmpty());
    }

    void pages_readTheirParts()
    {
        QFETCH(QString, path);
        QFETCH(QString, read);
        const QString text = readQml(path);
        QVERIFY2(!text.isEmpty(), qPrintable(path));
        QVERIFY2(text.contains(read), qPrintable(path));
        QVERIFY2(text.contains(QStringLiteral("required property QtObject controller")), qPrintable(path));
        QVERIFY2(!text.contains(QStringLiteral("settingsController.overlaysPage"))
                     && !text.contains(QStringLiteral("settingsController.animationsPage"))
                     && !text.contains(QStringLiteral("settingsController.decorationPage"))
                     && !text.contains(QStringLiteral("settingsController.overlayPresets")),
                 qPrintable(path));
    }

    /// Each page QML takes its ConfigPage as `controller` and reads the
    /// part that the composition root gives it, with no settingsController.
    void pages_readTheirParts_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("read");
        const QString library = QStringLiteral("pages/library/LibraryPage.qml");
        for (const char* part : {"animations", "decorations", "overlays", "sets", "animationPresets", "surfacePresets",
                                 "pointerPresets", "overlayPresets"}) {
            QTest::addRow("library %s", part) << library << QStringLiteral("root._parts.") + QLatin1String(part);
        }
        QTest::newRow("overlays-assignments") << QStringLiteral("pages/overlays/OverlaysAssignmentsPage.qml")
                                              << QStringLiteral("controller.parts.overlays");
        QTest::newRow("overlays-assignments card") << QStringLiteral("pages/overlays/OverlayShaderAssignmentCard.qml")
                                                   << QStringLiteral("controller.parts.presets");
    }

    /// The dialog of a pack uses the presets that its tab gives.
    void packDialog_takesItsPresetsFromTheTab()
    {
        const QString tab = readQml(QStringLiteral("pages/library/LibraryPackTab.qml"));
        QVERIFY(tab.contains(QStringLiteral("required property QtObject presets")));
        QVERIFY(tab.contains(QStringLiteral("presets: root.presets")));
        QVERIFY(tab.contains(QStringLiteral("pointerPresets: root.pointerPresets")));
        const QString dialog = readQml(QStringLiteral("pages/library/LibraryPackDialog.qml"));
        QVERIFY(dialog.contains(QStringLiteral("required property QtObject presets")));
    }
};

QTEST_MAIN(TestShaderDomainConfigPages)
#include "test_shader_domain_config_pages.moc"
