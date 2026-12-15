-- SPDX-FileCopyrightText: 2026 Phosphor Works Team
-- SPDX-License-Identifier: LGPL-2.1-or-later

local pluau = pluau

-- ─── Node helpers ────────────────────────────────────────────────────────────
local function makeNode(path)
    return {
        path = path or "r",
        first = nil,
        second = nil,
        geometry = { x = 0, y = 0, width = 0, height = 0 },
        cachedArea = 0,
        splitHorizontal = false,
        splitRatio = 0.5,
    }
end

local function isLeaf(node)
    return not node.first and not node.second
end

local function clampOrProportionalFallback(ratio, minFirstRatio, maxFirstRatio, firstDim, secondDim)
    if minFirstRatio <= maxFirstRatio then
        return pluau.clamp(ratio, minFirstRatio, maxFirstRatio) or maxFirstRatio
    end
    local totalMin = firstDim + secondDim
    if totalMin > 0 then
        ratio = firstDim / totalMin
        return pluau.clampSplitRatio(ratio)
    end
    return ratio
end

local function countLeavesInSubtree(node, depth)
    if not node or depth > pluau.MAX_TREE_DEPTH then return 0 end
    if isLeaf(node) then return 1 end
    return countLeavesInSubtree(node.first, depth + 1) + countLeavesInSubtree(node.second, depth + 1)
end

local function computeSubtreeMinDims(node, minSizes, leafStartIdx, innerGap, depth)
    depth = depth or 0
    if not node or depth > pluau.MAX_TREE_DEPTH then return { w = 0, h = 0, leafCount = 0 } end
    if isLeaf(node) then
        local mw, mh = pluau.minSizeAt(minSizes, leafStartIdx)
        return { w = mw, h = mh, leafCount = 1 }
    end
    local firstResult = computeSubtreeMinDims(node.first, minSizes, leafStartIdx, innerGap, depth + 1)
    local secondResult =
        computeSubtreeMinDims(node.second, minSizes, leafStartIdx + firstResult.leafCount, innerGap, depth + 1)
    local totalLeaves = firstResult.leafCount + secondResult.leafCount
    if node.splitHorizontal then
        return { w = math.max(firstResult.w, secondResult.w),
            h = firstResult.h + innerGap + secondResult.h, leafCount = totalLeaves }
    else
        return { w = firstResult.w + innerGap + secondResult.w,
            h = math.max(firstResult.h, secondResult.h), leafCount = totalLeaves }
    end
end

-- Two areas this close count as the same size, so a split that floors an odd
-- extent (one child a pixel larger) still leaves the tie to `order`.
local TIE_TOLERANCE = 0.01

-- The leaf to split next and its depth. Of two leaves the same size, "First"
-- takes the earlier one (left or top) and "Last" the later one.
local function findLargestLeaf(node, depth, order)
    if not node or depth > pluau.MAX_TREE_DEPTH then return nil, depth end
    if isLeaf(node) then return node, depth end
    local left, leftDepth = findLargestLeaf(node.first, depth + 1, order)
    local right, rightDepth = findLargestLeaf(node.second, depth + 1, order)
    if not left then return right, rightDepth end
    if not right then return left, leftDepth end
    local leftArea = left.cachedArea
    local rightArea = right.cachedArea
    if leftArea == 0 and rightArea == 0 then return right, rightDepth end
    if math.abs(leftArea - rightArea) <= TIE_TOLERANCE * math.max(leftArea, rightArea) then
        if order == pluau.SPLIT_LAST then return right, rightDepth end
        return left, leftDepth
    end
    if leftArea > rightArea then return left, leftDepth end
    return right, rightDepth
end

local function zeroLeaves(node)
    if not node then return end
    if not node.first and not node.second then
        node.geometry = { x = 0, y = 0, width = 0, height = 0 }
        node.cachedArea = 0
        return
    end
    if node.first then zeroLeaves(node.first) end
    if node.second then zeroLeaves(node.second) end
end

