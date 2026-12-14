-- SPDX-FileCopyrightText: 2026 Phosphor Works Team
-- SPDX-License-Identifier: LGPL-2.1-or-later

local pluau = pluau

return pluau.algorithm {
    metadata = {
        name = "Columns",
        id = "columns",
        description = "Equal-width vertical columns",
        producesOverlappingZones = false,
        supportsMasterCount = false,
        supportsSplitRatio = false,
        defaultMaxWindows = 4,
        minimumWindows = 1,
        zoneNumberDisplay = "all",
        supportsMemory = false,
        supportsScriptState = true,
    },

    tile = function(ctx)
        local count = ctx.windowCount
        local area = ctx.area
        local early = pluau.guardArea(area, count)
        if early then return early end
        local gap = ctx.innerGap

        local st = ctx.state
        local fr = (st and st.count == count) and pluau.normalizeFractions(st.colFractions, count) or nil
        local contentW = area.width - (count - 1) * gap
        if not fr or contentW < count then
            return pluau.equalColumnsLayout(area, count, gap, ctx.minSizes)
        end

        local widths = pluau.distributeFractions(contentW, fr)
        local xs = pluau.cumulativeOffsets(area.x, widths, gap)
        local zones = {}
        for i = 1, count do
            zones[i] = { x = xs[i], y = area.y, width = widths[i], height = area.height }
        end
        return zones
    end,

    onWindowResized = function(state, resize)
        return pluau.resizeStripFractions(state, resize, "colFractions", false)
    end,
}
