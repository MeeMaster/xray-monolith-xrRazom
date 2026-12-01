-- Host + peer: the peer's pstor report waits for the join. The host gives a task and puts a
-- field of its own in the task's pstor table; the peer adds an own field to that table and an
-- own plain key. The peer rejoins with its CLIENT_READY held on the host, so the task bulk lands
-- well after the peer's first update. No report may run in that window: one would delete the
-- own task key on the host and, after the bulk, send the host's field back as the peer's own.
-- Judged from both logs and from the peer's record in the host's sidecar, before and after.
local TID        = "simulation_task_1"
local GIVER      = "bar_dolg_general_petrenko_stalker"
local HOST_FIELD = "xrr_t_pfr_host"    -- host-owned field in pstor[TID]
local OWN_FIELD  = "xrr_t_pfr_own"     -- the peer's own field in pstor[TID]
local PLAIN      = "xrr_t_pfr_plain"   -- the peer's own non-task key
local PHASE = "xrr_t_pfr_phase"        -- host -> peer: own / leave / rejoin / clean
local STEP  = "xrr_t_pfr_step"         -- peer -> host: "own" once both writes are made
local DONE  = "xrr_t_pfr_done"         -- peer -> host: "ok" or what failed
local KEYS  = { PHASE, STEP, DONE }
local SAVE_BEFORE = "xrr_test_pfr_before"
local SAVE_AFTER  = "xrr_test_pfr_after"
-- The cap is a backstop; the host releases the hold itself after HOLD_SEC.
local HOLD_FRAMES = 20000
local HOLD_SEC    = 15

local HOLD_ON  = "[xrRazom][test] CLIENT_READY hold on"
local HELD     = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF = "[xrRazom][test] CLIENT_READY hold off"

