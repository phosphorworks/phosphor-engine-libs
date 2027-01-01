// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/CenteredResize.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/ScrollContractTypes.h>

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <functional>

namespace PhosphorEngine {

/// Abstract contract for scrolling placement engines.
///
/// Decouples runtime services, IPC targets, and compositor hosts from any
/// concrete scrolling engine implementation so scrolling can ship as an
/// out-of-tree plugin on the `placement-engine` seam.
class PHOSPHORENGINE_EXPORT ScrollEngineBase : public PlacementEngineBase
{
    Q_OBJECT

public:
    using VisibleTile = ScrollVisibleTile;
    using VisibleTileWithRect = ScrollVisibleTileWithRect;
    using FocusedColumnRefusal = PhosphorEngine::FocusedColumnRefusal;
    using PresetListProvider = std::function<QList<PlacementModePreset>(const QString& screenId)>;
    using PresetApplyHandler = std::function<bool(const QString& screenId, const QString& presetId, bool sessionOnly)>;
    using FloatPredicate = std::function<bool(const QString& windowId, const QString& screenId)>;
    using RestorePositionPredicate = std::function<bool(const QString& windowId)>;
    using OpenParamsResolver = std::function<ScrollOpenParams(const QString& windowId, const QString& screenId)>;
    using ModeResolver = std::function<bool(const QString& screenId, int desktop, const QString& activity)>;
    using ContextGapProvider =
        std::function<QVariantMap(const QString& screenId, int desktop, const QString& activity)>;

    ~ScrollEngineBase() override;

    // ── Strip identity, grants & re-emit ────────────────────────────────────

    virtual QHash<QString, QString> announcedStripEpochs() const = 0;
    virtual void dropGrantsOutsideMode() = 0;
    virtual void forceReemit(const QString& screenId) = 0;

    // ── Float, fullscreen hold & centered resize ────────────────────────────

    virtual CenteredResize::Span centeredResizeSpan(const QString& rawWindowId) const = 0;
    virtual bool isWindowFloatingInScroll(const QString& windowId) const = 0;
    virtual void markEngineFloat(const QString& windowId) = 0;
    virtual void markUserFloat(const QString& windowId) = 0;
    virtual bool setWindowFullscreenFloat(const QString& windowId, bool floating, const QString& screenId) = 0;
    virtual bool isFullscreenHeld(const QString& windowId) const = 0;
    virtual bool isInColumnMaximizedToEdges(const QString& windowId) const = 0;
    virtual void forgetClosedFullscreenHold(const QString& windowId) = 0;
    virtual void clearWindowedFullscreen(const QString& windowId) = 0;
    virtual void reapplyWindowGeometry(const QString& windowId) = 0;
    virtual void reportCommittedSize(const QString& windowId, const QSize& offered, const QSize& committed) = 0;

    // ── Column & window verbs ───────────────────────────────────────────────

    virtual void focusColumnFirst(const QString& screenId) = 0;
    virtual void focusColumnLast(const QString& screenId) = 0;
    virtual void moveColumnToFirst(const QString& screenId) = 0;
    virtual void moveColumnToLast(const QString& screenId) = 0;
    virtual void consumeWindowIntoColumn(const QString& screenId) = 0;
    virtual void expelWindowFromColumn(const QString& screenId) = 0;
    virtual void consumeOrExpelWindow(int delta, const QString& screenId) = 0;
    virtual void centerColumn(const QString& screenId) = 0;
    virtual void toggleColumnTabbed(const QString& screenId) = 0;
    virtual void toggleWindowedFullscreen(const QString& screenId) = 0;
    virtual void cycleColumnPresetWidth(int delta, const QString& screenId) = 0;
    virtual void adjustColumnWidth(qreal deltaPercent, const QString& screenId) = 0;
    virtual bool toggleMaximizeColumn(const QString& screenId, const QString& windowId = QString()) = 0;
    virtual bool toggleMaximizeToEdges(const QString& screenId, const QString& windowId = QString()) = 0;
    virtual void expandColumnToAvailableWidth(const QString& screenId) = 0;
    virtual void equalizeVisibleColumnWidths(const QString& screenId) = 0;
    virtual void equalizeGroupColumnWidths(const QString& screenId) = 0;
    virtual void linkActiveColumn(int delta, const QString& screenId) = 0;
    virtual void unlinkActiveColumn(const QString& screenId) = 0;
    virtual void dissolveActiveColumnGroup(const QString& screenId) = 0;
    virtual bool linkColumnForWindow(const QString& windowId, int delta, const QString& screenId = QString()) = 0;
    virtual bool unlinkColumnForWindow(const QString& windowId, const QString& screenId = QString()) = 0;
    virtual int linkedGroupCount(const QString& screenId) const = 0;
    virtual int columnCount(const QString& screenId) const = 0;
    virtual void minimizeColumnWidth(const QString& screenId) = 0;
    virtual void cycleWindowPresetHeight(int delta, const QString& screenId) = 0;
    virtual void adjustWindowHeight(qreal deltaPercent, const QString& screenId) = 0;
    virtual void maximizeWindowHeight(const QString& screenId) = 0;
    virtual void minimizeWindowHeight(const QString& screenId) = 0;
    virtual void expandWindowToAvailableHeight(const QString& screenId) = 0;
    virtual void equalizeWindowHeights(const QString& screenId) = 0;
    virtual void centerVisibleColumns(const QString& screenId) = 0;
    virtual void scrollViewByPercent(qreal percent, const QString& screenId) = 0;
    virtual void scrollViewByPx(int px, const QString& screenId) = 0;
    virtual void commitScrollPan(double deltaPx, double velocityPxPerSec, const QString& screenId) = 0;
    virtual void focusColumnAtIndex(int index, const QString& screenId) = 0;
    virtual void moveColumnToIndex(int from, int to, const QString& screenId) = 0;
    virtual bool moveWindowToColumnAsTab(const QString& rawWindowId, int targetColumn, const QString& screenId) = 0;
    virtual void focusWindowTop(const QString& screenId) = 0;
    virtual void focusWindowBottom(const QString& screenId) = 0;
    virtual void focusColumnPlain(int delta, const QString& screenId) = 0;
    virtual void focusColumnWrap(int delta, const QString& screenId) = 0;
    virtual void cycleTab(int delta, const QString& screenId) = 0;
    virtual void focusTab(int ordinal, const QString& screenId) = 0;
    virtual void moveFocusedToFloating(const QString& screenId) = 0;
    virtual void moveFocusedToTiling(const QString& screenId) = 0;
    virtual void setColumnWidth(const ColumnWidth& width, const QString& screenId) = 0;
    virtual void setWindowHeight(const WindowHeight& height, const QString& screenId) = 0;
    virtual StripAxis stripAxisForScreen(const QString& screenId) const = 0;
    virtual void focusColumnByDelta(int delta, const QString& screenId) = 0;
    virtual void moveColumnByDelta(int delta, const QString& screenId) = 0;
    virtual void swapColumnByDelta(int delta, const QString& screenId) = 0;
    virtual void focusWindowByCrossDelta(int delta, const QString& screenId) = 0;

