-- Host + peer, the first test of its launch (it needs solo): a listening host with no
-- peers opens the main menu over its world, which pauses its timer, and the first peer
-- joins behind it. The host must accept and answer that HELLO on paused frames, and the
-- first peer's arrival must release the pause with the menu still open; the host then
-- closes the menu and both carry on.
-- An open menu stops this coroutine with the timer, so solo opens it as its last act and
-- the host's half resumes only once the peer has unpaused it.
local STAGE = "xrr_t_jbm_stage"   -- host -> peer: "closed" once the menu is shut

local MENU_OPEN = "[xrr_test][host] join_behind_esc_menu: main menu open"
local ACCEPTED  = "[xrRazom] Host accepted incoming conn="
local HELLO     = "[xrRazom] HELLO accepted: peer_id="
local HELD      = "[xrRazom] HELLO held: conn="
local PEER_LIVE = "-> Live (world ready)"

-- solo and host share this VM under -Test.
local menu_wnd
local paused_global, paused_continual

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

local function guest()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i)
        end
    end
end

local function on_menu_init(menu) menu_wnd = menu end

return {
    save    = "29",
    timeout = 240,

    solo = function(t)
        t.wait_until(function() return XrrHosting == true end, 60, "the host's socket to open")
        t.check(XrrPeerCount == 0, "no peer before the menu opens", tostring(XrrPeerCount))
        t.defer(function()
            UnregisterScriptCallback("main_menu_on_init", on_menu_init)
            menu_wnd = nil
        end)
        RegisterScriptCallback("main_menu_on_init", on_menu_init)
        t.log("join_behind_esc_menu: main menu open")
        -- The menu's Lua page is built by this call: on the main thread, not this coroutine's.
        t.main(function() exec_console_cmd("main_menu on") end)
        paused_global, paused_continual = time_global(), time_continual()
        t.check(menu_wnd ~= nil, "the main menu opened over the world")
        t.check(device():is_paused(), "the open menu paused the host with no peer")
    end,

    host = function(t)
        local players = XrrPlayers()
        -- The body runs only on a ticking world: reaching it means the pause was lifted.
        t.check(not device():is_paused(), "the first peer's join released the host's pause")
        local frozen = (time_continual() - paused_continual) - (time_global() - paused_global)
        t.check(frozen > 0, "the host's clock stood still behind the menu", frozen .. " ms frozen")
        t.log("join_behind_esc_menu: " .. frozen .. " ms frozen")
        t.check(menu_wnd ~= nil and menu_wnd:IsShown(), "the menu is still open")

        local nick, netid = guest()
        if not nick or nick == "" then t.fail("no peer") end
        t.defer(function()
            menu_wnd = nil
            t.cmd("main_menu off")
            players:SetPeerVarOf(nick, STAGE, "")
        end)

        local lines = log_lines(t)
        local open = last_index(lines, MENU_OPEN)
        if not open then t.fail("no menu marker in the log") end
        t.check(first_after(lines, open, ACCEPTED) ~= nil, "the host accepted the connection behind the menu")
        t.check(first_after(lines, open, HELLO, " nick=" .. nick .. " ") ~= nil, "the host answered the peer's HELLO")
        t.check(count_after(lines, open, HELD) == 0, "the HELLO was answered, not held",
                count_after(lines, open, HELD) .. " held lines")
        t.wait_until(function()
            return first_after(log_lines(t), open, "HOST: peer " .. netid .. " is live") ~= nil
        end, 120, "the peer's PEER_LIVE with the menu open")
        t.check(menu_wnd ~= nil and menu_wnd:IsShown(), "the whole join ran with the menu open")

        menu_wnd = nil   -- the page is destroyed with the menu
        t.log("join_behind_esc_menu: closing the main menu")
        t.cmd("main_menu off")
        players:SetPeerVarOf(nick, STAGE, "closed")
        t.wait(3)
        t.check(not device():is_paused(), "still running after the menu closed")
        t.check(players:GetPeerCount() == 1, "the peer still in the roster", players:GetPeerCount())
        t.peers_done()   -- the defer clears the stage the peer waits on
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

        t.wait_until(function() return players:GetPeerVar(STAGE) == "closed" end, 120, "the host to close its menu")
        t.wait(3)
        t.check(XrrNet():IsConnected(), "still connected after the host closed its menu")
    end,
}
