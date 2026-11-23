-- Host + peer: the peer's create gate is armed by the peer session, not by a Lua call.
--   peer  after XrrNet():SetClientCreateGate(false), a parentless alife():create and an
--         alife():create_on_level return nil and add no a-life record, each with its
--         refusal line; a create into the peer's own actor still lands in its inventory;
--         the deprecated call logs its line once
--   host  a parentless alife():create still makes its item
local SECTION = "medkit"
local REFUSAL = "!XRR: alife():" .. SECTION .. " blocked on client"
local DEPRECATED = "[xrRazom] deprecated: XrrNet():SetClientCreateGate()"

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

local function count_since(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
end

local function next_frame(t)
    local frame = device().frame
    t.wait_until(function() return device().frame > frame end, 5, "the next frame")
end

-- The create and both counts in one resume: nothing else registers in between.
local function refused_create(t, name, create, strays)
    next_frame(t)
    local before = alife():object_count()
    local se = create()
    local after = alife():object_count()
    if se then
        strays[#strays + 1] = se.id
        xrr_release_direct(se.id)
    end
    t.check(se == nil, "peer: " .. name .. " returns nil", se and ("created id " .. se.id) or "")
    t.check(after == before, "peer: " .. name .. " adds no a-life record",
        string.format("%d -> %d records", before, after))
end

return {
    save    = "test_place",
    timeout = 120,

    host = function(t)
        local id
        t.defer(function() if id and alife_object(id) then alife_release_id(id) end end)
        local actor = db.actor
        local se = alife():create(SECTION, actor:position(), actor:level_vertex_id(), actor:game_vertex_id())
        t.check(se ~= nil, "host: a parentless alife():create makes its item")
        if not se then return end
        id = se.id
        t.wait_until(function() return level.object_by_id(id) ~= nil end, 15, "the host's item online")
        alife_release_id(id)
        t.wait_until(function() return level.object_by_id(id) == nil end, 15, "the host's item released")
    end,

    peer = function(t)
        local strays, own = {}, nil
        t.defer(function()
            XrrNet():SetClientCreateGate(true)
            if own and alife_object(own) then alife_release_id(own) end
            for _, id in ipairs(strays) do
                if alife_object(id) then xrr_release_direct(id) end
            end
        end)
        t.check(XrrPeering, "peer: in a peer session")
        local actor = db.actor
        local mark = #log_lines(t)

        XrrNet():SetClientCreateGate(false)
        refused_create(t, "a parentless alife():create", function()
            return alife():create(SECTION, actor:position(), actor:level_vertex_id(), actor:game_vertex_id())
        end, strays)
        refused_create(t, "alife():create_on_level", function()
            return alife():create_on_level(SECTION, level.name(), actor:position(), actor:level_vertex_id())
        end, strays)

        local se = alife():create(SECTION, actor:position(), actor:level_vertex_id(), actor:game_vertex_id(), 0)
        t.check(se ~= nil, "peer: a create into its own actor returns an object")
        if se then
            own = se.id
            t.wait_until(function()
                local item = level.object_by_id(own)
                local parent = item and item:parent()
                return parent ~= nil and parent:id() == actor:id()
            end, 15, "the peer's item in its inventory")
        end

        XrrNet():SetClientCreateGate(true)
        local lines = log_lines(t)
        local refusals = count_since(lines, mark, REFUSAL)
        t.check(refusals >= 2, "peer: both refusals logged", string.format("%d '%s' lines", refusals, REFUSAL))
        -- The warning is once per process, and the log holds one launch.
        local warnings = count_since(lines, 0, DEPRECATED)
        t.check(warnings == 1, "peer: the deprecation is logged once", string.format("%d '%s' lines", warnings, DEPRECATED))
    end,
}
