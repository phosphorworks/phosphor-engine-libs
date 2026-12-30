// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappinglayoutscontroller.h"

#include "snappingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/RuleStoreWatcher.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QScreen>
#include <QUrl>
#include <QUuid>

#include <algorithm>

namespace PhosphorPlacementSnapping {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;

QString aspectRatioLabelFor(int aspectRatioClass)
{
    switch (static_cast<PhosphorLayout::AspectRatioClass>(aspectRatioClass)) {
    case PhosphorLayout::AspectRatioClass::Standard:
        return snappingTr("Standard (16:9)");
    case PhosphorLayout::AspectRatioClass::Ultrawide:
        return snappingTr("Ultrawide (21:9)");
    case PhosphorLayout::AspectRatioClass::SuperUltrawide:
        return snappingTr("Super ultrawide (32:9)");
    case PhosphorLayout::AspectRatioClass::Portrait:
        return snappingTr("Portrait (9:16)");
    case PhosphorLayout::AspectRatioClass::Any:
    default:
        return snappingTr("All screens");
    }
}

double previewRatioFor(int aspectRatioClass)
{
    switch (static_cast<PhosphorLayout::AspectRatioClass>(aspectRatioClass)) {
    case PhosphorLayout::AspectRatioClass::Ultrawide:
        return 21.0 / 9.0;
    case PhosphorLayout::AspectRatioClass::SuperUltrawide:
        return 32.0 / 9.0;
    case PhosphorLayout::AspectRatioClass::Portrait:
        return 9.0 / 16.0;
    case PhosphorLayout::AspectRatioClass::Standard:
    case PhosphorLayout::AspectRatioClass::Any:
    default:
        return 16.0 / 9.0;
    }
}

QVariantList buildPreviewZones(const PhosphorZones::Layout* layout)
{
    QVariantList zones;
    if (layout == nullptr) {
        return zones;
    }
    const QRectF ref(0.0, 0.0, 1920.0, 1080.0);
    const auto list = layout->zones();
    zones.reserve(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const PhosphorZones::Zone* z = list.at(i);
        if (z == nullptr) {
            continue;
        }
        const QRectF norm = z->normalizedGeometry(ref);
        QVariantMap entry;
        entry.insert(QStringLiteral("x"), std::clamp(norm.x(), 0.0, 1.0));
        entry.insert(QStringLiteral("y"), std::clamp(norm.y(), 0.0, 1.0));
        entry.insert(QStringLiteral("w"), std::clamp(norm.width(), 0.0, 1.0));
        entry.insert(QStringLiteral("h"), std::clamp(norm.height(), 0.0, 1.0));
        const int number = z->zoneNumber() > 0 ? z->zoneNumber() : (i + 1);
        entry.insert(QStringLiteral("label"), QString::number(number));
        zones.append(entry);
    }
    return zones;
}

} // namespace

SnappingLayoutsController::SnappingLayoutsController(PhosphorEngineRuntime::Settings& settings,
                                                     PhosphorPlacementControlCore::PlacementControlSession& session,
                                                     QObject* parent)
    : PhosphorControl::PageController(scopedSnappingPageId(QStringLiteral("snapping-layouts")), parent)
    , m_settings(settings)
    , m_session(session)
    , m_ipc(session.ipcClient())
    , m_registry(std::make_unique<PhosphorZones::LayoutRegistry>(session.ruleStore(), CD::layoutsSubdir()))
{
    m_registry->loadLayouts();
    m_registry->loadAssignments();

    connect(m_registry.get(), &PhosphorZones::LayoutRegistry::layoutsChanged, this,
            &SnappingLayoutsController::rebuildLayoutList);
    connect(m_registry.get(), &PhosphorZones::LayoutRegistry::layoutSettingsChanged, this,
            &SnappingLayoutsController::rebuildLayoutList);
    connect(&m_settings, &PhosphorEngineRuntime::Settings::defaultLayoutIdChanged, this,
            &SnappingLayoutsController::defaultLayoutIdChanged);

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
                        m_registry->loadLayouts();
                        rebuildLayoutList();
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
    rebuildLayoutList();
}

SnappingLayoutsController::~SnappingLayoutsController()
{
    if (m_ipc) {
        if (m_layoutsChangedSub != 0) {
            m_ipc->unsubscribe(m_layoutsChangedSub);
        }
        if (m_assignmentsChangedSub != 0) {
            m_ipc->unsubscribe(m_assignmentsChangedSub);
        }
    }
}

