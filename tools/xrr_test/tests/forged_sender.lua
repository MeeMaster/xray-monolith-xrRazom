-- Host + peer: a message whose payload names a sender other than the connection it came on
-- is refused before it is applied or relayed (xrr_sent_by). The peer forges each checked type
-- with xrr_test_forge_sender, naming the host; the host's log must show one refusal per type
-- and none of the traces the apply would leave. That nothing was relayed needs a second peer
-- and is not judged here.
local PHASE = "xrr_t_forge_phase"   -- host -> peer: "<run>:forge|<host netid>", "<run>:done"
local ACK   = "xrr_t_forge_ack"     -- peer -> host: "<run>:sent"

-- The command's type name, and the name the host's refusal line carries.
local FORGED = {
    { "PLAYER_STATE",          "PLAYER_STATE" },
    { "PLAYER_EQUIPPED",       "PLAYER_EQUIPPED" },
    { "PLAYER_GRENADE_THROW",  "PLAYER_GRENADE_THROW" },
    { "PLAYER_DIED",           "PLAYER_DIED" },
    { "PEER_ANIM",             "PEER_ANIM" },
    { "ACTOR_SHOTS",           "ACTOR_SHOTS" },
    { "WPN_STATE_EDGE",        "WPN_STATE_EDGE" },
    { "PLAYER_TAG",            "PLAYER_TAG" },
    { "PEER_NPC_KILLED",       "PEER_NPC_KILLED" },
    { "DETECTOR_BEEP",         "DETECTOR_BEEP" },
    { "CORPSE_DRAG",           "CORPSE_DRAG" },
    { "PEER_DESTROYABLE_HIT",  "PEER_DESTROYABLE_HIT" },
    { "PEER_HELI_HIT",         "PEER_HELI_HIT" },
    { "PEER_CHARACTER_SELECT", "PEER_CHARACTER_SELECT" },
    { "WOUNDED_ENTER",         "WOUNDED_STATE ENTER" },
    { "WOUNDED_EXIT",          "WOUNDED_STATE EXIT" },
}

-- What an unrefused forgery naming the host would log on the host (%s = the host's netid):
-- the host has no avatar of itself and no player record under its own netid.
local APPLY_TRACES = {
    "no avatar for peer=%s ",
    "DETECTOR_BEEP: no dummy mapping for netid=%s",
    "PEER_DESTROYABLE_HIT: no proxy for peer %s",
    "PEER_HELI_HIT: no proxy for peer %s",
    "PEER_CHARACTER_SELECT from unknown peer %s ",
}

local BEGIN = "] BEGIN forged_sender"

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

-- The lines of this test's run: after its last BEGIN, without the runner's own.
local function test_lines(t)
    local lines, from = log_lines(t), 0
    for i = #lines, 1, -1 do
        if lines[i]:find(BEGIN, 1, true) then
            from = i
            break
        end
    end
    local out = {}
    for i = from + 1, #lines do
        if not lines[i]:find("[xrr_test]", 1, true) then out[#out + 1] = lines[i] end
    end
    return out
end

local function count(lines, needle)
    local hits = 0
    for _, line in ipairs(lines) do
        if line:find(needle, 1, true) then hits = hits + 1 end
    end
    return hits
end

local function peer_entry()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i)
        end
    end
end

return {
    save    = "29",
    timeout = 180,

    host = function(t)
        local players = XrrPlayers()
        local nick, peer_netid
        t.wait_until(function()
            nick, peer_netid = peer_entry()
            return nick ~= nil and nick ~= "" and (tonumber(peer_netid) or 0) ~= 0
        end, 90, "the peer's nick and its avatar's netid")
        local host_netid = XrrNet():GetMySNETID()
        t.defer(function()
            players:SetPeerVarOf(nick, PHASE, "")
            players:SetPeerVarOf(nick, ACK, "")
        end)

        players:SetPeerVarOf(nick, PHASE, stamped("forge|" .. host_netid))
        t.wait_until(function() return unstamp(players:GetPeerVarOf(nick, ACK)) == "sent" end, 60,
                     "the peer's forgeries")

        local lines
        local function refusal(what)
            return what .. " refused: names " .. host_netid .. ", sent by " .. peer_netid .. " "
        end
        t.wait_until(function()
            lines = test_lines(t)
            for _, entry in ipairs(FORGED) do
                if count(lines, refusal(entry[2])) == 0 then return false end
            end
            return true
        end, 20, "a refusal for every forged type")
        for _, entry in ipairs(FORGED) do
            local hits = count(lines, refusal(entry[2]))
            t.check(hits == 1, entry[2] .. ": refused once, naming the host and the real sender", hits .. " line(s)")
        end
        for _, trace in ipairs(APPLY_TRACES) do
            local needle = string.format(trace, host_netid)
            local hits = count(lines, needle)
            t.check(hits == 0, "no apply trace '" .. needle .. "'", hits .. " line(s)")
        end
        -- The peer's own traffic names itself: nothing it sent unforged is refused.
        local own = count(lines, " refused: names " .. peer_netid .. ",")
        t.check(own == 0, "the peer's own claims are never refused", own .. " line(s)")

        players:SetPeerVarOf(nick, PHASE, stamped("done"))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local host_netid
        t.wait_until(function()
            host_netid = (unstamp(players:GetPeerVar(PHASE)) or ""):match("^forge|(%d+)$")
            return host_netid ~= nil
        end, 90, "the host's go")
        for _, entry in ipairs(FORGED) do
            t.cmd("xrr_test_forge_sender " .. entry[1] .. " " .. host_netid)
            t.wait(0.2)
        end
        local lines = test_lines(t)
        for _, entry in ipairs(FORGED) do
            -- The console lowercases arguments, and the line echoes the name as typed.
            local hits = count(lines, "[xrRazom][test] forged " .. entry[1]:lower() .. " naming " .. host_netid .. " sent")
            t.check(hits == 1, entry[1] .. ": the forgery went out", hits .. " line(s)")
        end
        players:SetPeerVar(ACK, stamped("sent"))
        t.wait_until(function() return unstamp(players:GetPeerVar(PHASE)) == "done" end, 90, "the host's verdict")
    end,
}
