// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace PhosphorPlacementSettings {

class AlgorithmService;
class LayoutStore;

/// The actions on the stores of the layout library pages: snapping layouts,
/// tiling algorithms and scrolling templates. Create, edit, duplicate,
/// import, export, delete, and the per-layout flags. It is the `library` part
/// of the three library pages, and Main gives it to the layout context menu.
///
/// It holds no data. It forwards to LayoutStore, which owns the layout list
/// and the actions on the layout and template stores, and to
/// AlgorithmService, which owns the scripted algorithms. The layout list is
/// the `catalog` part, the order of each mode is its `order` part, and the
/// algorithm list is the `algorithms` part.
class LayoutLibrary : public QObject
{
    Q_OBJECT

public:
    /// The signals of @p layouts and @p algorithms reach the pages through
    /// this part.
    LayoutLibrary(LayoutStore& layouts, AlgorithmService& algorithms, QObject* parent = nullptr);

    Q_INVOKABLE void createLayout(const QString& name, const QString& type, int aspectRatioClass, bool openInEditor);
    Q_INVOKABLE void editLayout(const QString& layoutId);
    Q_INVOKABLE void editLayoutOnScreen(const QString& layoutId, const QString& screenId);
    Q_INVOKABLE void openLayoutFile(const QString& layoutId);
    Q_INVOKABLE void duplicateLayout(const QString& layoutId);
    Q_INVOKABLE void deleteLayout(const QString& layoutId);
    Q_INVOKABLE void importLayout(const QString& filePath);
    Q_INVOKABLE void exportLayout(const QString& layoutId, const QString& filePath);
    Q_INVOKABLE void openLayoutsFolder();
    /// LayoutStore::layoutImportSources().
    Q_INVOKABLE QVariantList layoutImportSources() const;
    Q_INVOKABLE bool layoutImportConfigAvailable(const QString& sourceId) const;
    Q_INVOKABLE int importLayoutsFromConfig(const QString& sourceId);
    Q_INVOKABLE int importLayoutsFromFile(const QString& sourceId, const QString& filePath);
    Q_INVOKABLE void setHidden(const QString& layoutId, bool hidden);
    Q_INVOKABLE void setAutoAssign(const QString& layoutId, bool enabled);
    Q_INVOKABLE void setAspectRatio(const QString& layoutId, int aspectRatioClass);

    Q_INVOKABLE QString createAlgorithm(const QString& name, const QString& baseTemplate,
                                        const QVariantMap& capabilities);
    Q_INVOKABLE void openAlgorithm(const QString& algorithmId);
    Q_INVOKABLE bool duplicateAlgorithm(const QString& algorithmId);
    Q_INVOKABLE bool deleteAlgorithm(const QString& algorithmId);
    Q_INVOKABLE bool importAlgorithm(const QString& filePath);
    Q_INVOKABLE bool exportAlgorithm(const QString& algorithmId, const QString& filePath);
    Q_INVOKABLE void openAlgorithmsFolder();
    /// The algorithm id in a layout id of the form "autotile:<id>".
    Q_INVOKABLE static QString algorithmIdFromLayoutId(const QString& layoutId);
    /// True for the id of one of the three library pages.
    Q_INVOKABLE bool isLibraryPage(const QString& pageId) const;

    Q_INVOKABLE void editTemplate(const QString& templateId);
    Q_INVOKABLE void openTemplateFile(const QString& templateId);
    Q_INVOKABLE void duplicateTemplate(const QString& templateId);
    Q_INVOKABLE void deleteTemplate(const QString& templateId);
    Q_INVOKABLE void importTemplate(const QString& filePath);
    Q_INVOKABLE void exportTemplate(const QString& templateId, const QString& filePath);
    Q_INVOKABLE void openTemplatesFolder();

Q_SIGNALS:
    /// A layout or template with @p layoutId was created, imported or
    /// duplicated.
    void layoutAdded(const QString& layoutId);
    /// An asynchronous createLayout() call finished.
    void layoutCreateFinished(bool ok, const QString& error);
    /// An import of a layout import source ended. @p message is the text to
    /// show.
    void layoutImportFinished(int count, const QString& message);
    /// The algorithm registry loaded the new algorithm @p algorithmId.
    void algorithmCreated(const QString& algorithmId);
    void algorithmOperationFailed(const QString& reason);
    void layoutOperationFailed(const QString& reason);

private:
    LayoutStore& m_layouts;
    AlgorithmService& m_algorithms;
};

} // namespace PhosphorPlacementSettings
