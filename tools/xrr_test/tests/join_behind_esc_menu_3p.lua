-- Host + two peers (-Peer -Peer2 peer2), the first test of its launch (it needs solo): the host
-- opens the main menu over its world with no peer, which pauses it; the first peer's join
-- releases the pause; the second joins behind the still-open menu with the first live, and
-- nothing may pause again. A sampler started at the first unpaused frame measures any frozen
-- time from there on. An open menu stops this coroutine with the timer, so solo opens it last.
local STAGE = "xrr_t_jbm3_stage"   -- host -> peers: "checked" once the host's last check ran

local MENU_OPEN ="[xrr_test][host] join_behind_esc_menu_3p: main menu open"
local HELLO     = "[xrRazom] HELLO accepted: peer_id="
local HELD      = "[xrRazom] HELLO held: conn="
local PEER_LIVE = "-> Live (world ready)"
-- Frame jitter between the two clocks; a pause of one frame or more is well above it.
local FROZEN_LIMIT_MS = 250

-- solo and host share this VM under -Test.
local menu_wnd
local sample = {}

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

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function first_after(lines, from, needle, also)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) and (not also or lines[i]:find(also, 1, true)) then return i end
    end
end

local function count_after(lines, from, needle)
    local count = 0
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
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

local function on_menu_init(menu) menu_wnd = menu end

-- Objects update only on unpaused frames, so the first call is the first frame after the
-- first peer's join; time_global stops under a pause, time_continual does not.
local function sample_clocks()
    if not sample.continual then
        sample.continual, sample.global = time_continual(), time_global()
        sample.peers = XrrPeerCount
    end
end

return {
    save    = "29",
    timeout = 300,
    join_timeout = 600,

    solo = function(t)
        t.wait_until(function() return XrrHosting == true end, 60, "the host's socket to open")
        t.check(XrrPeerCount == 0, "no peer before the menu opens", tostring(XrrPeerCount))
        t.defer(function()
            UnregisterScriptCallback("main_menu_on_init", on_menu_init)
            UnregisterScriptCallback("actor_on_update", sample_clocks)
            menu_wnd = nil
        end)
        RegisterScriptCallback("main_menu_on_init", on_menu_init)
        t.log("join_behind_esc_menu_3p: main menu open")
        -- The menu's Lua page is built by this call: on the main thread, not this coroutine's.
        t.main(function() exec_console_cmd("main_menu on") end)
        t.check(menu_wnd ~= nil, "the main menu opened over the world")
        t.check(device():is_paused(), "the open menu paused the host with no peer")
        RegisterScriptCallback("actor_on_update", sample_clocks)
    end,

    host = function(t)
        local players = XrrPlayers()
        t.check(not device():is_paused(), "the joins left the host unpaused")
        t.check(sample.continual ~= nil, "the sampler saw the first unpaused frame")
        t.log("join_behind_esc_menu_3p: XrrPeerCount at the first unpaused frame: " .. tostring(sample.peers))
        t.check(menu_wnd ~= nil and menu_wnd:IsShown(), "the menu is still open")

        local list = guests()
        if #list ~= 2 then t.fail("expected two peers, have " .. #list) end
        t.defer(function()
            menu_wnd = nil
            t.cmd("main_menu off")
            for _, guest in ipairs(list) do players:SetPeerVarOf(guest.nick, STAGE, "") end
        end)

        local lines = log_lines(t)
        local open = last_index(lines, MENU_OPEN)
        if not open then t.fail("no menu marker in the log") end
        for _, guest in ipairs(list) do
            t.check(first_after(lines, open, HELLO, " nick=" .. guest.nick .. " ") ~= nil,
                    "the host answered " .. guest.nick .. "'s HELLO behind the menu")
        end
        t.check(count_after(lines, open, HELD) == 0, "no HELLO was held", count_after(lines, open, HELD) .. " held lines")
        for _, guest in ipairs(list) do
            t.wait_until(function()
                return first_after(log_lines(t), open, "HOST: peer " .. guest.netid .. " is live") ~= nil
            end, 180, guest.nick .. "'s PEER_LIVE with the menu open")
        end
        t.check(menu_wnd ~= nil and menu_wnd:IsShown(), "both joins ran with the menu open")

        local frozen = (time_continual() - sample.continual) - (time_global() - sample.global)
        t.log("join_behind_esc_menu_3p: " .. frozen .. " ms frozen after the first join")
        t.check(frozen < FROZEN_LIMIT_MS, "nothing paused the host after the first join", frozen .. " ms frozen")

        menu_wnd = nil   -- the page is destroyed with the menu
        t.cmd("main_menu off")
        t.wait(3)
        t.check(not device():is_paused(), "still running after the menu closed")
        t.check(players:GetPeerCount() == 2, "both peers still in the roster", players:GetPeerCount())
        for _, guest in ipairs(list) do players:SetPeerVarOf(guest.nick, STAGE, "checked") end
        t.peers_done()   -- the defer clears the stage the peers wait on
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.check(XrrNet():IsConnected() and XrrSessionActive == true and XrrHosting == false, "a client session")
        t.wait_until(function() return first_after(log_lines(t), 0, PEER_LIVE) ~= nil end, 60, "the join to reach Live")
        local host_online = false
        for i = 1, players:GetPeerCount() do
            if players:IsPeerHostAt(i) and obj(players:GetPeerLocalIdAt(i)) then host_online = true end
        end
        t.check(host_online, "the host's avatar is online in this world")
        -- Peer 1 waits through peer 2's whole join and the host's checks.
        t.wait_until(function() return players:GetPeerVar(STAGE) == "checked" end, 240, "the host's roster check")
        t.check(XrrNet():IsConnected(), "still connected")
    end,
}
