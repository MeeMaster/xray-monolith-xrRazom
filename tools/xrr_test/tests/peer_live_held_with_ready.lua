-- Host + peer, save "test_place" (Zaton) -> Jupiter -> Zaton: a PEER_LIVE that arrives while its
-- CLIENT_READY is held does not open the in-flight barrier. With the CLIENT_READY hold armed the host
-- changes level; on Jupiter the peer's CLIENT_READY is held and its PEER_LIVE arrives behind it. The
-- runner's wait for the avatar blocks host(t), so an actor_on_update driver then tries a host
-- transition, which must be refused, and releases the hold. Once the replay made the peer live, host(t)
-- changes level back to Zaton, which must start. A transition that went through while the hold was up
-- is seen on the Zaton re-entry and fails the test, as does one that was never tried.
local HOME_SMART  = "zat_stalker_base_smart"
local DEST_LEVEL  = "jupiter"
local DEST_SMART  = "jup_b1"
local HOLD_FRAMES = 20000
local HELD_SEC    = 180   -- the host's first Jupiter update to the held CLIENT_READY: the peer's load
local LIVE_SEC    = 60    -- the held CLIENT_READY to the peer's PEER_LIVE
local REFUSE_SEC  = 15

local CHANGING = "peer_live_held_with_ready: changing level with the CLIENT_READY hold armed"
local ATTEMPT  = "peer_live_held_with_ready: transition attempted while the CLIENT_READY is held"
local FINAL    = "peer_live_held_with_ready: transition attempted with the peer live"
local WAITING  = "peer_live_held_with_ready: peer waiting on Zaton"
local HELD     = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF = "[xrRazom][test] CLIENT_READY hold off"
local BLOCKED  = "[xrRazom] transition blocked"
local STARTED  = "[xrRazom] Host level change: broadcast done"

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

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

local function smart_target(name)
    local smart = SIMBOARD.smarts_by_names[name]
    return smart and alife_object(smart.id)
end

local function change_level_to(se)
    ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
end

local function peer_nick()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i) end
    end
end

local function peer_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNetidAt(i) end
    end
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
    local function stop(why)
        window.error = why
        window.done = true
        exec_console_cmd("xrr_test_hold_client_ready 0")
        UnregisterScriptCallback("actor_on_update", drive_window)
    end
    window.started = window.started or time_global()
    local mark = last_index(lines, CHANGING)
    if not mark then
        if time_global() - window.started > 5000 then stop("no transition marker in this launch") end
        return
    end
    if not window.netid then
        for i = mark + 1, #lines do
            window.netid = lines[i]:match("%[xrRazom%]%[test%] CLIENT_READY from peer (%d+) held until frame ")
            if window.netid then window.held_at = i break end
        end
        if not window.netid then
            if time_global() - window.started > HELD_SEC * 1000 then stop("no CLIENT_READY was held") end
            return
        end
        window.held_time = time_global()
        return
    end
    if not window.attempted then
        -- The held hold line, or on a tree without it the PEER_LIVE applied at once.
        local live = first_after(lines, window.held_at, "HOST: PEER_LIVE from peer " .. window.netid .. " held behind")
                  or first_after(lines, window.held_at, "HOST: peer " .. window.netid .. " is live")
        if not live then
            if time_global() - window.held_time > LIVE_SEC * 1000 then stop("no PEER_LIVE behind the held CLIENT_READY") end
            return
        end
        local se = smart_target(HOME_SMART)
        if not se then return stop("no " .. HOME_SMART .. " smart terrain") end
        printf("[xrr_test][host] %s", ATTEMPT)
        window.attempted = time_global()
        change_level_to(se)
        return
    end
    local attempt_at = last_index(lines, ATTEMPT)
    if attempt_at and first_after(lines, attempt_at, BLOCKED) then return stop(nil) end
    if time_global() - window.attempted > REFUSE_SEC * 1000 then stop("no refusal line after the attempt") end
end

local function release_hold_on_return()
    -- A transition the barrier let through left the hold armed: the peer would never get here.
    local lines = read_log()
    local attempt_at = last_index(lines, ATTEMPT)
    if attempt_at and not marker_after(lines, attempt_at, FINAL) then
        exec_console_cmd("xrr_test_hold_client_ready 0")
    end
end

if (cli_arg("xrr_role") or "host") == "host" and level.present() then
    if level.name() == DEST_LEVEL then
        RegisterScriptCallback("actor_on_update", drive_window)
    elseif last_index(read_log(), CHANGING) then
        release_hold_on_return()
    end
