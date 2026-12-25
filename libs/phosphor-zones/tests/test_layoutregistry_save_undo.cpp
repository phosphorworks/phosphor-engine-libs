// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// saveLayout() writes two files. When the second rename fails, the first file
// is what it was before.

#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QRectF>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QTemporaryDir>
#include <QTest>

#include <cerrno>
#include <cstdio>
#include <memory>
#include <optional>
#include <string_view>

#include <fcntl.h>

using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;

namespace {

bool failsSettingsRename = false;
int failedRenames = 0;

} // namespace

// QSaveFile puts its file in place with rename(). Each error that a test can
// make with permissions comes before that, so this one takes the call itself.
extern "C" Q_DECL_EXPORT int rename(const char* from, const char* to) noexcept
{
    if (failsSettingsRename && std::string_view(to).ends_with("layout-settings.json")) {
        ++failedRenames;
        errno = EIO;
        return -1;
    }
    return renameat(AT_FDCWD, from, AT_FDCWD, to);
}

class TestLayoutRegistrySaveUndo : public QObject
{
    Q_OBJECT

private:
    static std::optional<QByteArray> contentOf(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? std::optional(file.readAll()) : std::nullopt;
    }

private Q_SLOTS:
    void failedSettingsRename_putsTheLayoutFileBack_data()
    {
        QTest::addColumn<bool>("isSavedBefore");
        QTest::newRow("saved before") << true;
        QTest::newRow("new layout") << false;
    }
    void failedSettingsRename_putsTheLayoutFileBack()
    {
        QFETCH(const bool, isSavedBefore);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("XDG_DATA_HOME", QFile::encodeName(dir.path()));
        PhosphorRules::RuleStore store(dir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&store, QStringLiteral("phosphor-zones-test/layouts"));
        const QString layouts = dir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layouts));
        registry.setLayoutDirectory(layouts);

        // The settings file exists already, from another layout.
        const auto makeLayout = [](const QString& name) {
            auto layout = std::make_unique<Layout>(name);
            auto* const zone = new PhosphorZones::Zone();
            zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
            layout->addZone(zone);
            layout->setZonePadding(3);
            return layout;
        };
        registry.addLayout(makeLayout(QStringLiteral("Other")).release());
        auto fresh = makeLayout(QStringLiteral("First"));
        Layout* const layout = fresh.get();
        if (isSavedBefore) {
            registry.addLayout(fresh.release());
            QVERIFY(!layout->isDirty());
        }
        const auto files = [&layouts, &dir] {
            QHash<QString, QByteArray> content;
            for (const QString& root : {layouts, dir.path()}) {
                const QStringList names = QDir(root).entryList({QStringLiteral("*.json")}, QDir::Files);
                for (const QString& name : names) {
                    const QString path = QDir(root).filePath(name);
                    content.insert(path, contentOf(path).value_or(QByteArray()));
                }
            }
            return content;
        };
        const QHash<QString, QByteArray> before = files();
        QVERIFY(!before.isEmpty());

        {
            // The registry saves at each signal, and one save must have both edits.
            const QSignalBlocker blocker(layout);
            layout->setName(QStringLiteral("Renamed"));
            layout->setZonePadding(17);
        }
        layout->markDirty();
        {
            failsSettingsRename = true;
            failedRenames = 0;
            const auto works = qScopeGuard([] {
                failsSettingsRename = false;
            });
            QVERIFY(!registry.saveLayout(layout));
            QCOMPARE(failedRenames, 1);
        }
        QCOMPARE(files(), before);
        QVERIFY(layout->isDirty());

        QVERIFY(registry.saveLayout(layout));
        QVERIFY(!layout->isDirty());
        const QHash<QString, QByteArray> after = files();
        QVERIFY(after != before);
        QCOMPARE(after.size(), before.size() + (isSavedBefore ? 0 : 1));
    }
};

QTEST_GUILESS_MAIN(TestLayoutRegistrySaveUndo)
#include "test_layoutregistry_save_undo.moc"
