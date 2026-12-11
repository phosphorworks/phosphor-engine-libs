// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The window tags kept beside the window metadata, and the rule query that
// reads them.

#include <QTest>

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRuntime/WindowTags.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>

#include <memory>

using namespace PhosphorEngineRuntime;

class TestWindowTags : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void setReadAndClear()
    {
        PhosphorEngine::WindowRegistry registry;
        const QString id = QStringLiteral("instance-1");
        QVERIFY(!windowTag(&registry, id).has_value());

        QVERIFY(setWindowTag(&registry, id, QStringLiteral("region-editor")));
        QCOMPARE(windowTag(&registry, id), std::optional<QString>(QStringLiteral("region-editor")));
        // The same tag again is no change.
        QVERIFY(!setWindowTag(&registry, id, QStringLiteral("region-editor")));

        // An app that gives no tag: the compositor reports an empty one.
        QVERIFY(setWindowTag(&registry, id, QString()));
        QCOMPARE(windowTag(&registry, id), std::optional<QString>(QString()));

        QVERIFY(setWindowTag(&registry, id, std::nullopt));
        QVERIFY(!windowTag(&registry, id).has_value());
        QVERIFY(!setWindowTag(&registry, id, std::nullopt));
    }

    // The tag goes with its window, and every tag with the registry.
    void followsTheRegistry()
    {
        auto registry = std::make_unique<PhosphorEngine::WindowRegistry>();
        const QString id = QStringLiteral("instance-2");
        PhosphorEngine::WindowMetadata meta;
        meta.appId = QStringLiteral("org.kde.spectacle");
        registry->upsert(id, meta);
        setWindowTag(registry.get(), id, QStringLiteral("region-editor"));
        registry->remove(id);
        QVERIFY(!windowTag(registry.get(), id).has_value());

        setWindowTag(registry.get(), id, QStringLiteral("region-editor"));
        const PhosphorEngine::WindowRegistry* const gone = registry.get();
        registry.reset();
        QVERIFY(!windowTag(gone, id).has_value());
    }

    // The rule query carries the tag as the registered field, and no value
    // when the compositor reported none.
    void ruleQueryCarriesTheTag()
    {
        PhosphorEngine::WindowRegistry registry;
        const QString id = QStringLiteral("instance-3");
        PhosphorEngine::WindowMetadata meta;
        meta.appId = QStringLiteral("org.kde.spectacle");
        registry.upsert(id, meta);
        const QPointer<PhosphorEngine::WindowRegistry> pointer(&registry);

        auto query = buildRuleQueryForWindow(pointer, id, nullptr);
        QVERIFY(query.has_value());
        QVERIFY(!query->registeredValues.contains(PhosphorEngineRules::MatchField::WindowTag));

        setWindowTag(&registry, id, QStringLiteral("region-editor"));
        query = buildRuleQueryForWindow(pointer, id, nullptr);
        QVERIFY(query.has_value());
        QCOMPARE(query->registeredValues.value(PhosphorEngineRules::MatchField::WindowTag).toString(),
                 QStringLiteral("region-editor"));
    }
};

QTEST_GUILESS_MAIN(TestWindowTags)
#include "test_window_tags.moc"
