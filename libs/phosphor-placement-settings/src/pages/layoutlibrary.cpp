// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "layoutlibrary.h"

#include "pages/pagekeys.h"
#include "services/algorithmservice.h"
#include "services/layoutstore.h"

#include <PhosphorLayoutApi/LayoutId.h>

#include <QDesktopServices>
#include <QUrl>

namespace PhosphorPlacementSettings {

LayoutLibrary::LayoutLibrary(LayoutStore& layouts, AlgorithmService& algorithms, QObject* parent)
    : QObject(parent)
    , m_layouts(layouts)
    , m_algorithms(algorithms)
{
    connect(&m_layouts, &LayoutStore::layoutAdded, this, &LayoutLibrary::layoutAdded);
    connect(&m_layouts, &LayoutStore::layoutCreateFinished, this, &LayoutLibrary::layoutCreateFinished);
    connect(&m_layouts, &LayoutStore::layoutImportFinished, this, &LayoutLibrary::layoutImportFinished);
    connect(&m_layouts, &LayoutStore::operationFailed, this, &LayoutLibrary::layoutOperationFailed);
    connect(&m_algorithms, &AlgorithmService::algorithmCreated, this, &LayoutLibrary::algorithmCreated);
    connect(&m_algorithms, &AlgorithmService::algorithmOperationFailed, this, &LayoutLibrary::algorithmOperationFailed);
}

void LayoutLibrary::createLayout(const QString& name, const QString& type, int aspectRatioClass, bool openInEditor)
{
    m_layouts.createLayout(name, type, aspectRatioClass, openInEditor);
}

void LayoutLibrary::editLayout(const QString& layoutId)
{
    m_layouts.editLayout(layoutId);
}

void LayoutLibrary::editLayoutOnScreen(const QString& layoutId, const QString& screenId)
{
    m_layouts.editLayoutOnScreen(layoutId, screenId);
}

void LayoutLibrary::openLayoutFile(const QString& layoutId)
{
    // The registry knows where it loaded each layout from, bundled ones
    // included. The fallback is the UUID-named lookup, for a freshly created
    // user layout that the in-process registry has not loaded yet.
    const QString path = m_layouts.layoutFilePath(layoutId);
    if (!path.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        return;
    }
    m_algorithms.openLayoutFile(layoutId);
}

void LayoutLibrary::duplicateLayout(const QString& layoutId)
{
    m_layouts.duplicateLayout(layoutId);
}

void LayoutLibrary::deleteLayout(const QString& layoutId)
{
    m_layouts.deleteLayout(layoutId);
}

void LayoutLibrary::importLayout(const QString& filePath)
{
    m_layouts.importLayout(filePath);
}

void LayoutLibrary::exportLayout(const QString& layoutId, const QString& filePath)
{
    m_layouts.exportLayout(layoutId, filePath);
}

void LayoutLibrary::openLayoutsFolder()
{
    m_layouts.openLayoutsFolder();
}

QVariantList LayoutLibrary::layoutImportSources() const
{
    return m_layouts.layoutImportSources();
}

bool LayoutLibrary::layoutImportConfigAvailable(const QString& sourceId) const
{
    return m_layouts.layoutImportConfigAvailable(sourceId);
}

int LayoutLibrary::importLayoutsFromConfig(const QString& sourceId)
{
    return m_layouts.importLayoutsFromConfig(sourceId);
}

int LayoutLibrary::importLayoutsFromFile(const QString& sourceId, const QString& filePath)
{
    return m_layouts.importLayoutsFromFile(sourceId, filePath);
}

void LayoutLibrary::setHidden(const QString& layoutId, bool hidden)
{
    m_layouts.setLayoutHidden(layoutId, hidden);
}

void LayoutLibrary::setAutoAssign(const QString& layoutId, bool enabled)
{
    m_layouts.setLayoutAutoAssign(layoutId, enabled);
}

void LayoutLibrary::setAspectRatio(const QString& layoutId, int aspectRatioClass)
{
    m_layouts.setLayoutAspectRatio(layoutId, aspectRatioClass);
}

QString LayoutLibrary::createAlgorithm(const QString& name, const QString& baseTemplate,
                                       const QVariantMap& capabilities)
{
    return m_algorithms.createNewAlgorithm(name, baseTemplate, capabilities);
}

void LayoutLibrary::openAlgorithm(const QString& algorithmId)
{
    m_algorithms.openAlgorithm(algorithmId);
}

bool LayoutLibrary::duplicateAlgorithm(const QString& algorithmId)
{
    return m_algorithms.duplicateAlgorithm(algorithmId);
}

bool LayoutLibrary::deleteAlgorithm(const QString& algorithmId)
{
    return m_algorithms.deleteAlgorithm(algorithmId);
}

bool LayoutLibrary::importAlgorithm(const QString& filePath)
{
    return m_algorithms.importAlgorithm(filePath);
}

bool LayoutLibrary::exportAlgorithm(const QString& algorithmId, const QString& filePath)
{
    return m_algorithms.exportAlgorithm(algorithmId, filePath);
}

void LayoutLibrary::openAlgorithmsFolder()
{
    m_algorithms.openAlgorithmsFolder();
}

void LayoutLibrary::editTemplate(const QString& templateId)
{
    m_layouts.editTemplate(templateId);
}

void LayoutLibrary::openTemplateFile(const QString& templateId)
{
    m_layouts.openTemplateFile(templateId);
}

void LayoutLibrary::duplicateTemplate(const QString& templateId)
{
    m_layouts.duplicateTemplate(templateId);
}

void LayoutLibrary::deleteTemplate(const QString& templateId)
{
    m_layouts.deleteTemplate(templateId);
}

void LayoutLibrary::importTemplate(const QString& filePath)
{
    m_layouts.importTemplate(filePath);
}

void LayoutLibrary::exportTemplate(const QString& templateId, const QString& filePath)
{
    m_layouts.exportTemplate(templateId, filePath);
}

void LayoutLibrary::openTemplatesFolder()
{
    m_layouts.openTemplatesFolder();
}

QString LayoutLibrary::algorithmIdFromLayoutId(const QString& layoutId)
{
    return PhosphorLayout::LayoutId::isAutotile(layoutId) ? PhosphorLayout::LayoutId::extractAlgorithmId(layoutId)
                                                          : layoutId;
}

bool LayoutLibrary::isLibraryPage(const QString& pageId) const
{
    return PhosphorPlacementSettings::isLibraryPage(pageId);
}

} // namespace PhosphorPlacementSettings
