// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollinggeneralcontroller.h"

#include "scrollingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Enums.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorScreens/ScreenIdentity.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QQmlPropertyMap>
#include <QScreen>
#include <QVariantMap>

namespace PhosphorPlacementScrolling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;
using DragModifier = PhosphorEngineRuntime::DragModifier;

constexpr int ShiftMask = static_cast<int>(Qt::ShiftModifier);
constexpr int CtrlMask = static_cast<int>(Qt::ControlModifier);
constexpr int AltMask = static_cast<int>(Qt::AltModifier);
constexpr int MetaMask = static_cast<int>(Qt::MetaModifier);

int dragModifierToBitmask(int enumValue)
{
    switch (static_cast<DragModifier>(enumValue)) {
    case DragModifier::Shift:
        return ShiftMask;
    case DragModifier::Ctrl:
        return CtrlMask;
    case DragModifier::Alt:
        return AltMask;
    case DragModifier::Meta:
        return MetaMask;
    case DragModifier::CtrlAlt:
        return CtrlMask | AltMask;
    case DragModifier::CtrlShift:
        return CtrlMask | ShiftMask;
    case DragModifier::AltShift:
        return AltMask | ShiftMask;
    case DragModifier::AltMeta:
        return AltMask | MetaMask;
    case DragModifier::CtrlAltMeta:
        return CtrlMask | AltMask | MetaMask;
    case DragModifier::MetaShift:
        return MetaMask | ShiftMask;
    case DragModifier::CtrlMeta:
        return CtrlMask | MetaMask;
    case DragModifier::Disabled:
    case DragModifier::AlwaysActive:
    default:
        return 0;
    }
}

int bitmaskToDragModifier(int bitmask)
{
    if (bitmask == 0) {
        return static_cast<int>(DragModifier::Disabled);
    }
    const bool hasShift = (bitmask & ShiftMask) != 0;
    const bool hasCtrl = (bitmask & CtrlMask) != 0;
    const bool hasAlt = (bitmask & AltMask) != 0;
    const bool hasMeta = (bitmask & MetaMask) != 0;

    if (hasShift && !hasCtrl && !hasAlt && !hasMeta) {
        return static_cast<int>(DragModifier::Shift);
    }
    if (hasCtrl && !hasShift && !hasAlt && !hasMeta) {
        return static_cast<int>(DragModifier::Ctrl);
    }
    if (hasAlt && !hasCtrl && !hasShift && !hasMeta) {
        return static_cast<int>(DragModifier::Alt);
    }
    if (hasMeta && !hasCtrl && !hasAlt && !hasShift) {
        return static_cast<int>(DragModifier::Meta);
    }
    if (hasMeta && hasShift && !hasCtrl && !hasAlt) {
        return static_cast<int>(DragModifier::MetaShift);
    }
    if (hasCtrl && hasMeta && !hasAlt && !hasShift) {
        return static_cast<int>(DragModifier::CtrlMeta);
    }
    if (hasAlt && hasMeta && !hasCtrl && !hasShift) {
        return static_cast<int>(DragModifier::AltMeta);
    }
    if (hasCtrl && hasAlt && hasMeta && !hasShift) {
        return static_cast<int>(DragModifier::CtrlAltMeta);
    }
    if (hasCtrl && hasAlt && !hasShift && !hasMeta) {
        return static_cast<int>(DragModifier::CtrlAlt);
    }
    if (hasCtrl && hasShift && !hasAlt && !hasMeta) {
        return static_cast<int>(DragModifier::CtrlShift);
    }
    if (hasAlt && hasShift && !hasCtrl && !hasMeta) {
        return static_cast<int>(DragModifier::AltShift);
    }
    if (hasCtrl && hasAlt && hasMeta) {
        return static_cast<int>(DragModifier::CtrlAltMeta);
    }
    if (hasMeta && hasShift) {
        return static_cast<int>(DragModifier::MetaShift);
    }
    if (hasCtrl && hasMeta) {
        return static_cast<int>(DragModifier::CtrlMeta);
    }
    if (hasCtrl && hasAlt) {
        return static_cast<int>(DragModifier::CtrlAlt);
    }
    if (hasCtrl && hasShift) {
        return static_cast<int>(DragModifier::CtrlShift);
    }
    if (hasAlt && hasShift) {
        return static_cast<int>(DragModifier::AltShift);
    }
    if (hasCtrl) {
        return static_cast<int>(DragModifier::Ctrl);
    }
    if (hasAlt) {
        return static_cast<int>(DragModifier::Alt);
    }
    if (hasShift) {
        return static_cast<int>(DragModifier::Shift);
    }
    return hasMeta ? static_cast<int>(DragModifier::Meta) : static_cast<int>(DragModifier::Disabled);
}

