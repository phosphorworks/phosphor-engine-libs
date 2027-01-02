// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// PackTrash: only a folder directly in the pack folder of the user goes to the
// trash, and a failure leaves the pack where it was. Each test has its own data
// folder, and the trash is in it.

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include <sys/stat.h>
#include <unistd.h>

#include "helpers/XdgEnvGuard.h"
#include "services/packtrash.h"

using namespace PhosphorPlacementSettings;
using Result = PackTrash::Result;

class TestPackTrash : public QObject
{
    Q_OBJECT

private:
    XdgEnvGuard m_environment;
    std::unique_ptr<QTemporaryDir> m_data;
    QString m_packs;
    QString m_included;

    static bool writePack(const QString& folder, const QByteArray& metadata = "{}")
    {
        QFile file(folder + QStringLiteral("/metadata.json"));
        return QDir().mkpath(folder) && file.open(QIODevice::WriteOnly) && file.write(metadata) == metadata.size();
    }

    QString pack(const QString& name) const
    {
        return m_packs + QLatin1Char('/') + name;
    }

    QStringList trash() const
    {
        return QDir(m_data->path() + QStringLiteral("/Trash/files"))
            .entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
    }

private Q_SLOTS:
    void init()
    {
        m_data = std::make_unique<QTemporaryDir>();
        QVERIFY(m_data->isValid());
        QVERIFY(qputenv("XDG_DATA_HOME", m_data->path().toUtf8()));
        m_packs = m_data->path() + QStringLiteral("/packs");
        m_included = m_data->path() + QStringLiteral("/included");
        QVERIFY(writePack(pack(QStringLiteral("ink"))));
        QVERIFY(writePack(pack(QStringLiteral("other"))));
        QVERIFY(QDir().mkpath(m_included));
    }

    void aPackGoesToTheTrash()
    {
        QCOMPARE(PackTrash::moveToTrash(pack(QStringLiteral("ink")), m_packs), Result::Success);
        QVERIFY(!QFileInfo::exists(pack(QStringLiteral("ink"))));
        QVERIFY(QFileInfo::exists(pack(QStringLiteral("other"))));
        QCOMPARE(trash(), QStringList{QStringLiteral("ink")});
        QVERIFY(QFileInfo::exists(m_data->path() + QStringLiteral("/Trash/files/ink/metadata.json")));
        QVERIFY(PackTrash::errorMessage(Result::Success, QStringLiteral("Ink")).isEmpty());
    }

    void aSlashAtTheEndChangesNothing()
    {
        QCOMPARE(PackTrash::moveToTrash(pack(QStringLiteral("ink/")), m_packs + QLatin1Char('/')), Result::Success);
        QCOMPARE(trash(), QStringList{QStringLiteral("ink")});
    }

    void onlyAFolderDirectlyInThePackFolderGoes_data()
    {
        QTest::addColumn<QString>("folder");
        QTest::newRow("empty") << QString();
        QTest::newRow("relative") << QStringLiteral("ink");
        QTest::newRow("root") << QStringLiteral("/");
        QTest::newRow("the pack folder") << QStringLiteral("%1");
        QTest::newRow("the pack folder with a slash") << QStringLiteral("%1/");
        QTest::newRow("dot") << QStringLiteral("%1/.");
        QTest::newRow("dot dot") << QStringLiteral("%1/..");
        QTest::newRow("dot dot of a pack") << QStringLiteral("%1/ink/..");
        QTest::newRow("up and to the side") << QStringLiteral("%1/../included");
        QTest::newRow("beside") << QStringLiteral("%1/../packs-of-others/ink");
        QTest::newRow("in a pack") << QStringLiteral("%1/ink/textures");
        QTest::newRow("through a link") << QStringLiteral("%1/way-out/ink");
        QTest::newRow("a file") << QStringLiteral("%1/notes.txt");
        QTest::newRow("gone") << QStringLiteral("%1/gone");
        QTest::newRow("a link to nothing") << QStringLiteral("%1/broken");
    }

