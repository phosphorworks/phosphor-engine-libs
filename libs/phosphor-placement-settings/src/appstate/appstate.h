// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include "isettingssession.h"

namespace PhosphorPlacementSettings {

class PageRegistry;
class SettingsSession;
class SettingsTransfer;

// The state of the module that several pages read, as slices. Each slice is a
// group of data that pages read together, with the actions that change it. A
// page gets only the slices that it reads, as parts of its ConfigPage
// (`view`, `edits`, `dirty`, `configFile`).
//
// A slice holds the service that owns its data: the PageRegistry (the active
// page, the mode of the host and the dirty marks) and the session (the value
// truth and the config file). The data has one owner, and a test gives a real
// PageRegistry and a fake session. A property is data and has no side effect.
// An action is a Q_INVOKABLE function.
//
// Every page id that a slice takes or gives is a local id (pageids.h), as the
// QML of the module names its pages. The PageRegistry passes the scoped id to
// the host.

/// The unsaved changes: whether a Save has anything to write, which pages are
/// dirty, and the scope that the Reset and Discard of the active page act on.
class DirtyState : public QObject
{
    Q_OBJECT

    /// True when a Save has something to write.
    Q_PROPERTY(bool needsSave READ needsSave NOTIFY dirtyPagesChanged)
    /// The local ids of the pages with unsaved changes.
    Q_PROPERTY(QStringList dirtyPages READ dirtyPages NOTIFY dirtyPagesChanged)
    /// The page id that the Reset and Discard of the active page act on. In
    /// simple mode a condensed page acts on its whole feature area.
    Q_PROPERTY(QString activeScope READ activeScope NOTIFY activeScopeChanged)

public:
    /// Follows the dirty set and the active scope of @p pages.
    DirtyState(const PageRegistry& pages, const ISettingsSession& session, QObject* parent = nullptr);

    bool needsSave() const;
    QStringList dirtyPages() const;
    QString activeScope() const;

    /// True when @p page, or a page in its group, has unsaved changes.
    Q_INVOKABLE bool isPageDirty(const QString& page) const;
    /// The id whose dirty state the sidebar row of @p page shows.
    Q_INVOKABLE QString scopeFor(const QString& page) const;
    Q_INVOKABLE bool supportsReset(const QString& page) const;
    Q_INVOKABLE bool supportsDiscard(const QString& page) const;

Q_SIGNALS:
    void dirtyPagesChanged();
    void activeScopeChanged();

private:
    const PageRegistry& m_pages;
    const ISettingsSession& m_session;
};

/// The actions that change settings outside one page: the external edit
/// envelope, Reset and Discard of a page, and the reset of all settings.
class EditActions : public QObject
{
    Q_OBJECT

public:
    EditActions(PageRegistry& pages, ISettingsSession& session, QObject* parent = nullptr);

    /// Starts an edit that a control outside @p page makes on the settings of
    /// @p page, so that the edit marks @p page dirty. Each call needs one
    /// endExternal().
    Q_INVOKABLE void beginExternal(const QString& page);
    Q_INVOKABLE void endExternal();
    /// Stages the default values of @p page until Save.
    Q_INVOKABLE void resetPage(const QString& page);
    /// Reverts the unsaved changes of @p page.
    Q_INVOKABLE void discardPage(const QString& page);
    /// Resets every setting to its default value.
    Q_INVOKABLE void resetAll();

Q_SIGNALS:
    /// resetPage() or resetAll() changed nothing. @p page is empty for
    /// resetAll().
    void resetFailed(const QString& page, const QString& reason);
    /// discardPage() left some settings unchanged.
    void discardFailed(const QString& page, const QString& reason);

private:
    PageRegistry& m_pages;
    ISettingsSession& m_session;
};

/// What the window shows: the simple or the advanced mode of the host, and
/// the action that opens a page of the module. The host owns the mode and
/// the current page, so this slice only reads the mode, and asks the host
/// for a page.
class ViewState : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool advancedMode READ advancedMode NOTIFY advancedModeChanged)

public:
    /// Follows the mode of @p pages, which follows the host.
    explicit ViewState(PageRegistry& pages, QObject* parent = nullptr);

    bool advancedMode() const;

    /// Opens the page of @p address ("page" or "page#anchor", with the local
    /// id of the page) and reveals the anchor.
    Q_INVOKABLE void navigateTo(const QString& address);

Q_SIGNALS:
    void advancedModeChanged();

private:
    PageRegistry& m_pages;
};

/// The health of the config file: where it is, and whether it can be read.
class ConfigFileState : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString path READ path CONSTANT)
    /// True when unreadable is set because the file is not converted to the
    /// current version yet. The next start of the program tries it again.
    Q_PROPERTY(bool waitsForConversion READ waitsForConversion NOTIFY unreadableChanged)
    /// True while the config file cannot be read. Then the pages can show
    /// defaults, and a Save does not write that file.
    Q_PROPERTY(bool unreadable READ unreadable NOTIFY unreadableChanged)

public:
    explicit ConfigFileState(const ISettingsSession& session, QObject* parent = nullptr);

    QString path() const;
    bool unreadable() const;
    bool waitsForConversion() const;

Q_SIGNALS:
    void unreadableChanged();
    /// A Save did not write the config file.
    void writeFailed(const QString& reason);
    /// The host moved a config file that it could not read to @p backupPath.
    void quarantined(const QString& backupPath);
    /// The host read @p file and reported settings that could not be applied
    /// (`refused`, `changed`, or `unreadable`). Each entry is `{key, reason}`.
    void applyFailed(const QString& file, const QVariantList& errors);

private:
    const ISettingsSession& m_session;
};

/// Forward the signals of @p session to the slices that announce them: the
/// failed Reset and Discard of a page to @p edits, and the health of the
/// config file to @p configFile. When @p transfer is not null, its imported
/// files go to the session, which adopts them. Call once, when the slices are
/// made.
void forwardSessionSignals(SettingsSession& session, EditActions& edits, ConfigFileState& configFile,
                           SettingsTransfer* transfer);

} // namespace PhosphorPlacementSettings