QString mouseButtonLabel(int mouseButton)
{
    switch (mouseButton) {
    case Qt::RightButton:
        return scrollingTr("Right");
    case Qt::MiddleButton:
        return scrollingTr("Middle");
    case Qt::BackButton:
        return scrollingTr("Back");
    case Qt::ForwardButton:
        return scrollingTr("Forward");
    case Qt::ExtraButton3:
        return scrollingTr("Mouse 6");
    case Qt::ExtraButton4:
        return scrollingTr("Mouse 7");
    case Qt::ExtraButton5:
        return scrollingTr("Mouse 8");
    case Qt::ExtraButton6:
        return scrollingTr("Mouse 9");
    default:
        return mouseButton > 0 ? scrollingTr("Mouse %1").arg(mouseButton) : QString();
    }
}

QStringList labelsForTrigger(const QVariantMap& trigger)
{
    const int modEnum = trigger.value(CD::triggerModifierField(), 0).toInt();
    const int mouseBtn = trigger.value(CD::triggerMouseButtonField(), 0).toInt();
    if (modEnum == static_cast<int>(DragModifier::AlwaysActive) && mouseBtn == 0) {
        return {scrollingTr("Always")};
    }
    const int mask = dragModifierToBitmask(modEnum);
    QStringList caps;
    if ((mask & MetaMask) != 0) {
        caps.append(QStringLiteral("Meta"));
    }
    if ((mask & CtrlMask) != 0) {
        caps.append(QStringLiteral("Ctrl"));
    }
    if ((mask & AltMask) != 0) {
        caps.append(QStringLiteral("Alt"));
    }
    if ((mask & ShiftMask) != 0) {
        caps.append(QStringLiteral("Shift"));
    }
    const QString btn = mouseButtonLabel(mouseBtn);
    if (!btn.isEmpty()) {
        caps.append(btn);
    }
    if (caps.isEmpty()) {
        caps.append(scrollingTr("None"));
    }
    return caps;
}

bool isResetExemptAnchor(const QString& anchor)
{
    return anchor == QLatin1String("scrollingEnabled") || anchor == QLatin1String("scrollingDefaultTemplate");
}

bool isTriggerAnchor(const QString& anchor)
{
    return anchor == QLatin1String("wheelFocusTriggers") || anchor == QLatin1String("wheelViewTriggers");
}

bool isValidTriggerMouseButton(int mouseButton)
{
    if (mouseButton == 0) {
        return true;
    }
    if (mouseButton < 0) {
        return false;
    }
    if ((mouseButton & static_cast<int>(Qt::LeftButton)) != 0) {
        return false;
    }
    return (mouseButton & ~static_cast<int>(Qt::AllButtons)) == 0;
}

void stripAlwaysActiveSentinels(QVariantList& list)
{
    list.removeIf([](const QVariant& v) {
        const QVariantMap m = v.toMap();
        return m.value(CD::triggerModifierField(), 0).toInt() == static_cast<int>(DragModifier::AlwaysActive)
            && m.value(CD::triggerMouseButtonField(), 0).toInt() == 0;
    });
}

} // namespace

