-- Host + peer: mirror deaths both ways, and peer task shadows.
-- Run with -Peer. The peer stands next to the host; the host spawns a stalker and
-- a mutant it kills itself, and a stalker and a crow the peer kills with Lua.
-- After the run, the peer log's [RPC-out] lines should count PEER_NPC_K = 2.
local VAR = "xrr_test_ids"     -- host -> peer: "a,b,c,d"
local DONE = "xrr_test_peer"   -- peer -> host: "killed"

local function obj(id) return id and level.object_by_id(id) end

local function alive(id)
    local o = obj(id)
    return o ~= nil and o:alive()
end

local function dead(id)
    local o = obj(id)
    return o ~= nil and not o:alive()
end

-- The roster calls are 1-based.
local function peer_nick_and_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i)
        end
    end
end

local function host_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if p:IsPeerHostAt(i) then return p:GetPeerLocalIdAt(i) end
    end
end

-- dist metres in front of the actor, on the level graph.
local function spawn_ahead(section, dist, angle)
    local a = db.actor
    local dir = vector_rotate_y(a:direction(), angle)
    local lvid = level.vertex_in_direction(a:level_vertex_id(), dir, dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, a:game_vertex_id())
    return se and se.id
end

return {
    save    = "test_place",
    timeout = 420,

    host = function(t)
        t.cmd("xrr_rpc_stats 1")
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local o = obj(avatar)
            return o and t.flat_distance(o:position(), db.actor:position()) < 15
        end, 90, "the peer's avatar next to the host")

        local a = spawn_ahead("sim_default_stalker_0", 7, -30)
        local b = spawn_ahead("sim_default_stalker_0", 7, 30)
        local c = spawn_ahead("m_crow", 5, 0)
        local d = spawn_ahead("flesh_weak", 9, 0)
        if not (a and b and c and d) then
            t.fail("spawn failed: " .. tostring(a) .. "," .. tostring(b) .. "," .. tostring(c) .. "," .. tostring(d))
        end
        t.wait_until(function() return alive(a) and alive(b) and alive(c) and obj(d) end, 30, "the creatures online")
        -- At once: left alive, the stalkers fight it.
        if alive(d) then obj(d):kill(db.actor) end
        for _, id in ipairs({ a, b }) do
            local o = obj(id)
            o:force_set_goodwill(5000, db.actor)
            o:force_set_goodwill(5000, obj(avatar))
        end

        XrrPlayers():SetPeerVarOf(nick, VAR, a .. "," .. b .. "," .. c .. "," .. d)
        -- Long enough for the peer's mirrors to come online.
        t.wait(8)

        obj(a):kill(db.actor)
        t.wait_until(function() return dead(a) and dead(d) end, 10, "the host's own kills")
        t.check(true, "host killed its stalker and mutant")

        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, DONE) == "killed" end, 90, "the peer's kills")
        t.wait_until(function() return dead(b) end, 20, "the peer-killed stalker to die on the host")
        t.check(dead(b), "peer Lua kill reached the host (stalker)")
        t.wait_until(function() return dead(c) end, 20, "the peer-killed crow to die on the host")
        t.check(dead(c), "peer Lua kill reached the host (crow)")

        XrrPlayers():SetPeerVarOf(nick, VAR, "")
        XrrPlayers():SetPeerVarOf(nick, DONE, "")
    end,

    peer = function(t)
        t.cmd("xrr_rpc_stats 1")
        local h = host_avatar()
        t.check(h ~= nil, "host avatar found", tostring(h))
        t.cmd("xrr_goto " .. h)

        local ids
        t.wait_until(function()
            local v = XrrPlayers():GetPeerVar(VAR)
            if v == "" then return false end
            ids = {}
            for n in v:gmatch("%d+") do ids[#ids + 1] = tonumber(n) end
            return #ids == 4
        end, 120, "the host's creature ids")
        local a, b, c, d = ids[1], ids[2], ids[3], ids[4]

        t.wait_until(function() return alive(a) and alive(b) and alive(c) and obj(d) end, 60, "the four mirrors online")
        t.check(true, "mirrors online")

        -- Host kills: the mirrors die, and the corpses stay.
        t.wait_until(function() return dead(a) and dead(d) end, 30, "the host's kills to reach the mirrors")
        t.wait(5)
        t.check(dead(a), "host-killed stalker is a corpse here")
        t.check(dead(d), "host-killed mutant is a corpse here")

        -- Peer kills by Lua: the host decides; the local copy dies at once.
        obj(b):kill(db.actor)
        obj(c):kill(db.actor)
        t.wait_until(function() return dead(b) and dead(c) end, 10, "the peer's Lua kills to apply locally")
        t.check(true, "peer Lua kills applied locally")
        XrrPlayers():SetPeerVar(DONE, "killed")

        -- Task shadows of both kinds: never online, not the host's, released cleanly.
        local p = db.actor:position()
        local lvid, gvid = db.actor:level_vertex_id(), db.actor:game_vertex_id()
        local shadows = {
            creature = xrr_net_client.xrr_create_shadow_npc(65001, "sim_default_stalker_0", p.x, p.y, p.z, lvid, gvid),
            item     = xrr_net_client.xrr_create_shadow_npc(65002, "medkit", p.x, p.y, p.z, lvid, gvid),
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
        -- Let the last RPC-out window log before the quit.
        t.wait(6)
    end,
}
