// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/ScrollingAdaptor.h>

#include <PhosphorPlacementDBus/DBusHelpers.h>

#include <PhosphorEngineRuntime/ScrollingService.h>

namespace PhosphorPlacementDBus {

using namespace PhosphorEngineRuntime;

ScrollingAdaptor::ScrollingAdaptor(ScrollingService* service, QObject* parent)
    : QDBusAbstractAdaptor(parent)
    , m_service(service)
{
    Q_ASSERT(service);
    connect(service, &ScrollingService::scrollingScreensChanged, this, &ScrollingAdaptor::scrollingScreensChanged);
    connect(service, &ScrollingService::stripContextChanged, this, &ScrollingAdaptor::stripContextChanged);
    connect(service, &ScrollingService::scrollEffectBehaviourChanged, this,
            &ScrollingAdaptor::scrollEffectBehaviourChanged);
    connect(service, &ScrollingService::scrollFocusScrollBlockedWindowsChanged, this,
            &ScrollingAdaptor::scrollFocusScrollBlockedWindowsChanged);
    connect(service, &ScrollingService::stripChanged, this, &ScrollingAdaptor::stripChanged);
    connect(service, &ScrollingService::scrollColumnGroupsChanged, this, &ScrollingAdaptor::scrollColumnGroupsChanged);
}

ScrollingAdaptor::~ScrollingAdaptor() = default;

QStringList ScrollingAdaptor::scrollingScreens() const
{
    return m_service ? m_service->scrollingScreens() : QStringList{};
}

QVariantMap ScrollingAdaptor::scrollEffectBehaviour() const
{
    return m_service ? m_service->scrollEffectBehaviour() : QVariantMap{};
}

QStringList ScrollingAdaptor::scrollFocusScrollBlockedWindows() const
{
    return m_service ? m_service->scrollFocusScrollBlockedWindows() : QStringList{};
}

QVariantMap ScrollingAdaptor::stripEpochs() const
{
    return m_service ? m_service->stripEpochs() : QVariantMap{};
}

void ScrollingAdaptor::focusColumn(const QString& screenId, int delta)
{
    if (m_service) {
        m_service->focusColumn(screenId, delta);
    }
}

void ScrollingAdaptor::scrollView(const QString& screenId, int delta)
{
    if (m_service) {
        m_service->scrollView(screenId, delta);
    }
}

void ScrollingAdaptor::focusColumnAt(const QString& screenId, int index)
{
    if (m_service) {
        m_service->focusColumnAt(screenId, index);
    }
}

void ScrollingAdaptor::moveColumnTo(const QString& screenId, int from, int to)
{
    if (m_service) {
        m_service->moveColumnTo(screenId, from, to);
    }
}

bool ScrollingAdaptor::moveWindowToColumnAsTab(const QString& screenId, const QString& windowId, int targetColumn)
{
    return m_service ? m_service->moveWindowToColumnAsTab(screenId, windowId, targetColumn) : false;
}

void ScrollingAdaptor::scrollViewByPx(const QString& screenId, int px)
{
    if (m_service) {
        m_service->scrollViewByPx(screenId, px);
    }
}

void ScrollingAdaptor::commitScrollPan(const QString& screenId, double deltaPx, double velocityPxPerSec)
{
    if (m_service) {
        m_service->commitScrollPan(screenId, deltaPx, velocityPxPerSec);
    }
}

void ScrollingAdaptor::setColumnWidthProportion(const QString& screenId, double proportion)
{
    if (m_service) {
        m_service->setColumnWidthProportion(screenId, proportion);
    }
}

void ScrollingAdaptor::setColumnWidthPixels(const QString& screenId, int px)
{
    if (m_service) {
        m_service->setColumnWidthPixels(screenId, px);
    }
}

void ScrollingAdaptor::setWindowHeightProportion(const QString& screenId, double proportion)
{
    if (m_service) {
        m_service->setWindowHeightProportion(screenId, proportion);
    }
}

void ScrollingAdaptor::setWindowHeightPixels(const QString& screenId, int px)
{
    if (m_service) {
        m_service->setWindowHeightPixels(screenId, px);
    }
}

bool ScrollingAdaptor::toggleMaximizeColumn(const QString& screenId, const QString& windowId)
{
    return m_service ? m_service->toggleMaximizeColumn(screenId, windowId) : bool{};
}

bool ScrollingAdaptor::toggleMaximizeToEdges(const QString& screenId, const QString& windowId)
{
    return m_service ? m_service->toggleMaximizeToEdges(screenId, windowId) : bool{};
}

bool ScrollingAdaptor::linkColumn(const QString& windowId, int delta)
{
    return m_service ? m_service->linkColumn(windowId, delta) : bool{};
}

bool ScrollingAdaptor::unlinkColumn(const QString& windowId)
{
    return m_service ? m_service->unlinkColumn(windowId) : bool{};
}

QVariantMap ScrollingAdaptor::scrollColumnGroups() const
{
    return m_service ? m_service->scrollColumnGroups() : QVariantMap{};
}

void ScrollingAdaptor::clearWindowedFullscreen(const QString& windowId)
{
    if (!DbusHelpers::admitCompositorReport(this, QLatin1StringView(__func__))) {
        return;
    }
    if (m_service) {
        m_service->clearWindowedFullscreen(windowId);
    }
}

void ScrollingAdaptor::reapplyWindowGeometry(const QString& windowId)
{
    if (!DbusHelpers::admitCompositorReport(this, QLatin1StringView(__func__))) {
        return;
    }
    if (m_service) {
        m_service->reapplyWindowGeometry(windowId);
    }
}

void ScrollingAdaptor::reportCommittedSize(const QString& windowId, int offeredWidth, int offeredHeight,
                                           int committedWidth, int committedHeight)
{
    if (!DbusHelpers::admitCompositorReport(this, QLatin1StringView(__func__))) {
        return;
    }
    if (m_service) {
        m_service->reportCommittedSize(windowId, offeredWidth, offeredHeight, committedWidth, committedHeight);
    }
}

QVariantMap ScrollingAdaptor::centeredResizeSpan(const QString& windowId) const
{
    return m_service ? m_service->centeredResizeSpan(windowId) : QVariantMap{};
}

bool ScrollingAdaptor::setWindowFullscreenFloat(const QString& windowId, const QString& screenId, bool floating)
{
    if (!DbusHelpers::admitCompositorReport(this, QLatin1StringView(__func__))) {
        return false;
    }
    return m_service ? m_service->setWindowFullscreenFloat(windowId, screenId, floating) : bool{};
}

QString ScrollingAdaptor::visibleStripJson(const QString& screenId) const
{
    return m_service ? m_service->visibleStripJson(screenId) : QString{};
}

QString ScrollingAdaptor::stripModelJson(const QString& screenId) const
{
    return m_service ? m_service->stripModelJson(screenId) : QString{};
}

QString ScrollingAdaptor::presetVocabularyJson(const QString& screenId) const
{
    return m_service ? m_service->presetVocabularyJson(screenId) : QString{};
}

QString ScrollingAdaptor::blueprintProgressJson(const QString& screenId) const
{
    return m_service ? m_service->blueprintProgressJson(screenId) : QString{};
}

} // namespace PhosphorPlacementDBus