ScrollingGeneralController::ScrollingGeneralController(PhosphorControl::ConfigValueSource& source,
                                                       PhosphorEngineRuntime::Settings& settings,
                                                       PhosphorPlacementControlCore::PlacementControlSession& session,
                                                       QObject* parent)
    : PhosphorControl::ConfigPageController(scopedScrollingPageId(QStringLiteral("scrolling-general")), source,
                                            pageEntries(), parent)
    , m_settings(settings)
    , m_ipc(session.ipcClient())
{
    connect(this, &PhosphorControl::ConfigPageController::changed, this, &ScrollingGeneralController::bumpRevision);
    connect(&source, &PhosphorControl::ConfigValueSource::baselineChanged, this, [this] {
        refreshDirty();
        bumpRevision();
    });
    connect(&m_settings, &PhosphorEngineRuntime::Settings::perScreenScrollingSettingsChanged, this, [this] {
        refreshDirty();
        bumpRevision();
    });

    if (m_ipc) {
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::ready, this,
                &ScrollingGeneralController::refreshScreens);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::connectedChanged, this,
                [this](bool connected) {
                    if (!connected) {
                        ++m_screensGen;
                        refreshScreens();
                    }
                });
    }

    refreshScreens();
    resyncDirty();
}

ScrollingGeneralController::~ScrollingGeneralController() = default;

const QList<PhosphorControl::ConfigEntry>& ScrollingGeneralController::pageEntries()
{
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString strip = QStringLiteral("strip");
        const QString view = QStringLiteral("view");
        const QString columns = QStringLiteral("columns");
        const QString wheelScroll = QStringLiteral("wheelScroll");
        const QString dragScroll = QStringLiteral("dragScroll");
        return QList<PhosphorControl::ConfigEntry>{
            // Mode enable and default template are owned here so staged Apply /
            // Discard cover them, while Reset skips both.
            {QStringLiteral("scrollingEnabled"), CD::scrollingGroup(), CD::enabledKey()},
            {QStringLiteral("scrollingDefaultTemplate"), CD::scrollingGroup(), CD::defaultTemplateKey()},
            // Strip
            {QStringLiteral("stripAxis"), CD::scrollingGroup(), CD::stripAxisKey(), strip},
            // View
            {QStringLiteral("centerFocusedColumn"), CD::scrollingGroup(), CD::centerFocusedColumnKey(), view},
            {QStringLiteral("alwaysCenterSingleColumn"), CD::scrollingGroup(), CD::alwaysCenterSingleColumnKey(), view},
            {QStringLiteral("centerShortColumns"), CD::scrollingBehaviorGroup(), CD::centerShortColumnsKey(), view},
            {QStringLiteral("cropStraddlers"), CD::scrollingGroup(), CD::cropStraddlersKey(), view},
            {QStringLiteral("viewScrollStep"), CD::scrollingBehaviorGroup(), CD::viewScrollStepPercentKey(), view},
            // Columns
            {QStringLiteral("dropSideLinks"), CD::scrollingBehaviorGroup(), CD::dropSideLinksKey(), columns},
            {QStringLiteral("groupSameAppAsTabs"), CD::scrollingBehaviorGroup(), CD::groupSameAppAsTabsKey(), columns},
            // Scroll with mouse wheel
            {wheelScroll, CD::scrollingGroup(), CD::wheelFocusEnabledKey(), wheelScroll},
            {QStringLiteral("wheelFocusTriggers"), CD::scrollingWheelFocusGroup(), CD::triggersKey(), wheelScroll},
            {QStringLiteral("wheelViewTriggers"), CD::scrollingWheelViewGroup(), CD::triggersKey(), wheelScroll},
            {QStringLiteral("wheelFocusInverted"), CD::scrollingGroup(), CD::wheelFocusInvertedKey(), wheelScroll},
            // Edge scrolling while dragging
            {dragScroll, CD::scrollingDragScrollGroup(), CD::enabledKey(), dragScroll},
            {QStringLiteral("dragScrollTriggerWidth"), CD::scrollingDragScrollGroup(), CD::triggerWidthKey(),
             dragScroll},
            {QStringLiteral("dragScrollDelayMs"), CD::scrollingDragScrollGroup(), CD::delayMsKey(), dragScroll},
            {QStringLiteral("dragScrollMaxSpeed"), CD::scrollingDragScrollGroup(), CD::maxSpeedKey(), dragScroll},
        };
    }();
    return entries;
}

int ScrollingGeneralController::maxTriggers() const
{
    return CD::maxTriggersPerAction();
}

