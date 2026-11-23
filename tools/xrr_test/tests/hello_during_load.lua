-- Host + peer, alone in its world: a rejoining peer's HELLO, held by xrr_test_hold_hello.
--   drop  the peer cancels its first held join: the host drops it, registers nobody
--   load  the host loads another level's save over the second one and lifts the hold
--         after the load command, so only the save-load gate holds it past the teardown;
--         it is answered from the loaded world, with no collision on the peer
-- Each role tells its entries apart by its own marker lines: the log is per launch.
local STAGE = "xrr_t_hdl_stage"   -- host -> peer: "leave"
local FIXTURES = { "test_place", "29" }
local CANCEL_AFTER_MS = 10000

local LOADING = "[xrr_test][host] hello_during_load: loading "
local LEAVING = "hello_during_load: leaving from "
local CANCELLED = "hello_during_load: cancelling the held join"

local HOLD_ON  = "[xrRazom][test] HELLO hold on"
local HELD     = "[xrRazom] HELLO held: conn="
local RELEASED = "[xrRazom] HELLO released: conn="
local ACCEPTED = "[xrRazom] HELLO accepted: peer_id="
local WORLD_CREATE = "[xrRazom] Sent WORLD_CREATE"
local REDIRECT     = "but host is on"
local NO_PEERS_LOAD = "[xrRazom] on_host_save_load: no peers"
local LIVE_HERE     = "[xrRazom] set_game_loaded(true)"
local COLLISION     = "id collision, releasing"
local PEER_LIVE     = "-> Live (world ready)"

local function obj(id) return id and level.object_by_id(id) end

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

local function has_all(line, needles)
    for _, needle in ipairs(needles) do
        if not line:find(needle, 1, true) then return false end
    end
    return true
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function first_after(lines, from, ...)
    local needles = { ... }
    for i = (from or 0) + 1, #lines do
        if has_all(lines[i], needles) then return i end
    end
end

-- Lines in (from, to], to defaulting to the end.
local function count_between(lines, from, to, ...)
    local needles, count = { ... }, 0
    for i = (from or 0) + 1, to or #lines do
        if has_all(lines[i], needles) then count = count + 1 end
    end
    return count
end

local function wait_logged(t, from, sec, what, ...)
    local needles = { ... }
    local lines, at
    t.wait_until(function()
        lines = log_lines(t)
        at = first_after(lines, from, unpack(needles))
        return at ~= nil
    end, sec, what)
    return at, lines
end

local function guest()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

-- A fixture save on another level than the one the host stands on.
local function other_level_save()
    for _, save in ipairs(FIXTURES) do
        if valid_saved_game(save) then
            local level_name = CSavedGameWrapper(save):level_name()
            if level_name ~= "" and level_name ~= level.name() then return save, level_name end
        end
    end
end

-- The first held HELLO after `from`: its connection id and line.
local function held_conn(t, from, what)
    local at, lines = wait_logged(t, from, 180, what, HELD, "test hold")
    return lines[at]:match("HELLO held: conn=(%d+)"), at
end

-- Host

local function host_hold_and_load(t, players, nick)
    local save, target = other_level_save()
    if not save then t.fail("no fixture save on another level than " .. level.name()) end

    local mark = #log_lines(t)
    t.cmd("xrr_test_hold_hello 1")
    wait_logged(t, mark, 5, "the HELLO hold (is the hook registered?)", HOLD_ON)
    players:SetPeerVarOf(nick, STAGE, "leave")
    t.wait_until(function() return players:GetPeerCount() == 0 end, 90, "the peer to leave")
    -- Stored, not pushed: the rejoin's restore push must not carry it.
    players:SetPeerVarOf(nick, STAGE, "")

    -- drop
    local first, first_at = held_conn(t, mark, "the first rejoin's HELLO held")
    local lines = log_lines(t)
    t.check(count_between(lines, mark, first_at, "Host accepted incoming conn=" .. first .. ":") == 1,
            "drop: the transport accepted the held connection")
    local dropped_at
    dropped_at, lines = wait_logged(t, first_at, 60, "the held HELLO dropped",
                                    RELEASED .. first .. " ", "dropped, the connection closed")
    t.check(count_between(lines, first_at, nil, "Peer disconnected: conn=" .. first .. " (unregistered)") == 1,
            "drop: the closed connection drained as unregistered")
    t.check(count_between(lines, first_at, nil, RELEASED .. first .. " ", "world is live") == 0,
            "drop: the dropped HELLO was never answered")
    t.check(players:GetPeerCount() == 0 and XrrPeerCount == 0, "drop: no player registered for it",
            players:GetPeerCount() .. " / " .. tostring(XrrPeerCount))

    -- load
    local second = held_conn(t, dropped_at, "the second rejoin's HELLO held")
    lines = log_lines(t)
    t.check(count_between(lines, mark, nil, ACCEPTED) == 0, "nothing accepted while held")
    t.check(count_between(lines, mark, nil, WORLD_CREATE) == 0, "no world served while held")
    t.check(players:GetPeerCount() == 0, "still nobody registered before the load", players:GetPeerCount())
    t.log(string.format("hello_during_load: loading %s (%s) from %s conn=%s", save, target, level.name(), second))
    -- Same tick, no yield: the gate runs in the next ClientReceive, ahead of the
    -- next net tick, so the hold is off only once the load has committed.
    t.cmd("load " .. save)
    t.cmd("xrr_test_hold_hello 0")
    t.wait(60)   -- this VM dies with the load
    t.fail("the load of " .. save .. " never started")
