-- SPDX-FileCopyrightText: 2026 Phosphor Works Team
-- SPDX-License-Identifier: LGPL-2.1-or-later

local pluau = pluau

return pluau.algorithm {
    metadata = {
        name = "Rows",
        id = "rows",
        description = "Equal-height horizontal rows",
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
        local fr = (st and st.count == count) and pluau.normalizeFractions(st.rowFractions, count) or nil
        local contentH = area.height - (count - 1) * gap
        local rowHeights
        if fr and contentH >= count then
            rowHeights = pluau.distributeFractions(contentH, fr)
        else
            local minHeights = pluau.extractMinHeights(ctx.minSizes, count)
            rowHeights = pluau.distributeWithOptionalMins(area.height, count, gap, minHeights)
        end
        local rowYs = pluau.cumulativeOffsets(area.y, rowHeights, gap)

        local zones = {}
        for i = 1, count do
            zones[i] = { x = area.x, y = rowYs[i], width = area.width, height = rowHeights[i] }
        end
        return zones
    end,

    onWindowResized = function(state, resize)
        return pluau.resizeStripFractions(state, resize, "rowFractions", true)
    end,
}
