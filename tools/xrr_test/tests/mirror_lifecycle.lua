-- Host + peer: mirror deaths both ways, and peer task shadows. Run with -Peer.
-- The peer stands next to the host; the host spawns a stalker and a mutant it kills
-- itself, a stalker the peer's script kill is refused on, and a crow the peer kills with
-- a lethal script hit, the local death that PEER_NPC_KILLED reports. The peer's
-- [RPC-out] lines after its own actions count PEER_NPC_K = 1, the crow's.
local VAR = "xrr_test_ids"     -- host -> peer: "a,b,c,d"
local DONE = "xrr_test_peer"   -- peer -> host: "killed"

local function obj(id) return id and level.object_by_id(id) end

local function alive(id)
    local object = obj(id)
    return object ~= nil and object:alive()
end

local function dead(id)
    local object = obj(id)
    return object ~= nil and not object:alive()
end

-- The roster calls are 1-based.
local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

-- dist metres in front of the actor, on the level graph.
local function spawn_ahead(section, dist, angle)
    local actor = db.actor
    local dir = vector_rotate_y(actor:direction(), angle)
    local lvid = level.vertex_in_direction(actor:level_vertex_id(), dir, dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, actor:game_vertex_id())
    return se and se.id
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

-- One launch log spans the suite and ids recycle, so only lines after `from` count.
local function count_since(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
end

-- The summed PEER_NPC_K count of the [RPC-out] lines after `from`, and how many such lines.
local function peer_npc_killed_sent(lines, from)
    local sent, summaries = 0, 0
    for i = from + 1, #lines do
        if lines[i]:find("[xrRazom][RPC-out]", 1, true) then
            summaries = summaries + 1
            sent = sent + (tonumber(lines[i]:match("PEER_NPC_K:(%d+)")) or 0)
        end
    end
    return sent, summaries
end

return {
    save    = "test_place",
    timeout = 420,

    host = function(t)
        t.cmd("xrr_rpc_stats 1")
        local nick, avatar
        local host_stalker, peer_stalker, crow, mutant
        t.defer(function()
            for _, id in ipairs({ host_stalker, peer_stalker, crow, mutant }) do
                if id and alife_object(id) then xrr_release_entity(id) end
            end
            if nick then
                XrrPlayers():SetPeerVarOf(nick, VAR, "")
                XrrPlayers():SetPeerVarOf(nick, DONE, "")
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), db.actor:position()) < 15
        end, 90, "the peer's avatar next to the host")

        host_stalker = spawn_ahead("sim_default_stalker_0", 7, -30)
        peer_stalker = spawn_ahead("sim_default_stalker_0", 7, 30)
        crow = spawn_ahead("m_crow", 5, 0)
        mutant = spawn_ahead("flesh_weak", 9, 0)
        if not (host_stalker and peer_stalker and crow and mutant) then
            t.fail("spawn failed: " .. tostring(host_stalker) .. "," .. tostring(peer_stalker) .. "," .. tostring(crow) .. "," .. tostring(mutant))
        end
        t.wait_until(function() return alive(host_stalker) and alive(peer_stalker) and alive(crow) and obj(mutant) end, 30, "the creatures online")
        -- At once: left alive, the stalkers fight it.
        if alive(mutant) then obj(mutant):kill(db.actor) end
        for _, id in ipairs({ host_stalker, peer_stalker }) do
            local object = obj(id)
            object:force_set_goodwill(5000, db.actor)
            object:force_set_goodwill(5000, obj(avatar))
        end

        XrrPlayers():SetPeerVarOf(nick, VAR, host_stalker .. "," .. peer_stalker .. "," .. crow .. "," .. mutant)
        -- Long enough for the peer's mirrors to come online.
        t.wait(8)

        obj(host_stalker):kill(db.actor)
        t.wait_until(function() return dead(host_stalker) and dead(mutant) end, 10, "the host's own kills")
        t.check(true, "host killed its stalker and mutant")

        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, DONE) == "killed" end, 90, "the peer's kills")
        t.wait_until(function() return dead(crow) end, 20, "the peer-hit crow to die on the host")
        t.check(dead(crow), "peer's lethal hit on the crow reached the host")
        t.check(alive(peer_stalker), "peer's refused Lua kill left the stalker alive on the host")
    end,

    peer = function(t)
        t.cmd("xrr_rpc_stats 1")
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        local ids
        t.wait_until(function()
            local ids_text = XrrPlayers():GetPeerVar(VAR)
            if ids_text == "" then return false end
            ids = {}
            for id_text in ids_text:gmatch("%d+") do ids[#ids + 1] = tonumber(id_text) end
            return #ids == 4
        end, 120, "the host's creature ids")
        local host_stalker, peer_stalker, crow, mutant = ids[1], ids[2], ids[3], ids[4]

        t.wait_until(function() return alive(host_stalker) and alive(peer_stalker) and alive(crow) and obj(mutant) end, 60, "the four mirrors online")
        t.check(true, "mirrors online")

        -- Host kills: the mirrors die, and the corpses stay.
        t.wait_until(function() return dead(host_stalker) and dead(mutant) end, 30, "the host's kills to reach the mirrors")
        t.wait(5)
        t.check(dead(host_stalker), "host-killed stalker is a corpse here")
        t.check(dead(mutant), "host-killed mutant is a corpse here")

        -- A script kill of a mirror is the host's verdict: refused here, nothing sent.
        local mark = #log_lines(t)
        obj(peer_stalker):kill(db.actor)
        t.wait(3)
        local refused = count_since(log_lines(t), mark,
            "[xrRazom][authority] obj:kill blocked on peer: id=" .. peer_stalker .. " ")
        t.check(refused >= 1, "peer Lua kill of a mirror refused", refused .. " refusal lines")
        t.check(alive(peer_stalker), "the refused stalker mirror is alive here")

        -- A lethal hit kills a crow locally, as a shot does; CAI_Crow::Hit is not relayed.
        local shot = hit()
        shot.power = 100
        shot.impulse = 0
        shot.direction = vector():set(0, -1, 0)
        shot.draftsman = db.actor
        shot.type = hit.fire_wound
        obj(crow):hit(shot)
        t.wait_until(function() return dead(crow) end, 10, "the peer's hit to kill the crow locally")
        t.check(true, "peer's lethal hit killed the crow locally")
        XrrPlayers():SetPeerVar(DONE, "killed")

        -- Task shadows of both kinds: never online, not the host's, released cleanly.
        local pos = db.actor:position()
        local lvid, gvid = db.actor:level_vertex_id(), db.actor:game_vertex_id()
        local shadows = {
            creature = xrr_net_client.xrr_create_shadow_npc(65001, "sim_default_stalker_0", pos.x, pos.y, pos.z, lvid, gvid),
            item     = xrr_net_client.xrr_create_shadow_npc(65002, "medkit", pos.x, pos.y, pos.z, lvid, gvid),
        }
        for kind, id in pairs(shadows) do
            t.check(id ~= nil and alife_object(id) ~= nil, "shadow created (" .. kind .. ")", tostring(id))
        end
        t.wait(6)
        for kind, id in pairs(shadows) do
            local se = id and alife_object(id)
            t.check(se and not se.online, "shadow stays offline (" .. kind .. ")")
            t.check(id and not xrr_is_host_owned(id), "shadow is not the host's (" .. kind .. ")")
            t.check(obj(id) == nil, "shadow has no object (" .. kind .. ")")
            if id then xrr_release_direct(id) end
        end
        t.wait(2)
        for kind, id in pairs(shadows) do
            t.check(id and alife_object(id) == nil, "shadow released (" .. kind .. ")")
        end

        -- Let the last RPC-out window log.
        t.wait(6)
        local sent, summaries = peer_npc_killed_sent(log_lines(t), mark)
        t.check(summaries > 0, "an RPC-out summary was logged here", summaries .. " lines")
        t.check(sent == 1, "PEER_NPC_KILLED sent once, for the crow", sent .. " sent")
    end,
}
