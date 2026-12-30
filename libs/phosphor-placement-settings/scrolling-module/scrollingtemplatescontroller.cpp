// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingtemplatescontroller.h"

#include "scrollingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayoutApi/ILayoutSource.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/RuleStoreWatcher.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateSource.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScreen>
#include <QUrl>
#include <QUuid>

#include <algorithm>

namespace PhosphorPlacementScrolling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;
constexpr qint64 kMaxTemplateFileBytes = 64 * 1024;

QVariantList buildPreviewZones(const PhosphorZones::ScrollingTemplate& templ, bool verticalAxis)
{
    const PhosphorLayout::LayoutPreview preview = PhosphorZones::previewFromScrollingTemplate(templ, verticalAxis);
    QVariantList zones;
    zones.reserve(preview.zones.size());
    for (int i = 0; i < preview.zones.size(); ++i) {
        const QRectF& rect = preview.zones.at(i);
        QVariantMap entry;
        entry.insert(QStringLiteral("x"), std::clamp(rect.x(), 0.0, 1.0));
        entry.insert(QStringLiteral("y"), std::clamp(rect.y(), 0.0, 1.0));
        entry.insert(QStringLiteral("w"), std::clamp(rect.width(), 0.0, 1.0));
        entry.insert(QStringLiteral("h"), std::clamp(rect.height(), 0.0, 1.0));
        const int number =
            (i < preview.zoneNumbers.size() && preview.zoneNumbers.at(i) > 0) ? preview.zoneNumbers.at(i) : (i + 1);
        entry.insert(QStringLiteral("label"), QString::number(number));
        const bool tabbed =
            i < templ.columns.size() ? (templ.columns.at(i).display == 1) : (templ.defaultColumnDisplay == 1);
        entry.insert(QStringLiteral("tabbed"), tabbed);
        zones.append(entry);
    }
    return zones;
}

PhosphorZones::ScrollingTemplate buildStarterTemplate(const QString& name, const QString& starterKind)
{
    PhosphorZones::ScrollingTemplate templ;
    templ.id = QUuid::createUuid();
    templ.name = name;
    templ.presetWindowHeights = {0.333, 0.5, 0.667};

    if (starterKind == QLatin1String("halves")) {
        templ.columns = {{0.5, 0}, {0.5, 0}};
        templ.defaultColumnWidthKind = PhosphorZones::DefaultWidthKindPreset;
        templ.defaultColumnWidthValue = 0.5;
        templ.defaultColumnWidthPresetIndex = 1;
        templ.defaultColumnDisplay = 0;
        templ.presetColumnWidths = {0.333, 0.5, 0.667};
    } else if (starterKind == QLatin1String("sixtyForty")) {
        templ.columns = {{0.6, 0}, {0.4, 0}};
        templ.defaultColumnWidthKind = PhosphorZones::DefaultWidthKindPreset;
        templ.defaultColumnWidthValue = 0.4;
        templ.defaultColumnWidthPresetIndex = 0;
        templ.defaultColumnDisplay = 0;
        templ.presetColumnWidths = {0.4, 0.5, 0.6};
    } else if (starterKind == QLatin1String("tabbedHalves")) {
        templ.columns = {{0.5, 1}, {0.5, 1}};
        templ.defaultColumnWidthKind = PhosphorZones::DefaultWidthKindPreset;
        templ.defaultColumnWidthValue = 0.5;
        templ.defaultColumnWidthPresetIndex = 1;
        templ.defaultColumnDisplay = 1;
        templ.presetColumnWidths = {0.333, 0.5, 0.667};
    } else if (starterKind == QLatin1String("blank")) {
        templ.columns = {{0.5, 0}};
        templ.defaultColumnWidthKind = PhosphorZones::DefaultWidthKindProportion;
        templ.defaultColumnWidthValue = 0.5;
        templ.defaultColumnWidthPresetIndex = 0;
        templ.defaultColumnDisplay = 0;
        templ.presetColumnWidths = {0.333, 0.5, 0.667};
    } else {
        // Default: "thirds"
        templ.columns = {};
        templ.defaultColumnWidthKind = PhosphorZones::DefaultWidthKindPreset;
        templ.defaultColumnWidthValue = 0.5;
        templ.defaultColumnWidthPresetIndex = 1;
        templ.defaultColumnDisplay = 0;
        templ.presetColumnWidths = {0.333, 0.5, 0.667};
    }
    return templ;
}

} // namespace