QString SnappingLayoutsController::defaultLayoutId() const
{
    return m_settings.defaultLayoutId();
}

QString SnappingLayoutsController::layoutsDirectory() const
{
    return m_registry->layoutDirectory();
}

void SnappingLayoutsController::refresh()
{
    clearError();
    m_registry->loadLayouts();
    m_registry->loadAssignments();
    refreshScreensAndAssignments();
    rebuildLayoutList();
}

QString SnappingLayoutsController::createLayout(const QString& name, const QString& templateKind)
{
    clearError();
    const QString trimmed = PhosphorEngineRuntime::clampName(name.trimmed());
    if (trimmed.isEmpty()) {
        setError(snappingTr("Enter a name for the new layout."));
        return QString();
    }

    std::unique_ptr<PhosphorZones::Layout> layout;
    if (templateKind == QLatin1String("rows")) {
        layout.reset(PhosphorZones::Layout::createRowsLayout(2));
    } else if (templateKind == QLatin1String("grid")) {
        layout.reset(PhosphorZones::Layout::createGridLayout(2, 2));
    } else if (templateKind == QLatin1String("priority")) {
        layout.reset(PhosphorZones::Layout::createPriorityGridLayout());
    } else if (templateKind == QLatin1String("focus")) {
        layout.reset(PhosphorZones::Layout::createFocusLayout());
    } else if (templateKind == QLatin1String("blank")) {
        layout = std::make_unique<PhosphorZones::Layout>(trimmed);
    } else {
        layout.reset(PhosphorZones::Layout::createColumnsLayout(3));
    }

    layout->setName(trimmed);
    if (layout->zoneCount() == 0) {
        auto* const zone = new PhosphorZones::Zone(layout.get());
        zone->setZoneNumber(1);
        zone->setName(QStringLiteral("Zone 1"));
        zone->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
        layout->addZone(zone);
    }

    PhosphorZones::Layout* saved = m_registry->addSavedLayout(std::move(layout));
    if (saved == nullptr) {
        setError(snappingTr("Could not save the new layout."));
        return QString();
    }
    const QString id = saved->id().toString();
    rebuildLayoutList();
    Q_EMIT filesWritten();
    return id;
}

QString SnappingLayoutsController::duplicateLayout(const QString& layoutId)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    PhosphorZones::Layout* source = uuid.isNull() ? nullptr : m_registry->layoutById(uuid);
    if (source == nullptr) {
        setError(snappingTr("The selected layout no longer exists."));
        return QString();
    }
    PhosphorZones::Layout* copy = m_registry->duplicateLayout(source);
    if (copy == nullptr) {
        setError(snappingTr("Could not duplicate the layout."));
        return QString();
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
    return copy->id().toString();
}

bool SnappingLayoutsController::deleteLayout(const QString& layoutId)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    if (uuid.isNull()) {
        return false;
    }
    PhosphorZones::Layout* target = m_registry->layoutById(uuid);
    if (target == nullptr) {
        setError(snappingTr("The selected layout no longer exists."));
        return false;
    }
    if (target->isSystemLayout() && !target->hasSystemOrigin()) {
        setError(snappingTr("Included layouts cannot be deleted."));
        return false;
    }
    if (!m_registry->removeLayoutById(uuid)) {
        setError(snappingTr("Could not delete the layout."));
        return false;
    }
    // Only clear defaultLayoutId when the layout is actually gone (deleting a
    // user override of a built-in layout restores the built-in with the same id).
    if (m_registry->layoutById(uuid) == nullptr && QUuid::fromString(m_settings.defaultLayoutId()) == uuid) {
        m_settings.setDefaultLayoutId(QString());
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
    return true;
}

bool SnappingLayoutsController::importLayout(const QString& filePathOrUrl)
{
    clearError();
    const QString path = toLocalFilePath(filePathOrUrl);
    if (path.isEmpty()) {
        setError(snappingTr("Choose a local layout file to import."));
        return false;
    }
    PhosphorZones::Layout* imported = m_registry->importLayout(path);
    if (imported == nullptr) {
        setError(snappingTr("Could not import the layout file."));
        return false;
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
    return true;
}

bool SnappingLayoutsController::exportLayout(const QString& layoutId, const QString& filePathOrUrl)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    PhosphorZones::Layout* layout = uuid.isNull() ? nullptr : m_registry->layoutById(uuid);
    const QString path = toLocalFilePath(filePathOrUrl);
    if (layout == nullptr || path.isEmpty()) {
        setError(snappingTr("Could not export the layout."));
        return false;
    }
    if (!m_registry->exportLayout(layout, path)) {
        setError(snappingTr("Could not write the exported layout file."));
        return false;
    }
    return true;
}