local function bspApplyGeometry(node, rect, innerGap, minSizes, leafStartIdx, depth)
    if not node or depth > pluau.MAX_TREE_DEPTH then return end

    node.geometry = { x = rect.x, y = rect.y, width = rect.width, height = rect.height }
    node.cachedArea = (rect.width > 0 and rect.height > 0) and (rect.width * rect.height) or 0

    if isLeaf(node) then return end

    local ratio = pluau.clampSplitRatio(node.splitRatio)

    if #minSizes > 0 then
        local firstResult = computeSubtreeMinDims(node.first, minSizes, leafStartIdx, innerGap)
        local secondResult =
            computeSubtreeMinDims(node.second, minSizes, leafStartIdx + firstResult.leafCount, innerGap)

        if node.splitHorizontal then
            local contentHeight = rect.height - innerGap
            if contentHeight > 0 and (firstResult.h > 0 or secondResult.h > 0) then
                local minFirstRatio = (firstResult.h > 0) and (firstResult.h / contentHeight) or pluau.MIN_SPLIT
                local maxFirstRatio = (secondResult.h > 0) and (1.0 - secondResult.h / contentHeight) or pluau.MAX_SPLIT
                minFirstRatio = pluau.clampSplitRatio(minFirstRatio)
                maxFirstRatio = pluau.clampSplitRatio(maxFirstRatio)
                ratio = clampOrProportionalFallback(ratio, minFirstRatio, maxFirstRatio, firstResult.h, secondResult.h)
            end
        else
            local contentWidth = rect.width - innerGap
            if contentWidth > 0 and (firstResult.w > 0 or secondResult.w > 0) then
                local minFirstRatio = (firstResult.w > 0) and (firstResult.w / contentWidth) or pluau.MIN_SPLIT
                local maxFirstRatio = (secondResult.w > 0) and (1.0 - secondResult.w / contentWidth) or pluau.MAX_SPLIT
                minFirstRatio = pluau.clampSplitRatio(minFirstRatio)
                maxFirstRatio = pluau.clampSplitRatio(maxFirstRatio)
                ratio = clampOrProportionalFallback(ratio, minFirstRatio, maxFirstRatio, firstResult.w, secondResult.w)
            end
        end
    end

    local firstChildLeaves = countLeavesInSubtree(node.first, 0)

    if node.splitHorizontal then
        local contentHeight = rect.height - innerGap
        if contentHeight <= 0 then return end
        local firstHeight = math.floor(contentHeight * ratio)
        local secondHeight = contentHeight - firstHeight
        local firstRect = { x = rect.x, y = rect.y, width = rect.width, height = firstHeight }
        local secondRect = { x = rect.x, y = rect.y + firstHeight + innerGap, width = rect.width, height = secondHeight }
        if firstRect.width <= 0 or firstRect.height <= 0 or secondRect.width <= 0 or secondRect.height <= 0 then
            zeroLeaves(node.first)
            zeroLeaves(node.second)
            return
        end
        bspApplyGeometry(node.first, firstRect, innerGap, minSizes, leafStartIdx, depth + 1)
        bspApplyGeometry(node.second, secondRect, innerGap, minSizes, leafStartIdx + firstChildLeaves, depth + 1)
    else
        local contentWidth = rect.width - innerGap
        if contentWidth <= 0 then return end
        local firstWidth = math.floor(contentWidth * ratio)
        local secondWidth = contentWidth - firstWidth
        local firstRect = { x = rect.x, y = rect.y, width = firstWidth, height = rect.height }
        local secondRect = { x = rect.x + firstWidth + innerGap, y = rect.y, width = secondWidth, height = rect.height }
        if firstRect.width <= 0 or firstRect.height <= 0 or secondRect.width <= 0 or secondRect.height <= 0 then
            zeroLeaves(node.first)
            zeroLeaves(node.second)
            return
        end
        bspApplyGeometry(node.first, firstRect, innerGap, minSizes, leafStartIdx, depth + 1)
        bspApplyGeometry(node.second, secondRect, innerGap, minSizes, leafStartIdx + firstChildLeaves, depth + 1)
    end
end