    void onlyAFolderDirectlyInThePackFolderGoes()
    {
        QFETCH(QString, folder);
        const QString others = m_data->path() + QStringLiteral("/packs-of-others");
        QVERIFY(writePack(others + QStringLiteral("/ink")));
        QVERIFY(QDir().mkpath(pack(QStringLiteral("ink/textures"))));
        QVERIFY(QFile::link(others, pack(QStringLiteral("way-out"))));
        QVERIFY(QFile::link(m_data->path() + QStringLiteral("/nothing"), pack(QStringLiteral("broken"))));
        QFile notes(pack(QStringLiteral("notes.txt")));
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.close();
        const auto all = [this] {
            return QDir(m_packs).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        };
        const QStringList before = all();

        if (folder.contains(QLatin1String("%1"))) {
            folder = folder.arg(m_packs);
        }
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("PackTrash: refusing")));
        QCOMPARE(PackTrash::moveToTrash(folder, m_packs), Result::NotOwn);
        QCOMPARE(all(), before);
        QVERIFY(QFileInfo::exists(pack(QStringLiteral("ink/textures"))));
        QVERIFY(QFileInfo::exists(others + QStringLiteral("/ink/metadata.json")));
        QVERIFY(QFileInfo::exists(m_included));
        QVERIFY(trash().isEmpty());
    }

    void noPackFolderOfTheUser()
    {
        for (const QString& folder : QStringList{QString(), m_data->path() + QStringLiteral("/gone")}) {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("PackTrash: refusing")));
            QCOMPARE(PackTrash::moveToTrash(pack(QStringLiteral("ink")), folder), Result::NotOwn);
        }
        QVERIFY(QFileInfo::exists(pack(QStringLiteral("ink"))));
    }

    void aLinkGoesAndItsTargetStays()
    {
        const QString source = m_data->path() + QStringLiteral("/source/glow");
        QVERIFY(writePack(source));
        QVERIFY(QFile::link(source, pack(QStringLiteral("glow"))));
        QCOMPARE(PackTrash::moveToTrash(pack(QStringLiteral("glow")), m_packs), Result::Success);
        QVERIFY(!QFileInfo(pack(QStringLiteral("glow"))).isSymLink());
        QVERIFY(QFileInfo::exists(source + QStringLiteral("/metadata.json")));
        QCOMPARE(trash(), QStringList{QStringLiteral("glow")});
        QVERIFY(QFileInfo(m_data->path() + QStringLiteral("/Trash/files/glow")).isSymLink());
    }

    /// The pack folder itself can be a link, for example to a folder of settings files.
    void thePackFolderIsALink()
    {
        const QString link = m_data->path() + QStringLiteral("/linked-packs");
        QVERIFY(QFile::link(m_packs, link));
        QCOMPARE(PackTrash::moveToTrash(link + QStringLiteral("/ink"), link), Result::Success);
        QVERIFY(!QFileInfo::exists(pack(QStringLiteral("ink"))));
        QCOMPARE(PackTrash::moveToTrash(pack(QStringLiteral("other")), link), Result::Success);
        QCOMPARE(trash(), (QStringList{QStringLiteral("ink"), QStringLiteral("other")}));
    }

    void withoutATrashThePackStays()
    {
        QFile noTrash(m_data->path() + QStringLiteral("/Trash"));
        QVERIFY(noTrash.open(QIODevice::WriteOnly));
        noTrash.close();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("PackTrash: could not move")));
        const Result result = PackTrash::moveToTrash(pack(QStringLiteral("ink")), m_packs);
        QCOMPARE(result, Result::Failed);
        QVERIFY(QFileInfo::exists(pack(QStringLiteral("ink/metadata.json"))));
        QCOMPARE(PackTrash::errorMessage(result, QStringLiteral("Broken Ink")),
                 QStringLiteral("An error occurred. Broken Ink is not moved to the trash."));
    }

    void withoutPermissionThePackStays_data()
    {
        QTest::addColumn<QString>("readOnly");
        QTest::newRow("the pack folder") << QStringLiteral("/packs");
        QTest::newRow("the pack") << QStringLiteral("/packs/ink");
    }

    void withoutPermissionThePackStays()
    {
        if (::geteuid() == 0) {
            QSKIP("root can write in each folder");
        }
        QFETCH(QString, readOnly);
        const QString folder = m_data->path() + readOnly;
        QVERIFY(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto restore = qScopeGuard([&folder] {
            QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("PackTrash: could not move")));
        const Result result = PackTrash::moveToTrash(pack(QStringLiteral("ink")), m_packs);
        QCOMPARE(result, Result::NoPermission);
        QVERIFY(QFileInfo::exists(pack(QStringLiteral("ink/metadata.json"))));
        QCOMPARE(PackTrash::errorMessage(result, QStringLiteral("Broken Ink")),
                 QStringLiteral("You do not have permission. Broken Ink is not moved to the trash."));
    }

    void theOtherPackHasTheSameId()
    {
        const QStringList paths{m_included, m_packs};
        const auto other = [&](const QString& name, bool isOverlay = false) {
            return PackTrash::otherPack(pack(name), m_packs, paths, isOverlay);
        };
        QVERIFY(writePack(pack(QStringLiteral("ink")), R"({"id": "ink", "name": "Broken Ink"})"));
        QVERIFY(!other(QStringLiteral("ink")).has_value());

        // The name of the folder says nothing.
        QVERIFY(writePack(m_included + QStringLiteral("/ink"), R"({"id": "blot", "name": "Blot"})"));
        QVERIFY(!other(QStringLiteral("ink")).has_value());
        QVERIFY(writePack(m_included + QStringLiteral("/zz"), R"({"id": "ink", "name": "Ink"})"));
        QVERIFY(other(QStringLiteral("ink")).has_value());
        QCOMPARE(other(QStringLiteral("ink"))->name, QStringLiteral("Ink"));
        QVERIFY(!other(QStringLiteral("ink"))->isUserPack);

        // A second pack of the user has priority over an included one.
        QVERIFY(writePack(pack(QStringLiteral("ink-copy")), R"({"id": "ink", "name": "Ink copy"})"));
        QCOMPARE(other(QStringLiteral("ink"))->name, QStringLiteral("Ink copy"));
        QVERIFY(other(QStringLiteral("ink"))->isUserPack);
        QCOMPARE(other(QStringLiteral("ink-copy"))->name, QStringLiteral("Broken Ink"));

        // Only an overlay without an id has the name of its folder as its id, and only an overlay needs its
        // shader file.
        const auto writeShader = [](const QString& folder) {
            QFile shader(folder + QStringLiteral("/effect.frag"));
            return shader.open(QIODevice::WriteOnly);
        };
        QVERIFY(writePack(pack(QStringLiteral("blot")), R"({"name": "My blot"})"));
        QVERIFY(writeShader(pack(QStringLiteral("blot"))));
        QVERIFY(writeShader(m_included + QStringLiteral("/ink")));
        QVERIFY(!other(QStringLiteral("blot")).has_value());
        QCOMPARE(other(QStringLiteral("blot"), true)->name, QStringLiteral("Blot"));
        QVERIFY(writeShader(pack(QStringLiteral("ink"))));
        QVERIFY(!other(QStringLiteral("ink"), true).has_value());
        QVERIFY(writeShader(pack(QStringLiteral("ink-copy"))));
        QCOMPARE(other(QStringLiteral("ink"), true)->name, QStringLiteral("Ink copy"));

        // A pipe is no metadata, and nothing waits for it.
        QVERIFY(QFile::remove(pack(QStringLiteral("ink-copy/metadata.json"))));
        QCOMPARE(::mkfifo(QFile::encodeName(pack(QStringLiteral("ink-copy/metadata.json"))).constData(), 0600), 0);
        QCOMPARE(other(QStringLiteral("ink"))->name, QStringLiteral("Ink"));
        QVERIFY(!other(QStringLiteral("gone")).has_value());
        QVERIFY(!other(QString()).has_value());
    }
};

QTEST_MAIN(TestPackTrash)
#include "test_pack_trash.moc"
