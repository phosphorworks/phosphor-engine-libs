// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappinggeneralcontroller.h"

#include "snappingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Enums.h>

#include <QQmlPropertyMap>
#include <QVariantMap>

namespace PhosphorPlacementSnapping {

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
        return snappingTr("Right");
    case Qt::MiddleButton:
        return snappingTr("Middle");
    case Qt::BackButton:
        return snappingTr("Back");
    case Qt::ForwardButton:
        return snappingTr("Forward");
    case Qt::ExtraButton3:
        return snappingTr("Mouse 6");
    case Qt::ExtraButton4:
        return snappingTr("Mouse 7");
    case Qt::ExtraButton5:
        return snappingTr("Mouse 8");
    case Qt::ExtraButton6:
        return snappingTr("Mouse 9");
    default:
        return mouseButton > 0 ? snappingTr("Mouse %1").arg(mouseButton) : QString();
    }
}

QStringList labelsForTrigger(const QVariantMap& trigger)
{
    const int modEnum = trigger.value(CD::triggerModifierField(), 0).toInt();
    const int mouseBtn = trigger.value(CD::triggerMouseButtonField(), 0).toInt();
    if (modEnum == static_cast<int>(DragModifier::AlwaysActive) && mouseBtn == 0) {
        return {snappingTr("Always")};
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
        caps.append(snappingTr("None"));
    }
    return caps;
}

bool isResetExemptAnchor(const QString& anchor)
{
    return anchor == QLatin1String("snappingEnabled") || anchor == QLatin1String("snappingDefaultLayout");
}

bool isTriggerAnchor(const QString& anchor)
{
    return anchor == QLatin1String("spanTriggers") || anchor == QLatin1String("snapAssistTriggers");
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

SnappingGeneralController::SnappingGeneralController(PhosphorControl::ConfigValueSource& source, QObject* parent)
    : PhosphorControl::ConfigPageController(scopedSnappingPageId(QStringLiteral("snapping-general")), source,
                                            pageEntries(), parent)
{
    connect(this, &PhosphorControl::ConfigPageController::changed, this, &SnappingGeneralController::bumpRevision);
    connect(&source, &PhosphorControl::ConfigValueSource::baselineChanged, this,
            &SnappingGeneralController::bumpRevision);
}

SnappingGeneralController::~SnappingGeneralController() = default;

const QList<PhosphorControl::ConfigEntry>& SnappingGeneralController::pageEntries()
{
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString zoneSpan = QStringLiteral("zoneSpan");
        const QString snapAssist = QStringLiteral("snapAssist");
        const QString layouts = QStringLiteral("layouts");
        return QList<PhosphorControl::ConfigEntry>{
            // Mode enable and default layout are owned here so staged Apply /
            // Discard cover them, while Reset skips both.
            {QStringLiteral("snappingEnabled"), CD::snappingGroup(), CD::enabledKey()},
            {QStringLiteral("snappingDefaultLayout"), CD::snappingBehaviorWindowHandlingGroup(),
             CD::defaultLayoutIdKey()},
            // Zone spanning
            {zoneSpan, CD::snappingBehaviorZoneSpanGroup(), CD::enabledKey(), zoneSpan},
            {QStringLiteral("spanTriggers"), CD::snappingBehaviorZoneSpanGroup(), CD::triggersKey(), zoneSpan},
            {QStringLiteral("zoneSpanToggleMode"), CD::snappingBehaviorZoneSpanGroup(), CD::toggleActivationKey(),
             zoneSpan},
            {QStringLiteral("adjacentThreshold"), CD::snappingGapsGroup(), CD::adjacentThresholdKey(), zoneSpan},
            // Snap assist
            {snapAssist, CD::snappingBehaviorSnapAssistGroup(), CD::featureEnabledKey(), snapAssist},
            {QStringLiteral("snapAssistEnabled"), CD::snappingBehaviorSnapAssistGroup(), CD::enabledKey(), snapAssist},
            {QStringLiteral("snapAssistTriggers"), CD::snappingBehaviorSnapAssistGroup(), CD::triggersKey(),
             snapAssist},
            // Layouts
            {QStringLiteral("showZonesOnAllMonitors"), CD::snappingBehaviorDisplayGroup(), CD::showOnAllMonitorsKey(),
             layouts},
            {QStringLiteral("filterByAspectRatio"), CD::snappingBehaviorDisplayGroup(), CD::filterByAspectRatioKey(),
             layouts},
        };
    }();
    return entries;
}

int SnappingGeneralController::maxTriggers() const
{
    return CD::maxTriggersPerAction();
}

bool SnappingGeneralController::isModifiedFromDefault(const QString& anchor) const
{
    const QVariantMap info = meta(anchor);
    if (info.isEmpty() || !info.contains(QStringLiteral("defaultValue"))) {
        return false;
    }
    const QVariant current = values()->value(anchor);
    const QVariant def = info.value(QStringLiteral("defaultValue"));
    return current != def;
}

QVariantList SnappingGeneralController::triggerLabels(const QString& anchor) const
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
        out.append(QVariant::fromValue(QStringList{snappingTr("None")}));
    }
    return out;
}

void SnappingGeneralController::setTrigger(const QString& anchor, int index, int modifierMask, int mouseButton)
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
    // Strip any bare AlwaysActive sentinel when the user writes an explicit trigger.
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

void SnappingGeneralController::removeTrigger(const QString& anchor, int index)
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

void SnappingGeneralController::resetToDefaults()
{
    QStringList resettable;
    for (const PhosphorControl::ConfigEntry& entry : pageEntries()) {
        if (!isResetExemptAnchor(entry.anchor)) {
            resettable.append(entry.anchor);
        }
    }
    resetAnchors(resettable);
}

void SnappingGeneralController::bumpRevision()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

} // namespace PhosphorPlacementSnapping