local function growTree(root, defaultRatio, scheme, order, buildRect)
    if not root then return false end
    local leaf, depth = findLargestLeaf(root, 0, order)
    if not leaf or not isLeaf(leaf) then return false end
    leaf.first = makeNode(leaf.path .. "0")
    leaf.second = makeNode(leaf.path .. "1")
    if leaf.geometry.width > 0 and leaf.geometry.height > 0 then
        leaf.splitHorizontal = pluau.splitHorizontally(leaf.geometry, depth, scheme, buildRect)
    else
        leaf.splitHorizontal = false
    end
    leaf.splitRatio = defaultRatio
    return true
end

local function buildTree(windowCount, defaultRatio, refRect, scheme, order)
    if windowCount <= 0 then return nil end
    local ratio = math.min(math.max(defaultRatio, pluau.MIN_SPLIT), pluau.MAX_SPLIT)
    local root = makeNode("r")
    local buildRect
    if refRect and refRect.width > 0 and refRect.height > 0 then
        buildRect = refRect
    else
        buildRect = { x = 0, y = 0, width = 1920, height = 1080 }
    end
    local leafCount = 1
    local maxIterations = 1000
    local iterations = 0
    while leafCount < windowCount and iterations < maxIterations do
        iterations = iterations + 1
        bspApplyGeometry(root, buildRect, 0, {}, 0, 0)
        local result = growTree(root, ratio, scheme, order, buildRect)
        if not result then break end
        leafCount = leafCount + 1
    end
    return root
end

local function collectLeaves(node, zones, depth)
    if not node or depth > pluau.MAX_TREE_DEPTH then return end
    if isLeaf(node) then
        zones[#zones + 1] = { x = node.geometry.x, y = node.geometry.y,
            width = node.geometry.width, height = node.geometry.height }
    else
        collectLeaves(node.first, zones, depth + 1)
        collectLeaves(node.second, zones, depth + 1)
    end
end

local function applyStoredSplits(node, splits, depth)
    if not node or isLeaf(node) or depth > pluau.MAX_TREE_DEPTH then return end
    local saved = splits[node.path]
    if type(saved) == "number" and saved == saved then
        node.splitRatio = pluau.clampSplitRatio(saved)
    end
    applyStoredSplits(node.first, splits, depth + 1)
    applyStoredSplits(node.second, splits, depth + 1)
end

local function inferAreaAndGap(zones: { { x: number, y: number, width: number, height: number } })
    local minX, minY = math.huge, math.huge
    local maxR, maxB = -math.huge, -math.huge
    for i = 1, #zones do
        local z = zones[i]
        if z.x < minX then minX = z.x end
        if z.y < minY then minY = z.y end
        if z.x + z.width > maxR then maxR = z.x + z.width end
        if z.y + z.height > maxB then maxB = z.y + z.height end
    end
    local area = { x = minX, y = minY, width = math.max(1, maxR - minX), height = math.max(1, maxB - minY) }
    local minGap = math.huge
    for i = 1, #zones do
        local a = zones[i]
        local aR, aB = a.x + a.width, a.y + a.height
        for j = i + 1, #zones do
            local b = zones[j]
            local bR, bB = b.x + b.width, b.y + b.height
            if math.max(a.y, b.y) < math.min(aB, bB) then
                local dx = (b.x >= aR) and (b.x - aR) or ((a.x >= bR) and (a.x - bR) or nil)
                if dx and dx < minGap then minGap = dx end
            end
            if math.max(a.x, b.x) < math.min(aR, bR) then
                local dy = (b.y >= aB) and (b.y - aB) or ((a.y >= bB) and (a.y - bB) or nil)
                if dy and dy < minGap then minGap = dy end
            end
        end
    end
    local gap = (minGap < math.huge) and minGap or 0
    return area, gap
end

