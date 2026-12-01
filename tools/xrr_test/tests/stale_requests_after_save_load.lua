-- Host + peer: a host save load drops every message the peer sent from the world it discards.
-- The host saves with a box beside it and no TID task, then loads that save. On the peer, inside
-- the handling of the DETACH LOAD_LEVEL (after the host began the discard), a wrap of
-- xrr_release_level_shadows sends a quest accept for TID, a despawn request for the box, a
-- PLAYER_EQUIPPED naming itself and one naming a bogus netid. In the loaded world the host must
-- run none of them: no TID task, the box still there, no handler reached. A quest accept the peer
-- sends behind its CLIENT_READY for the loaded world is applied.
local TID   = "simulation_task_1"
local GIVER = "bar_dolg_general_petrenko_stalker"
local IDS   = "xrr_t_srs_ids"     -- host -> peer, in the save: "<run>:<box>,<giver>"
local PHASE = "xrr_t_srs_phase"   -- host -> peer, in the save: "<run>:saved"
local STEP  = "xrr_t_srs_step"    -- peer -> host: "<run>:armed", then "<run>:sent"
local CHECK = "xrr_t_srs_check"   -- host -> peer: "<run>:1" = send the live accept
local KEYS  = { IDS, PHASE, STEP, CHECK }
local SAVE  = "xrr_t_stale_requests"

local LOADING  = "stale_requests_after_save_load: loading"          -- host log
local STALE    = "stale_requests_after_save_load: stale messages sent"   -- peer log
local CUT_END  = " CLIENT_READY for the loaded world"
local ACCEPTED = "[xrRazom][Quest] QUEST_ACCEPT task=" .. TID
local REFUSED  = "PLAYER_EQUIPPED refused: names"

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

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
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

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i), players:GetPeerNetidAt(i)
        end
    end
end

local function parse_ids(value)
    local box, giver = (value or ""):match("^(%d+),(%d+)$")
    return tonumber(box), tonumber(giver)
end

local function drop_task(tm)
    if tm.task_info[TID] then tm:set_task_cancelled(TID) end
    save_var(db.actor, TID .. "_fetch", nil)
    save_var(db.actor, TID .. "_fetch_count", nil)
end

-- The fetch pick keeps the given task open: nobody holds 99 of it.
local function send_accept(giver)
    XrrAlife():SendQuestAcceptFetch(TID, giver, "af_fire", 99)
end

return {
    save         = "test_place",
    timeout      = 500,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local tm = task_manager.get_task_manager()
        local nick, avatar, netid
        t.wait_until(function()
            nick, avatar, netid = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, stamped(value)) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if hear(PHASE) ~= "saved" then
            drop_task(tm)
            local giver = get_story_object_id(GIVER)
            if not giver then t.fail("no " .. GIVER .. " in this save") end
            local pos = db.actor:position()
            local box_se = alife_create("inventory_box", vector():set(pos.x + 1.5, pos.y, pos.z),
                                        db.actor:level_vertex_id(), db.actor:game_vertex_id())
            if not box_se then t.fail("box not created") end
            t.wait_until(function() return level.object_by_id(box_se.id) end, 30, "the box online")
            say(IDS, box_se.id .. "," .. giver)
            say(PHASE, "saved")
            t.wait(5)
            t.cmd("save " .. SAVE)
            t.wait(3)
            t.wait_until(function() return hear(STEP) == "armed" end, 60, "the peer's wrap")
            t.log(LOADING)
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        local box, giver = parse_ids(hear(IDS))
        t.defer(function()
            if box and alife_object(box) and alife_object(box):section_name() == "inventory_box" then alife_release_id(box) end
            drop_task(tm)
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
        end)
        if not box then t.fail("the save's ids did not come back: " .. tostring(hear(IDS))) end
        t.wait(5)   -- past the peer's join

        local lines = log_lines(t)
        local mark  = last_index(lines, LOADING)
        local ready = mark and first_after(lines, mark, "peer " .. netid .. CUT_END)
        if not ready then t.fail("no load marker or no line for the discard's end") end
        local dropped = tonumber(lines[ready]:match("(%d+) reports from the discarded timeline")) or 0
        -- Stream samples are dropped uncounted, so nothing the peer sends by itself stands in for
        -- one of the four, unless one of its periodic reports falls into the DETACH's latency.
        t.check(dropped >= 4, "the discard counted the four stale messages", dropped .. " dropped")
        t.check(count_between(lines, mark, ready, ACCEPTED) == 0, "the stale quest accept reached no handler")
        t.check(tm.task_info[TID] == nil, "the loaded world has no " .. TID .. " task")
        local se = alife_object(box)
        t.check(se ~= nil and se:section_name() == "inventory_box", "the box the stale despawn named is still there")
        t.check(count_between(lines, mark, ready, REFUSED) == 0, "the stale PLAYER_EQUIPPED reached no handler")

        local live_from = #lines
        say(CHECK, "1")
        t.wait_until(function() return hear(STEP) == "sent" end, 90, "the peer's live accept")
        t.wait_until(function() return tm.task_info[TID] ~= nil end, 30, "the live accept's task on the host")
        t.check(count_between(log_lines(t), live_from, nil, ACCEPTED) == 1, "the live accept was handled once")
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end

        -- Not PHASE, which the host may set before this body first runs.
        if not last_index(log_lines(t), STALE) then
            local box, giver
            t.wait_until(function()
                box, giver = parse_ids(hear(IDS))
                return box and level.object_by_id(box)
            end, 120, "the box")
            local own = XrrNet():GetMySNETID()
            local release_shadows = _G.xrr_release_level_shadows
            _G.xrr_release_level_shadows = function(...)
                send_accept(giver)
                XrrAlife():RequestEntityDespawn(box)
                t.cmd("xrr_test_forge_sender PLAYER_EQUIPPED " .. own)
                t.cmd("xrr_test_forge_sender PLAYER_EQUIPPED")
                t.log(STALE)
                return release_shadows(...)
            end
            players:SetPeerVar(STEP, stamped("armed"))
            t.wait(1e6)   -- the host loads; this VM dies with the DETACH
        end

        t.wait_until(function() return hear(CHECK) == "1" end, 180, "the host's post-load check")
        local _, giver = parse_ids(hear(IDS))
        send_accept(giver)
        players:SetPeerVar(STEP, stamped("sent"))
        t.wait(3)
    end,
}
