-- Host + peer: the host loads a save with no record for the peer, which gets SESSION_RESET.
-- The host unregisters it there, in the world being left, not at its link's close, which lands
-- in the loaded world: "Peer disconnected" and the lease free precede "Loading objects...".
-- The peer then rejoins with a new character. Run alone with -Test, so the whole host log is this
-- launch's: it must hold no lease line "already taken AT ALIFE LOAD". After the load's mark the
-- reset peer's in-flight messages must not be logged as from a sender with no record, nor the peer
-- be served a save-load WORLD_CREATE.
local SAVE    = "29"
local LOADING = "save_load_resets_peer: loading " .. SAVE .. " to reset peer "   -- host log, then the netid
local WAITING = "save_load_resets_peer: waiting for the reset"                      -- peer log
local STEP    = "xrr_t_slr_step"   -- peer -> host: "waiting"; the loaded save drops the record holding it
local LOST_LEASE = "[xrRazom][idspace] lease id "   -- the [possess] gear-id lines of the same text are the fixture's

local function obj(id) return id and level.object_by_id(id) end

-- The roster calls are 1-based.
local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i), players:GetPeerNetidAt(i)
        end
    end
end

-- flush() only asks the logger thread; the wait lets it write before the read. The
-- file is named for the Windows user at startup; user_name() can change later.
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

local function first_after(lines, from, needle, also)
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and (not also or lines[i]:find(also, 1, true)) then return i end
    end
end

local function count_between(lines, from, to, needle, also)
    local count = 0
    for i = from + 1, (to or #lines + 1) - 1 do
        if lines[i]:find(needle, 1, true) and (not also or lines[i]:find(also, 1, true)) then count = count + 1 end
    end
    return count
end

local function read_sidecar(save)
    local file = io.open(getFS():update_path("$game_saves$", "") .. save .. ".xrr_peers", "rb")
    if not file then return nil end
    local data = file:read("*a")
    file:close()
    return data
end

local function host_load(t, nick, netid)
    local sidecar = read_sidecar(SAVE)
    if sidecar and sidecar:find(nick, 1, true) then
        t.fail(SAVE .. ".xrr_peers holds a record for '" .. nick .. "': the peer would be detached, not reset")
    end
    t.log(LOADING .. netid)
    for _ = 1, 3 do
        t.cmd("load " .. SAVE)
        t.wait(5)   -- this VM dies with the load
    end
    t.fail("the load of " .. SAVE .. " never started")
end

local function host_checks(t, lines, from)
    local netid = lines[from]:match("reset peer (%d+)")
    if not netid then t.fail("no netid in the load marker") end
    local of_peer = "of peer " .. netid

    local reset_at  = first_after(lines, from, "SESSION_RESET (no data) sent to '", "(netid=" .. netid .. ")")
    local gone_at   = first_after(lines, from, "[xrRazom] Peer disconnected: netid=" .. netid)
    local freed_at  = first_after(lines, from, "[xrRazom][idspace] lease: freed ", of_peer)
    -- The first of the prefetch's and the a-life registry's (logged "* [time]  Loading objects...").
    local load_at   = first_after(lines, from, "Loading objects...")
    local rejoin_at = first_after(lines, from, "HELLO accepted: peer_id=" .. netid)

    t.check(reset_at ~= nil, "the host sent the peer SESSION_RESET (no data)")
    t.check(load_at ~= nil, "the load's objects are in the log")
    t.check(gone_at ~= nil and load_at ~= nil and gone_at < load_at,
            "the reset peer was unregistered before the load's objects",
            string.format("disconnect line %s, Loading objects line %s", tostring(gone_at), tostring(load_at)))
    t.check(reset_at ~= nil and gone_at ~= nil and reset_at < gone_at, "the unregister follows the reset")
    t.check(freed_at ~= nil and load_at ~= nil and freed_at < load_at,
            "its lease was freed before the load's objects",
            string.format("freed line %s, Loading objects line %s", tostring(freed_at), tostring(load_at)))
    local lost = count_between(lines, 0, nil, LOST_LEASE, "already taken AT ALIFE LOAD")
    t.check(lost == 0, "no leased id lost at an alife load in this launch", lost .. " lines")
    local unknown = count_between(lines, from, nil, "dropped: sender has no player record")
    t.check(unknown == 0, "no message from the reset peer logged as from an unknown sender", unknown .. " lines")
    local served = count_between(lines, from, nil, "save-load notify: WORLD_CREATE sent to '", "(netid=" .. netid .. ")")
    t.check(served == 0, "the reset peer is not served the loaded world", served .. " lines")
    t.log(string.format("lease re-reserve lines in the load: %d; unregistered drains after it: %d",
                        count_between(lines, from, rejoin_at, "[xrRazom][idspace] lease: re-reserved"),
                        count_between(lines, from, rejoin_at, "(unregistered)")))
end

return {
    save         = SAVE,
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local nick, avatar, netid
        t.wait_until(function()
            nick, avatar, netid = peer_slot()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")

        local lines = log_lines(t)
        local from = last_index(lines, LOADING)
        if from then return host_checks(t, lines, from) end
        -- Not before: a reset ahead of the peer's marker would send its next entry back here.
        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, STEP) == "waiting" end, 120,
                     "the peer to wait for the reset")
        host_load(t, nick, netid)
    end,

    peer = function(t)
        local lines = log_lines(t)
        local from = last_index(lines, WAITING)
        if from then
            t.check(first_after(lines, from, "SESSION_RESET received", "reason=1") ~= nil,
                    "peer: the host's load reset this session")
            return
        end
        XrrNet():ClearPendingError()
        t.log(WAITING)
        XrrPlayers():SetPeerVar(STEP, "waiting")
        -- Every tick, never inside t.wait: the level unloads a frame or two after the reset.
        t.wait_until(function() return XrrNet():PendingError() ~= "" end, 120, "the host's SESSION_RESET")
        t.wait(1e6)   -- the reset disconnects this world; the runner reconnects from the menu
    end,
}
