-- Host + peer: a host save load discards the peer's item messages of the timeline it leaves. The host
-- saves with a box beside it and bandage KEPT in the avatar, then gives the peer bandage GHOST and
-- loads that save. On the peer, inside the handling of the DETACH LOAD_LEVEL (after the host began the
-- discard), a wrap of xrr_release_level_shadows sends a PLAYER_INVENTORY, which lists GHOST, and a PUT
-- of KEPT into the box. The host must act on neither: no inventory stored before the peer's
-- CLIENT_READY, no answer to the PUT, KEPT with the peer and GHOST nowhere.
local IDS   = "xrr_t_sdi_ids"     -- host -> peer, in the save: "<run>:<box>,<kept>"
local PHASE = "xrr_t_sdi_phase"   -- host -> peer, in the save: "<run>:saved"
local STEP  = "xrr_t_sdi_step"    -- peer -> host: "<run>:armed", then "<run>:ok" / "<run>:<problem>"
local CHECK = "xrr_t_sdi_check"   -- host -> peer: "<run>:1" = judge yourself
local KEYS  = { IDS, PHASE, STEP, CHECK }
local SAVE  = "xrr_t_discard_items"

local LOADING = "save_load_discards_items: loading with ghost "   -- host log
local STALE   = "save_load_discards_items: stale messages sent"   -- peer log
local CUT_END = " CLIENT_READY for the loaded world"

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist in a save's sidecar: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local function stamped(value) return RUN .. ":" .. value end
local function unstamp(value)
    local prefix = RUN .. ":"
    if value and value:sub(1, #prefix) == prefix then return value:sub(#prefix + 1) end
end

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

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function count_between(lines, from, to, needle)
    local count = 0
    for i = (from or 0) + 1, to or #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then count = count + 1 end
    end
    return count
end

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function held_by_actor(id)
    local object = id and level.object_by_id(id)
    local parent = object and object:parent()
    return parent ~= nil and parent:id() == db.actor:id()
end

local function give_bandage(t, players, netid, avatar)
    local se = alife_create_item("bandage", db.actor)
    if not se then t.fail("bandage not created") end
    local id = se.id
    t.wait_until(function() return held_by_actor(id) end, 10, "a bandage in the host's inventory")
    players:SendGiveItem(tostring(netid), id)
    t.wait_until(function() return parent_of(id) == avatar end, 10, "the gift in the avatar")
    return id
end

return {
    save         = "test_place",
    timeout      = 500,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, stamped(value)) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if hear(PHASE) ~= "saved" then
            local pos = db.actor:position()
            local box_se = alife_create("inventory_box", vector():set(pos.x + 1.5, pos.y, pos.z),
                                        db.actor:level_vertex_id(), db.actor:game_vertex_id())
            if not box_se then t.fail("box not created") end
            t.wait_until(function() return level.object_by_id(box_se.id) end, 30, "the box online")
            local kept = give_bandage(t, players, netid, avatar)
            say(IDS, box_se.id .. "," .. kept)
            say(PHASE, "saved")
            t.wait(5)
            t.cmd("save " .. SAVE)
            t.wait(3)
            local ghost = give_bandage(t, players, netid, avatar)
            say(IDS, box_se.id .. "," .. kept .. "," .. ghost)
            t.wait_until(function() return hear(STEP) == "armed" end, 60, "the peer's wrap, with the ghost held")
            t.log(LOADING .. ghost)
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        t.defer(function()
            local box = tonumber((hear(IDS) or ""):match("^(%d+),"))
            if box and alife_object(box) and alife_object(box):section_name() == "inventory_box" then alife_release_id(box) end
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
        end)
        local kept = tonumber((hear(IDS) or ""):match("^%d+,(%d+)$"))
        if not kept then t.fail("the save's ids did not come back: " .. tostring(hear(IDS))) end
        t.wait_until(function() return parent_of(kept) == avatar end, 30, "the kept bandage in the new avatar")
        t.wait(5)   -- past the peer's respawn ADDs

        local lines = log_lines(t)
        local mark = last_index(lines, LOADING)
        local ghost = mark and tonumber(lines[mark]:match("with ghost (%d+)"))
        local ready = mark and first_after(lines, mark, "peer " .. netid .. CUT_END)
        if not ghost or not ready then t.fail("no load marker or no line for the discard's end") end
        local dropped = tonumber(lines[ready]:match("(%d+) reports from the discarded timeline")) or 0
        -- Stream samples are dropped uncounted. Not exact: the peer may send item reports of its own
        -- in the DETACH's latency, and such a one would stand in for a message that never left.
        t.check(dropped >= 2, "the discard counted the inventory and the PUT", dropped .. " dropped")
        t.check(count_between(lines, mark, ready, "[xrRazom][PeerDb] store_inventory nick=") == 0,
                "no inventory was stored before the loaded world's CLIENT_READY")
        t.check(count_between(lines, mark, nil, "container-put: id " .. kept .. " ") == 0, "the stale PUT got no answer")
        t.check(count_between(lines, mark, nil, "in no lease record and TAKEN on host") == 0, "no stale promotion was tried")
        local se = alife_object(ghost)
        t.check(not (se and se.parent_id == avatar and se:section_name() == "bandage"),
                "the discarded gift is not in the avatar", tostring(se and se:section_name()))

        say(CHECK, "1")
        t.wait_until(function() return hear(STEP) ~= nil and hear(STEP) ~= "armed" end, 90, "the peer's verdict")
        t.check(hear(STEP) == "ok", "the peer's side", hear(STEP))
        t.check(parent_of(kept) == avatar, "the avatar still holds the kept bandage", tostring(parent_of(kept)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end

        -- Not PHASE, which the host may set before this body first runs.
        if not last_index(log_lines(t), STALE) then
            local box, kept, ghost
            t.wait_until(function()
                local a, b, c = (hear(IDS) or ""):match("^(%d+),(%d+),(%d+)$")
                box, kept, ghost = tonumber(a), tonumber(b), tonumber(c)
                return ghost and held_by_actor(kept) and held_by_actor(ghost) and level.object_by_id(box)
            end, 120, "the box, the kept bandage and the ghost")
            t.wait(3)   -- past the gift's in-flight reports
            local release_shadows = _G.xrr_release_level_shadows
            _G.xrr_release_level_shadows = function(...)
                players:ForceSendInventorySnapshot()
                db.actor:transfer_item(level.object_by_id(kept), level.object_by_id(box))
                t.log(STALE)
                return release_shadows(...)
            end
            players:SetPeerVar(STEP, stamped("armed"))
            t.wait(1e6)   -- the host loads; this VM dies with the DETACH
        end

        t.wait_until(function() return hear(CHECK) == "1" end, 180, "the host's post-load check")
        local kept = tonumber((hear(IDS) or ""):match("^%d+,(%d+)$"))
        local verdict = held_by_actor(kept) and "ok" or "the kept bandage is not held"
        t.check(verdict == "ok", "the save's bandage is kept", verdict)
        players:SetPeerVar(STEP, stamped(verdict))
        t.wait(3)
    end,
}
