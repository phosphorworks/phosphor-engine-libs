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

#include <QSet>
#include <QTest>

#include "pages/pagetopology.h"
#include "pages/pagekeys.h"

using namespace PhosphorPlacementSettings;

namespace {

QSet<QString> surfaceIds()
{
    return pageGroupChildren().value(QStringLiteral("decorations-surfaces"));
}

} // namespace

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
};

QTEST_MAIN(TestDecorationSurfacePages)
#include "test_decoration_surface_pages.moc"
