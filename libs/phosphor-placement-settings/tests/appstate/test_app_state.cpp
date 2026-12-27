// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_app_state.cpp
 * @brief The slices of the state that the pages of the module read: the dirty
 *        state, the edit actions, the view and the config file.
 *
 * Each slice forwards its reads and its actions to the PageRegistry or to the
 * session. These cases drive the slices with a real PageRegistry and a fake
 * session, check that the view follows the mode of the host and cannot set
 * it, that the session signals reach the slices, and that every member that
 * the QML of the module reads on a slice exists.
 */

#include <QDirIterator>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#include "appstate/appstate.h"
#include "appstate/settingstransfer.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pageadapter.h"
#include "pageids.h"
#include "placementsettingsnamespace.h"
#include "qmlsource.h"
#include "services/pageregistry.h"
#include "services/settingssession.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRuntime/Settings.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// A fake session: the value truth and the config file are plain data, and
/// each action is logged.
struct FakeSession : QObject, ISettingsSession
{
    QStringList dirty;
    QStringList calls;

    bool isPageDirty(const QString& page) const override
    {
        return dirty.contains(page);
    }
    bool pageSupportsReset(const QString& page) const override
    {
        return page == QLatin1String("general");
    }
    bool pageSupportsDiscard(const QString& page) const override
    {
        return page == QLatin1String("general") || page == QLatin1String("snapping");
    }
    void resetPage(const QString& page) override
    {
        calls << QStringLiteral("reset:") + page;
    }
    void discardPage(const QString& page) override
    {
        calls << QStringLiteral("discard:") + page;
    }
    void refuseReset(const QString& page) override
    {
        calls << QStringLiteral("refuse:") + page;
    }
    void defaults() override
    {
        calls << QStringLiteral("resetAll");
    }
    QString configFilePath() const override
    {
        return QStringLiteral("/home/u/.config/app/config.json");
    }
    bool configWaitsForConversion() const override
    {
        return false;
    }
    bool configUnreadable() const override
    {
        return true;
    }
    const QObject* lifetimeObject() const override
    {
        return this;
    }
};

/// Whether @p meta has a property or a method named @p name.
bool hasMember(const QMetaObject& meta, const QString& name)
{
    if (meta.indexOfProperty(name.toLatin1().constData()) >= 0) {
        return true;
    }
    for (int i = 0; i < meta.methodCount(); ++i) {
        if (QString::fromLatin1(meta.method(i).name()) == name) {
            return true;
        }
    }
    return false;
}

/// A transfer that shows whether its signals are connected.
class ProbeTransfer : public SettingsTransfer
{
public:
    using QObject::isSignalConnected;
    using SettingsTransfer::SettingsTransfer;
};

} // namespace

