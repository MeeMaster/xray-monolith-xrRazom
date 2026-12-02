-- Host + peer, the first test of its launch (it needs solo): a listening host with no peers
-- pauses its timer from script (device():pause, not the menu) and the first peer joins
-- behind it. The level stays framed, so CLevel::OnFrame pumps the join on paused frames; the
-- first peer's arrival must release the pause. A paused host updates no objects, so this
-- coroutine is frozen until then: a pause nothing lifts shows as a stall, not a FAIL line.
local PAUSED   = "[xrr_test][host] join_behind_pause: paused by script"
local ACCEPTED = "[xrRazom] Host accepted incoming conn="
local HELLO    = "[xrRazom] HELLO accepted: peer_id="
local HELD     = "[xrRazom] HELLO held: conn="

-- solo and host share this VM under -Test.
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

return {
    save    = "29",
    timeout = 240,

    solo = function(t)
        -- maybe_host_auto_start returns under a pause.
        t.wait_until(function() return XrrHosting == true end, 60, "the host's socket to open")
        t.check(XrrPeerCount == 0, "no peer before the pause", tostring(XrrPeerCount))
        t.check(not device():is_paused(), "not paused before the script pause")
        t.log("join_behind_pause: paused by script")
        paused_global, paused_continual = time_global(), time_continual()
        device():pause(true)
        t.check(device():is_paused(), "the script pause took with no peer")
    end,

    host = function(t)
        t.check(not device():is_paused(), "the first peer's join released the script pause")
        local frozen = (time_continual() - paused_continual) - (time_global() - paused_global)
        t.check(frozen > 0, "the host's clock stood still behind the pause", frozen .. " ms frozen")
        t.log("join_behind_pause: " .. frozen .. " ms frozen")

        local nick, netid = guest()
        if not nick or nick == "" then t.fail("no peer") end

        local lines = log_lines(t)
        local paused = last_index(lines, PAUSED)
        if not paused then t.fail("no pause marker in the log") end
        t.check(first_after(lines, paused, ACCEPTED) ~= nil, "the host accepted the connection while paused")
        t.check(first_after(lines, paused, HELLO, " nick=" .. nick .. " ") ~= nil, "the host answered the peer's HELLO")
        t.check(count_after(lines, paused, HELD) == 0, "the HELLO was answered, not held",
                count_after(lines, paused, HELD) .. " held lines")
        t.wait_until(function()
            return first_after(log_lines(t), paused, "HOST: peer " .. netid .. " is live") ~= nil
        end, 120, "the peer's PEER_LIVE")

        -- With a peer, CanBePaused refuses any new pause.
        device():pause(true)
        local refused = not device():is_paused()
        if not refused then device():pause(false) end
        t.check(refused, "a script pause is refused with a peer in the session")
        t.wait(3)
        t.check(XrrPlayers():GetPeerCount() == 1, "the peer still in the roster", XrrPlayers():GetPeerCount())
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.check(XrrNet():IsConnected() and XrrSessionActive == true and XrrHosting == false, "a client session")
        local host_online = false
        for i = 1, players:GetPeerCount() do
            if players:IsPeerHostAt(i) and obj(players:GetPeerLocalIdAt(i)) then host_online = true end
        end
        t.check(host_online, "the host's avatar is online in this world")
        t.wait(3)
        t.check(XrrNet():IsConnected(), "still connected")
    end,
}
