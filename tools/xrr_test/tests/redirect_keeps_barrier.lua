-- Host + peer, save "test_place" (Zaton) -> Jupiter: a redirected peer does not open the in-flight
-- barrier with the PEER_LIVE of the world it was redirected from. The peer refuses the host's
-- transition (xrr_change_level stubbed, as refused_change_level.lua does), so it stays on Zaton,
-- Joining on the host. On Jupiter an actor_on_update driver arms the CLIENT_READY hold and sends the
-- peer a LOAD_LEVEL for Zaton, the level it stayed on: a fresh rejoin there, whose CLIENT_READY names
-- the wrong level. It is held, the PEER_LIVE of that Zaton world arrives behind it, and the release
-- replays both: the CLIENT_READY is redirected to Jupiter and the PEER_LIVE dropped. Inside the
-- handling of that redirect the peer sends one more PEER_LIVE, so it meets a peer that is Joining with
-- nothing held; it is dropped too. A host transition tried after it, during the redirected boot, is
-- refused: a stage rule that takes a PEER_LIVE from a Joining peer lets it through. The peer is first
-- live behind its Jupiter CLIENT_READY. Ends on Jupiter. A PEER_LIVE the peer sends by itself between
-- its redirect and the LOAD_LEVEL is not produced here.
local HOME_LEVEL  = "zaton"
local HOME_SMART  = "zat_stalker_base_smart"
local DEST_LEVEL  = "jupiter"
local DEST_SMART  = "jup_b1"
local HOLD_FRAMES = 20000
local BOOT_SEC    = 180   -- a driver wait that spans a peer boot
local STEP_SEC    = 30    -- any other wait of the driver
local REFUSE_SEC  = 15

local ARMED  = "xrr_t_rkb_armed"    -- peer -> host: "<run>:1" once the stub is in
local STAYED = "xrr_t_rkb_stayed"   -- peer -> host: "<run>:1" once it refused the transition

local CHANGING = "redirect_keeps_barrier: changing level, the peer refuses it"
local SENT     = "redirect_keeps_barrier: sending the peer a LOAD_LEVEL for Zaton"
local PROBE    = "redirect_keeps_barrier: transition attempted during the redirected boot"
local STUBBED  = "redirect_keeps_barrier: xrr_change_level stubbed"
local HOLD_ON  = "[xrRazom][test] CLIENT_READY hold on"
local HOLD_OFF = "[xrRazom][test] CLIENT_READY hold off"
local BLOCKED  = "[xrRazom] transition blocked"

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist in a save's sidecar: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local function stamped(value) return RUN .. ":" .. value end

local function read_log()
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    return read_log()
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- Skips the test's own lines: they quote the lines they report.
local function first_after(lines, from, ...)
    local needles = { ... }
    for i = (from or 0) + 1, #lines do
        local all = not lines[i]:find("[xrr_test]", 1, true)
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then all = false break end
        end
        if all then return i end
    end
end

-- The test's own marker lines, which first_after skips.
local function marker_after(lines, from, marker)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(marker, 1, true) then return i end
    end
end

local function count_between(lines, from, to, ...)
    local count, at = 0, from or 0
    while true do
        at = first_after(lines, at, ...)
        if not at or (to and at > to) then return count end
        count = count + 1
    end
end

local function smart_target(name)
    local smart = SIMBOARD.smarts_by_names[name]
    return smart and alife_object(smart.id)
end

local function change_level_to(se)
    ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
end

local function peer_nick_and_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

-- The second dropped PEER_LIVE after the redirect: the first is the replayed one.
local function extra_drop(lines, redirect, netid)
    local dropped = "HOST: PEER_LIVE from peer " .. netid .. " dropped"
    local replayed = first_after(lines, redirect, dropped)
    return replayed and first_after(lines, replayed, dropped)
end

local function redirect_needles(nick)
    return "CLIENT_READY from '" .. nick .. "' on level '" .. HOME_LEVEL .. "' but host is on '" .. DEST_LEVEL .. "'",
           "redirect #"
end

-- Host, Jupiter: written by drive_window, read by host(t) once the peer is Ready.
local window = {}

