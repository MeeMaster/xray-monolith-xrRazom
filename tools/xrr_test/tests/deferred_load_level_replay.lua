-- Host + peer, save "test_place" (Zaton) -> Jupiter: a LOAD_LEVEL that reaches a peer mid-boot is
-- deferred and replayed once that world is live. The peer refuses the host's transition
-- (xrr_change_level stubbed, as refused_change_level.lua does), so it stays on Zaton, Joining on
-- the host. On Jupiter an actor_on_update driver sends it a LOAD_LEVEL for Pripyat: a cross-level
-- ChangeLevel, a boot that builds nothing. That world's CLIENT_READY names the wrong level, and
-- the host's redirect to Jupiter lands while the boot is still in flight: it must be deferred and
-- replayed after the Pripyat world's first update, and bring the peer to Jupiter. Ends on Jupiter.
-- A redirect slower than the boot's tail is handled live, not deferred: that run fails, unpinned.
local START_LEVEL = "zaton"
local DEST_LEVEL  = "jupiter"
local DEST_SMART  = "jup_b1"
local AWAY_LEVEL  = "pripyat"
local AWAY_SMART  = "pri_a16"

local ARMED  = "xrr_t_dllr_armed"    -- peer -> host: "<run>:1" once the stub is in
local STAYED = "xrr_t_dllr_stayed"   -- peer -> host: "<run>:1" once it refused the transition
local DONE   = "xrr_t_dllr_done"     -- peer -> host: "<run>:ok" or "<run>:<what failed>"

local CHANGING = "deferred_load_level_replay: changing level, the peer refuses it"
local SENT     = "deferred_load_level_replay: sending the peer a LOAD_LEVEL for " .. AWAY_LEVEL
local STUBBED  = "deferred_load_level_replay: xrr_change_level stubbed"
local DEFERRED = "[xrRazom] deferring LOAD_LEVEL (boot in flight)"
local REPLAYED = "[xrRazom] replaying deferred LOAD_LEVEL #"
local RAISED   = "[xrRazom] set_game_loaded(true)  was=false"
local PEER_LIVE = "[xrRazom] PEER_LIVE sent"
local MOVED    = "[xrRazom] LOAD_LEVEL | target="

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

local function last_after(lines, from, needle)
    local at
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then at = i end
    end
    return at
end

local function smart_target(name)
    local smart = SIMBOARD.smarts_by_names[name]
    return smart and alife_object(smart.id)
end

local function peer_nick_and_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

-- Host, Jupiter: host(t) runs only once the peer's Jupiter avatar exists, after the whole
-- chain, so the send comes from here.
local driver = {}
local next_poll = 0
local function drive_send()
    if time_global() < next_poll then return end
    next_poll = time_global() + 500
    -- The previous poll's flush has been written by now.
    local lines = read_log()
    flush()
    driver.since = driver.since or time_global()
    local function stop(why)
        driver.error = why
        driver.done = true
        printf("[xrr_test][host] deferred_load_level_replay: driver stopped: %s", why or "ok")
        UnregisterScriptCallback("actor_on_update", drive_send)
    end
    local changing = last_index(lines, CHANGING)
    local netid = changing and lines[changing]:match("%(peer (%d+)%)")
    if not netid then
        if time_global() - driver.since > 30000 then stop("no transition marker naming the peer") end
        return
    end
    local players = XrrPlayers()
    local nick = players:PeerNickByNetid(netid)
    if nick == "" or players:GetPeerVarOf(nick, STAYED) ~= stamped("1") then
        if time_global() - driver.since > 90000 then stop("the peer never reported its refused ChangeLevel") end
        return
    end
    local se = smart_target(AWAY_SMART)
    if not se then return stop("no " .. AWAY_SMART .. " smart terrain") end
    printf("[xrr_test][host] %s", SENT)
    players:SendLoadLevel(netid, AWAY_LEVEL, se.m_level_vertex_id, se.m_game_vertex_id,
                          se.position.x, se.position.y, se.position.z, players:GetPeerFaction(nick))
    stop(nil)
end

if (cli_arg("xrr_role") or "host") == "host" and level.present() and level.name() == DEST_LEVEL then
    RegisterScriptCallback("actor_on_update", drive_send)
end

