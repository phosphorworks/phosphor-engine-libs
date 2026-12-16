// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Pure/inline helper functions shared between overlayservice TUs and tests.
// This header has NO dependency on ConfigDefaults, ShaderRegistry, or
// settings_interfaces, so it can be included directly from test TUs.

#include <QObject>
#include <QVariant>
#include <QString>
#include <QQmlProperty>
#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
// No QQuickWindow, no QJson* and no logging.h here. The first six were orphaned by the
// removal of parseZonesJson and the shader-preview helpers; logging.h outlived them by one
// round, because the edit that dropped the six moved the load-bearing copy into internal.h
// (which does call qCWarning) and left this one standing. This header's own body uses no
// qC macro and no category.
//
// Verified before removal, not after, and twice over: each pass scanned every TU that
// reaches this header (directly or through internal.h) plus every TU in the two unity
// targets, with comments AND string literals stripped, and resolved the provision graph —
// exactly one TU uses a QJson type without its own include and it lands in a target that
// compiles nothing reaching this header. A unity build cannot tell an orphan from a
// load-bearing transitive include, so each removal was checked against a NON-UNITY build
// with the shell both on and off.
#include <QQuickItem>
#include <QRectF>
#include <QVarLengthArray>
#include <QVector>
#include <atomic>

#include <PhosphorZones/ZoneJsonKeys.h>
#include <PhosphorEngineRuntime/OverlayQmlPropertyNames.h>
#include <PhosphorEngineRuntime/Enums.h>