    // ── Introspection, snapshots, models & workspace stash ──────────────────

    virtual QStringList focusedColumnWindows(const QString& screenId, FocusedColumnRefusal* reason = nullptr) const = 0;
    virtual bool stashColumnForDesktopMove(const QString& screenId, const QStringList& windowIds,
                                           int targetDesktop) = 0;
    virtual bool stashStripForOutputMove(const QString& sourceStripScreenId, const QString& targetStripScreenId,
                                         int desktop, const QStringList& windowIds) = 0;
    virtual QVector<VisibleTile> visibleTiles(const QString& screenId) const = 0;
    virtual ScrollStripSnapshot stripSnapshot(const QString& screenId,
                                              const QString& excludeWindowId = QString()) const = 0;
    virtual QVector<VisibleTileWithRect> visibleTilesWithRects(const QString& screenId) const = 0;
    virtual ScrollStripModel stripModelForScreen(const QString& screenId) const = 0;
    virtual QVector<ScrollStripPlacedTile> stripTilesForDesktop(const QString& screenId, int desktop,
                                                                const QStringList& leftOut = {}) const = 0;
    virtual QList<qreal> effectivePresetColumnWidths(const QString& screenId) const = 0;
    virtual QList<qreal> effectivePresetWindowHeights(const QString& screenId) const = 0;
    virtual ScrollBlueprintProgress blueprintProgressForScreen(const QString& screenId) const = 0;
    virtual QStringList windowsBeyondFocusScrollLimit(const QString& screenId, int maxScrollPercent) const = 0;

    // ── Persistence & host-injected providers ───────────────────────────────

    virtual void setPresetHandlers(PresetListProvider listProvider, PresetApplyHandler applyHandler) = 0;
    virtual void setPersistenceDelegate(std::function<void()> saveFn, std::function<void()> loadFn) = 0;
    virtual QJsonObject serializeStripState() const = 0;
    virtual void restoreStripState(const QJsonObject& state) = 0;
    virtual void remapRestoredStripStash(const DesktopRemap& remap) = 0;
    virtual void setFloatPredicate(FloatPredicate predicate) = 0;
    virtual void setRestorePositionPredicate(RestorePositionPredicate predicate) = 0;
    virtual void setOpenParamsResolver(OpenParamsResolver resolver) = 0;
    virtual void setScrollingModeResolver(ModeResolver resolver) = 0;
    virtual void setContextGapProvider(ContextGapProvider provider) = 0;

protected:
    explicit ScrollEngineBase(QObject* parent = nullptr);

Q_SIGNALS:
    void windowsTiled(const QString& tileRequestsJson);
    void hiddenWindowsTiled(const QString& tileRequestsJson);
    void scrollingScreensChanged(const QStringList& screenIds, bool isDesktopSwitch);
    void stripContextChanged(const QString& screenId, const QString& epoch, const QString& debugLabel);
    void enabledChanged(bool enabled);
    void tabStripsChanged(const QString& screenId, const QString& stripsJson);
    void columnGroupsChanged(const QString& screenId, const QString& groupsJson);
};

} // namespace PhosphorEngine