local next_poll = 0
local function drive_window()
    if time_global() < next_poll then return end
    next_poll = time_global() + 500
    -- The previous poll's flush has been written by now.
    local lines = read_log()
    flush()
    local now = time_global()
    -- host(t) runs only once the peer's Jupiter avatar exists, so the driver reports for itself.
    local function stop(why)
        window.error = why
        window.done = true
        printf("[xrr_test][host] redirect_keeps_barrier: driver stopped at '%s': %s", window.step, why or "ok")
        exec_console_cmd("xrr_test_hold_client_ready 0")
        UnregisterScriptCallback("actor_on_update", drive_window)
    end
    local function late(what, sec)
        window.step_at = window.step_at or now
        if now - window.step_at > (sec or STEP_SEC) * 1000 then stop(what) end
    end
    local function next_step(name)
        printf("[xrr_test][host] redirect_keeps_barrier: driver step '%s' -> '%s'", window.step, name)
        window.step = name
        window.step_at = now
    end
    window.step = window.step or "stayed"
    local players = XrrPlayers()

    if window.step == "stayed" then
        local changing = last_index(lines, CHANGING)
        if not changing then return late("no transition marker in this launch") end
        window.netid = lines[changing]:match("%(peer (%d+)%)")
        if not window.netid then return stop("the transition marker names no peer") end
        window.nick = players:PeerNickByNetid(window.netid)
        if window.nick == "" or players:GetPeerVarOf(window.nick, STAYED) ~= stamped("1") then
            return late("the peer never reported its refused ChangeLevel")
        end
        exec_console_cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
        window.hold_from = #lines
        return next_step("hold")
    end
    if window.step == "hold" then
        if not first_after(lines, window.hold_from, HOLD_ON) then return late("the CLIENT_READY hold never armed") end
        local se = smart_target(HOME_SMART)
        if not se then return stop("no " .. HOME_SMART .. " smart terrain") end
        printf("[xrr_test][host] %s", SENT)
        players:SendLoadLevel(window.netid, HOME_LEVEL, se.m_level_vertex_id, se.m_game_vertex_id,
                              se.position.x, se.position.y, se.position.z, players:GetPeerFaction(window.nick))
        return next_step("held")
    end
    local sent_at = last_index(lines, SENT)
    if not sent_at then return late("the marker of the sent LOAD_LEVEL never reached the log") end
    if window.step == "held" then
        window.held_at = first_after(lines, sent_at, "[xrRazom][test] CLIENT_READY from peer " .. window.netid .. " held until frame ")
        if not window.held_at then return late("the Zaton CLIENT_READY was never held", BOOT_SEC) end
        return next_step("live")
    end
    if window.step == "live" then
        -- The hold line, or on a tree without it the PEER_LIVE applied at once.
        local live = first_after(lines, window.held_at, "HOST: PEER_LIVE from peer " .. window.netid .. " held behind")
                  or first_after(lines, window.held_at, "HOST: peer " .. window.netid .. " is live")
        if not live then return late("no PEER_LIVE from the Zaton world", BOOT_SEC) end
        exec_console_cmd("xrr_test_hold_client_ready 0")
        return next_step("redirect")
    end
    if window.step == "redirect" then
        local redirect = first_after(lines, window.held_at, redirect_needles(window.nick))
        if not redirect then return late("the replayed CLIENT_READY was not redirected") end
        if first_after(lines, redirect, "[xrRazom][Server] Client ready: id=" .. window.netid .. " ") then
            return stop("the peer was ready on Jupiter before the probe")
        end
        -- On a tree without the drop the PEER_LIVE is applied.
        if not extra_drop(lines, redirect, window.netid)
           and not first_after(lines, redirect, "HOST: peer " .. window.netid .. " is live") then
            return late("the PEER_LIVE sent behind the redirect never arrived")
        end
        local se = smart_target(HOME_SMART)
        if not se then return stop("no " .. HOME_SMART .. " smart terrain") end
        printf("[xrr_test][host] %s", PROBE)
        change_level_to(se)
        return next_step("refused")
    end
    if window.step == "refused" then
        local probe_at = last_index(lines, PROBE)
        if probe_at and first_after(lines, probe_at, BLOCKED) then return stop(nil) end
        if now - window.step_at > REFUSE_SEC * 1000 then stop("no refusal line after the probe") end
    end
end

if (cli_arg("xrr_role") or "host") == "host" and level.present() and level.name() == DEST_LEVEL then
    RegisterScriptCallback("actor_on_update", drive_window)
end

-- Peer, the rejoined Zaton world, where peer(t) never runs. handle_load_level calls
-- xrr_change_level for the redirect while this world still counts as live.
if cli_arg("xrr_role") == "peer" and level.present() and level.name() == HOME_LEVEL
   and last_index(read_log(), STUBBED) then
    local change_level = _G.xrr_change_level
    _G.xrr_change_level = function(...)
        _G.xrr_change_level = change_level
        exec_console_cmd("xrr_test_send_peer_live")
        return change_level(...)
    end
end

