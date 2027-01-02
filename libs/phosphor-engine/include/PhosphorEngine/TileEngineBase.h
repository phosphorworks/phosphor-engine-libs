// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/AutotileContractTypes.h>
#include <PhosphorEngine/PlacementEngineBase.h>

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>

namespace PhosphorEngine {

/// Abstract contract for autotiling placement engines.
///
/// Decouples runtime services, IPC targets, and compositor hosts from any
/// concrete tiling engine implementation so tiling can ship as an out-of-tree
/// plugin on the `placement-engine` seam.
class PHOSPHORENGINE_EXPORT TileEngineBase : public PlacementEngineBase
{
    Q_OBJECT

public:
    using RestorePositionPredicate = std::function<bool(const QString& windowId, const QString& screenIdHint)>;
    using FloatPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;
    using ContextGapProvider = std::function<QVariantMap(const QString& screenId)>;
    using ContextTilesResolver = std::function<bool(const QString& screenId, int desktop, const QString& activity)>;

    ~TileEngineBase() override;

    // ── Algorithm & config access ───────────────────────────────────────────

    virtual QString algorithm() const = 0;
    virtual AutotileConfig* config() const = 0;

    // ── Float & grant management ────────────────────────────────────────────

    virtual bool isWindowFloatingInAutotile(const QString& windowId) const = 0;
    virtual bool isUserFloat(const QString& windowId) const = 0;
    virtual void markEngineFloat(const QString& windowId) = 0;
    virtual void markUserFloat(const QString& windowId) = 0;
    virtual void dropGrantsOutsideMode() = 0;

    // ── Manual tiling & focus verbs ─────────────────────────────────────────

    virtual void swapWindows(const QString& windowId1, const QString& windowId2) = 0;
    virtual void promoteToMaster(const QString& windowId) = 0;
    virtual void demoteFromMaster(const QString& windowId) = 0;
    virtual bool toggleMaximizeToEdges(const QString& screenId, const QString& windowId) = 0;
    virtual void focusNext() = 0;
    virtual void focusPrevious() = 0;

    // ── Global tuning & config setters ──────────────────────────────────────

    virtual void setGlobalSplitRatio(qreal ratio) = 0;
    virtual void setGlobalMasterCount(int count) = 0;
    virtual void setInnerGap(int gap) = 0;
    virtual void setOuterGap(int gap) = 0;
    virtual void setSmartGaps(bool enabled) = 0;
    virtual void setFocusNewWindows(bool enabled) = 0;

    // ── Host coordination & lifecycle hooks ─────────────────────────────────

    virtual void setLiveMinSizeReports(bool live) = 0;
    virtual bool liveMinSizeReports() const = 0;
    virtual void setHostDrivenVirtualScreens(bool hostDriven) = 0;
    virtual void pruneOrphanedVirtualScreens(const QString& physicalScreenId) = 0;
    virtual void clearPendingInitialOrder(const QString& screenId) = 0;

    // ── Persistence & host-injected providers ───────────────────────────────

    virtual void setPersistenceDelegate(std::function<void()> saveFn, std::function<void()> loadFn) = 0;
    virtual void setRestorePositionPredicate(RestorePositionPredicate predicate) = 0;
    virtual void setFloatPredicate(FloatPredicate predicate) = 0;
    virtual void setContextGapProvider(ContextGapProvider provider) = 0;
    virtual void setContextModeResolver(ContextTilesResolver resolver) = 0;

protected:
    explicit TileEngineBase(QObject* parent = nullptr);

Q_SIGNALS:
    void enabledChanged(bool enabled);
    void autotileScreensChanged(const QStringList& screenIds, bool isDesktopSwitch);
    void windowsTiled(const QString& tileRequestsJson);
    void hiddenWindowsTiled(const QString& tileRequestsJson);
};

} // namespace PhosphorEngine