ScrollingTemplatesController::ScrollingTemplatesController(
    PhosphorEngineRuntime::Settings& settings, PhosphorPlacementControlCore::PlacementControlSession& session,
    QObject* parent)
    : PhosphorControl::PageController(scopedScrollingPageId(QStringLiteral("scrolling-templates")), parent)
    , m_settings(settings)
    , m_session(session)
    , m_ipc(session.ipcClient())
    , m_store(std::make_unique<PhosphorZones::ScrollingTemplateStore>(CD::scrollingTemplatesSubdir()))
    , m_registry(std::make_unique<PhosphorZones::LayoutRegistry>(session.ruleStore(), CD::layoutsSubdir()))
{
    m_store->loadTemplates();
    m_registry->setScrollingTemplateStore(m_store.get());
    m_registry->loadAssignments();

    connect(m_store.get(), &PhosphorZones::ScrollingTemplateStore::templatesChanged, this,
            &ScrollingTemplatesController::rebuildTemplateList);
    connect(&m_settings, &PhosphorEngineRuntime::Settings::defaultScrollingTemplateChanged, this,
            &ScrollingTemplatesController::defaultTemplateIdChanged);
    connect(&m_settings, &PhosphorEngineRuntime::Settings::scrollingStripAxisChanged, this, [this] {
        Q_EMIT previewAxisChanged();
        rebuildTemplateList();
    });

    if (PhosphorRules::RuleStoreWatcher* watcher = m_session.ruleStoreWatcher()) {
        watcher->start();
    }
    if (PhosphorRules::RuleStore* store = m_session.ruleStore()) {
        connect(store, &PhosphorRules::RuleStore::rulesChanged, this, [this](bool) {
            m_registry->loadAssignments();
            refreshScreensAndAssignments();
        });
    }

    if (m_ipc) {
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::ready, this, [this] {
            probeEditorCapability();
            refreshScreensAndAssignments();
        });
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::connectedChanged, this,
                [this](bool connected) {
                    if (!connected) {
                        ++m_refreshGen;
                        ++m_editorGen;
                        setEditorAvailable(false);
                    }
                });
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::disconnected, this, [this](const QString&) {
            ++m_refreshGen;
            ++m_editorGen;
            setEditorAvailable(false);
            refreshScreensAndAssignments();
        });
        m_layoutsChangedSub =
            m_ipc->subscribe(PhosphorPlacementIpc::Target::Layouts, PhosphorPlacementIpc::Event::Changed);
        m_assignmentsChangedSub =
            m_ipc->subscribe(PhosphorPlacementIpc::Target::Assignments, PhosphorPlacementIpc::Event::Changed);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::eventReceived, this,
                [this](const QString& target, const QString& signalName, const QJsonArray&) {
                    if (signalName != PhosphorPlacementIpc::Event::Changed) {
                        return;
                    }
                    if (target == PhosphorPlacementIpc::Target::Layouts) {
                        m_store->loadTemplates();
                        rebuildTemplateList();
                    } else if (target == PhosphorPlacementIpc::Target::Assignments) {
                        m_registry->loadAssignments();
                        refreshScreensAndAssignments();
                    }
                });
        if (m_ipc->isConnected()) {
            probeEditorCapability();
        }
    }

    refreshScreensAndAssignments();
    rebuildTemplateList();
}