return {
    save         = "test_place",
    timeout      = 420,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function() nick, netid = peer_nick_and_netid(); return nick and nick ~= "" end, 120, "the peer")
        t.defer(function() t.cmd("xrr_test_hold_client_ready 0") end)
        t.defer(function()
            players:SetPeerVarOf(nick, ARMED, "")
            players:SetPeerVarOf(nick, STAYED, "")
        end)

        if level.name() == HOME_LEVEL then
            local lines = log_lines(t)
            if last_index(lines, CHANGING) then t.fail("the host left Jupiter: the probe transition went through") end
            -- The barrier counts the peer: a transition before its PEER_LIVE is refused.
            local entered = last_index(lines, "[xrRazom] set_game_loaded(true)")
            t.wait_until(function() return first_after(log_lines(t), entered, "HOST: peer " .. netid .. " is live") ~= nil end,
                         120, "the peer's PEER_LIVE")
            t.wait_until(function() return players:GetPeerVarOf(nick, ARMED) == stamped("1") end, 60, "the peer's stub")
            local se = smart_target(DEST_SMART)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            -- On Jupiter the peer has no avatar, so the driver takes its netid from this line.
            t.log(CHANGING .. " (peer " .. netid .. ")")
            change_level_to(se)
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.wait_until(function() return window.done end, 60, "the window driver")
        t.check(window.error == nil, "the window driver ran to the end", window.error)

        local lines    = log_lines(t)
        local changing = last_index(lines, CHANGING) or 0
        local sent     = marker_after(lines, changing, SENT)
        local held     = window.held_at
        local held_pl  = held and first_after(lines, held, "HOST: PEER_LIVE from peer " .. netid .. " held behind its CLIENT_READY")
        local released = held and first_after(lines, held, HOLD_OFF)
        local redirect = released and first_after(lines, released, redirect_needles(nick))
        local dropped  = redirect and first_after(lines, redirect, "HOST: PEER_LIVE from peer " .. netid .. " dropped")
        local extra    = redirect and extra_drop(lines, redirect, netid)
        local probe    = redirect and marker_after(lines, redirect, PROBE)
        local blocked  = probe and first_after(lines, probe, BLOCKED)
        local ready    = redirect and first_after(lines, redirect, "[xrRazom][Server] Client ready: id=" .. netid .. " ")
        t.check(sent ~= nil and held ~= nil and held > sent, "the Zaton CLIENT_READY was held",
                string.format("sent=%s held=%s", tostring(sent), tostring(held)))
        t.check(held_pl ~= nil, "the Zaton PEER_LIVE was held behind it", tostring(held_pl))
        t.check(redirect ~= nil, "the replayed CLIENT_READY was redirected", tostring(redirect))
        t.check(dropped ~= nil and (not ready or dropped < ready),
                "the replayed Zaton PEER_LIVE was dropped", string.format("dropped=%s ready=%s", tostring(dropped), tostring(ready)))
        t.check(extra ~= nil and probe ~= nil and extra < probe,
                "the PEER_LIVE sent behind the redirect was dropped, ahead of the probe",
                string.format("extra=%s probe=%s", tostring(extra), tostring(probe)))
        t.check(blocked ~= nil and (not ready or blocked < ready),
                "a host transition during the redirected boot was refused",
                string.format("probe=%s blocked=%s ready=%s", tostring(probe), tostring(blocked), tostring(ready)))
        t.check(ready ~= nil, "the redirected Jupiter CLIENT_READY was handled", tostring(ready))
        if ready then
            local live_before = count_between(lines, changing, ready, "HOST: peer " .. netid .. " is live")
            t.check(live_before == 0, "the peer was not live from the transition to its Jupiter CLIENT_READY",
                    live_before .. " 'is live' line(s) before it")
            t.wait_until(function() return first_after(log_lines(t), ready, "HOST: peer " .. netid .. " is live") ~= nil end,
                         60, "the peer's Jupiter PEER_LIVE")
        end
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        if level.name() == HOME_LEVEL and not last_index(lines, STUBBED) then
            local mark = #lines
            local orig = _G.xrr_change_level
            _G.xrr_change_level = function() return false end
            t.defer(function() _G.xrr_change_level = orig end)
            t.log(STUBBED)
            players:SetPeerVar(ARMED, stamped("1"))
            t.wait_until(function()
                return first_after(log_lines(t), mark, "LOAD_LEVEL | ChangeLevel not issued") ~= nil
            end, 180, "the host transition's LOAD_LEVEL to be refused")
            _G.xrr_change_level = orig
            players:SetPeerVar(STAYED, stamped("1"))
            t.wait(1e6)   -- the host's LOAD_LEVEL for Zaton rebuilds this world
        end
        if level.name() == HOME_LEVEL then
            t.wait(1e6)   -- the redirect moves this world to Jupiter
        end
        t.check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        t.wait(3)
    end,
}