local function matchTree(count, defaultRatio, area, gap, splits, zones)
    local combos = {
        { pluau.SPLIT_LONGEST_SIDE, pluau.SPLIT_FIRST },
        { pluau.SPLIT_LONGEST_SIDE, pluau.SPLIT_LAST },
        { pluau.SPLIT_ALTERNATE, pluau.SPLIT_FIRST },
        { pluau.SPLIT_ALTERNATE, pluau.SPLIT_LAST },
    }
    local bestRoot = nil
    local bestErr = math.huge
    for _, combo in ipairs(combos) do
        local root = buildTree(count, defaultRatio, area, combo[1], combo[2])
        if root then
            if splits then
                applyStoredSplits(root, splits, 0)
            end
            bspApplyGeometry(root, area, gap, {}, 0, 0)
            if not zones then
                return root
            end
            local candZones = {}
            collectLeaves(root, candZones, 0)
            if #candZones == #zones then
                local err = 0
                for k = 1, #zones do
                    err = err
                        + math.abs(candZones[k].x - zones[k].x)
                        + math.abs(candZones[k].y - zones[k].y)
                        + math.abs(candZones[k].width - zones[k].width)
                        + math.abs(candZones[k].height - zones[k].height)
                end
                if err <= #zones * 4 then
                    return root
                end
                if err < bestErr then
                    bestErr = err
                    bestRoot = root
                end
            end
        end
    end
    return bestRoot
end