ScrollingTemplatesController::~ScrollingTemplatesController()
{
    if (m_registry) {
        m_registry->setScrollingTemplateStore(nullptr);
    }
    if (m_ipc) {
        if (m_layoutsChangedSub != 0) {
            m_ipc->unsubscribe(m_layoutsChangedSub);
        }
        if (m_assignmentsChangedSub != 0) {
            m_ipc->unsubscribe(m_assignmentsChangedSub);
        }
    }
}

QString ScrollingTemplatesController::defaultTemplateId() const
{
    return m_settings.defaultScrollingTemplate();
}

QString ScrollingTemplatesController::templatesDirectory() const
{
    return m_store->userTemplateDirectory();
}

QString ScrollingTemplatesController::previewAxis() const
{
    return m_settings.scrollingStripAxis() == CD::scrollingStripAxisVertical() ? QStringLiteral("vertical")
                                                                               : QStringLiteral("horizontal");
}

void ScrollingTemplatesController::refresh()
{
    clearError();
    m_store->loadTemplates();
    m_registry->loadAssignments();
    refreshScreensAndAssignments();
    rebuildTemplateList();
}

QString ScrollingTemplatesController::createTemplate(const QString& name, const QString& starterKind)
{
    clearError();
    const QString trimmed = PhosphorEngineRuntime::clampName(name.trimmed());
    if (trimmed.isEmpty()) {
        setError(scrollingTr("Enter a name for the new template."));
        return QString();
    }
    PhosphorZones::ScrollingTemplate templ = buildStarterTemplate(trimmed, starterKind);
    const QUuid savedId = m_store->saveTemplate(std::move(templ));
    if (savedId.isNull()) {
        setError(scrollingTr("Could not save the new template."));
        return QString();
    }
    rebuildTemplateList();
    Q_EMIT filesWritten();
    return savedId.toString();
}

QString ScrollingTemplatesController::duplicateTemplate(const QString& templateId)
{
    clearError();
    const QUuid uuid = QUuid::fromString(templateId);
    if (uuid.isNull() || !m_store->contains(uuid)) {
        setError(scrollingTr("The selected template no longer exists."));
        return QString();
    }
    const QUuid copyId = m_store->duplicateTemplate(uuid);
    if (copyId.isNull()) {
        setError(scrollingTr("Could not duplicate the template."));
        return QString();
    }
    rebuildTemplateList();
    Q_EMIT filesWritten();
    return copyId.toString();
}

bool ScrollingTemplatesController::renameTemplate(const QString& templateId, const QString& newName)
{
    clearError();
    const QUuid uuid = QUuid::fromString(templateId);
    const QString trimmed = PhosphorEngineRuntime::clampName(newName.trimmed());
    if (trimmed.isEmpty()) {
        setError(scrollingTr("Enter a name for the template."));
        return false;
    }
    PhosphorZones::ScrollingTemplate templ =
        uuid.isNull() ? PhosphorZones::ScrollingTemplate{} : m_store->templateById(uuid);
    if (!templ.isValid()) {
        setError(scrollingTr("The selected template no longer exists."));
        return false;
    }
    templ.name = trimmed;
    if (m_store->saveTemplate(std::move(templ)).isNull()) {
        setError(scrollingTr("Could not rename the template."));
        return false;
    }
    rebuildTemplateList();
    Q_EMIT filesWritten();
    return true;
}

bool ScrollingTemplatesController::deleteTemplate(const QString& templateId)
{
    clearError();
    const QUuid uuid = QUuid::fromString(templateId);
    if (uuid.isNull()) {
        return false;
    }
    const PhosphorZones::ScrollingTemplate target = m_store->templateById(uuid);
    if (!target.isValid()) {
        setError(scrollingTr("The selected template no longer exists."));
        return false;
    }
    if (target.isSystem && !target.hasSystemOrigin) {
        setError(scrollingTr("Included templates cannot be deleted."));
        return false;
    }
    if (!m_store->removeTemplate(uuid)) {
        setError(scrollingTr("Could not delete the template."));
        return false;
    }
    if (!m_store->contains(uuid) && QUuid::fromString(m_settings.defaultScrollingTemplate()) == uuid) {
        m_settings.setDefaultScrollingTemplate(QString());
    }
    rebuildTemplateList();
    Q_EMIT filesWritten();
    return true;
}

