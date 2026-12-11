// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_decoration_surface_pages.cpp
 * @brief The decoration surface pages, ConfigPages with the decoration
 *        controller as their `shaders` part and the preset stores of the
 *        surface and pointer families as their `presets` and
 *        `pointerPresets` parts.
 *
 * The composition root makes one ConfigPage for each child of
 * "decorations-surfaces" in pageGroupChildren() and registers each one by its
 * id. These cases pin the group: an id that the registration names but the
 * group does not have is a null page at startup.
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QSet>
#include <QTest>

#include "pages/pagetopology.h"
#include "pages/pagekeys.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

QSet<QString> surfaceIds()
{
    return pageGroupChildren().value(QStringLiteral("decorations-surfaces"));
}

} // namespace

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(path);
}

class TestDecorationSurfacePages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Each surface page is a leaf of the Decorations tree, so the tree keeps
    /// its dirty mark, Reset and Discard. The library pages are not in the
    /// group.
    void ids_areDecorationLeaves()
    {
        const QSet<QString> ids = surfaceIds();
        QCOMPARE(ids,
                 (QSet<QString>{QStringLiteral("decorations-windows"), QStringLiteral("decorations-osds"),
                                QStringLiteral("decorations-popups"), QStringLiteral("decorations-shell"),
                                QStringLiteral("decorations-pointer")}));
        for (const QString& id : ids) {
            QVERIFY2(isDecorationPage(id), qPrintable(id));
        }
    }

    /// The list and card components reach the decoration
    /// controller and the presets through the ConfigPage, not through
    /// settingsController.
    void qml_componentsReadTheParts()
    {
        QStringList files;
        files << QStringLiteral("qml/pages/decoration/DecorationSurfaceCardList.qml")
              << QStringLiteral("qml/pages/decoration/DecorationSurfaceCard.qml");
        for (const QString& file : files) {
            const QString text = readSource(file);
            QVERIFY2(!text.isEmpty(), qPrintable(file));
            QVERIFY2(!text.contains(QLatin1String("settingsController")), qPrintable(file));
        }
        const QString list = readSource(QStringLiteral("qml/pages/decoration/DecorationSurfaceCardList.qml"));
        QVERIFY(list.contains(QLatin1String("bridge: page.controller.parts.shaders")));
        QVERIFY(list.contains(QLatin1String("presets: page.controller.parts.presets")));
        QVERIFY(list.contains(QLatin1String("pointerPresets: page.controller.parts.pointerPresets")));
        const QString card = readSource(QStringLiteral("qml/pages/decoration/DecorationSurfaceCard.qml"));
        QVERIFY(card.contains(QLatin1String("presetBridge: root._isPointer ? root.pointerPresets : root.presets")));
    }
};

QTEST_MAIN(TestDecorationSurfacePages)
#include "test_decoration_surface_pages.moc"
