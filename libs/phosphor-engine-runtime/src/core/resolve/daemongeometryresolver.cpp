// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/DaemonGeometryResolver.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngine/IGeometrySettings.h>
#include <PhosphorLayoutApi/EdgeGaps.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDefaults.h>

namespace PhosphorEngineRuntime {

QVariantMap DaemonGeometryResolver::contextGapOverrideFor(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return {};
    }
    // Translation to the PerScreenKeys-shaped map is shared with the
    // preview/query geometry helpers via GeometryUtils::contextGapOverrideMap.
    // This is the snap-commit geometry path, so resolve against the "snapping"
    // placement mode — a per-mode `Mode Equals "snapping"` gap rule applies here.
    // The config per-monitor gap is merged UNDER the rule override so a user gap
    // rule still wins per slot, while a monitor with only a config gap gets it.
    QVariantMap ruleGaps;
    if (m_layoutRegistry) {
        const int virtualDesktop = m_currentVirtualDesktop ? m_currentVirtualDesktop(screenId) : 0;
        const QString activity = m_currentActivity ? m_currentActivity() : QString();
        const PhosphorZones::ContextGapOverride resolved =
            m_layoutRegistry->resolveContextGaps(screenId, virtualDesktop, activity, QStringLiteral("snapping"));
        if (!resolved.isEmpty()) {
            ruleGaps = GeometryUtils::contextGapOverrideMap(resolved);
        }
    }
    return GeometryUtils::mergeConfigPerScreenGaps(std::move(ruleGaps), m_settings, screenId);
}

int DaemonGeometryResolver::resolveInnerGap(PhosphorZones::Layout* layout, const QString& screenId) const
{
    if (!m_settings) {
        return PhosphorEngine::GeometryDefaults::InnerGap;
    }
    PhosphorZones::ContextGapOverride ruleGaps;
    if (m_layoutRegistry && !screenId.isEmpty()) {
        const int virtualDesktop = m_currentVirtualDesktop ? m_currentVirtualDesktop(screenId) : 0;
        const QString activity = m_currentActivity ? m_currentActivity() : QString();
        ruleGaps = m_layoutRegistry->resolveContextGaps(screenId, virtualDesktop, activity, QStringLiteral("snapping"));
    }
    return GeometryUtils::resolveEffectiveGaps(layout, m_settings, ruleGaps, screenId).innerGap;
}

PhosphorLayout::EdgeGaps DaemonGeometryResolver::resolveOuterGaps(PhosphorZones::Layout* layout,
                                                                  const QString& screenId) const
{
    if (!m_settings) {
        return PhosphorLayout::EdgeGaps::uniform(PhosphorEngine::GeometryDefaults::OuterGap);
    }
    PhosphorZones::ContextGapOverride ruleGaps;
    if (m_layoutRegistry && !screenId.isEmpty()) {
        const int virtualDesktop = m_currentVirtualDesktop ? m_currentVirtualDesktop(screenId) : 0;
        const QString activity = m_currentActivity ? m_currentActivity() : QString();
        ruleGaps = m_layoutRegistry->resolveContextGaps(screenId, virtualDesktop, activity, QStringLiteral("snapping"));
    }
    return GeometryUtils::resolveEffectiveGaps(layout, m_settings, ruleGaps, screenId).outerGaps;
}

int DaemonGeometryResolver::defaultBorderWidth() const
{
    // Fall back to the canonical zone default (same source GeometryUtils uses)
    // rather than a magic number, for the degenerate no-settings case.
    return m_settings ? m_settings->borderWidth() : ::PhosphorZones::ZoneDefaults::BorderWidth;
}

int DaemonGeometryResolver::defaultBorderRadius() const
{
    return m_settings ? m_settings->borderRadius() : ::PhosphorZones::ZoneDefaults::BorderRadius;
}

int DaemonGeometryResolver::snapBorderInset() const
{
    // No inset. The KWin effect's border shader recolors the window's OWN
    // outermost band (inside the frame), for decorated and borderless windows
    // alike, so the border never extends past the frame edge into the neighbor.
    // A snapped window therefore fills its zone exactly; any visible separation
    // between tiles must come from the zone gap/padding settings, not from a
    // border-width inset (which previously assumed the border was drawn OUTSIDE
    // the frame and added a spurious 2x-border-width gap between tiles).
    return 0;
}

} // namespace PhosphorEngineRuntime