bool ScrollingTemplatesController::importTemplate(const QString& filePathOrUrl)
{
    clearError();
    const QString path = toLocalFilePath(filePathOrUrl);
    if (path.isEmpty()) {
        setError(scrollingTr("Choose a local template file to import."));
        return false;
    }
    if (!QFileInfo(path).isFile()) {
        setError(scrollingTr("The selected path is not a readable template file."));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(scrollingTr("Could not read the template file."));
        return false;
    }
    const QByteArray bytes = file.read(kMaxTemplateFileBytes + 1);
    if (bytes.size() > kMaxTemplateFileBytes) {
        setError(scrollingTr("The selected file is too large to be a scrolling template."));
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        setError(scrollingTr("The selected file is not valid template JSON."));
        return false;
    }
    QJsonObject obj = doc.object();
    if (obj.contains(PhosphorZones::ZoneJsonKeys::Zones)) {
        setError(scrollingTr("The selected file is a snapping layout, not a scrolling template."));
        return false;
    }
    if (obj.value(PhosphorZones::ZoneJsonKeys::Name).toString().trimmed().isEmpty()) {
        setError(scrollingTr("The template file must include a name."));
        return false;
    }
    // Mint a fresh id so importing never overwrites an existing template.
    obj.insert(PhosphorZones::TemplateJsonKeys::Id, QUuid::createUuid().toString());
    PhosphorZones::ScrollingTemplate templ = PhosphorZones::ScrollingTemplate::fromJson(obj);
    templ.name = PhosphorEngineRuntime::clampName(templ.name.trimmed());
    if (!templ.isValid()) {
        setError(scrollingTr("Could not import the template file."));
        return false;
    }
    if (m_store->saveTemplate(std::move(templ)).isNull()) {
        setError(scrollingTr("Could not save the imported template."));
        return false;
    }
    rebuildTemplateList();
    Q_EMIT filesWritten();
    return true;
}

bool ScrollingTemplatesController::exportTemplate(const QString& templateId, const QString& filePathOrUrl)
{
    clearError();
    const QUuid uuid = QUuid::fromString(templateId);
    const PhosphorZones::ScrollingTemplate templ =
        uuid.isNull() ? PhosphorZones::ScrollingTemplate{} : m_store->templateById(uuid);
    const QString path = toLocalFilePath(filePathOrUrl);
    if (!templ.isValid() || path.isEmpty()) {
        setError(scrollingTr("Could not export the template."));
        return false;
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        setError(scrollingTr("Could not write the exported template file."));
        return false;
    }
    const QByteArray payload = QJsonDocument(templ.toJson()).toJson(QJsonDocument::Indented);
    if (out.write(payload) != payload.size()) {
        out.cancelWriting();
        setError(scrollingTr("Could not write the exported template file."));
        return false;
    }
    if (!out.commit()) {
        setError(scrollingTr("Could not write the exported template file."));
        return false;
    }
    return true;
}

void ScrollingTemplatesController::setDefaultTemplate(const QString& templateId)
{
    clearError();
    if (m_settings.defaultScrollingTemplate() == templateId) {
        return;
    }
    m_settings.setDefaultScrollingTemplate(templateId);
}

void ScrollingTemplatesController::clearDefaultTemplate()
{
    setDefaultTemplate(QString());
}

