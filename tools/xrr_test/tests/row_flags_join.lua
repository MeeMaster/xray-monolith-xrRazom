-- Host + peer: client-only row state made before a join reaches the joiner. Run with
-- -Peer, alone or first in a suite: solo runs only for a launch's first test, before
-- the peer joins.
--   pin     solo freezes a ground item's shell; on the peer every element of its copy
--           is fixed (the cut's client-flags section, XRR_ROW_FIXED)
--   attach  solo attaches a prop on a live stalker; on the peer the client-flags line
--           reports it attached on the mirror and the prop is enabled (the join bulk's
--           child row, XRR_ROW_ATTACHED)
local PHASE   = "xrr_rfj_phase"    -- host -> peer: "<name>|<payload>"
local RESULT  = "xrr_rfj_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local PINNED  = "medkit"
local STALKER = "sim_default_stalker_0"
-- In m_stalker's attachable_items; sr_light releases a stalker's device_torch by day.
local PROP    = "pri_a15_documents"
local SETTLE_S = 10

-- solo and host run in one load of this file.
local spawned = {}

local function obj(id) return id and level.object_by_id(id) end

local function holds_section(id, section)
    local se = id and alife_object(id)
    return se ~= nil and se:section_name() == section
end

local function split_ids(text)
    local ids = {}
    for digits in (text or ""):gmatch("%d+") do ids[#ids + 1] = tonumber(digits) end
    return ids
end

local function all_fixed(object)
    local shell = object and object:get_physics_shell()
    if not shell or shell:get_elements_number() == 0 then return false end
    for i = 0, shell:get_elements_number() - 1 do
        if not shell:get_element_by_order(i):is_fixed() then return false end
    end
    return true
end

local function in_parent(item, parent)
    local holder = obj(item) and obj(item):parent()
    return holder ~= nil and holder:id() == parent
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function logged(t, ...)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return false end
    local needles = { ... }
    local hit = false
    for line in file:lines() do
        hit = true
        for _, needle in ipairs(needles) do
            if not line:find(needle, 1, true) then hit = false break end
        end
        if hit then break end
    end
    file:close()
    return hit
end

-- logged() waits a second per read, so it cannot be a wait_until predicate.
local function logged_within(t, sec, ...)
    local deadline = time_global() + sec * 1000
    repeat
        if logged(t, ...) then return true end
    until time_global() > deadline
    return false
end

-- Polls `cond` for up to `sec`: true once it holds.
local function holds_within(t, cond, sec, what)
    local from = time_global()
    local held = false
    t.wait_until(function()
        held = cond()
        return held or time_global() - from >= sec * 1000
    end, sec + 5, what)
    return held
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 120, "the peer's verdict on " .. name)
    local verdict = players:GetPeerVarOf(nick, RESULT)
    t.check(verdict == name .. "|ok", "peer: " .. name, verdict)
end

-- Peer

local function peer_wait_phase(t, name, timeout)
    local payload
    t.wait_until(function()
        local phase_name, rest = XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|(.*)$")
        if phase_name == name then payload = rest return true end
        return false
    end, timeout or 180, "the host's " .. name .. " phase")
    return payload
end

local function peer_report(name, ok)
    XrrPlayers():SetPeerVar(RESULT, name .. "|" .. (ok and "ok" or "fail"))
end

return {
    save    = "test_place",
    timeout = 400,

    solo = function(t)
        t.cmd("g_god on")   -- solo runs ahead of the runner's BEGIN, which turns it on
        t.clear_hostiles()
        local actor = db.actor
        local gvid = actor:game_vertex_id()

        local item_lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 2)
        local item = alife():create(PINNED, level.vertex_position(item_lvid), item_lvid, gvid)
        if not item then t.fail(PINNED .. " not created") end
        spawned.pinned = item.id
        t.wait_until(function() return obj(item.id) and obj(item.id):get_physics_shell() end, 30, "the item's shell")
        t.wait(2)   -- at rest first: a pin mid-fall leaves it floating
        obj(item.id):get_physics_shell():freeze()
        t.check(all_fixed(obj(item.id)), "host: every element of the item is fixed")

        local behind = vector_rotate_y(actor:direction(), 180)
        local npc_lvid = level.vertex_in_direction(actor:level_vertex_id(), behind, 5)
        local npc = alife():create(STALKER, level.vertex_position(npc_lvid), npc_lvid, gvid)
        if not npc then t.fail(STALKER .. " not created") end
        spawned.stalker = npc.id
        t.wait_until(function() return obj(npc.id) and obj(npc.id):alive() end, 60, "the stalker online here")
        obj(npc.id):force_set_goodwill(5000, actor)

        local prop = alife():create(PROP, level.vertex_position(npc_lvid), npc_lvid, gvid, npc.id)
        if not prop then t.fail(PROP .. " not created") end
        spawned.prop = prop.id
        t.wait_until(function() return in_parent(prop.id, npc.id) end, 30, "the prop in the stalker's inventory")
        obj(prop.id):enable_attachable_item(true)
        t.check(obj(prop.id):attachable_item_enabled(), "host: the prop is enabled")
    end,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.defer(function()
            if holds_section(spawned.pinned, PINNED) then alife_release_id(spawned.pinned) end
            if holds_section(spawned.prop, PROP) then alife_release_id(spawned.prop) end
            if holds_section(spawned.stalker, STALKER) then xrr_release_entity(spawned.stalker) end
            if nick then
                players:SetPeerVarOf(nick, PHASE, "")
                players:SetPeerVarOf(nick, RESULT, "")
            end
        end)
        if not spawned.pinned then t.fail("solo did not run: this test must be the launch's first") end
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), db.actor:position()) < 15
        end, 120, "the peer's avatar next to the host")

        -- The state the join carried must still be the host's, or the peer's verdict proves nothing.
        local pinned, stalker, prop = spawned.pinned, spawned.stalker, spawned.prop
        t.check(holds_section(pinned, PINNED) and alife_object(pinned).parent_id == 65535,
            "host: the pinned item is still on the ground")
        t.check(all_fixed(obj(pinned)), "host: the item is still pinned")
        t.check(obj(stalker) ~= nil and obj(stalker):alive(), "host: the stalker is still online and alive")
        t.check(in_parent(prop, stalker) and obj(prop):attachable_item_enabled(),
            "host: the prop is still enabled in the stalker")

        host_phase(t, nick, "pin", tostring(pinned))
        host_phase(t, nick, "attach", stalker .. "," .. prop)
    end,

    peer = function(t)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        do
            local pinned = tonumber(peer_wait_phase(t, "pin"))
            t.wait_until(function() return obj(pinned) and obj(pinned):get_physics_shell() end, 60,
                "the pinned item online here with a shell")
            peer_report("pin", t.check(holds_within(t, function() return all_fixed(obj(pinned)) end, SETTLE_S,
                "the pin"), "pin: every element of the copy is fixed"))
        end
        do
            local ids = split_ids(peer_wait_phase(t, "attach"))
            local stalker, prop = ids[1], ids[2]
            t.wait_until(function() return obj(stalker) ~= nil end, 60, "the stalker's mirror online here")
            t.wait_until(function() return in_parent(prop, stalker) end, 30, "the prop in the mirror's inventory")
            local needle = "sec=" .. PROP .. " attach to " .. stalker .. " -> attached="
            local ok = t.check(logged_within(t, SETTLE_S, "[xrRazom] client flags: id=" .. prop .. " ", needle .. "1"),
                "attach: the mirror holds the prop attached",
                logged(t, needle .. "0") and "logged attached=0" or "no client flags line")
            ok = t.check(obj(prop):attachable_item_enabled(), "attach: the prop is enabled on the mirror") and ok
            peer_report("attach", ok)
        end
        t.wait(3)
    end,
}