return {
    save         = "test_place",
    timeout      = 400,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function() nick, netid = peer_nick_and_netid(); return nick and nick ~= "" end, 120, "the peer")
        t.defer(function()
            for _, key in ipairs({ ARMED, STAYED, DONE }) do players:SetPeerVarOf(nick, key, "") end
        end)

        if level.name() == START_LEVEL then
            local entered = last_index(log_lines(t), RAISED)
            t.wait_until(function() return first_after(log_lines(t), entered, "HOST: peer " .. netid .. " is live") ~= nil end,
                         120, "the peer's PEER_LIVE")
            t.wait_until(function() return players:GetPeerVarOf(nick, ARMED) == stamped("1") end, 60, "the peer's stub")
            local se = smart_target(DEST_SMART)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            -- On Jupiter the peer has no avatar until the end, so the driver takes its netid from this line.
            t.log(CHANGING .. " (peer " .. netid .. ")")
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.wait_until(function() return driver.done end, 60, "the send driver")
        t.check(driver.error == nil, "the send driver ran to the end", driver.error)
        t.wait_until(function() return (unstamp(players:GetPeerVarOf(nick, DONE)) or "") ~= "" end, 180, "the peer's verdict")
        t.check(unstamp(players:GetPeerVarOf(nick, DONE)) == "ok", "the peer replayed the deferred redirect",
                unstamp(players:GetPeerVarOf(nick, DONE)))

        local lines = log_lines(t)
        local sent = last_index(lines, SENT)
        local redirect = sent and first_after(lines, sent,
            "CLIENT_READY from '" .. nick .. "' on level '" .. AWAY_LEVEL .. "' but host is on '" .. DEST_LEVEL .. "'", "redirect #")
        t.check(redirect ~= nil, "the " .. AWAY_LEVEL .. " CLIENT_READY was redirected", tostring(redirect))
        t.check(redirect ~= nil and first_after(lines, redirect, "HOST: peer " .. netid .. " is live") ~= nil,
                "the peer is live on the host after the redirect")
        t.check(players:GetPeerCount() == 1, "one peer in the roster", players:GetPeerCount())
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local stubbed = last_index(lines, STUBBED)
        if level.name() == START_LEVEL and not stubbed then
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
            t.wait(1e6)   -- the LOAD_LEVEL for Pripyat ends this world
        end
        if level.name() ~= DEST_LEVEL then
            t.wait(1e6)   -- Zaton until the LOAD_LEVEL, Pripyat until the replayed redirect
        end

        -- A world a later LOAD_LEVEL is leaving is not the last one.
        local moved
        t.wait_until(function()
            lines = log_lines(t)
            moved = last_after(lines, stubbed, MOVED)
            return first_after(lines, moved, PEER_LIVE) ~= nil
        end, 180, "this world's PEER_LIVE")
        t.wait(5)
        lines = log_lines(t)
        if last_after(lines, stubbed, MOVED) ~= moved then t.wait(1e6) end

        local failed = {}
        local function check(cond, what, detail)
            if not cond then failed[#failed + 1] = what end
            t.check(cond and true or false, what, detail)
        end
        local away     = first_after(lines, stubbed, MOVED .. AWAY_LEVEL .. " ")
        local deferred = away and first_after(lines, away, DEFERRED)
        local raised   = deferred and first_after(lines, deferred, RAISED)
        local replayed = deferred and first_after(lines, deferred, REPLAYED)
        local dest     = replayed and first_after(lines, replayed, MOVED .. DEST_LEVEL .. " ")
        check(away ~= nil and deferred ~= nil, "a LOAD_LEVEL was deferred behind the " .. AWAY_LEVEL .. " boot",
              string.format("away=%s deferred=%s", tostring(away), tostring(deferred)))
        check(replayed ~= nil, "the deferred LOAD_LEVEL was replayed", "no replay line")
        check(raised ~= nil and replayed ~= nil and raised < replayed,
              "the replay waited for the " .. AWAY_LEVEL .. " world's first update",
              string.format("raised=%s replayed=%s", tostring(raised), tostring(replayed)))
        check(dest ~= nil, "the replay dispatched the " .. DEST_LEVEL .. " LOAD_LEVEL", tostring(dest))
        check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        check(XrrNet():IsConnected() and XrrNet():IsGameLoaded(), "connected and live")

        players:SetPeerVar(DONE, stamped(#failed == 0 and "ok" or table.concat(failed, "; ")))
        t.wait(3)
    end,
}