void SnappingLayoutsController::setDefaultLayout(const QString& layoutId)
{
    clearError();
    if (m_settings.defaultLayoutId() == layoutId) {
        return;
    }
    m_settings.setDefaultLayoutId(layoutId);
}

void SnappingLayoutsController::clearDefaultLayout()
{
    setDefaultLayout(QString());
}

void SnappingLayoutsController::setLayoutHidden(const QString& layoutId, bool hidden)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    if (uuid.isNull() || !m_registry->setLayoutHidden(uuid, hidden)) {
        setError(snappingTr("Could not update layout visibility."));
        return;
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
}

void SnappingLayoutsController::setLayoutAutoAssign(const QString& layoutId, bool enabled)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    if (uuid.isNull() || !m_registry->setLayoutAutoAssign(uuid, enabled)) {
        setError(snappingTr("Could not update automatic window placement for this layout."));
        return;
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
}

void SnappingLayoutsController::setLayoutAspectRatioClass(const QString& layoutId, int aspectRatioClass)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    if (uuid.isNull() || !m_registry->setLayoutAspectRatioClass(uuid, aspectRatioClass)) {
        setError(snappingTr("Could not update the screen shape for this layout."));
        return;
    }
    rebuildLayoutList();
    Q_EMIT filesWritten();
}

void SnappingLayoutsController::assignToScreen(const QString& layoutId, const QString& screenName)
{
    clearError();
    const QUuid uuid = QUuid::fromString(layoutId);
    PhosphorZones::Layout* layout = uuid.isNull() ? nullptr : m_registry->layoutById(uuid);
    if (layout == nullptr || screenName.isEmpty()) {
        return;
    }
    if (m_ipc && m_ipc->isConnected()) {
        const QJsonArray changes{QJsonObject{
            {QStringLiteral("screen"), screenName},
            {QStringLiteral("mode"), QString::fromLatin1(PhosphorPlacementIpc::Mode::Snapping)},
            {QStringLiteral("layout"), layoutId},
        }};
        m_ipc->call(PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("apply"), QJsonArray{changes, false},
                    this, [this](const PhosphorIpc::IpcReply& reply) {
                        if (reply.isError()) {
                            setError(snappingTr("Could not apply the screen assignment to the placement host."));
                            return;
                        }
                        m_registry->loadAssignments();
                        refreshScreensAndAssignments();
                        Q_EMIT filesWritten();
                    });
        return;
    }
    if (!m_registry->assignLayout(screenName, 0, QString(), layout)) {
        setError(snappingTr("Could not save the screen assignment."));
        return;
    }
    refreshScreensAndAssignments();
    Q_EMIT filesWritten();
}

QString SnappingLayoutsController::screenLabel(const QString& screenId) const
{
    const QString label = m_screenLabels.value(screenId);
    return label.isEmpty() ? screenId : label;
}

void SnappingLayoutsController::openLayoutEditor(const QString& layoutId, const QString& screenName)
{
    clearError();
    if (!m_ipc || !m_ipc->isConnected()) {
        setError(snappingTr("Could not open the layout editor because the placement host is not running."));
        return;
    }
    const QString kind = layoutId.isEmpty() ? QString() : QString::fromLatin1(PhosphorPlacementIpc::LayoutKind::Zones);
    m_ipc->call(PhosphorPlacementIpc::Target::Layouts, QLatin1StringView("edit"),
                QJsonArray{layoutId, screenName, kind}, this, [this](const PhosphorIpc::IpcReply& reply) {
                    if (reply.isError()) {
                        setError(snappingTr("Could not open the layout editor."));
                    }
                });
}

void SnappingLayoutsController::openLayoutsFolder()
{
    const QString dir = layoutsDirectory();
    if (dir.isEmpty()) {
        return;
    }
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void SnappingLayoutsController::openInTextEditor(const QString& layoutId)
{
    const QUuid uuid = QUuid::fromString(layoutId);
    const PhosphorZones::Layout* layout = uuid.isNull() ? nullptr : m_registry->layoutById(uuid);
    if (layout == nullptr || layout->sourcePath().isEmpty()) {
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(layout->sourcePath()));
}

void SnappingLayoutsController::clearError()
{
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        Q_EMIT lastErrorChanged();
    }
}