void ScrollingTemplatesController::assignToScreen(const QString& templateId, const QString& screenName)
{
    clearError();
    const QUuid uuid = QUuid::fromString(templateId);
    if (uuid.isNull() || !m_store->contains(uuid) || screenName.isEmpty()) {
        return;
    }
    if (m_ipc && m_ipc->isConnected()) {
        const QJsonArray changes{QJsonObject{
            {QStringLiteral("screen"), screenName},
            {QStringLiteral("mode"), QString::fromLatin1(PhosphorPlacementIpc::Mode::Scrolling)},
            {QStringLiteral("template"), templateId},
        }};
        m_ipc->call(PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("apply"), QJsonArray{changes, false},
                    this, [this](const PhosphorIpc::IpcReply& reply) {
                        if (reply.isError()) {
                            setError(scrollingTr("Could not apply the screen assignment to the placement host."));
                            return;
                        }
                        m_registry->loadAssignments();
                        refreshScreensAndAssignments();
                        Q_EMIT filesWritten();
                    });
        return;
    }
    if (!m_registry->assignScrollingTemplate(screenName, 0, QString(), templateId)) {
        setError(scrollingTr("Could not save the screen assignment."));
        return;
    }
    refreshScreensAndAssignments();
    Q_EMIT filesWritten();
}

QString ScrollingTemplatesController::screenLabel(const QString& screenId) const
{
    const QString label = m_screenLabels.value(screenId);
    return label.isEmpty() ? screenId : label;
}

void ScrollingTemplatesController::openTemplateEditor(const QString& templateId, const QString& screenName)
{
    clearError();
    if (!m_ipc || !m_ipc->isConnected()) {
        setError(scrollingTr("Could not open the template editor because the placement host is not running."));
        return;
    }
    const QString kind = QString::fromLatin1(PhosphorPlacementIpc::LayoutKind::Template);
    m_ipc->call(PhosphorPlacementIpc::Target::Layouts, QLatin1StringView("edit"),
                QJsonArray{templateId, screenName, kind}, this, [this](const PhosphorIpc::IpcReply& reply) {
                    if (reply.isError()) {
                        setError(scrollingTr("Could not open the template editor."));
                    }
                });
}

void ScrollingTemplatesController::openTemplatesFolder()
{
    const QString dir = templatesDirectory();
    if (dir.isEmpty()) {
        return;
    }
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void ScrollingTemplatesController::openInTextEditor(const QString& templateId)
{
    const QUuid uuid = QUuid::fromString(templateId);
    const PhosphorZones::ScrollingTemplate templ =
        uuid.isNull() ? PhosphorZones::ScrollingTemplate{} : m_store->templateById(uuid);
    if (!templ.isValid() || templ.sourcePath.isEmpty()) {
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(templ.sourcePath));
}

void ScrollingTemplatesController::clearError()
{
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        Q_EMIT lastErrorChanged();
    }
}

void ScrollingTemplatesController::apply()
{
    Q_EMIT applyResult(true, QString());
}

void ScrollingTemplatesController::discard()
{
    Q_EMIT discardResult(true, QString());
}

void ScrollingTemplatesController::resetToDefaults()
{
    // Library pages have no settings to reset.
}

void ScrollingTemplatesController::rebuildTemplateList()
{
    QVariantList rows;
    const QList<PhosphorZones::ScrollingTemplate> all = m_store->templates();
    rows.reserve(all.size());

    const bool vertical = m_settings.scrollingStripAxis() == CD::scrollingStripAxisVertical();
    const QString axis = vertical ? QStringLiteral("vertical") : QStringLiteral("horizontal");

    for (const PhosphorZones::ScrollingTemplate& templ : all) {
        if (!templ.isValid()) {
            continue;
        }
        const QString id = templ.id.toString();
        const int columnCount = static_cast<int>(templ.columns.size());
        const int widthCount = static_cast<int>(templ.presetColumnWidths.size());

        QVariantMap row;
        row.insert(QStringLiteral("id"), id);
        row.insert(QStringLiteral("name"), templ.name);
        row.insert(QStringLiteral("description"), templ.description);
        row.insert(QStringLiteral("columnCount"), columnCount);
        row.insert(QStringLiteral("widthCount"), widthCount);
        row.insert(QStringLiteral("isSystemTemplate"), templ.isSystem);
        row.insert(QStringLiteral("hasUserOverride"), templ.hasSystemOrigin);
        row.insert(QStringLiteral("canDelete"), !templ.isSystem || templ.hasSystemOrigin);
        row.insert(QStringLiteral("inUseScreens"), m_inUseByTemplateId.value(id));
        row.insert(QStringLiteral("sourcePath"), templ.sourcePath);
        row.insert(QStringLiteral("previewAxis"), axis);
        row.insert(QStringLiteral("previewZones"), buildPreviewZones(templ, vertical));
        rows.append(row);
    }

    if (m_templates == rows) {
        return;
    }
    m_templates = std::move(rows);
    Q_EMIT templatesChanged();
}