end

local function host_after_load(t, players, nick, netid, lines, loading)
    local target, old, conn = lines[loading]:match("loading %S+ %((%S+)%) from (%S+) conn=(%d+)")
    if not conn then t.fail("unreadable marker: " .. lines[loading]) end
    t.check(level.name() == target and level.name() ~= old, "host on the loaded level",
            level.name() .. " (loaded " .. tostring(target) .. ", left " .. tostring(old) .. ")")

    local gated = first_after(lines, loading, NO_PEERS_LOAD)
    local live_here = first_after(lines, loading, LIVE_HERE)
    local released = first_after(lines, loading, RELEASED .. conn .. " ", "world is live")
    t.check(gated ~= nil, "the load passed the gate with no peer registered")
    t.check(released ~= nil and live_here ~= nil and live_here < released,
            "the held HELLO was answered only once the loaded world was live",
            string.format("released=%s live=%s", tostring(released), tostring(live_here)))
    t.check(count_between(lines, loading, nil, ACCEPTED, " nick=" .. nick .. " ") == 1,
            "one HELLO accepted for the peer after the load")
    t.check(count_between(lines, loading, nil, WORLD_CREATE, "level=" .. old .. " faction=") == 0,
            "no WORLD_CREATE for the discarded level")
    t.check(count_between(lines, loading, nil, WORLD_CREATE, "level=" .. target .. " faction=") >= 1,
            "WORLD_CREATE served from the loaded level")
    t.check(count_between(lines, loading, nil, REDIRECT) == 0, "no CLIENT_READY redirect")

    t.wait_until(function()
        return first_after(log_lines(t), loading, "HOST: peer " .. netid .. " is live") ~= nil
    end, 90, "the peer's PEER_LIVE on the loaded level")
    local entries = 0
    for i = 1, players:GetPeerCount() do
        if players:GetPeerNicknameAt(i) == nick then entries = entries + 1 end
    end
    t.check(entries == 1, "the peer once in the roster", entries .. " entries")
end

-- Peer

-- The runner's menu tick reconnects; this cancels that first connection once it has
-- sat unanswered, as the connecting dialog's cancel does.
local function cancel_first_held_join(t)
    local cls = ui_main_menu.main_menu
    local update = cls.Update
    local connected_at, cancelled
    cls.Update = function(self, ...)
        update(self, ...)
        if cancelled or level.present() then return end
        if not XrrNet():IsConnected() then connected_at = nil return end
        connected_at = connected_at or time_continual()
        if time_continual() - connected_at < CANCEL_AFTER_MS then return end
        cancelled = true
        cls.Update = update
        t.log("hello_during_load: cancelling the held join")
        XrrNet():EndSession()
    end
    return function() if not cancelled then cls.Update = update end end
end

local function peer_after_rejoin(t, lines, leaving)
    local old = lines[leaving]:match("leaving from (%S+)")
    t.wait(5)   -- late world-sync collisions land in the log
    lines = log_lines(t)
    t.check(first_after(lines, leaving, CANCELLED) ~= nil, "drop: the first held join was cancelled")
    t.check(XrrNet():IsConnected() and XrrSessionActive == true and XrrHosting == false, "a client session")
    t.check(count_between(lines, leaving, nil, PEER_LIVE) >= 1, "the rejoin reached Live")

    local first_load = first_after(lines, leaving, "[xrRazom] LOAD_LEVEL | target=")
    local target = first_load and lines[first_load]:match("target=(%S+)")
    t.check(target == level.name(), "the first LOAD_LEVEL after the rejoin targets this level",
            tostring(target) .. " vs " .. level.name())
    t.check(level.name() ~= old, "the peer left the discarded level behind", level.name())
    local collisions = count_between(lines, leaving, nil, COLLISION)
    t.check(collisions == 0, "no id collision since the rejoin", collisions .. " lines")

    local players = XrrPlayers()
    local online = players:GetPeerCount() > 0
    for i = 1, players:GetPeerCount() do
        if not obj(players:GetPeerLocalIdAt(i)) then online = false end
    end
    t.check(online, "the host's avatar is online in this world", players:GetPeerCount() .. " roster entries")
end

return {
    save         = "29",
    timeout      = 400,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        t.defer(function()
            t.cmd("xrr_test_hold_hello 0")
            for i = 1, players:GetPeerCount() do players:SetPeerVarOf(players:GetPeerNicknameAt(i), STAGE, "") end
        end)
        local nick, netid, avatar
        t.wait_until(function()
            nick, netid, avatar = guest()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")
        local lines = log_lines(t)
        local loading = last_index(lines, LOADING)
        if loading then return host_after_load(t, players, nick, netid, lines, loading) end
        host_hold_and_load(t, players, nick)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local leaving = last_index(lines, LEAVING)
        if leaving then return peer_after_rejoin(t, lines, leaving) end

        t.wait_until(function() return players:GetPeerVar(STAGE) == "leave" end, 120, "the host's go to leave")
        t.defer(cancel_first_held_join(t))
        t.log("hello_during_load: leaving from " .. level.name())
        XrrNet():EndSession()
        t.cmd("disconnect")
        t.wait(1e6)   -- this VM lives on at the menu; the join's world starts a new one
    end,
}
