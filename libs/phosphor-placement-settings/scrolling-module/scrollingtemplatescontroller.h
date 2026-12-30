// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/PageController.h>

#include <QHash>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <memory>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementControlCore {
class PlacementControlSession;
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorZones {
class LayoutRegistry;
class ScrollingTemplateStore;
} // namespace PhosphorZones

namespace PhosphorPlacementScrolling {

/// Controller for Scrolling > Templates (`placement-scrolling:scrolling-templates`).
///
/// Reads built-in and user scrolling templates from PhosphorZones::ScrollingTemplateStore,
/// tracks screen assignments via PhosphorZones::LayoutRegistry and live PlacementIpcClient,
/// and stages default template changes through shared Settings.
class ScrollingTemplatesController : public PhosphorControl::PageController
{
    Q_OBJECT

    Q_PROPERTY(QVariantList templates READ templates NOTIFY templatesChanged)
    Q_PROPERTY(QString defaultTemplateId READ defaultTemplateId NOTIFY defaultTemplateIdChanged)
    Q_PROPERTY(QStringList screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString templatesDirectory READ templatesDirectory CONSTANT)
    Q_PROPERTY(bool editorAvailable READ editorAvailable NOTIFY editorAvailableChanged)
    Q_PROPERTY(QString previewAxis READ previewAxis NOTIFY previewAxisChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    ScrollingTemplatesController(PhosphorEngineRuntime::Settings& settings,
                                 PhosphorPlacementControlCore::PlacementControlSession& session,
                                 QObject* parent = nullptr);
    ~ScrollingTemplatesController() override;

    QVariantList templates() const
    {
        return m_templates;
    }

    QString defaultTemplateId() const;

    QStringList screens() const
    {
        return m_screens;
    }

    QString templatesDirectory() const;

    bool editorAvailable() const
    {
        return m_editorAvailable;
    }

    QString previewAxis() const;

    QString lastError() const
    {
        return m_lastError;
    }

    Q_INVOKABLE void refresh();

    /// Creates a new user scrolling template from @p starterKind (`thirds`,
    /// `halves`, `sixtyForty`, `tabbedHalves`, `blank`). Returns the new id or
    /// empty on failure.
    Q_INVOKABLE QString createTemplate(const QString& name, const QString& starterKind = QStringLiteral("thirds"));

    /// Duplicates @p templateId into a new user template. Returns the new id or empty.
    Q_INVOKABLE QString duplicateTemplate(const QString& templateId);

    /// Renames @p templateId to @p newName. Returns true on success.
    Q_INVOKABLE bool renameTemplate(const QString& templateId, const QString& newName);

    /// Deletes a user template or removes a user override of an included template.
    Q_INVOKABLE bool deleteTemplate(const QString& templateId);

    /// Imports a template JSON file from a local path or `file://` URL.
    Q_INVOKABLE bool importTemplate(const QString& filePathOrUrl);

    /// Exports @p templateId to a local path or `file://` URL.
    Q_INVOKABLE bool exportTemplate(const QString& templateId, const QString& filePathOrUrl);

    /// Stages @p templateId as the default scrolling template in shared Settings.
    Q_INVOKABLE void setDefaultTemplate(const QString& templateId);
    Q_INVOKABLE void clearDefaultTemplate();

    /// Assigns @p templateId to @p screenName through live IPC or local registry.
    Q_INVOKABLE void assignToScreen(const QString& templateId, const QString& screenName);

    Q_INVOKABLE QString screenLabel(const QString& screenId) const;
    Q_INVOKABLE void openTemplateEditor(const QString& templateId, const QString& screenName = QString());
    Q_INVOKABLE void openTemplatesFolder();
    Q_INVOKABLE void openInTextEditor(const QString& templateId);
    Q_INVOKABLE void clearError();

    bool isDirty() const override
    {
        return false;
    }

    bool supportsReset() const override
    {
        return false;
    }

    void apply() override;
    void discard() override;
    void resetToDefaults() override;

Q_SIGNALS:
    void templatesChanged();
    void defaultTemplateIdChanged();
    void screensChanged();
    void editorAvailableChanged();
    void previewAxisChanged();
    void lastErrorChanged();
    void filesWritten();

private:
    void rebuildTemplateList();
    void refreshScreensAndAssignments();
    void probeEditorCapability();
    void setEditorAvailable(bool available);
    void setError(const QString& message);
    static QString toLocalFilePath(const QString& pathOrUrl);

    PhosphorEngineRuntime::Settings& m_settings;
    PhosphorPlacementControlCore::PlacementControlSession& m_session;
    QPointer<PhosphorPlacementControlCore::PlacementIpcClient> m_ipc;
    std::unique_ptr<PhosphorZones::ScrollingTemplateStore> m_store;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_registry;
    QVariantList m_templates;
    QStringList m_screens;
    QHash<QString, QString> m_screenLabels;
    QHash<QString, QStringList> m_inUseByTemplateId;
    bool m_editorAvailable = false;
    QString m_lastError;
    int m_layoutsChangedSub = 0;
    int m_assignmentsChangedSub = 0;
    quint64 m_refreshGen = 0;
    quint64 m_editorGen = 0;
};

} // namespace PhosphorPlacementScrolling
