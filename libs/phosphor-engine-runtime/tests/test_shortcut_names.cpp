// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorShortcuts/IBackend.h>

#include <QRegularExpression>
#include <QTest>

#include <memory>

using namespace PhosphorEngineRuntime;

namespace {

/// Takes every shortcut and tells the manager at once that it has them.
class NullBackend final : public PhosphorShortcuts::IBackend
{
    Q_OBJECT
public:
    using IBackend::IBackend;

    void registerShortcut(const QString&, const QKeySequence&, const QKeySequence&, const QString& description,
                          bool) override
    {
        descriptions.append(description);
    }
    void updateShortcut(const QString&, const QKeySequence&, const QKeySequence&) override
    {
    }
    void unregisterShortcut(const QString&) override
    {
    }
    void flush() override
    {
        Q_EMIT ready();
    }

    QStringList descriptions;
};

} // namespace

class TestShortcutNames : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
    }

    // A list shows these names next to the ones of the shell, and those use
    // sentence case.
    void namesUseSentenceCase()
    {
        Settings settings;
        ShortcutManager manager(&settings);
        auto owned = std::make_unique<NullBackend>();
        NullBackend* backend = owned.get();
        manager.setBackendForTesting(std::move(owned));
        manager.registerShortcuts();

        QStringList names = backend->descriptions;
        QVERIFY(names.size() > 50);
        const QVariantList rows = manager.shortcutCatalog() + manager.cheatsheetModel();
        QVERIFY(rows.size() > 50);
        for (const QVariant& row : rows) {
            const QVariantMap map = row.toMap();
            names.append(map.value(QStringLiteral("label")).toString());
            names.append(map.value(QStringLiteral("category")).toString());
        }
        names.removeDuplicates();

        static const QRegularExpression laterCapital(QStringLiteral("\\s\\(?\\p{Lu}"));
        QStringList wrong;
        for (const QString& name : std::as_const(names)) {
            if (name.isEmpty() || !name.front().isUpper() || laterCapital.match(name).hasMatch()) {
                wrong.append(name);
            }
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(QStringLiteral(", "))));
        manager.unregisterShortcuts();
    }
};

QTEST_MAIN(TestShortcutNames)
#include "test_shortcut_names.moc"