namespace PhosphorEngineRuntime {

/// Iterative QML item search by objectName, returning the first match in preorder.
inline QQuickItem* findQmlItemByName(QQuickItem* item, const QString& objectName)
{
    if (!item) {
        return nullptr;
    }

    QVarLengthArray<QQuickItem*, 64> stack;
    stack.append(item);
    while (!stack.isEmpty()) {
        QQuickItem* current = stack.back();
        stack.pop_back();
        if (current->objectName() == objectName) {
            return current;
        }
        const auto children = current->childItems();
        for (qsizetype i = children.size() - 1; i >= 0; --i) {
            if (QQuickItem* child = children.at(i)) {
                stack.append(child);
            }
        }
    }

    return nullptr;
}

/// Iterative QML item search collecting every match in preorder, for repeated
/// delegates where findQmlItemByName's first-hit contract is not enough.
inline void collectQmlItemsByName(QQuickItem* item, const QString& objectName, QVector<QQuickItem*>& out)
{
    if (!item) {
        return;
    }

    QVarLengthArray<QQuickItem*, 64> stack;
    stack.append(item);
    while (!stack.isEmpty()) {
        QQuickItem* current = stack.back();
        stack.pop_back();
        if (current->objectName() == objectName) {
            out.append(current);
        }
        const auto children = current->childItems();
        for (qsizetype i = children.size() - 1; i >= 0; --i) {
            if (QQuickItem* child = children.at(i)) {
                stack.append(child);
            }
        }
    }
}

/// Map @p item's bounding rect into @p target's coordinates, intersected with
/// every clipping ancestor along the way. Returns an empty rect when @p item is
/// entirely clipped away.
///
/// Cursor hit-testing must use this rather than a bare mapRectToItem: an item
/// scrolled outside a clipping ancestor (the zone selector's ScrollView clips
/// once the layout list overflows) still holds a position in the scene graph, so
/// its unclipped rect maps to coordinates where the item paints nothing. Hit
/// testing that rect matches the cursor against something the user cannot see.
inline QRectF mapVisibleRectToItem(QQuickItem* item, QQuickItem* target)
{
    if (!item || !target) {
        return QRectF();
    }

    QRectF visible = item->mapRectToItem(target, QRectF(0, 0, item->width(), item->height()));
    for (QQuickItem* ancestor = item->parentItem(); ancestor; ancestor = ancestor->parentItem()) {
        if (ancestor->clip()) {
            visible &= ancestor->mapRectToItem(target, QRectF(0, 0, ancestor->width(), ancestor->height()));
        }
        if (ancestor == target) {
            break;
        }
    }
    return visible;
}

inline void writeQmlProperty(QObject* object, const QString& name, const QVariant& value)
{
    if (!object) {
        return;
    }

    QQmlProperty prop(object, name);
    if (prop.isValid()) {
        prop.write(value);
    } else {
        object->setProperty(name.toUtf8().constData(), value);
    }
}

// Patch zone data with current highlight state from QML window properties.
// Returns @p zones unchanged without allocating when no zone highlight changes.
inline QVariantList patchZonesWithHighlight(const QVariantList& zones, QObject* propertyHost)
{
    if (!propertyHost || zones.isEmpty()) {
        return zones;
    }
    static const QString kIdKey = QString(PhosphorZones::ZoneJsonKeys::Id);
    static const QString kIsHighlightedKey = QString(PhosphorZones::ZoneJsonKeys::IsHighlighted);

    const QVariant hidVar = propertyHost->property(OverlayQmlPropertyNames::HighlightedZoneId.data());
    const QString hid =
        hidVar.typeId() == QMetaType::QString ? *static_cast<const QString*>(hidVar.constData()) : hidVar.toString();
    const QVariant hidsVar = propertyHost->property(OverlayQmlPropertyNames::HighlightedZoneIds.data());
    const QVariantList hids = hidsVar.typeId() == QMetaType::QVariantList
        ? *static_cast<const QVariantList*>(hidsVar.constData())
        : hidsVar.toList();

    QVariantList out;
    bool changed = false;

    for (qsizetype i = 0; i < zones.size(); ++i) {
        const QVariant& z = zones.at(i);
        const bool isMap = (z.typeId() == QMetaType::QVariantMap);
        const QVariantMap* mapPtr = isMap ? static_cast<const QVariantMap*>(z.constData()) : nullptr;

        QString idFallback;
        const QString* idPtr = &idFallback;
        if (mapPtr) {
            if (const auto idIt = mapPtr->constFind(kIdKey); idIt != mapPtr->constEnd()) {
                if (idIt.value().typeId() == QMetaType::QString) {
                    idPtr = static_cast<const QString*>(idIt.value().constData());
                } else {
                    idFallback = idIt.value().toString();
                }
            }
        }

        bool hi = (!idPtr->isEmpty() && *idPtr == hid);
        if (!hi && !hids.isEmpty()) {
            for (const QVariant& v : hids) {
                if (v.typeId() == QMetaType::QString) {
                    if (*static_cast<const QString*>(v.constData()) == *idPtr) {
                        hi = true;
                        break;
                    }
                } else if (v.toString() == *idPtr) {
                    hi = true;
                    break;
                }
            }
        }

        if (mapPtr) {
            const auto hiIt = mapPtr->constFind(kIsHighlightedKey);
            if (hiIt != mapPtr->constEnd() && hiIt.value().typeId() == QMetaType::Bool && hiIt.value().toBool() == hi) {
                if (changed) {
                    out.append(z);
                }
                continue;
            }
        }

        if (!changed) {
            out.reserve(zones.size());
            for (qsizetype j = 0; j < i; ++j) {
                out.append(zones.at(j));
            }
            changed = true;
        }
        QVariantMap m = mapPtr ? *mapPtr : z.toMap();
        m.insert(kIsHighlightedKey, hi);
        out.append(std::move(m));
    }

    if (changed) {
        return out;
    }
    return zones;
}

// parseZonesJson was removed: the zone payload travels as a QVariantList, not as a
// JSON string, so it had no production caller left.

// Initialize shader timer if not already running. Prevents large iTimeDelta jumps
// by only starting if invalid. Replaces 3 occurrences of mutex-guarded timer init.
inline void ensureShaderTimerStarted(QElapsedTimer& timer, QMutex& mutex, std::atomic<qint64>& lastFrame,
                                     std::atomic<int>& frameCount)
{
    QMutexLocker locker(&mutex);
    if (!timer.isValid()) {
        timer.start();
        lastFrame.store(0);
        frameCount.store(0);
    }
}

} // namespace PhosphorEngineRuntime
