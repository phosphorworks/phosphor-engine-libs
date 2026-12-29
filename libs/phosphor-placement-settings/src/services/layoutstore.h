// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <functional>
#include <optional>

namespace PhosphorLayout {
class LayoutSourceBundle;
}
namespace PhosphorZones {
class LayoutRegistry;
class ScrollingTemplateStore;
}

namespace PhosphorEngineRuntime {
struct LayoutImportResult;
}
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
}

namespace PhosphorPlacementSettings {

using PhosphorPlacementControlCore::PlacementIpcClient;

/// The layout list that the pages show, and the gate that holds back the
/// local view while a daemon read is in flight. Plain data: the functions
/// below are its transitions.
///
/// The local view comes from the in-process layout registry and enriches each
/// entry with hasSystemOrigin, hiddenFromSelector, autoAssign, defaultOrder,
/// allow-lists, and autotile overrides. While a getLayoutList read is in
/// flight, publishing local updates would still race with daemon-side
/// algorithm tuning and ordering, so local updates stay withheld and the last
/// reply adopts them only when the daemon cannot answer.
struct LayoutList
{
    QVariantList layouts;
    /// getLayoutList reads in flight. A count, not a flag: a burst readily
    /// puts two in flight, and a flag would be cleared by the first reply.
    int pendingDaemonReads = 0;
    /// Those of them that began before the last change that the engine makes
    /// for this program. Their lists have the old value.
    int staleDaemonReads = 0;
    /// The local view withheld while a read is in flight. Engaged (not merely
    /// non-empty) marks a withheld view, so a wipe to zero layouts is adopted
    /// too.
    std::optional<QVariantList> withheldLocal;
    /// The id to select once the list that holds it is published: a layout or
    /// template that this app just created, imported or duplicated.
    QString pendingSelectId;
};

/// A daemon read starts: counted in, and an earlier withheld view dropped
/// (the reload that follows re-stashes a fresh one).
void beginDaemonRead(LayoutList& list);
/// A local reload produced @p local (sorted). Withheld while a read is in
/// flight. Otherwise adopted. True when the published list changed.
bool adoptLocalLayouts(LayoutList& list, QVariantList local);
/// What the pages must hear after a daemon reply.
struct DaemonReplyOutcome
{
    bool layoutsChanged = false;
    /// Not empty: select this id (layoutAdded).
    QString selectId;
    /// The last read was a stale one, so the list needs a new read.
    bool readAgain = false;
};
/// A daemon reply landed: @p reply is the sorted list, or nullopt for an
/// error. An error with a newer read in flight changes nothing. The last
/// error adopts the withheld view, drops the pending selection and always
/// announces the list, because local reloads inside the gate were held
/// back. A success drops the withheld view, adopts a list that differs, and
/// hands out the pending selection. A stale read changes nothing, and
/// the last one asks for a new read.
DaemonReplyOutcome adoptDaemonReply(LayoutList& list, std::optional<QVariantList> reply);
/// Sorts a merged layout list: tiling algorithms last, everything else
/// first, then by displayName with no regard to case. Manual layouts and
/// scrolling templates interleave in the first block.
void sortMergedLayoutList(QVariantList& list);
/// The ActiveLayout match options of @p layouts for the rule editor: the bare
/// "scrolling:" sentinel first, then every row, with each scrolling template
/// row rewritten to its "scrolling:<uuid>" wire id and a "Template: …"
/// label.
QVariantList activeLayoutMatchOptions(const QVariantList& layouts);

/// The layouts of this app: the merged list of manual layouts, autotile rows
/// and scrolling templates that every page reads, and the actions on the
/// layout and template stores. The daemon owns the stores. Every action goes
/// to it over placement IPC and then reloads the list, which the in-process
/// registry also answers when the daemon is down.
///
/// It borrows the in-process layout registry, the source bundle over it,
/// the template store and the optional shared IPC client. Each outlives it.
class LayoutStore : public QObject
{
    Q_OBJECT

public:
    LayoutStore(PhosphorZones::LayoutRegistry& registry, const PhosphorLayout::LayoutSourceBundle& sources,
                PhosphorZones::ScrollingTemplateStore& templates, QObject* parent = nullptr,
                PlacementIpcClient* ipc = nullptr);
    ~LayoutStore() override;

    QVariantList layouts() const;
    QVariantList activeLayoutMatchOptions() const;
    PhosphorZones::LayoutRegistry& registry() const;

    /// Reads the layouts from disk into the registry, which publishes the
    /// local view. The first load at startup, before any daemon read.
    void loadLocal();
    /// Subscribes to the placement host's layout and screen change events
    /// through the shared IPC client.
    void subscribeToDaemon();

