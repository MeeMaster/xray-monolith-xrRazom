-- Host + peer: the host checks the bone of a peer's corpse grab. The host kills a stalker beside the
-- peer's avatar; the peer grabs it by the spine, then by a bone past its model. The host's one refusal
-- line names the second: the refusal is logged once per connection, so a refused spine grab would have
-- taken the line. Both grabs pass the same gates ahead of the bone check, so the second's refusal shows
-- that the first reached it. Not proven: that the spine grab captured or moved the corpse.
local IDS = "xrr_t_cdb_ids"   -- host -> peer: "<run>:<corpse>,<bone>"
local ACK = "xrr_t_cdb_ack"   -- peer -> host: "<run>:sent"

local SPINE    = "bip01_spine"
local BAD_BONE = 1000
local REFUSED  = "CORPSE_DRAG refused: element "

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

local function lines_with(lines, from, needle)
    local hits = {}
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then hits[#hits + 1] = lines[i] end
    end
    return hits
end

local function obj(id) return id and level.object_by_id(id) end

local function dead(id)
    local object = obj(id)
    return object ~= nil and not object:alive()
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

return {
    save    = "test_place",
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 90, "the peer's avatar")
        local corpse
        t.defer(function()
            players:SetPeerVarOf(nick, IDS, "")
            players:SetPeerVarOf(nick, ACK, "")
            if corpse and alife_object(corpse) then xrr_release_entity(corpse) end
        end)

        local av = obj(avatar)
        local vertex = level.vertex_in_direction(av:level_vertex_id(), vector():set(1, 0, 0), 2)
        local se = alife():create("sim_default_stalker_0", level.vertex_position(vertex), vertex, av:game_vertex_id())
        if not se then t.fail("no stalker spawned") end
        corpse = se.id
        t.wait_until(function() return obj(corpse) ~= nil end, 30, "the stalker online")
        local bone = obj(corpse):get_bone_id(SPINE)
        if bone >= BAD_BONE then t.fail("no " .. SPINE .. " bone on the stalker") end
        obj(corpse):kill(db.actor)
        t.wait_until(function() return dead(corpse) end, 10, "the corpse")
        t.wait(2)   -- past the ragdoll's activation

        local from = #log_lines(t)
        players:SetPeerVarOf(nick, IDS, stamped(corpse .. "," .. bone))
        t.wait_until(function() return unstamp(players:GetPeerVarOf(nick, ACK)) == "sent" end, 90, "the peer's grabs")
        local hits = lines_with(log_lines(t), from, REFUSED)
        t.check(#hits == 1 and hits[1]:find(REFUSED .. BAD_BONE .. " ", 1, true) ~= nil,
                "the grab past the model's bones was refused, the one by the spine was not",
                #hits .. " line(s): " .. tostring(hits[1]))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local corpse, bone
        t.wait_until(function()
            corpse, bone = (unstamp(players:GetPeerVar(IDS)) or ""):match("^(%d+),(%d+)$")
            return corpse and dead(tonumber(corpse))
        end, 120, "the corpse here")
        -- The forged message is a release, or the avatar would keep the corpse past this test.
        t.defer(function() t.cmd("xrr_test_forge_sender CORPSE_DRAG " .. XrrNet():GetMySNETID()) end)

        local from = #log_lines(t)
        for _, element in ipairs({ bone, BAD_BONE }) do
            t.cmd("xrr_test_corpse_grab " .. corpse .. " " .. element)
            t.wait(1)
            local sent = lines_with(log_lines(t), from, "corpse grab sent: corpse " .. corpse .. " element " .. element)
            t.check(#sent == 1, "the grab by element " .. element .. " went out", #sent .. " line(s)")
        end
        players:SetPeerVar(ACK, stamped("sent"))
        t.wait(5)
    end,
}