void ScrollingTemplatesController::refreshScreensAndAssignments()
{
    const quint64 gen = ++m_refreshGen;

    QStringList detectedScreens;
    QHash<QString, QString> detectedLabels;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        for (const QScreen* screen : QGuiApplication::screens()) {
            if (screen == nullptr) {
                continue;
            }
            QString screenId = PhosphorScreens::ScreenIdentity::identifierFor(screen);
            if (screenId.isEmpty()) {
                screenId = screen->name();
            }
            if (!screenId.isEmpty() && !detectedScreens.contains(screenId)) {
                detectedScreens.append(screenId);
                detectedLabels.insert(screenId, screen->name().isEmpty() ? screenId : screen->name());
            }
        }
    }

    auto resolveLocalInUse = [this](const QStringList& screens) {
        QHash<QString, QStringList> inUse;
        for (const QString& screen : screens) {
            const PhosphorZones::AssignmentEntry entry = m_registry->assignmentEntryForScreen(screen);
            if (entry.mode != PhosphorZones::AssignmentEntry::Scrolling || entry.scrollingTemplateLayout.isEmpty()
                || entry.scrollingTemplateLayout == PhosphorZones::NoScrollingTemplate) {
                continue;
            }
            const QUuid uuid = QUuid::fromString(entry.scrollingTemplateLayout);
            const QString key = uuid.isNull() ? entry.scrollingTemplateLayout : uuid.toString();
            inUse[key].append(screen);
        }
        return inUse;
    };

    auto applyResult = [this](const QStringList& screens, const QHash<QString, QString>& labels,
                              QHash<QString, QStringList> inUse) {
        const bool screensOrLabelsChanged = (m_screens != screens) || (m_screenLabels != labels);
        m_screenLabels = labels;
        if (m_screens != screens) {
            m_screens = screens;
            Q_EMIT screensChanged();
        } else if (screensOrLabelsChanged) {
            Q_EMIT screensChanged();
        }
        if (m_inUseByTemplateId != inUse) {
            m_inUseByTemplateId = std::move(inUse);
            rebuildTemplateList();
        }
    };

    if (!m_ipc || !m_ipc->isConnected()) {
        applyResult(detectedScreens, detectedLabels, resolveLocalInUse(detectedScreens));
        return;
    }

    m_ipc->call(
        PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, this,
        [this, gen, detectedScreens, detectedLabels, resolveLocalInUse,
         applyResult](const PhosphorIpc::IpcReply& reply) {
            if (gen != m_refreshGen) {
                return;
            }
            QStringList screens = detectedScreens;
            QHash<QString, QString> labels = detectedLabels;
            if (!reply.isError() && reply.result.isArray()) {
                const QList<PhosphorPlacementIpc::ScreenInfo> monitors =
                    PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenInfo>(reply.result.toArray());
                QStringList ipcScreens;
                QHash<QString, QString> ipcLabels;
                for (const PhosphorPlacementIpc::ScreenInfo& monitor : monitors) {
                    if (!monitor.parts.isEmpty()) {
                        for (const PhosphorPlacementIpc::ScreenPart& part : monitor.parts) {
                            if (!part.screen.isEmpty() && !ipcScreens.contains(part.screen)) {
                                ipcScreens.append(part.screen);
                                ipcLabels.insert(part.screen, !part.name.isEmpty() ? part.name : part.screen);
                            }
                        }
                        continue;
                    }
                    if (!monitor.screen.isEmpty() && !ipcScreens.contains(monitor.screen)) {
                        ipcScreens.append(monitor.screen);
                        const QString label = !monitor.name.isEmpty()
                            ? monitor.name
                            : (!monitor.output.isEmpty() ? monitor.output : monitor.screen);
                        ipcLabels.insert(monitor.screen, label);
                    }
                }
                if (!ipcScreens.isEmpty()) {
                    screens = std::move(ipcScreens);
                    labels = std::move(ipcLabels);
                }
            }

            if (!m_ipc || !m_ipc->isConnected()) {
                applyResult(screens, labels, resolveLocalInUse(screens));
                return;
            }

            m_ipc->call(
                PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("states"), {}, this,
                [this, gen, screens, labels, resolveLocalInUse, applyResult](const PhosphorIpc::IpcReply& statesReply) {
                    if (gen != m_refreshGen) {
                        return;
                    }
                    if (statesReply.isError() || !statesReply.result.isArray()) {
                        applyResult(screens, labels, resolveLocalInUse(screens));
                        return;
                    }
                    const QList<PhosphorPlacementIpc::ScreenStateInfo> states =
                        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenStateInfo>(
                            statesReply.result.toArray());
                    QHash<QString, QStringList> inUse;
                    for (const PhosphorPlacementIpc::ScreenStateInfo& state : states) {
                        if (state.screen.isEmpty() || state.mode == PhosphorPlacementIpc::Mode::Off
                            || state.assignedMode != PhosphorPlacementIpc::Mode::Scrolling) {
                            continue;
                        }
                        const QString& assignedId = !state.scrollingTemplateId.isEmpty()
                            ? state.scrollingTemplateId
                            : state.activeScrollingTemplateId;
                        if (assignedId.isEmpty() || assignedId == PhosphorZones::NoScrollingTemplate) {
                            continue;
                        }
                        const QUuid uuid = QUuid::fromString(assignedId);
                        const QString key = uuid.isNull() ? assignedId : uuid.toString();
                        if (!inUse[key].contains(state.screen)) {
                            inUse[key].append(state.screen);
                        }
                    }
                    applyResult(screens, labels, std::move(inUse));
                });
        });
}

