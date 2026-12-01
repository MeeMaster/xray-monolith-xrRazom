-- Host + peer, save "test_place" (Zaton) -> Jupiter: the peer ends its own session as the host
-- starts a load, first a save load of a save that knows the peer, then a level change. After each,
-- the host must hold exactly that peer once more, live, through its rejoin. Known gap: the
-- leaver stays registered until the loaded world's first frame; only the end state is asserted,
-- and which side of the host's load the drop landed is logged, not checked.
-- The level change hands off through the peer: it arms a stub of xrr_change_level, acknowledges,
-- and the host's LOAD_LEVEL reaching the stub is its cue to leave. The save load's DETACH calls no
-- such hook, so that half leaves on the host's var, which the DETACH follows on the wire.
local SAVE       = "xrr_t_pdhl"
local DEST_LEVEL = "jupiter"
local DEST_SMART = "jup_b1"

local LEAVE = "xrr_t_pdhl_leave"   -- host -> peer: "<run>:load" / "<run>:change" / "<run>:done"
local ARMED = "xrr_t_pdhl_armed"   -- peer -> host: "<run>:change" once the stub is in

local LOADING  = "[xrr_test][host] peer_drops_during_host_load: loading " .. SAVE .. " as the peer leaves"
local CHANGING = "[xrr_test][host] peer_drops_during_host_load: changing level as the peer leaves"
local LEFT     = "[xrr_test][peer] peer_drops_during_host_load: leaving at "
local DRAIN    = "[xrRazom] Peer disconnected: netid="
local RAISED   = "[xrRazom] set_game_loaded(true)  was=false"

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

local function guests()
    local players = XrrPlayers()
    local out = {}
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            out[#out + 1] = { nick = players:GetPeerNicknameAt(i), netid = players:GetPeerNetidAt(i) }
        end
    end
    return out
end

-- The end state after a drop at `mark`: the leaver unregistered, then one peer live again.
local function rejoined(t, label, mark)
    local drained
    t.wait_until(function() drained = first_after(log_lines(t), mark, DRAIN); return drained ~= nil end,
                 180, label .. ": the dropped peer unregistered")
    local guest
    t.wait_until(function()
        local lines = log_lines(t)
        for _, candidate in ipairs(guests()) do
            if first_after(lines, drained, "HOST: peer " .. candidate.netid .. " is live") then guest = candidate end
        end
        return guest ~= nil
    end, 240, label .. ": the rejoined peer live")
    local raised = first_after(log_lines(t), mark, RAISED)
    t.log(string.format("peer_drops_during_host_load: %s: the drop drained at line %d, %s the loaded world's first frame (line %s)",
                        label, drained, (raised and drained < raised) and "before" or "after", tostring(raised)))
    t.check(#guests() == 1, label .. ": one peer once it is live, no stale entry", #guests() .. " peers")
    return guest
end

return {
    save         = "test_place",
    timeout      = 400,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local loading, changing = last_index(lines, LOADING), last_index(lines, CHANGING)
        local nick
        t.defer(function()
            if nick then
                players:SetPeerVarOf(nick, LEAVE, "")
                players:SetPeerVarOf(nick, ARMED, "")
            end
        end)

        if not loading then
            local guest = guests()[1]
            if not guest then t.fail("no peer") end
            nick = guest.nick
            local entered = last_index(lines, RAISED)
            t.wait_until(function() return first_after(log_lines(t), entered, "HOST: peer " .. guest.netid .. " is live") ~= nil end,
                         120, "the peer's PEER_LIVE")
            t.cmd("save " .. SAVE)
            t.wait(2)
            t.check(valid_saved_game(SAVE), "the save exists", SAVE)
            players:SetPeerVarOf(nick, LEAVE, stamped("load"))
            t.log("peer_drops_during_host_load: loading " .. SAVE .. " as the peer leaves")
            for _ = 1, 3 do
                t.cmd("load " .. SAVE)
                t.wait(5)   -- this VM dies with the load
            end
            t.fail("the load of " .. SAVE .. " never started")
        end

        if not changing then
            local guest = rejoined(t, "save load", loading)
            nick = guest.nick
            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local se = target and alife_object(target.id)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            players:SetPeerVarOf(nick, LEAVE, stamped("change"))
            t.wait_until(function() return players:GetPeerVarOf(nick, ARMED) == stamped("change") end, 60,
                         "the peer armed to leave at the LOAD_LEVEL")
            t.log("peer_drops_during_host_load: changing level as the peer leaves")
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        local guest = rejoined(t, "level change", changing)
        nick = guest.nick
        players:SetPeerVarOf(nick, LEAVE, stamped("done"))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local phase
        t.wait_until(function()
            phase = unstamp(players:GetPeerVar(LEAVE))
            return phase == "done" or ((phase == "load" or phase == "change") and not last_index(lines, LEFT .. phase))
        end, 300, "the host's next load")
        if phase == "done" then
            t.check(XrrNet():IsConnected() and XrrNet():IsGameLoaded(), "connected and live at the end")
            return
        end
        if phase == "change" then
            -- Refused, so this world lives on one more tick; the session ends here, outside the dispatch.
            local change_level = _G.xrr_change_level
            local reached = false
            _G.xrr_change_level = function()
                _G.xrr_change_level = change_level
                reached = true
                return false
            end
            t.defer(function() _G.xrr_change_level = change_level end)
            players:SetPeerVar(ARMED, stamped("change"))
            t.wait_until(function() return reached end, 120, "the host's LOAD_LEVEL")
        end
        t.log("peer_drops_during_host_load: leaving at " .. phase)
        XrrNet():EndSession()
        t.cmd("disconnect")
        t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
    end,
}
