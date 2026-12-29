// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ScreenModeRouter.h>

#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QtGlobal>

namespace PhosphorEngineRuntime {

ScreenModeRouter::ScreenModeRouter(PhosphorZones::LayoutRegistry* layoutManager,
                                   const PhosphorEngine::PlacementModeRegistry* modeRegistry)
    : m_layoutManager(layoutManager)
    , m_modeRegistry(modeRegistry)
{
    if (!layoutManager || !modeRegistry) {
        qFatal("ScreenModeRouter: null dependency at construction (layoutManager=%p, modeRegistry=%p)",
               static_cast<void*>(layoutManager), static_cast<const void*>(modeRegistry));
    }
}

ScreenModeRouter::ScreenModeRouter(PhosphorZones::LayoutRegistry* layoutManager,
                                   PhosphorEngine::IPlacementEngine* snapEngine,
                                   PhosphorEngine::IPlacementEngine* autotileEngine,
                                   PhosphorEngine::IPlacementEngine* scrollEngine)
    : m_layoutManager(layoutManager)
    , m_snapEngine(snapEngine)
    , m_autotileEngine(autotileEngine)
    , m_scrollEngine(scrollEngine)
{
    if (!layoutManager || !snapEngine || !autotileEngine || !scrollEngine) {
        qFatal(
            "ScreenModeRouter: null dependency at construction "
            "(layoutManager=%p, snapEngine=%p, autotileEngine=%p, scrollEngine=%p)",
            static_cast<void*>(layoutManager), static_cast<void*>(snapEngine), static_cast<void*>(autotileEngine),
            static_cast<void*>(scrollEngine));
    }
}

QString ScreenModeRouter::fallbackModeId() const
{
    if (m_modeRegistry) {
        const QString id = m_modeRegistry->fallbackModeId();
        return (!id.isEmpty() && m_modeRegistry->engine(id) != nullptr) ? id : QString();
    }
    return QString(PhosphorLayout::ModeId::Snapping);
}

QString ScreenModeRouter::modeIdFor(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return fallbackModeId();
    }

    if (m_modeRegistry) {
        // Consult live non-fallback engines first in deterministic (order, id) order.
        for (const PhosphorEngine::PlacementEngineBase* engine : m_modeRegistry->nonFallbackEngines()) {
            if (engine && engine->isActiveOnScreen(screenId)) {
                return engine->modeId();
            }
        }

        const int desktop = m_layoutManager->currentVirtualDesktopForScreen(screenId);
        const QString activity = m_layoutManager->currentActivity();
        const PhosphorZones::AssignmentEntry entry =
            m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
        const QString cascadeModeId = entry.effectiveModeId();

        // Preserve explicit autotile opt-out ("autotile:none") steady state when autotile engine is loaded.
        if (cascadeModeId == PhosphorLayout::ModeId::Autotile
            && entry.tilingAlgorithm == PhosphorZones::NoTilingAlgorithm
            && m_modeRegistry->engine(QString(PhosphorLayout::ModeId::Autotile)) != nullptr) {
            return QString(PhosphorLayout::ModeId::Autotile);
        }

        if (const auto desc = m_modeRegistry->descriptor(cascadeModeId);
            desc && desc->fallbackEligible && m_modeRegistry->engine(cascadeModeId) != nullptr) {
            return cascadeModeId;
        }
        return fallbackModeId();
    }

    // Legacy 3-engine path when constructed without a PlacementModeRegistry.
    if (m_autotileEngine && m_autotileEngine->isActiveOnScreen(screenId)) {
        return QString(PhosphorLayout::ModeId::Autotile);
    }
    if (m_scrollEngine && m_scrollEngine->isActiveOnScreen(screenId)) {
        return QString(PhosphorLayout::ModeId::Scrolling);
    }
    const int desktop = m_layoutManager->currentVirtualDesktopForScreen(screenId);
    const QString activity = m_layoutManager->currentActivity();
    const auto entry = m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
    if (entry.mode == PhosphorZones::AssignmentEntry::Autotile
        && entry.tilingAlgorithm == PhosphorZones::NoTilingAlgorithm) {
        return QString(PhosphorLayout::ModeId::Autotile);
    }
    return QString(PhosphorLayout::ModeId::Snapping);
}

PhosphorZones::AssignmentEntry::Mode ScreenModeRouter::modeFor(const QString& screenId) const
{
    const QString id = modeIdFor(screenId);
    if (id == PhosphorLayout::ModeId::Autotile) {
        return PhosphorZones::AssignmentEntry::Autotile;
    }
    if (id == PhosphorLayout::ModeId::Scrolling) {
        return PhosphorZones::AssignmentEntry::Scrolling;
    }
    return PhosphorZones::AssignmentEntry::Snapping;
}

PhosphorEngine::IPlacementEngine* ScreenModeRouter::engineFor(const QString& screenId) const
{
    const QString id = modeIdFor(screenId);
    if (m_modeRegistry) {
        return id.isEmpty() ? nullptr : m_modeRegistry->engine(id);
    }
    if (id == PhosphorLayout::ModeId::Autotile) {
        return m_autotileEngine;
    }
    if (id == PhosphorLayout::ModeId::Scrolling) {
        return m_scrollEngine;
    }
    return m_snapEngine;
}

bool ScreenModeRouter::isMode(const QString& screenId, QStringView modeId) const
{
    return modeIdFor(screenId) == modeId;
}

bool ScreenModeRouter::isSnapMode(const QString& screenId) const
{
    return modeIdFor(screenId) == PhosphorLayout::ModeId::Snapping;
}

bool ScreenModeRouter::isAutotileMode(const QString& screenId) const
{
    return modeIdFor(screenId) == PhosphorLayout::ModeId::Autotile;
}

bool ScreenModeRouter::isScrollingMode(const QString& screenId) const
{
    return modeIdFor(screenId) == PhosphorLayout::ModeId::Scrolling;
}

QHash<QString, QStringList> ScreenModeRouter::partitionByModeId(const QStringList& screenIds) const
{
    QHash<QString, QStringList> out;
    for (const QString& sid : screenIds) {
        out[modeIdFor(sid)].append(sid);
    }
    return out;
}

ScreenModeRouter::Partitioned ScreenModeRouter::partitionByMode(const QStringList& screenIds) const
{
    Partitioned out;
    for (const QString& sid : screenIds) {
        const QString id = modeIdFor(sid);
        if (id == PhosphorLayout::ModeId::Autotile) {
            out.autotile.append(sid);
        } else if (id == PhosphorLayout::ModeId::Scrolling) {
            out.scrolling.append(sid);
        } else if (id == PhosphorLayout::ModeId::Snapping) {
            out.snap.append(sid);
        }
    }
    return out;
}

} // namespace PhosphorEngineRuntime