    // Snapping layouts.
    void createLayout(const QString& name, const QString& type, int aspectRatioClass, bool openInEditor);
    void editLayout(const QString& layoutId);
    void editLayoutOnScreen(const QString& layoutId, const QString& screenId);
    void duplicateLayout(const QString& layoutId);
    void deleteLayout(const QString& layoutId);
    void importLayout(const QString& filePath);
    void exportLayout(const QString& layoutId, const QString& filePath);
    void openLayoutsFolder();
    void setLayoutHidden(const QString& layoutId, bool hidden);
    void setLayoutAutoAssign(const QString& layoutId, bool enabled);
    void setLayoutAspectRatio(const QString& layoutId, int aspectRatioClass);
    /// The file of @p layoutId as the registry loaded it. Empty when the
    /// registry does not know the layout or the file is gone.
    QString layoutFilePath(const QString& layoutId) const;
    /// The layout import sources of the host
    /// (PlacementSettingsHost::layoutImportSources), each a map of `id`,
    /// `importLabel`, `fileLabel`, `fileDialogTitle` and `fileNameFilters`.
    /// A label is empty when the source has no such import.
    QVariantList layoutImportSources() const;
    /// Whether the source @p sourceId finds layouts in the config of its
    /// program.
    bool layoutImportConfigAvailable(const QString& sourceId) const;
    /// Import the layouts of the config of the program of @p sourceId.
    /// Returns the number of layouts that it created.
    int importLayoutsFromConfig(const QString& sourceId);
    /// Import the layouts of the file @p filePath with the source
    /// @p sourceId. Returns the number of layouts that it created.
    int importLayoutsFromFile(const QString& sourceId, const QString& filePath);

    // Scrolling templates.
    void editTemplate(const QString& templateId);
    void openTemplateFile(const QString& templateId);
    void duplicateTemplate(const QString& templateId);
    void deleteTemplate(const QString& templateId);
    void importTemplate(const QString& filePath);
    void exportTemplate(const QString& templateId, const QString& filePath);
    void openTemplatesFolder();
    /// Whether the local template store has @p templateId.
    bool hasTemplate(const QString& templateId) const;

public Q_SLOTS:
    /// Reloads the list after 50 ms, so that a burst of daemon signals
    /// folds into one read.
    void scheduleLoad();
    /// Asks the daemon for the scale of the primary screen, which the local
    /// previews of a device-pixel layout read.
    void refreshPrimaryScreenScale();

Q_SIGNALS:
    void layoutsChanged();
    /// This store wrote files of the layouts by itself, because no daemon is
    /// on the bus, or an import source added layouts. Emitted also after a
    /// change that was refused, which can have written a part.
    void filesWritten();
    /// @p layoutId was created, imported or duplicated by this app and is in
    /// the list now.
    void layoutAdded(const QString& layoutId);
    /// An asynchronous createLayout() call finished. @p ok is true when the
    /// host saved the new layout. Otherwise @p error explains why it failed.
    void layoutCreateFinished(bool ok, const QString& error);
    void operationFailed(const QString& reason);
    /// An import of a layout import source ended. @p message is the text to
    /// show.
    void layoutImportFinished(int count, const QString& message);
    /// The registry reloaded from disk. Emitted before the list is
    /// published, for the zone lists that read the registry's zones.
    void registryReloaded();

private Q_SLOTS:
    void loadAsync();
    void onTemplatesChanged();

private:
    void onRegistryReloaded();
    void onLayoutSettingsChanged();
    QVariantList localLayoutPreviews() const;
    void recalcLocalLayouts();
    void launchEditor(const QString& id, const QString& screen, const QString& kind);
    /// A change of one flag of a layout: the IPC `layouts.setFlags` key/value,
    /// and the corresponding key/value in the local row of the list.
    struct LayoutChange
    {
        QString layoutId;
        QString flagKey;
        QJsonValue flagValue;
        QString rowKey;
        QVariant rowValue;
        QString failureText;
    };
    /// Lets the engine make the change, so that it applies there at once, also
    /// when the engine does not watch its files. Without an engine, @p save
    /// saves the change in this program.
    void changeLayout(const LayoutChange& change, const std::function<bool()>& save);
    void showLayoutChange(const LayoutChange& change);
    int finishLayoutImport(const PhosphorEngineRuntime::LayoutImportResult& result);

    PhosphorZones::LayoutRegistry& m_registry;
    const PhosphorLayout::LayoutSourceBundle& m_sources;
    PhosphorZones::ScrollingTemplateStore& m_templates;
    QPointer<PlacementIpcClient> m_ipc;
    int m_layoutsSub = 0;
    int m_screensSub = 0;
    bool m_subscribed = false;
    LayoutList m_list;
    QTimer m_loadTimer;

    // The primary screen's logical scale as the daemon last reported it, and
    // the screen it was reported for. recalcLocalLayouts uses the scale only
    // while that screen is still the primary one, and zero otherwise (zero
    // keeps each layout's last scale). Written only by the reply to the newest
    // refreshPrimaryScreenScale request, which m_primaryScreenScaleRequest
    // numbers so a slower, older reply cannot overwrite a newer one.
    qreal m_primaryScreenScale = 0.0;
    QString m_primaryScreenScaleId;
    quint64 m_primaryScreenScaleRequest = 0;
    quint64 m_createGen = 0;
};

} // namespace PhosphorPlacementSettings
