// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The layout list of the layout picker (UnifiedLayoutController) when KWin
// renumbers its desktops. The list is cached for the desktop NUMBER of the
// screen, and a removed desktop's successor takes that number, so the cache
// must be built again when a renumber moves the desktops that a layout is
// allowed on.

#include <PhosphorEngineRuntime/DesktopLayoutRemap.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDir>
#include <QRectF>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <memory>

using PhosphorEngine::DesktopRemap;
using PhosphorEngineRuntime::UnifiedLayoutController;

namespace {

const QString Screen = QStringLiteral("DP-1");

bool lists(const QVector<PhosphorLayout::LayoutPreview>& list, const PhosphorZones::Layout* layout)
{
    const QString id = layout->id().toString();
    return std::any_of(list.cbegin(), list.cend(), [&id](const PhosphorLayout::LayoutPreview& preview) {
        return preview.id == id;
    });
}

} // namespace

class TestLayoutPickerRenumber : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The screen shows desktop 2 of 4, and desktop 2 is removed: the screen
    /// shows the old desktop 3 now, as desktop 2. "Only on desktop 3" is
    /// "only on desktop 2" after the renumber, so the picker of desktop 2
    /// lists that layout. "Only on desktop 2" named the removed desktop, so
    /// that layout is allowed everywhere again, and the picker lists it too.
    void renumberRebuildsTheCachedList()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PhosphorRules::RuleStore store(dir.path() + QStringLiteral("/rules.json"));
        PhosphorZones::LayoutRegistry registry(&store, QStringLiteral("phosphor-engine-runtime-test/layouts"));
        const QString layoutDir = dir.path() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutDir));
        registry.setLayoutDirectory(layoutDir);
        registry.setCurrentVirtualDesktop(2);
        const auto addLayout = [&registry](const QString& name, const QList<int>& desktops) {
            auto* layout = new PhosphorZones::Layout(name);
            auto* zone = new PhosphorZones::Zone();
            zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
            layout->addZone(zone);
            layout->setAllowedDesktops(desktops);
            registry.addLayout(layout);
            return layout;
        };
        addLayout(QStringLiteral("Everywhere"), {});
        PhosphorZones::Layout* onThird = addLayout(QStringLiteral("Third"), {3});
        PhosphorZones::Layout* onSecond = addLayout(QStringLiteral("Second"), {2});

        UnifiedLayoutController controller(&registry, nullptr, nullptr, nullptr);
        controller.setCurrentScreenName(Screen);
        QVERIFY(!lists(controller.layouts(), onThird));
        QVERIFY(lists(controller.layouts(), onSecond));

        QCOMPARE(PhosphorEngineRuntime::renumberLayoutAllowedDesktops(registry, DesktopRemap::removal(2, 4)), 2);

        const auto after = controller.layouts();
        QVERIFY(lists(after, onThird));
        QVERIFY(lists(after, onSecond));
        QVERIFY(onSecond->allowedDesktops().isEmpty());
        QCOMPARE(onThird->allowedDesktops(), QList<int>{2});
    }
};

QTEST_MAIN(TestLayoutPickerRenumber)
#include "test_layout_picker_renumber.moc"
