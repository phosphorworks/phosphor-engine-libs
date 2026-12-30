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

namespace PhosphorTiles {
class AlgorithmRegistry;
class ScriptedAlgorithmLoader;
} // namespace PhosphorTiles

namespace PhosphorZones {
class LayoutRegistry;
} // namespace PhosphorZones

namespace PhosphorPlacementTiling {

/// Controller for Tiling > Algorithms (`placement-tiling:tiling-algorithms`).
///
/// Reads bundled and user Luau tiling algorithms from AlgorithmRegistry and
/// ScriptedAlgorithmLoader, persists per-algorithm picker visibility through
/// LayoutRegistry, enriches active screen assignments over PlacementIpcClient
/// when the placement host is online, and stages default algorithm changes
/// through shared Settings.
class TilingAlgorithmsController : public PhosphorControl::PageController
{
    Q_OBJECT

    Q_PROPERTY(QVariantList algorithms READ algorithms NOTIFY algorithmsChanged)
    Q_PROPERTY(QString defaultAlgorithmId READ defaultAlgorithmId NOTIFY defaultAlgorithmIdChanged)
    Q_PROPERTY(QStringList screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString algorithmsDirectory READ algorithmsDirectory CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    TilingAlgorithmsController(PhosphorEngineRuntime::Settings& settings,
                               PhosphorPlacementControlCore::PlacementControlSession& session,
                               PhosphorTiles::AlgorithmRegistry& algorithmRegistry,
                               PhosphorTiles::ScriptedAlgorithmLoader& scriptLoader, QObject* parent = nullptr);
    ~TilingAlgorithmsController() override;

    QVariantList algorithms() const
    {
        return m_algorithms;
    }

    QString defaultAlgorithmId() const;

    QStringList screens() const
    {
        return m_screens;
    }

    QString algorithmsDirectory() const;

    QString lastError() const
    {
        return m_lastError;
    }

    /// Rescans Luau algorithm directories, reloads visibility/assignments, and
    /// refreshes live IPC screen states.
    Q_INVOKABLE void refresh();

    /// Creates a new user Luau algorithm (`blank` or an existing algorithm id
    /// as template). Returns the new algorithm id or empty on failure.
    Q_INVOKABLE QString createAlgorithm(const QString& name, const QString& baseTemplate = QStringLiteral("blank"));

    /// Duplicates @p algorithmId as a user Luau algorithm. Returns the new
    /// algorithm id or empty on failure.
    Q_INVOKABLE QString duplicateAlgorithm(const QString& algorithmId);

    /// Deletes a user Luau algorithm from the user algorithms directory.
    Q_INVOKABLE bool deleteAlgorithm(const QString& algorithmId);

    /// Imports a `.luau` algorithm file from a local path or `file://` URL.
    Q_INVOKABLE bool importAlgorithm(const QString& filePathOrUrl);

    /// Exports @p algorithmId to a local path or `file://` URL.
    Q_INVOKABLE bool exportAlgorithm(const QString& algorithmId, const QString& filePathOrUrl);

    /// Stages @p algorithmId as the default tiling algorithm in shared Settings.
    Q_INVOKABLE void setDefaultAlgorithm(const QString& algorithmId);
    Q_INVOKABLE void clearDefaultAlgorithm();

    /// Persists whether @p algorithmId is hidden from the picker/selector.
    Q_INVOKABLE void setAlgorithmHidden(const QString& algorithmId, bool hidden);

    /// Assigns @p algorithmId to @p screenName through live IPC when connected,
    /// or writes directly through LayoutRegistry when offline.
    Q_INVOKABLE void assignToScreen(const QString& algorithmId, const QString& screenName);

    /// Display label for canonical screen id @p screenId (falls back to @p screenId).
    Q_INVOKABLE QString screenLabel(const QString& screenId) const;

    /// Opens the user algorithms directory or an algorithm `.luau` file with the system handler.
    Q_INVOKABLE void openAlgorithmsFolder();
    Q_INVOKABLE void openInTextEditor(const QString& algorithmId);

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
    void algorithmsChanged();
    void defaultAlgorithmIdChanged();
    void screensChanged();
    void lastErrorChanged();
    void filesWritten();

private:
    void rebuildAlgorithmList();
    void refreshScreensAndAssignments();
    void setError(const QString& message);
    QString scriptedFilePath(const QString& algorithmId) const;
    static QString toLocalFilePath(const QString& pathOrUrl);

    PhosphorEngineRuntime::Settings& m_settings;
    PhosphorPlacementControlCore::PlacementControlSession& m_session;
    QPointer<PhosphorPlacementControlCore::PlacementIpcClient> m_ipc;
    PhosphorTiles::AlgorithmRegistry& m_algorithmRegistry;
    PhosphorTiles::ScriptedAlgorithmLoader& m_scriptLoader;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_layoutRegistry;

    QVariantList m_algorithms;
    QStringList m_screens;
    QHash<QString, QString> m_screenLabels;
    QHash<QString, QStringList> m_inUseByAlgoId;
    QString m_lastError;
    int m_layoutsChangedSub = 0;
    int m_assignmentsChangedSub = 0;
    quint64 m_refreshGen = 0;
};

} // namespace PhosphorPlacementTiling
