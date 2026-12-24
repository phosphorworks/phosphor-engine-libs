// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The table that tells where config.json has each setting of SettingsService.

#include "runtime/services/settingsservice/settingkeys.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorPaths/SuiteDirectories.h>

#include <QTest>

using namespace PhosphorEngineRuntime;

namespace {

/// Another value that the key can have, or an invalid one.
QVariant otherValue(const PhosphorConfig::KeyDef& def, const QVariant& now, const QString& type)
{
    for (const PhosphorConfig::ChoiceDef& choice : def.choices) {
        if (choice.value != now) {
            return choice.value;
        }
    }
    const auto range = def.range();
    switch (def.defaultValue.typeId()) {
    case QMetaType::Bool:
        return !now.toBool();
    case QMetaType::Int:
        return range ? (now == range->minimum ? range->maximum : range->minimum) : QVariant(now.toInt() + 1);
    case QMetaType::Double:
        return range ? (now == range->minimum ? range->maximum : range->minimum) : QVariant(now.toDouble() + 1);
    case QMetaType::QString:
        if (now.toString().contains(QLatin1String("0."))) {
            return QStringLiteral("0.25,0.75");
        }
        return type.contains(QLatin1StringView("olor")) ? QStringLiteral("#ff010203") : QStringLiteral("Meta+Ctrl+F9");
    case QMetaType::QVariantList:
        return QVariantList{QVariantMap{{QStringLiteral("modifier"), 7}, {QStringLiteral("mouseButton"), 0}}};
    default:
        return {};
    }
}

} // namespace

class TestSettingKeys : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-setting-keys"));
    }

    /// Each setting has a place, or is known to have none.
    void complete()
    {
        Settings settings;
        SettingsService service(&settings);
        QStringList without;
        const QStringList names = service.getSettingKeys();
        for (const QString& name : names) {
            const auto [group, key] = settingKeys().value(name);
            if (!settings.schema().findKey(group, key)) {
                without.append(name);
            }
        }
        without.sort();
        // Without a registry of profiles, the service has no motionProfileTree.
        QStringList expected{QStringLiteral("animationShaderSearchPaths")};
        for (const char* const mode : {"snapping", "autotile", "scrolling"}) {
            for (const char* const kind : {"Monitors", "Desktops", "Activities"}) {
                expected.append(QLatin1String(mode) + QStringLiteral("Disabled") + QLatin1String(kind));
            }
        }
        expected.sort();
        QCOMPARE(without.join(QLatin1Char(' ')), expected.join(QLatin1Char(' ')));
        for (auto it = settingKeys().cbegin(); it != settingKeys().cend(); ++it) {
            QVERIFY2(names.contains(it.key()), qPrintable(it.key()));
        }
    }

    /// Another value of the key is another value of the setting.
    void moves()
    {
        Settings settings;
        SettingsService service(&settings);
        QStringList wrong;
        QStringList skipped;
        for (auto it = settingKeys().cbegin(); it != settingKeys().cend(); ++it) {
            const auto& [group, key] = it.value();
            const PhosphorConfig::KeyDef* const def = settings.schema().findKey(group, key);
            QVERIFY2(def, qPrintable(it.key()));
            const QVariant now = settings.value(group, key);
            const QVariant other = otherValue(*def, now, service.getSettingSchema(it.key()));
            const QVariant before = service.getSettings({it.key()}).value(it.key());
            if (!other.isValid()) {
                skipped.append(it.key());
                continue;
            }
            settings.setValue(group, key, other);
            if (settings.value(group, key) == now) {
                wrong.append(it.key() + QStringLiteral(" has no other value"));
                continue;
            }
            if (service.getSettings({it.key()}).value(it.key()) == before) {
                wrong.append(it.key() + QStringLiteral(" is not at ") + group + QLatin1Char('.') + key);
            }
            settings.resetKeys({{group, key}});
        }
        wrong.sort();
        QCOMPARE(wrong.join(QLatin1StringView(", ")), QString());
        // Four settings are maps, each with a form of its own. The other five are fields of the profile of motion.
        skipped.sort();
        QCOMPARE(skipped.join(QLatin1Char(' ')),
                 QStringLiteral("animationDuration animationEasingCurve animationMinDistance animationSequenceMode "
                                "animationStaggerInterval autotilePerAlgorithmSettings decorationProfileTree "
                                "overlayShaderTree shaderProfileTree"));
    }
};

QTEST_MAIN(TestSettingKeys)
#include "test_setting_keys.moc"