class TestAppState : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The dirty set and the scopes are the registry's, the value truth and
    /// the Reset and Discard support the session's.
    void dirty_readsTheRegistryAndTheSession()
    {
        PageRegistry pages;
        FakeSession session;
        DirtyState dirty(pages, session);
        QSignalSpy dirtySpy(&dirty, &DirtyState::dirtyPagesChanged);
        QSignalSpy scopeSpy(&dirty, &DirtyState::activeScopeChanged);
        QCOMPARE(dirty.needsSave(), false);
        pages.setActivePage(QStringLiteral("general"));
        QCOMPARE(scopeSpy.count(), 1);
        pages.markEdited();
        session.dirty = {QStringLiteral("general")};
        QCOMPARE(dirtySpy.count(), 1);
        QCOMPARE(dirty.needsSave(), true);
        QCOMPARE(dirty.dirtyPages(), QStringList{QStringLiteral("general")});
        QCOMPARE(dirty.activeScope(), pages.activeDirtyScope());
        QVERIFY(dirty.isPageDirty(QStringLiteral("general")));
        QVERIFY(!dirty.isPageDirty(QStringLiteral("snapping")));
        QCOMPARE(dirty.scopeFor(QStringLiteral("snapping-simple")),
                 pages.dirtyScopeFor(QStringLiteral("snapping-simple")));
        QVERIFY(dirty.supportsReset(QStringLiteral("general")));
        QVERIFY(!dirty.supportsReset(QStringLiteral("snapping")));
        QVERIFY(dirty.supportsDiscard(QStringLiteral("snapping")));
    }

    /// The external edit goes to the registry, Reset and Discard to the
    /// session.
    void edits_actOnTheRegistryAndTheSession()
    {
        PageRegistry pages;
        FakeSession session;
        EditActions edits(pages, session);
        pages.setActivePage(QStringLiteral("general"));
        edits.beginExternal(QStringLiteral("tiling-algorithm"));
        pages.markEdited();
        edits.endExternal();
        QCOMPARE(pages.dirtyPages(), QStringList{QStringLiteral("tiling-algorithm")});
        edits.resetPage(QStringLiteral("general"));
        edits.discardPage(QStringLiteral("tiling"));
        edits.resetAll();
        QCOMPARE(session.calls,
                 (QStringList{QStringLiteral("reset:general"), QStringLiteral("discard:tiling"),
                              QStringLiteral("resetAll")}));
    }

    /// The view reads the mode of the host and announces its flips. It has
    /// no action that sets the mode.
    void view_followsTheModeOfTheHost()
    {
        PhosphorControl::ApplicationController app;
        PhosphorControl::PageRegistry::Entry general;
        general.id = scopedPageId(QStringLiteral("general"));
        general.title = general.id;
        general.controller = new PageAdapter(general.id, &app);
        general.qmlSource = QUrl(QStringLiteral("qrc:/test/general.qml"));
        QVERIFY(app.registry()->registerPage(general));
        app.registry()->setShowAdvanced(false);

        PageRegistry pages;
        pages.setApplication(&app);
        ViewState view(pages);
        QSignalSpy modeSpy(&view, &ViewState::advancedModeChanged);
        QVERIFY(!view.advancedMode());
        app.registry()->setShowAdvanced(true);
        QVERIFY(view.advancedMode());
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(ViewState::staticMetaObject.indexOfMethod("setAdvancedMode(bool)"), -1);

        // navigateTo asks the host for the scoped page.
        view.navigateTo(QStringLiteral("general#rendering"));
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:general"));
        QCOMPARE(pages.activePage(), QStringLiteral("general"));
        QCOMPARE(app.takePendingAnchor(QStringLiteral("placement:general")), QStringLiteral("rendering"));
    }

    void configFile_forwards()
    {
        FakeSession session;
        ConfigFileState configFile(session);
        QCOMPARE(configFile.path(), QStringLiteral("/home/u/.config/app/config.json"));
        QVERIFY(configFile.unreadable());
    }

    /// The signals of the session reach the slices that announce them, and
    /// an import reaches the session.
    void forwardSessionSignals_connectsEachSignal()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PageRegistry pages;
        SettingsSession session(SettingsSession::Services{&settings, &pages});
        EditActions edits(pages, session);
        ConfigFileState configFile(session);
        ProbeTransfer transfer(settings);
        const QMetaMethod importedSignal = QMetaMethod::fromSignal(&SettingsTransfer::imported);
        QVERIFY(!transfer.isSignalConnected(importedSignal));
        forwardSessionSignals(session, edits, configFile, &transfer);

        QSignalSpy resetFailed(&edits, &EditActions::resetFailed);
        QSignalSpy discardFailed(&edits, &EditActions::discardFailed);
        QSignalSpy unreadable(&configFile, &ConfigFileState::unreadableChanged);
        QSignalSpy writeFailed(&configFile, &ConfigFileState::writeFailed);
        QSignalSpy quarantined(&configFile, &ConfigFileState::quarantined);
        QSignalSpy applyFailed(&configFile, &ConfigFileState::applyFailed);
        Q_EMIT session.pageResetFailed(QStringLiteral("general"), QStringLiteral("why"));
        Q_EMIT session.pageDiscardFailed(QStringLiteral("general"), QStringLiteral("why"));
        Q_EMIT session.configUnreadableChanged();
        Q_EMIT session.configWriteFailed(QStringLiteral("why"));
        Q_EMIT session.configQuarantined(QStringLiteral("/backup"));
        const QVariantList applyErrors{QVariantMap{
            {QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
            {QStringLiteral("reason"), QStringLiteral("refused")},
        }};
        Q_EMIT session.settingsApplyFailed(QStringLiteral("config.json"), applyErrors);
        QCOMPARE(resetFailed.count(), 1);
        QCOMPARE(resetFailed.at(0).at(0).toString(), QStringLiteral("general"));
        QCOMPARE(discardFailed.count(), 1);
        QCOMPARE(unreadable.count(), 1);
        QCOMPARE(writeFailed.count(), 1);
        QCOMPARE(quarantined.count(), 1);
        QCOMPARE(quarantined.at(0).at(0).toString(), QStringLiteral("/backup"));
        QCOMPARE(applyFailed.count(), 1);
        QCOMPARE(applyFailed.at(0).at(0).toString(), QStringLiteral("config.json"));
        QCOMPARE(applyFailed.at(0).at(1).toList(), applyErrors);

        // A Reset that a page refuses reaches the same signal, with its own
        // reason.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("cannot be reset")));
        session.refuseReset(QStringLiteral("snapping-layouts"));
        QCOMPARE(resetFailed.count(), 2);
        QCOMPARE(resetFailed.at(1).at(0).toString(), QStringLiteral("snapping-layouts"));
        QCOMPARE(resetFailed.at(1).at(1).toString(), QString(SettingsSession::ReasonResetUnsupported));

        // The connection of the import, without the import itself.
        QVERIFY(transfer.isSignalConnected(importedSignal));
    }

    /// Each member that the QML of the module reads on a slice exists on it.
    /// A missing one fails only at run time.
    void qml_readsMembersThatTheSlicesHave()
    {
        const QHash<QString, const QMetaObject*> slices{
            {QStringLiteral("view"), &ViewState::staticMetaObject},
            {QStringLiteral("edits"), &EditActions::staticMetaObject},
            {QStringLiteral("dirty"), &DirtyState::staticMetaObject},
            {QStringLiteral("configFile"), &ConfigFileState::staticMetaObject},
            {QStringLiteral("transfer"), &SettingsTransfer::staticMetaObject},
        };
        static const QRegularExpression kUse(QStringLiteral(
            "\\b(?:root|layoutContextMenu|profileHeader|parts)\\.(view|edits|dirty|configFile|transfer)\\.(\\w+)"));
        QHash<QString, int> uses;
        QDirIterator it(QStringLiteral(P_MODULE_QML_DIR), {QStringLiteral("*.qml")}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString text = PlacementTest::stripComments(PlacementTest::readFile(path));
            auto match = kUse.globalMatch(text);
            while (match.hasNext()) {
                const auto m = match.next();
                const QString slice = m.captured(1);
                const QString member = m.captured(2);
                QVERIFY2(hasMember(*slices.value(slice), member),
                         qPrintable(path + QStringLiteral(": ") + slice + QLatin1Char('.') + member));
                ++uses[slice];
            }
            // The daemon and the rendering of the host are not parts of the
            // module.
            QVERIFY2(!text.contains(QStringLiteral("parts.daemon")), qPrintable(path));
            QVERIFY2(!text.contains(QStringLiteral("parts.rendering")), qPrintable(path));
        }
        for (const char* slice : {"view", "edits", "dirty", "transfer"}) {
            QVERIFY2(uses.value(QLatin1String(slice)) > 0, slice);
        }
    }
};

QTEST_MAIN(TestAppState)
#include "test_app_state.moc"