bool ScrollingGeneralController::wheelTriggersCollide() const
{
    const QVariantList focus = values()->value(QStringLiteral("wheelFocusTriggers")).toList();
    const QVariantList view = values()->value(QStringLiteral("wheelViewTriggers")).toList();
    for (const QVariant& f : focus) {
        if (view.contains(f)) {
            return true;
        }
    }
    return false;
}

QVariantList ScrollingGeneralController::screenItems() const
{
    QVariantList out;
    out.reserve(m_screens.size());
    for (const QString& id : m_screens) {
        const QString label = m_screenLabels.value(id);
        out.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("label"), label.isEmpty() ? id : label},
        });
    }
    return out;
}

void ScrollingGeneralController::setSelectedScreen(const QString& screenId)
{
    const QString canonical =
        screenId.isEmpty() ? QString() : PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
    const QString normalized = (canonical.isEmpty() || !m_screens.contains(canonical)) ? QString() : canonical;
    if (m_selectedScreen == normalized) {
        return;
    }
    m_selectedScreen = normalized;
    Q_EMIT selectedScreenChanged();
    bumpRevision();
}

bool ScrollingGeneralController::currentScreenModified() const
{
    return !m_selectedScreen.isEmpty() && m_settings.hasPerScreenScrollingAxisSettings(m_selectedScreen);
}

bool ScrollingGeneralController::isModifiedFromDefault(const QString& anchor) const
{
    if (anchor == QLatin1String("stripAxis") && !m_selectedScreen.isEmpty()) {
        return m_settings.hasPerScreenScrollingAxisSettings(m_selectedScreen);
    }
    const QVariantMap info = meta(anchor);
    if (info.isEmpty() || !info.contains(QStringLiteral("defaultValue"))) {
        return false;
    }
    const QVariant current = values()->value(anchor);
    const QVariant def = info.value(QStringLiteral("defaultValue"));
    return current != def;
}

int ScrollingGeneralController::effectiveStripAxis() const
{
    if (!m_selectedScreen.isEmpty()) {
        const QVariantMap overrides = m_settings.getPerScreenScrollingSettings(m_selectedScreen);
        const QString key = QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis);
        if (overrides.contains(key)) {
            return overrides.value(key).toInt();
        }
    }
    return values()->value(QStringLiteral("stripAxis")).toInt();
}

void ScrollingGeneralController::setEffectiveStripAxis(int axis)
{
    if (!CD::isValidScrollingStripAxis(axis)) {
        return;
    }
    if (!m_selectedScreen.isEmpty()) {
        m_settings.setPerScreenScrollingSetting(
            m_selectedScreen, QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis), axis);
        return;
    }
    values()->setProperty("stripAxis", axis);
}

void ScrollingGeneralController::clearScreenAxisOverride(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return;
    }
    m_settings.clearPerScreenScrollingAxisSettings(PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId));
}

QVariantList ScrollingGeneralController::triggerLabels(const QString& anchor) const
{
    const QVariantList stored = values()->value(anchor).toList();
    QVariantList out;
    out.reserve(stored.size());
    for (const QVariant& item : stored) {
        const QVariantMap map = item.toMap();
        const int modEnum = map.value(CD::triggerModifierField(), 0).toInt();
        if (modEnum == static_cast<int>(DragModifier::AlwaysActive)
            && map.value(CD::triggerMouseButtonField(), 0).toInt() == 0) {
            continue;
        }
        out.append(QVariant::fromValue(labelsForTrigger(map)));
    }
    if (out.isEmpty()) {
        out.append(QVariant::fromValue(QStringList{scrollingTr("None")}));
    }
    return out;
}

void ScrollingGeneralController::setTrigger(const QString& anchor, int index, int modifierMask, int mouseButton)
{
    if (!isTriggerAnchor(anchor) || !isValidTriggerMouseButton(mouseButton)) {
        return;
    }
    const int modEnum = bitmaskToDragModifier(modifierMask);
    if (modEnum == 0 && mouseButton == 0) {
        return;
    }
    QVariantMap entry;
    entry.insert(CD::triggerModifierField(), modEnum);
    entry.insert(CD::triggerMouseButtonField(), mouseButton);

    QVariantList list = values()->value(anchor).toList();
    stripAlwaysActiveSentinels(list);

    if (index >= 0 && index < list.size()) {
        list[index] = entry;
    } else if (list.size() < CD::maxTriggersPerAction()) {
        list.append(entry);
    } else {
        return;
    }
    values()->setProperty(anchor.toUtf8().constData(), list);
}

