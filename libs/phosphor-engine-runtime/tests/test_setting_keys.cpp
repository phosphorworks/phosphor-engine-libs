// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The table that tells where config.json has each setting of SettingsService.

#include "runtime/services/settingsservice/settingkeys.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <Qt>

#include <array>
#include <limits>
#include <memory>
#include <optional>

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
    case QMetaType::Int: {
        if (range) {
            return now == range->minimum ? range->maximum : range->minimum;
        }
        const QVariant candidate(now.toInt() + 1);
        if (!def.validator || def.validator(candidate) != now) {
            return candidate;
        }
        // Modifier bitmasks accept only Qt modifier bits rather than consecutive ints.
        return now.toInt() == static_cast<int>(Qt::AltModifier) ? QVariant(static_cast<int>(Qt::ShiftModifier))
                                                                : QVariant(static_cast<int>(Qt::AltModifier));
    }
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

    struct SavedEnv
    {
        QByteArray name;
        std::optional<QByteArray> value;
    };

    std::unique_ptr<QTemporaryDir> m_dir;
    std::array<SavedEnv, 4> m_savedEnv;

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-setting-keys"));
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        constexpr std::array<const char*, 4> names{"CONFIG", "DATA", "STATE", "CACHE"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const QByteArray variable = QByteArray("XDG_") + names[i] + "_HOME";
            m_savedEnv[i].name = variable;
            m_savedEnv[i].value = qEnvironmentVariableIsSet(variable.constData())
                ? std::optional<QByteArray>(qgetenv(variable.constData()))
                : std::nullopt;
            const QString path = QDir(m_dir->path()).filePath(QString::fromLatin1(names[i]));
            QVERIFY(QDir().mkpath(path));
            qputenv(variable.constData(), path.toUtf8());
        }
    }

    void cleanup()
    {
        for (const SavedEnv& saved : m_savedEnv) {
            if (saved.name.isEmpty()) {
                continue;
            }
            if (saved.value) {
                qputenv(saved.name.constData(), *saved.value);
            } else {
                qunsetenv(saved.name.constData());
            }
        }
        m_dir.reset();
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

    /// Each gap has its own getter and setter, and a value of the wrong type changes nothing.
    void gaps()
    {
        Settings settings;
        SettingsService service(&settings);
        namespace Key = PhosphorProtocol::Service::SettingProperty;
        constexpr std::array keys{Key::InnerGap,       Key::OuterGap,     Key::OuterGapTop,
                                  Key::OuterGapBottom, Key::OuterGapLeft, Key::OuterGapRight};
        QStringList names;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            names.append(QString(keys[i]));
            QCOMPARE(service.getSettingSchema(names.last()),
                     service.getSettingSchema(QStringLiteral("adjacentThreshold"))
                         .replace(QStringLiteral("adjacentThreshold"), names.last()));
            QVERIFY2(service.setSetting(names.last(), 11 + static_cast<int>(i)), qPrintable(names.last()));
        }
        const QList<int> values{settings.innerGap(),       settings.outerGap(),     settings.outerGapTop(),
                                settings.outerGapBottom(), settings.outerGapLeft(), settings.outerGapRight()};
        QCOMPARE(values, (QList<int>{11, 12, 13, 14, 15, 16}));
        for (qsizetype i = 0; i < names.size(); ++i) {
            QVERIFY2(!service.setSetting(names[i], QStringLiteral("wide")), qPrintable(names[i]));
            QCOMPARE(service.getSettings({names[i]}).value(names[i]), QVariant(values[i]));
        }
    }

    /// Direct SettingsService validation and single-key signals for all 12 Editor.* keys.
    void editorSettingsDirectValidationAndSignals()
    {
        Settings settings;
        SettingsService service(&settings);

        // Reject invalid types (including cross-type matches against current values),
        // out-of-range or non-finite numbers, invalid modifier masks, and invalid shortcuts.
        QVERIFY(!service.setSetting(QStringLiteral("editorGridSnappingEnabled"), QStringLiteral("nope")));
        QVERIFY(!service.setSetting(QStringLiteral("editorGridSnappingEnabled"), QStringLiteral("true")));
        QVERIFY(!service.setSetting(QStringLiteral("editorGridSnappingEnabled"), 1));
        QVERIFY(!service.setSetting(QStringLiteral("editorEdgeSnappingEnabled"), 2));
        QVERIFY(!service.setSetting(QStringLiteral("editorFillOnDropEnabled"), QStringLiteral("false")));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), 0.001));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), 0.9));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), std::numeric_limits<double>::quiet_NaN()));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), std::numeric_limits<double>::infinity()));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), -std::numeric_limits<double>::infinity()));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalX"), QStringLiteral("0.25")));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapIntervalY"), true));
        QVERIFY(!service.setSetting(QStringLiteral("editorBackgroundOpacity"), -0.1));
        QVERIFY(!service.setSetting(QStringLiteral("editorBackgroundOpacity"), 1.5));
        QVERIFY(
            !service.setSetting(QStringLiteral("editorBackgroundOpacity"), std::numeric_limits<double>::infinity()));
        QVERIFY(
            !service.setSetting(QStringLiteral("editorBackgroundOpacity"), -std::numeric_limits<double>::infinity()));
        QVERIFY(!service.setSetting(QStringLiteral("editorBackgroundOpacity"), QStringLiteral("0.25")));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"), 7));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"), QStringLiteral("0")));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"), 0.4));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"), QVariant(qlonglong{0x100000000LL})));
        QVERIFY(
            !service.setSetting(QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::KeypadModifier)));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"),
                                    static_cast<int>(Qt::GroupSwitchModifier)));
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"),
                                    static_cast<int>(Qt::ShiftModifier | Qt::KeypadModifier)));
        QVERIFY(
            !service.setSetting(QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::AltModifier | 1)));
        QVERIFY(!service.setSetting(QStringLiteral("editorFillOnDropModifier"), true));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QString()));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral(" ")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("   ")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("\t")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("\n")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral(" Ctrl+D")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+D ")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+\tD")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+D,")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+D, ")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral(",,")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"),
                                    QStringLiteral("Ctrl+A, Ctrl+B, Ctrl+C, Ctrl+D, Ctrl+E")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"),
                                    QStringLiteral("Ctrl+A,Ctrl+B,Ctrl+C,Ctrl+D,Ctrl+E")));
        QVERIFY(!service.setSetting(QStringLiteral("editorDuplicateShortcut"), QStringLiteral("NotAKey")));
        QVERIFY(!service.setSetting(QStringLiteral("editorFillShortcut"), 42));

        // Values remain at defaults after all rejected writes.
        QCOMPARE(settings.editorGridSnappingEnabled(), ConfigDefaults::editorGridSnappingEnabled());
        QCOMPARE(settings.editorSnapIntervalX(), ConfigDefaults::editorSnapIntervalX());
        QCOMPARE(settings.editorBackgroundOpacity(), ConfigDefaults::editorBackgroundOpacity());
        QCOMPARE(settings.editorSnapOverrideModifier(), ConfigDefaults::editorSnapOverrideModifier());
        QCOMPARE(settings.editorDuplicateShortcut(), ConfigDefaults::editorDuplicateShortcut());

        // Single-key setSetting emits editorSettingsChanged when an Editor.* value moves,
        // and rejects cross-type false even when a modifier is currently 0 (Qt::NoModifier).
        QSignalSpy settingsEditorSpy(&settings, &Settings::editorSettingsChanged);
        QSignalSpy serviceEditorSpy(&service, &SettingsService::editorSettingsChanged);
        QVERIFY(service.setSetting(QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::NoModifier)));
        QCOMPARE(settings.editorSnapOverrideModifier(), static_cast<int>(Qt::NoModifier));
        QCOMPARE(settingsEditorSpy.count(), 1);
        QCOMPARE(serviceEditorSpy.count(), 1);
        QVERIFY(!service.setSetting(QStringLiteral("editorSnapOverrideModifier"), false));
        QCOMPARE(settingsEditorSpy.count(), 1);
        QCOMPARE(serviceEditorSpy.count(), 1);

        // Valid comma-key PortableText shortcuts are accepted.
        for (const QString& valid : {QStringLiteral("Ctrl+,"), QStringLiteral(","), QStringLiteral("Ctrl+,, Ctrl+D")}) {
            QVERIFY2(service.setSetting(QStringLiteral("editorDuplicateShortcut"), valid), qPrintable(valid));
            QCOMPARE(settings.editorDuplicateShortcut(), valid);
        }
    }

    /// Batch setSettings replays all 12 editor signals and editorSettingsChanged without settingsChanged.
    void editorSettingsBatchSignals()
    {
        Settings settings;
        SettingsService service(&settings);

        QSignalSpy dupSpy(&settings, &Settings::editorDuplicateShortcutChanged);
        QSignalSpy splitHSpy(&settings, &Settings::editorSplitHorizontalShortcutChanged);
        QSignalSpy splitVSpy(&settings, &Settings::editorSplitVerticalShortcutChanged);
        QSignalSpy fillSpy(&settings, &Settings::editorFillShortcutChanged);
        QSignalSpy gridSpy(&settings, &Settings::editorGridSnappingEnabledChanged);
        QSignalSpy edgeSpy(&settings, &Settings::editorEdgeSnappingEnabledChanged);
        QSignalSpy intervalXSpy(&settings, &Settings::editorSnapIntervalXChanged);
        QSignalSpy intervalYSpy(&settings, &Settings::editorSnapIntervalYChanged);
        QSignalSpy snapModSpy(&settings, &Settings::editorSnapOverrideModifierChanged);
        QSignalSpy fillDropSpy(&settings, &Settings::fillOnDropEnabledChanged);
        QSignalSpy fillModSpy(&settings, &Settings::fillOnDropModifierChanged);
        QSignalSpy opacitySpy(&settings, &Settings::editorBackgroundOpacityChanged);
        QSignalSpy editorAggregateSpy(&settings, &Settings::editorSettingsChanged);
        QSignalSpy serviceEditorAggregateSpy(&service, &SettingsService::editorSettingsChanged);
        QSignalSpy settingsChangedSpy(&settings, &Settings::settingsChanged);
        QSignalSpy serviceSettingsChangedSpy(&service, &SettingsService::settingsChanged);

        QVERIFY(service.setSettings({
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+Shift+D")},
            {QStringLiteral("editorSplitHorizontalShortcut"), QStringLiteral("Ctrl+Alt+H")},
            {QStringLiteral("editorSplitVerticalShortcut"), QStringLiteral("Ctrl+Shift+V")},
            {QStringLiteral("editorFillShortcut"), QStringLiteral("Ctrl+Alt+F")},
            {QStringLiteral("editorGridSnappingEnabled"), false},
            {QStringLiteral("editorEdgeSnappingEnabled"), false},
            {QStringLiteral("editorSnapIntervalX"), 0.25},
            {QStringLiteral("editorSnapIntervalY"), 0.05},
            {QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::AltModifier | Qt::ControlModifier)},
            {QStringLiteral("editorFillOnDropEnabled"), false},
            {QStringLiteral("editorFillOnDropModifier"), static_cast<int>(Qt::NoModifier)},
            {QStringLiteral("editorBackgroundOpacity"), 0.42},
        }));

        QCOMPARE(dupSpy.count(), 1);
        QCOMPARE(splitHSpy.count(), 1);
        QCOMPARE(splitVSpy.count(), 1);
        QCOMPARE(fillSpy.count(), 1);
        QCOMPARE(gridSpy.count(), 1);
        QCOMPARE(edgeSpy.count(), 1);
        QCOMPARE(intervalXSpy.count(), 1);
        QCOMPARE(intervalYSpy.count(), 1);
        QCOMPARE(snapModSpy.count(), 1);
        QCOMPARE(fillDropSpy.count(), 1);
        QCOMPARE(fillModSpy.count(), 1);
        QCOMPARE(opacitySpy.count(), 1);
        QCOMPARE(editorAggregateSpy.count(), 1);
        QCOMPARE(serviceEditorAggregateSpy.count(), 1);
        QCOMPARE(settingsChangedSpy.count(), 0);
        QCOMPARE(serviceSettingsChangedSpy.count(), 0);

        QCOMPARE(settings.editorDuplicateShortcut(), QStringLiteral("Ctrl+Shift+D"));
        QCOMPARE(settings.editorSplitHorizontalShortcut(), QStringLiteral("Ctrl+Alt+H"));
        QCOMPARE(settings.editorSplitVerticalShortcut(), QStringLiteral("Ctrl+Shift+V"));
        QCOMPARE(settings.editorFillShortcut(), QStringLiteral("Ctrl+Alt+F"));
        QCOMPARE(settings.editorGridSnappingEnabled(), false);
        QCOMPARE(settings.editorEdgeSnappingEnabled(), false);
        QCOMPARE(settings.editorSnapIntervalX(), 0.25);
        QCOMPARE(settings.editorSnapIntervalY(), 0.05);
        QCOMPARE(settings.editorSnapOverrideModifier(), static_cast<int>(Qt::AltModifier | Qt::ControlModifier));
        QCOMPARE(settings.fillOnDropEnabled(), false);
        QCOMPARE(settings.fillOnDropModifier(), static_cast<int>(Qt::NoModifier));
        QCOMPARE(settings.editorBackgroundOpacity(), 0.42);
    }
};

QTEST_MAIN(TestSettingKeys)
#include "test_setting_keys.moc"
