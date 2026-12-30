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
} // namespace PhosphorZones

namespace PhosphorPlacementSnapping {

/// Controller for Snapping > Layouts (`placement-snapping:snapping-layouts`).
///
/// Reads built-in and user snapping layouts directly from PhosphorZones::LayoutRegistry
/// backed by the shared RuleStore, enriches screen assignments over PlacementIpcClient
/// when the placement host is online, and stages default layout changes through the
/// shared Settings object.
class SnappingLayoutsController : public PhosphorControl::PageController
{
    Q_OBJECT

    Q_PROPERTY(QVariantList layouts READ layouts NOTIFY layoutsChanged)
    Q_PROPERTY(QString defaultLayoutId READ defaultLayoutId NOTIFY defaultLayoutIdChanged)
    Q_PROPERTY(QStringList screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString layoutsDirectory READ layoutsDirectory CONSTANT)
    Q_PROPERTY(bool editorAvailable READ editorAvailable NOTIFY editorAvailableChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    SnappingLayoutsController(PhosphorEngineRuntime::Settings& settings,
                              PhosphorPlacementControlCore::PlacementControlSession& session,
                              QObject* parent = nullptr);
    ~SnappingLayoutsController() override;

    QVariantList layouts() const
    {
        return m_layouts;
    }

    QString defaultLayoutId() const;

    QStringList screens() const
    {
        return m_screens;
    }

    QString layoutsDirectory() const;

    bool editorAvailable() const
    {
        return m_editorAvailable;
    }

    QString lastError() const
    {
        return m_lastError;
    }

    /// Reloads layouts and assignments from disk and refreshes IPC screen state.
    Q_INVOKABLE void refresh();

    /// Creates a new user snapping layout from @p templateKind (`blank`,
    /// `columns`, `rows`, `grid`, `priority`, `focus`). Returns the new layout
    /// id or empty on failure.
    Q_INVOKABLE QString createLayout(const QString& name, const QString& templateKind = QStringLiteral("columns"));

    /// Duplicates the layout with @p layoutId as a user layout. Returns the new
    /// layout id or empty on failure.
    Q_INVOKABLE QString duplicateLayout(const QString& layoutId);

    /// Deletes a user layout or removes the user override of a built-in layout.
    Q_INVOKABLE bool deleteLayout(const QString& layoutId);

    /// Imports a layout JSON file from a local path or `file://` URL.
    Q_INVOKABLE bool importLayout(const QString& filePathOrUrl);

    /// Exports @p layoutId to a local path or `file://` URL.
    Q_INVOKABLE bool exportLayout(const QString& layoutId, const QString& filePathOrUrl);

    /// Stages @p layoutId as the default snapping layout in shared Settings.
    Q_INVOKABLE void setDefaultLayout(const QString& layoutId);
    Q_INVOKABLE void clearDefaultLayout();

    Q_INVOKABLE void setLayoutHidden(const QString& layoutId, bool hidden);
    Q_INVOKABLE void setLayoutAutoAssign(const QString& layoutId, bool enabled);
    Q_INVOKABLE void setLayoutAspectRatioClass(const QString& layoutId, int aspectRatioClass);

    /// Assigns @p layoutId to @p screenName through live IPC when connected, or
    /// falls back to writing directly through LayoutRegistry when offline.
    Q_INVOKABLE void assignToScreen(const QString& layoutId, const QString& screenName);

    /// Display label for canonical screen id @p screenId (falls back to @p screenId).
    Q_INVOKABLE QString screenLabel(const QString& screenId) const;

    /// Asks the placement host to open the layout editor for @p layoutId.
    Q_INVOKABLE void openLayoutEditor(const QString& layoutId, const QString& screenName = QString());

    /// Opens the user layouts directory or a layout JSON file with the system handler.
    Q_INVOKABLE void openLayoutsFolder();
    Q_INVOKABLE void openInTextEditor(const QString& layoutId);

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
    void layoutsChanged();
    void defaultLayoutIdChanged();
    void screensChanged();
    void editorAvailableChanged();
    void lastErrorChanged();
    void filesWritten();

private:
    void rebuildLayoutList();
    void refreshScreensAndAssignments();
    void probeEditorCapability();
    void setEditorAvailable(bool available);
    void setError(const QString& message);
    static QString toLocalFilePath(const QString& pathOrUrl);

    PhosphorEngineRuntime::Settings& m_settings;
    PhosphorPlacementControlCore::PlacementControlSession& m_session;
    QPointer<PhosphorPlacementControlCore::PlacementIpcClient> m_ipc;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_registry;
    QVariantList m_layouts;
    QStringList m_screens;
    QHash<QString, QString> m_screenLabels;
    QHash<QString, QStringList> m_inUseByLayoutId;
    bool m_editorAvailable = false;
    QString m_lastError;
    int m_layoutsChangedSub = 0;
    int m_assignmentsChangedSub = 0;
    quint64 m_refreshGen = 0;
    quint64 m_editorGen = 0;
};

} // namespace PhosphorPlacementSnapping