-- Locate 0-based leaf `targetIdx`, recording its ancestor chain and each
-- internal node's leaf range [firstLeaf, lastLeaf] (1-based) so subtree bounds
-- can be read directly from state.zones.
local function indexLeavesAndFind(node, targetIdx, nextIdx, ancestors, leafRanges, depth)
    if not node or depth > pluau.MAX_TREE_DEPTH then return false, nextIdx end
    if isLeaf(node) then
        local myIdx = nextIdx
        leafRanges[node.path] = { first = myIdx + 1, last = myIdx + 1 }
        return myIdx == targetIdx, nextIdx + 1
    end
    local startLeaf = nextIdx + 1
    local foundFirst, afterFirst = indexLeavesAndFind(node.first, targetIdx, nextIdx, ancestors, leafRanges, depth + 1)
    local foundSecond, afterSecond =
        indexLeavesAndFind(node.second, targetIdx, afterFirst, ancestors, leafRanges, depth + 1)
    leafRanges[node.path] = { first = startLeaf, last = afterSecond }
    if foundFirst then
        ancestors[#ancestors + 1] = { node = node, inFirst = true }
        return true, afterSecond
    end
    if foundSecond then
        ancestors[#ancestors + 1] = { node = node, inFirst = false }
        return true, afterSecond
    end
    return false, afterSecond
end

local function nodeBoundsFromZones(node, leafRanges, zones)
    local range = zones and leafRanges[node.path]
    if not range or range.first > range.last or range.last > #zones then
        return node.geometry
    end
    local minX, minY = math.huge, math.huge
    local maxR, maxB = -math.huge, -math.huge
    for k = range.first, range.last do
        local z = zones[k]
        if z.x < minX then minX = z.x end
        if z.y < minY then minY = z.y end
        if z.x + z.width > maxR then maxR = z.x + z.width end
        if z.y + z.height > maxB then maxB = z.y + z.height end
    end
    return { x = minX, y = minY, width = math.max(1, maxR - minX), height = math.max(1, maxB - minY) }
end

return pluau.algorithm {
    metadata = {
        name = "Binary Split",
        id = "bsp",
        description = "Balanced recursive splitting into equal regions",
        producesOverlappingZones = false,
        supportsMasterCount = false,
        supportsSplitRatio = true,
        defaultSplitRatio = 0.5,
        defaultMaxWindows = 5,
        minimumWindows = 1,
        zoneNumberDisplay = "all",
        supportsMemory = false,
        supportsScriptState = true,
        customParams = {
            pluau.splitSchemeParam(pluau.SPLIT_LONGEST_SIDE),
            pluau.splitOrderParam(),
        },
    },

    tile = function(ctx)
        local count = ctx.windowCount
        local area = ctx.area
        local gap = ctx.innerGap
        local minSizes = ctx.minSizes
        local splitRatio = ctx.splitRatio

        local early = pluau.guardArea(area, count)
        if early then return early end

        local root = buildTree(count, splitRatio, area, pluau.splitScheme(ctx, pluau.SPLIT_LONGEST_SIDE),
            pluau.splitOrder(ctx))
        local st = ctx.state
        if st and st.count == count and type(st.splits) == "table" then
            applyStoredSplits(root, st.splits, 0)
        end
        bspApplyGeometry(root, area, gap, minSizes, 0, 0)

        local zones = {}
        collectLeaves(root, zones, 0)

        local filtered = {}
        for _, z in ipairs(zones) do
            if z.width > 0 and z.height > 0 then
                filtered[#filtered + 1] = z
            end
        end
        zones = filtered

        if #zones == 0 then
            return pluau.equalColumnsLayout(area, count, gap, minSizes)
        end
        -- If the tree could not yield one leaf per window (e.g. a zero-size leaf
        -- was filtered at an extreme window count), fall back to an even split
        -- of the whole area — guaranteed `count` non-overlapping zones.
        -- (appendGracefulDegradation expects a genuine leftover rect, which a
        -- whole-area BSP doesn't have, so it can't be used here.)
        if #zones < count then
            return pluau.equalColumnsLayout(area, count, gap, minSizes)
        end

        return zones
    end,

    -- Reflow on interactive resize: adjust only the ancestor split node(s)
    -- owning the dragged interior edge(s) and persist per-split ratios in
    -- ctx.state so sibling subtrees keep their own ratios intact.
    onWindowResized = function(state, resize)
        local count = state.windowCount
        if count <= 1 then return state.scriptState end
        local idx = resize.index
        if type(idx) ~= "number" or idx < 0 or idx >= count then return state.scriptState end
        local edges = resize.edges
        local new = resize.newRect
        if not edges or not new then return nil end

        local zones = state.zones
        if type(zones) ~= "table" or #zones ~= count then
            return nil
        end
        local area, gap = inferAreaAndGap(zones)

        local bag = state.scriptState
        local splits = {}
        if type(bag) == "table" and bag.count == count and type(bag.splits) == "table" then
            for k, v in pairs(bag.splits) do
                if type(k) == "string" and type(v) == "number" and v == v then
                    splits[k] = pluau.clampSplitRatio(v)
                end
            end
        end

        local defaultRatio = pluau.clampSplitRatio(state.splitRatio or 0.5)
        local root = matchTree(count, defaultRatio, area, gap, splits, zones)
        if not root then return nil end

        -- ancestors is populated bottom-up (nearest parent first).
        local ancestors = {}
        local leafRanges = {}
        local found = indexLeavesAndFind(root, idx, 0, ancestors, leafRanges, 0)
        if not found then return nil end

        local changed = false

        if edges.left ~= edges.right then
            for _, anc in ipairs(ancestors) do
                if not anc.node.splitHorizontal then
                    if (edges.right and anc.inFirst) or (edges.left and not anc.inFirst) then
                        local sr = nodeBoundsFromZones(anc.node, leafRanges, zones)
                        local contentW = sr.width - gap
                        if contentW > 0 then
                            local raw = edges.right and (((new.x + new.width) - sr.x) / contentW)
                                or ((new.x - sr.x - gap) / contentW)
                            splits[anc.node.path] = pluau.clampSplitRatio(raw)
                            changed = true
                        end
                        break
                    end
                end
            end
        end

        if edges.top ~= edges.bottom then
            for _, anc in ipairs(ancestors) do
                if anc.node.splitHorizontal then
                    if (edges.bottom and anc.inFirst) or (edges.top and not anc.inFirst) then
                        local sr = nodeBoundsFromZones(anc.node, leafRanges, zones)
                        local contentH = sr.height - gap
                        if contentH > 0 then
                            local raw = edges.bottom and (((new.y + new.height) - sr.y) / contentH)
                                or ((new.y - sr.y - gap) / contentH)
                            splits[anc.node.path] = pluau.clampSplitRatio(raw)
                            changed = true
                        end
                        break
                    end
                end
            end
        end

        if not changed then return nil end
        return { count = count, splits = splits }
    end,
}