void ScrollingTemplatesController::probeEditorCapability()
{
    const quint64 gen = ++m_editorGen;
    if (!m_ipc || !m_ipc->isConnected()) {
        setEditorAvailable(false);
        return;
    }
    m_ipc->call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_editorGen) {
                        return;
                    }
                    if (reply.isError() || !reply.result.isObject()) {
                        setEditorAvailable(false);
                        return;
                    }
                    const auto status = PhosphorPlacementIpc::PlacementStatus::fromJson(reply.result.toObject());
                    setEditorAvailable(status.has_value() && status->running
                                       && status->capabilities.contains(PhosphorPlacementIpc::Capability::Editor));
                });
}

void ScrollingTemplatesController::setEditorAvailable(bool available)
{
    if (m_editorAvailable == available) {
        return;
    }
    m_editorAvailable = available;
    Q_EMIT editorAvailableChanged();
}

void ScrollingTemplatesController::setError(const QString& message)
{
    if (m_lastError != message) {
        m_lastError = message;
        Q_EMIT lastErrorChanged();
    }
}

QString ScrollingTemplatesController::toLocalFilePath(const QString& pathOrUrl)
{
    const QString trimmed = pathOrUrl.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QUrl url(trimmed);
    QString localPath;
    if (!url.scheme().isEmpty()) {
        if (!url.isLocalFile()) {
            return QString();
        }
        localPath = url.toLocalFile();
    } else {
        localPath = trimmed;
    }
    return PhosphorEngineRuntime::Utils::sanitizeIOPath(localPath);
}

} // namespace PhosphorPlacementScrolling