void ScrollingGeneralController::removeTrigger(const QString& anchor, int index)
{
    if (!isTriggerAnchor(anchor)) {
        return;
    }
    QVariantList list = values()->value(anchor).toList();
    stripAlwaysActiveSentinels(list);
    if (list.size() <= 1 || index < 0 || index >= list.size()) {
        return;
    }
    list.removeAt(index);
    values()->setProperty(anchor.toUtf8().constData(), list);
}

bool ScrollingGeneralController::isDirty() const
{
    return PhosphorControl::ConfigPageController::isDirty() || m_settings.hasUnsavedPerScreenScrollingAxisEdits();
}

void ScrollingGeneralController::apply()
{
    if (!PhosphorControl::ConfigPageController::isDirty() && m_settings.hasUnsavedPerScreenScrollingAxisEdits()) {
        const bool ok = source().commit();
        if (ok) {
            refreshDirty();
            bumpRevision();
        }
        Q_EMIT applyResult(ok, ok ? QString() : scrollingTr("Could not save scrolling settings."));
        return;
    }
    PhosphorControl::ConfigPageController::apply();
}

void ScrollingGeneralController::discard()
{
    m_settings.discardPerScreenScrollingAxisEdits();
    PhosphorControl::ConfigPageController::discard();
    refreshDirty();
    bumpRevision();
}

void ScrollingGeneralController::resetToDefaults()
{
    m_settings.clearAllPerScreenScrollingAxisSettings();
    QStringList resettable;
    for (const PhosphorControl::ConfigEntry& entry : pageEntries()) {
        if (!isResetExemptAnchor(entry.anchor)) {
            resettable.append(entry.anchor);
        }
    }
    resetAnchors(resettable);
}

void ScrollingGeneralController::bumpRevision()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

void ScrollingGeneralController::refreshScreens()
{
    const quint64 gen = ++m_screensGen;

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
            screenId = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
            if (!screenId.isEmpty() && !detectedScreens.contains(screenId)) {
                detectedScreens.append(screenId);
                detectedLabels.insert(screenId, screen->name().isEmpty() ? screenId : screen->name());
            }
        }
    }

    auto applyScreens = [this](const QStringList& screens, const QHash<QString, QString>& labels) {
        const bool changed = (m_screens != screens) || (m_screenLabels != labels);
        m_screens = screens;
        m_screenLabels = labels;
        if (!m_selectedScreen.isEmpty() && !m_screens.contains(m_selectedScreen)) {
            m_selectedScreen.clear();
            Q_EMIT selectedScreenChanged();
        }
        if (changed) {
            Q_EMIT screensChanged();
            bumpRevision();
        }
    };

    if (!m_ipc || !m_ipc->isConnected()) {
        applyScreens(detectedScreens, detectedLabels);
        return;
    }

    m_ipc->call(
        PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, this,
        [this, gen, detectedScreens, detectedLabels, applyScreens](const PhosphorIpc::IpcReply& reply) {
            if (gen != m_screensGen) {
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
                            const QString canonical =
                                PhosphorEngineRuntime::Settings::canonicalPerScreenKey(part.screen);
                            if (!canonical.isEmpty() && !ipcScreens.contains(canonical)) {
                                ipcScreens.append(canonical);
                                ipcLabels.insert(canonical, !part.name.isEmpty() ? part.name : canonical);
                            }
                        }
                        continue;
                    }
                    const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(monitor.screen);
                    if (!canonical.isEmpty() && !ipcScreens.contains(canonical)) {
                        ipcScreens.append(canonical);
                        const QString label = !monitor.name.isEmpty()
                            ? monitor.name
                            : (!monitor.output.isEmpty() ? monitor.output : canonical);
                        ipcLabels.insert(canonical, label);
                    }
                }
                if (!ipcScreens.isEmpty()) {
                    screens = std::move(ipcScreens);
                    labels = std::move(ipcLabels);
                }
            }
            applyScreens(screens, labels);
        });
}

} // namespace PhosphorPlacementScrolling