void SnappingLayoutsController::apply()
{
    Q_EMIT applyResult(true, QString());
}

void SnappingLayoutsController::discard()
{
    Q_EMIT discardResult(true, QString());
}

void SnappingLayoutsController::resetToDefaults()
{
    // Library pages have no settings to reset.
}

void SnappingLayoutsController::rebuildLayoutList()
{
    QVariantList rows;
    const QVector<PhosphorZones::Layout*> all = m_registry->layouts();
    rows.reserve(all.size());

    for (const PhosphorZones::Layout* layout : all) {
        if (layout == nullptr) {
            continue;
        }
        const QString id = layout->id().toString();
        const int aspectClass = layout->aspectRatioClassInt();
        const bool isSystem = layout->isSystemLayout();
        const bool hasOverride = layout->hasSystemOrigin();

        QVariantMap row;
        row.insert(QStringLiteral("id"), id);
        row.insert(QStringLiteral("name"), layout->name());
        row.insert(QStringLiteral("description"), layout->description());
        row.insert(QStringLiteral("zoneCount"), layout->zoneCount());
        row.insert(QStringLiteral("isSystemLayout"), isSystem);
        row.insert(QStringLiteral("hasUserOverride"), hasOverride);
        row.insert(QStringLiteral("canDelete"), !isSystem || hasOverride);
        row.insert(QStringLiteral("hiddenFromSelector"), layout->hiddenFromSelector());
        row.insert(QStringLiteral("autoAssign"), layout->autoAssign());
        row.insert(QStringLiteral("aspectRatioClass"), aspectClass);
        row.insert(QStringLiteral("aspectRatioLabel"), aspectRatioLabelFor(aspectClass));
        row.insert(QStringLiteral("previewRatio"), previewRatioFor(aspectClass));
        row.insert(QStringLiteral("inUseScreens"), m_inUseByLayoutId.value(id));
        row.insert(QStringLiteral("sourcePath"), layout->sourcePath());
        row.insert(QStringLiteral("previewZones"), buildPreviewZones(layout));
        rows.append(row);
    }

    if (m_layouts == rows) {
        return;
    }
    m_layouts = std::move(rows);
    Q_EMIT layoutsChanged();
}

void SnappingLayoutsController::refreshScreensAndAssignments()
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
            if (entry.mode != PhosphorZones::AssignmentEntry::Snapping || entry.snappingLayout.isEmpty()
                || entry.snappingLayout == PhosphorZones::NoSnappingLayout) {
                continue;
            }
            const QUuid uuid = QUuid::fromString(entry.snappingLayout);
            const QString key = uuid.isNull() ? entry.snappingLayout : uuid.toString();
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
        if (m_inUseByLayoutId != inUse) {
            m_inUseByLayoutId = std::move(inUse);
            rebuildLayoutList();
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
                                const QString label = !part.name.isEmpty() ? part.name : part.screen;
                                ipcLabels.insert(part.screen, label);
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
                            || state.assignedMode != PhosphorPlacementIpc::Mode::Snapping) {
                            continue;
                        }
                        QString assignedId;
                        if (!state.snappingLayoutId.isEmpty()
                            && state.snappingLayoutId != PhosphorZones::NoSnappingLayout) {
                            assignedId = state.snappingLayoutId;
                        } else if (state.layoutIdExplicit && !state.layoutId.isEmpty()
                                   && state.layoutId != PhosphorZones::NoSnappingLayout) {
                            assignedId = state.layoutId;
                        }
                        if (assignedId.isEmpty()) {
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

void SnappingLayoutsController::probeEditorCapability()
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

void SnappingLayoutsController::setEditorAvailable(bool available)
{
    if (m_editorAvailable == available) {
        return;
    }
    m_editorAvailable = available;
    Q_EMIT editorAvailableChanged();
}

void SnappingLayoutsController::setError(const QString& message)
{
    if (m_lastError != message) {
        m_lastError = message;
        Q_EMIT lastErrorChanged();
    }
}

QString SnappingLayoutsController::toLocalFilePath(const QString& pathOrUrl)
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

} // namespace PhosphorPlacementSnapping
