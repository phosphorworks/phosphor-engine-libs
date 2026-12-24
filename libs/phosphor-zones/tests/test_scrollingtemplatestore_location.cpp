// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Where ScrollingTemplateStore looks: only under the subdirectory its owner
// passes, and nowhere at all without one. The rest of the store's contract
// (CRUD, shadowing, the delete refusal) is tested in the suite of the app.

#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using PhosphorZones::ScrollingTemplate;
using PhosphorZones::ScrollingTemplateStore;

namespace {

ScrollingTemplate makeTemplate()
{
    ScrollingTemplate templ;
    templ.id = QUuid::createUuid();
    templ.name = QStringLiteral("Test template");
    templ.columns = {{0.6, 0}, {0.4, 1}};
    return templ;
}

bool writeTemplate(const QString& dir, const ScrollingTemplate& templ)
{
    if (!QDir().mkpath(dir)) {
        return false;
    }
    QFile file(dir + QLatin1Char('/') + templ.id.toString(QUuid::WithoutBraces) + QStringLiteral(".json"));
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray bytes = QJsonDocument(templ.toJson()).toJson();
    return file.write(bytes) == bytes.size();
}

} // namespace

class TestScrollingTemplateStoreLocation : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // The system half of the search: one data dir this test owns, set
        // before anything asks QStandardPaths. Test mode moves the user half
        // into Qt's own sandbox.
        QVERIFY(m_system.isValid());
        qputenv("XDG_DATA_DIRS", QFile::encodeName(m_system.path()));
        QStandardPaths::setTestModeEnabled(true);
        m_user = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    }

    void init()
    {
        QDir(m_user + QStringLiteral("/phosphor-test")).removeRecursively();
        QDir(m_system.path() + QStringLiteral("/phosphor-test")).removeRecursively();
    }

    void cleanupTestCase()
    {
        QDir(m_user + QStringLiteral("/phosphor-test")).removeRecursively();
    }

    void loadsFromTheSubdirectoryUnderEveryDataDir()
    {
        const ScrollingTemplate bundled = makeTemplate();
        const ScrollingTemplate own = makeTemplate();
        QVERIFY(writeTemplate(m_system.path() + QStringLiteral("/phosphor-test/scrolling-templates"), bundled));
        QVERIFY(writeTemplate(m_user + QStringLiteral("/phosphor-test/scrolling-templates"), own));

        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        QCOMPARE(store.templateSubdirectory(), QStringLiteral("phosphor-test/scrolling-templates"));
        QCOMPARE(store.userTemplateDirectory(), m_user + QStringLiteral("/phosphor-test/scrolling-templates"));
        store.loadTemplates();

        QCOMPARE(store.count(), 2);
        QVERIFY(store.templateById(bundled.id).isSystem);
        QVERIFY(!store.templateById(own.id).isSystem);
    }

    void savesIntoTheSubdirectoryUnderTheUserDataDir()
    {
        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        const QUuid id = store.saveTemplate(makeTemplate());
        QVERIFY(!id.isNull());
        QVERIFY(QFile::exists(m_user + QStringLiteral("/phosphor-test/scrolling-templates/")
                              + id.toString(QUuid::WithoutBraces) + QStringLiteral(".json")));
    }

    /// The next load would take the template from one that stays.
    void removalOfThreeFiles()
    {
        const QString directory = m_user + QStringLiteral("/phosphor-test/scrolling-templates");
        QDir(directory).removeRecursively();
        const ScrollingTemplate templ = makeTemplate();
        QVERIFY(writeTemplate(directory, templ));
        const QByteArray content = QJsonDocument(templ.toJson()).toJson();
        for (const QString& name : {QStringLiteral("!own.json"), QStringLiteral("~own.json")}) {
            QFile file(directory + QLatin1Char('/') + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(content), content.size());
        }
        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        store.loadTemplates();
        QVERIFY(store.contains(templ.id));
        QSignalSpy changed(&store, &ScrollingTemplateStore::templatesChanged);
        QVERIFY(!store.removeTemplate(templ.id, [] {
            return false;
        }));
        QCOMPARE(changed.size(), 0);
        QCOMPARE(QDir(directory).entryList({QStringLiteral("*.json")}, QDir::Files).size(), 3);
        QVERIFY(store.removeTemplate(templ.id));
        QVERIFY(!store.contains(templ.id));
        QCOMPARE(changed.size(), 1);
        QCOMPARE(QDir(directory).entryList({QStringLiteral("*.json")}, QDir::Files).size(), 0);
    }

    /// The load takes the last file with the ID, so a save must reach that one, also
    /// when it cannot delete the others.
    void saveReachesTheFileOfTheLoad()
    {
        const QString directory = m_user + QStringLiteral("/phosphor-test/scrolling-templates");
        QDir(directory).removeRecursively();
        const ScrollingTemplate templ = makeTemplate();
        QVERIFY(writeTemplate(directory, templ));
        const QString idFile =
            directory + QLatin1Char('/') + templ.id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
        const QString last = directory + QStringLiteral("/~last.json");
        QVERIFY(QFile::copy(idFile, last));
        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        store.loadTemplates();
        const QString lock = idFile + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        ScrollingTemplate changed = templ;
        changed.name = QStringLiteral("Changed");
        QCOMPARE(store.saveTemplate(changed), templ.id);
        QVERIFY(QDir().rmdir(lock));
        QVERIFY(QFile::exists(idFile));
        ScrollingTemplateStore again(QStringLiteral("phosphor-test/scrolling-templates"));
        again.loadTemplates();
        QCOMPARE(again.templateById(templ.id).name, changed.name);
    }

    /// A user can change the ID in a file at any time.
    void fileOfAnotherTemplate_isKept()
    {
        const QString directory = m_user + QStringLiteral("/phosphor-test/scrolling-templates");
        QDir(directory).removeRecursively();
        const ScrollingTemplate templ = makeTemplate();
        QVERIFY(writeTemplate(directory, templ));
        const QString idFile =
            directory + QLatin1Char('/') + templ.id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        store.loadTemplates();
        QVERIFY(store.contains(templ.id));

        ScrollingTemplate other = templ;
        other.id = QUuid::createUuid();
        const QByteArray content = QJsonDocument(other.toJson()).toJson();
        const auto write = [&idFile](const QByteArray& bytes) {
            QFile file(idFile);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto now = [&idFile] {
            QFile file(idFile);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(write(content));
        ScrollingTemplate changed = templ;
        changed.name = QStringLiteral("Changed");
        QCOMPARE(store.saveTemplate(changed), templ.id);
        QCOMPARE(now(), content);
        QCOMPARE(store.templateById(templ.id).name, changed.name);
        // The file of the other one is broken now, and the store still has that one.
        store.loadTemplates();
        QVERIFY(store.contains(other.id) && store.contains(templ.id));
        const QByteArray broken = "{ broken";
        QVERIFY(write(broken));
        changed.name = QStringLiteral("Again");
        QCOMPARE(store.saveTemplate(changed), templ.id);
        QCOMPARE(now(), broken);
        QVERIFY(store.removeTemplate(templ.id));
        QCOMPARE(now(), broken);
        // A refused removal keeps a template that no load can give back.
        store.loadTemplates();
        QVERIFY(store.contains(other.id));
        QVERIFY(!store.removeTemplate(other.id, [] {
            return false;
        }));
        QVERIFY(store.contains(other.id));
        QCOMPARE(now(), broken);
    }

    /// A removal that cannot be finished gives each file its content again.
    void refusedRemoval_keepsTheFiles()
    {
        const QString directory = m_user + QStringLiteral("/phosphor-test/scrolling-templates");
        int cases = 0;
        // The names are before and after the one with the ID, and one of the two is the
        // file that the store reads.
        for (const QString& name : {QStringLiteral("!own.json"), QStringLiteral("~own.json")}) {
            QDir(directory).removeRecursively();
            const ScrollingTemplate templ = makeTemplate();
            QVERIFY(writeTemplate(directory, templ));
            const QString own = directory + QLatin1Char('/') + name;
            const QString idFile =
                directory + QLatin1Char('/') + templ.id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
            QJsonObject json = templ.toJson();
            json.insert(QStringLiteral("unknown"), 1);
            const QByteArray content = QJsonDocument(json).toJson();
            QFile file(own);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(content), content.size());
            file.close();
            const auto isAsBefore = [&] {
                QFile now(own);
                return now.open(QIODevice::ReadOnly) && now.readAll() == content && QFile::exists(idFile);
            };

            ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
            store.loadTemplates();
            if (store.templateById(templ.id).sourcePath == idFile) {
                continue;
            }
            ++cases;
            QVERIFY(QDir().mkpath(idFile + QStringLiteral(".lock")));
            QVERIFY(!store.removeTemplate(templ.id));
            QVERIFY(QDir().rmdir(idFile + QStringLiteral(".lock")));
            QVERIFY(isAsBefore() && store.contains(templ.id));

            bool isGone = false;
            QVERIFY(!store.removeTemplate(templ.id, [&] {
                isGone = !store.contains(templ.id);
                return false;
            }));
            QVERIFY(isGone);
            QVERIFY(isAsBefore() && store.contains(templ.id));

            QVERIFY(store.removeTemplate(templ.id));
            QVERIFY(!QFile::exists(own) && !QFile::exists(idFile));
        }
        QCOMPARE(cases, 1);
    }

    void withoutASubdirectoryLoadsNothingAndSavesNothing()
    {
        // Templates in the data dirs' ROOTS, which is what locateAll would
        // answer for an empty subdirectory. The store must not read them.
        QVERIFY(writeTemplate(m_system.path(), makeTemplate()));
        QVERIFY(writeTemplate(m_user, makeTemplate()));

        ScrollingTemplateStore store{QString()};
        QVERIFY(store.userTemplateDirectory().isEmpty());
        QSignalSpy changed(&store, &ScrollingTemplateStore::templatesChanged);
        store.loadTemplates();
        QCOMPARE(store.count(), 0);
        QCOMPARE(changed.count(), 0);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("no template subdirectory")));
        QVERIFY(store.saveTemplate(makeTemplate()).isNull());
        QCOMPARE(store.count(), 0);

        const QStringList rootFiles = QDir(m_system.path()).entryList({QStringLiteral("*.json")}, QDir::Files);
        for (const QString& file : rootFiles) {
            QFile::remove(m_system.path() + QLatin1Char('/') + file);
        }
        const QStringList userFiles = QDir(m_user).entryList({QStringLiteral("*.json")}, QDir::Files);
        for (const QString& file : userFiles) {
            QFile::remove(m_user + QLatin1Char('/') + file);
        }
    }

private:
    QTemporaryDir m_system;
    QString m_user;
};

QTEST_GUILESS_MAIN(TestScrollingTemplateStoreLocation)
#include "test_scrollingtemplatestore_location.moc"