local function obj(id) return id and level.object_by_id(id) end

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

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function last_before(lines, before, needle)
    for i = (before or #lines + 1) - 1, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function read_sidecar(save)
    local file = io.open(getFS():update_path("$game_saves$", "") .. save .. ".xrr_peers", "rb")
    if not file then return nil end
    local data = file:read("*a")
    file:close()
    return data
end

-- The roster calls are 1-based.
local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function task_table()
    local value = load_var(db.actor, TID)
    return type(value) == "table" and value or {}
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 90, "the peer's avatar")
        local tm = task_manager.get_task_manager()
        t.defer(function()
            t.cmd("xrr_test_hold_client_ready 0")
            if tm.task_info[TID] then tm:set_task_cancelled(TID) end
            save_var(db.actor, TID, nil)
            save_var(db.actor, TID .. "_fetch", nil)
            save_var(db.actor, TID .. "_fetch_count", nil)
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
        end)
        players:SetPeerVarOf(nick, PHASE, "")
        players:SetPeerVarOf(nick, STEP, "")
        players:SetPeerVarOf(nick, DONE, "")

        -- What the task's job setup stores: an item nobody holds 99 of keeps it open.
        save_var(db.actor, TID .. "_fetch", "af_fire")
        save_var(db.actor, TID .. "_fetch_count", 99)
        local giver = get_story_object_id(GIVER)
        if not giver then t.fail("no " .. GIVER .. " in this save") end
        tm:give_task(TID, giver)
        t.wait_until(function() return tm.task_info[TID] ~= nil end, 10, "the task given on the host")
        -- After the give, so its setup cannot replace the table.
        local value = task_table()
        value[HOST_FIELD] = "h"
        save_var(db.actor, TID, value)

        players:SetPeerVarOf(nick, PHASE, "own")
        t.wait_until(function() return players:GetPeerVarOf(nick, STEP) == "own" end, 90, "the peer's own writes")
        t.wait(12)   -- past the peer's 5 s pstor report period
        t.cmd("save " .. SAVE_BEFORE)
        local before = read_sidecar(SAVE_BEFORE) or ""
        local stored_own   = t.check(before:find(OWN_FIELD, 1, true) ~= nil, "before: the record holds the own task field")
        local stored_plain = t.check(before:find(PLAIN, 1, true) ~= nil, "before: the record holds the own plain key")
        local clean        = t.check(before:find(HOST_FIELD, 1, true) == nil, "before: the record lacks the host's field")
        if not (stored_own and stored_plain and clean) then t.fail("precondition not met: " .. SAVE_BEFORE .. ".xrr_peers") end

        local mark = #log_lines(t)
        t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
        t.wait_until(function() return first_after(log_lines(t), mark, HOLD_ON) ~= nil end, 10, "the CLIENT_READY hold")
        players:SetPeerVarOf(nick, PHASE, "leave")
        t.wait_until(function() return players:GetPeerCount() == 0 end, 90, "the peer to leave")
        -- Before anything else: a fast rejoin must not read "leave" again.
        players:SetPeerVarOf(nick, PHASE, "rejoin")

        local held
        t.wait_until(function()
            held = first_after(log_lines(t), mark, HELD)
            return held ~= nil
        end, 300, "the rejoin's CLIENT_READY held")
        t.wait(HOLD_SEC)
        t.cmd("xrr_test_hold_client_ready 0")

        t.wait_until(function() return players:GetPeerVarOf(nick, DONE) ~= "" end, 240, "the peer's verdict")
        t.check(players:GetPeerVarOf(nick, DONE) == "ok", "peer: no report before the join, its keys restored",
                players:GetPeerVarOf(nick, DONE))

        local lines = log_lines(t)
        -- Two needles: the line's arrow is not ASCII.
        local restore
        for i = mark + 1, #lines do
            if lines[i]:find("[xrRazom][PeerPstor] restore ", 1, true) and lines[i]:find(" " .. nick .. ": ", 1, true) then
                restore = i
                break
            end
        end
        local released = first_after(lines, held, HOLD_OFF)
        t.check(restore ~= nil and restore < held, "the rejoin's restore went out before the held CLIENT_READY",
                string.format("restore=%s held=%s", tostring(restore), tostring(held)))
        -- The stored line names the PeerDb record, whose nickname case varies between runs.
        local stored_needle = ("[xrRazom][PeerPstor] " .. nick .. ": stored "):lower()
        local stored
        if restore and released then
            for i = restore + 1, #lines do
                if lines[i]:lower():find(stored_needle, 1, true) then stored = i break end
            end
        end
        t.check(restore and released and not (stored and stored < released),
                "host: no pstor report stored while the bulk was held",
                stored and lines[stored] or string.format("restore=%s released=%s", tostring(restore), tostring(released)))

        t.cmd("save " .. SAVE_AFTER)
        local after = read_sidecar(SAVE_AFTER) or ""
        t.check(after:find(OWN_FIELD, 1, true) ~= nil, "after: the record keeps the own task field")
        t.check(after:find(PLAIN, 1, true) ~= nil, "after: the record keeps the own plain key")
        t.check(after:find(HOST_FIELD, 1, true) == nil, "after: the host's field is not stored as the peer's own")

        players:SetPeerVarOf(nick, PHASE, "clean")
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.wait_until(function()
            local phase = players:GetPeerVar(PHASE)
            return phase == "own" or phase == "rejoin"
        end, 120, "a phase from the host")

        if players:GetPeerVar(PHASE) == "own" then
            t.wait_until(function() return task_manager.get_task_manager().task_info[TID] ~= nil end, 60,
                         "the host's task here")
            local value = task_table()
            value[OWN_FIELD] = "o"
            save_var(db.actor, TID, value)
            save_var(db.actor, PLAIN, "p")
            players:SetPeerVar(STEP, "own")
            t.wait_until(function() return players:GetPeerVar(PHASE) == "leave" end, 120, "the host's leave")
            t.log("leaving so the rejoin's task bulk lands after the first update")
            XrrNet():EndSession()
            t.cmd("disconnect")
            t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
        end

        local all_ok, failed = true, {}
        local function check(cond, what, detail)
            if not cond then all_ok = false; failed[#failed + 1] = what end
            t.check(cond and true or false, what, detail)
        end

        local lines = log_lines(t)
        local replayed = last_before(lines, nil, "[xrRazom] actor-state hold: replayed")
        local snap     = replayed and last_before(lines, replayed, "[xrRazom] SNAPSHOT_END held")
        local restore  = snap and first_after(lines, snap, "[xrRazom][PeerPstor] restore: applied ")
        local loaded   = replayed and first_after(lines, replayed, "[xrRazom] set_game_loaded(true)  was=false")
        check(snap and restore and restore < replayed and loaded,
              "the restore was held and replayed ahead of the first update, and the world went live behind it",
              string.format("held=%s restore=%s replayed=%s live=%s",
                            tostring(snap), tostring(restore), tostring(replayed), tostring(loaded)))
        local applied = restore and tonumber(lines[restore]:match("restore: applied (%d+) keys")) or 0
        check(applied >= 2, "the restore applied the own keys", tostring(applied))

        local joined = replayed and first_after(lines, replayed, "[xrRazom] JOIN_PRE_COMPLETE received")
        check(joined ~= nil, "the task bulk landed after the first update", "JOIN_PRE_COMPLETE inside the hold or missing")
        local early = joined and first_after(lines, replayed, "[xrRazom][PeerPstor] report(")
        check(joined and not (early and early < joined), "no pstor report before the join completed",
              early and lines[early] or "none")

        check(load_var(db.actor, PLAIN) == "p", "the own plain key is present after the first update",
              tostring(load_var(db.actor, PLAIN)))
        local value = task_table()
        check(value[OWN_FIELD] == "o", "the own task field is restored", tostring(value[OWN_FIELD]))
        check(value[HOST_FIELD] == "h", "the host's field arrived with the join", tostring(value[HOST_FIELD]))

        -- Past one report after the bulk, before the host reads its record.
        t.wait(12)
        players:SetPeerVar(DONE, all_ok and "ok" or table.concat(failed, "; "))
        t.wait_until(function() return players:GetPeerVar(PHASE) == "clean" end, 120, "the host's post-rejoin save")
        save_var(db.actor, PLAIN, nil)
        value = task_table()
        value[OWN_FIELD] = nil
        save_var(db.actor, TID, value)
        t.wait(6)   -- the delete reaches the host before this test ends
    end,
}