end

return {
    save         = "test_place",
    timeout      = 900,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local nick
        t.wait_until(function() nick = peer_nick(); return nick and nick ~= "" end, 120, "the peer's nickname")
        t.defer(function() t.cmd("xrr_test_hold_client_ready 0") end)
        local lines = log_lines(t)
        local mark = last_index(lines, CHANGING)

        if not mark then
            t.check(level.name() == "zaton", "host starts on Zaton", level.name())
            -- The barrier counts the peer: a transition before its PEER_LIVE is refused.
            local netid = peer_netid()
            local entered = last_index(lines, "[xrRazom] set_game_loaded(true)")
            t.wait_until(function() return first_after(log_lines(t), entered, "HOST: peer " .. netid .. " is live") ~= nil end,
                         120, "the peer's PEER_LIVE")
            local before = #log_lines(t)
            t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
            t.wait_until(function() return first_after(log_lines(t), before, "[xrRazom][test] CLIENT_READY hold on") ~= nil end,
                         10, "the CLIENT_READY hold (is the hook registered?)")
            local se = smart_target(DEST_SMART)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            t.log(CHANGING)
            change_level_to(se)
            t.wait(1e6)   -- this VM dies with the load
        end

        if level.name() == DEST_LEVEL then
            t.wait_until(function() return window.done end, 60, "the window driver")
            t.check(window.error == nil, "the window driver ran to the end", window.error)
            lines = log_lines(t)
            local netid = window.netid or "?"
            local held_live = first_after(lines, mark, "HOST: PEER_LIVE from peer " .. netid .. " held behind its CLIENT_READY")
            local attempt   = marker_after(lines, mark, ATTEMPT)
            local blocked   = attempt and first_after(lines, attempt, BLOCKED)
            local released  = blocked and first_after(lines, blocked, HOLD_OFF)
            local ready     = first_after(lines, mark, "[xrRazom][Server] Client ready: id=" .. netid .. " ")
            local live      = first_after(lines, mark, "HOST: peer " .. netid .. " is live")
            t.check(held_live ~= nil and window.held_at ~= nil and held_live > window.held_at,
                    "the PEER_LIVE was held behind the held CLIENT_READY", tostring(held_live))
            t.check(attempt ~= nil and blocked ~= nil and blocked > (held_live or 0),
                    "a host transition tried while both were held was refused",
                    string.format("attempt=%s blocked=%s", tostring(attempt), tostring(blocked)))
            t.check(released ~= nil and ready ~= nil and ready > released,
                    "the CLIENT_READY was processed after the hold was released",
                    string.format("released=%s ready=%s", tostring(released), tostring(ready)))
            t.check(live ~= nil and ready ~= nil and live > ready,
                    "the peer was first live behind its replayed CLIENT_READY",
                    string.format("ready=%s live=%s", tostring(ready), tostring(live)))
            if window.error then t.fail("the window driver gave no verdict: " .. window.error) end

            local se = smart_target(HOME_SMART)
            if not se then t.fail("no " .. HOME_SMART .. " smart terrain") end
            t.log(FINAL)
            change_level_to(se)
            t.wait(1e6)   -- this VM dies with the load
        end

        -- Back on Zaton: through FINAL, or through the attempt the barrier should have refused.
        local attempt = marker_after(lines, mark, ATTEMPT)
        local blocked = attempt and first_after(lines, attempt, BLOCKED)
        local final   = marker_after(lines, mark, FINAL)
        t.check(final ~= nil and blocked ~= nil and blocked < final,
                "the transition tried while the CLIENT_READY was held was refused",
                string.format("attempt=%s blocked=%s final=%s", tostring(attempt), tostring(blocked), tostring(final)))
        t.check(final ~= nil and first_after(lines, final, STARTED) ~= nil,
                "the transition with the peer live started", tostring(final))
        t.check(level.name() == "zaton", "host back on Zaton", level.name())
        t.peers_done()
    end,

    peer = function(t)
        local lines = log_lines(t)
        if level.name() == "zaton" and not last_index(lines, WAITING) then
            t.log(WAITING)
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end
        if level.name() == DEST_LEVEL then
            t.wait(1e6)   -- the host changes level back
        end
        t.check(level.name() == "zaton", "peer back on Zaton", level.name())
        t.wait(3)
    end,
}
