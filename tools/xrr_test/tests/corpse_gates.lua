-- Host + peer: a mirror's corpse is still the host's.
-- Run with -Peer. The host spawns two stalkers next to the peer, marks one as a
-- companion and kills both. On the peer, the dead companion leaves the roster, the
-- host's npcx_ info reaches the corpse, a local npcx_ write or invulnerable flag on
-- the corpse is refused, and the corpse holds the same items as the host's.
local VAR = "xrr_test_ids"     -- host -> peer: "a,b"
local DONE = "xrr_test_peer"   -- peer -> host: "listed", then "done"
local INV = "xrr_test_inv"     -- host -> peer: the sorted item sections of the host's corpse a
local HOST_INFO = "npcx_xrr_test_host"
local LOCAL_INFO = "npcx_xrr_test_local"

local function obj(id) return id and level.object_by_id(id) end

local function alive(id)
    local o = obj(id)
    return o ~= nil and o:alive()
end

local function dead(id)
    local o = obj(id)
    return o ~= nil and not o:alive()
end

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

local function spawn_ahead(section, dist, angle)
    local a = db.actor
    local dir = vector_rotate_y(a:direction(), angle)
    local lvid = level.vertex_in_direction(a:level_vertex_id(), dir, dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, a:game_vertex_id())
    return se and se.id
end

-- The sorted item sections, so a swapped item fails as well as a missing one. The
-- NPC bolt is left out: it has no a-life record and takes its own path to a peer.
local function inventory_key(id, with_bolt)
    local o = obj(id)
    if not o then return "<no object>" end
    local sections = {}
    o:iterate_inventory(function(_, item)
        if with_bolt or item:section() ~= "bolt" then sections[#sections + 1] = item:section() end
    end, o)
    table.sort(sections)
    -- Prefixed: an empty inventory must not read as "not sent yet".
    return "inv:" .. table.concat(sections, ",")
end

local function in_roster(id)
    local m = XrrMirrors()
    for i = 0, m:CompanionCount() - 1 do
        if m:CompanionIdAt(i) == id then return true end
    end
    return false
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local o = obj(avatar)
            return o and o:position():distance_to(db.actor:position()) < 15
        end, 90, "the peer's avatar next to the host")

        local a = spawn_ahead("sim_default_stalker_0", 7, -30)
        local b = spawn_ahead("sim_default_stalker_0", 7, 30)
        if not (a and b) then t.fail("spawn failed: " .. tostring(a) .. "," .. tostring(b)) end
        t.wait_until(function() return alive(a) and alive(b) end, 30, "the stalkers online")
        for _, id in ipairs({ a, b }) do
            obj(id):force_set_goodwill(5000, db.actor)
            obj(id):force_set_goodwill(5000, obj(avatar))
        end
        obj(b):give_info_portion("npcx_is_companion")

        XrrPlayers():SetPeerVarOf(nick, VAR, a .. "," .. b)
        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, DONE) == "listed" end, 90, "the peer to list the companion")
        t.log("live inventory of a: " .. inventory_key(a, true))

        obj(a):kill(db.actor)
        obj(b):kill(db.actor)
        t.wait_until(function() return dead(a) and dead(b) end, 10, "the host's kills")
        obj(a):give_info_portion(HOST_INFO)
        t.check(obj(a):has_info(HOST_INFO), "host gave an npcx_ info to its corpse")
        -- Die()'s ammo destroys are events: let them land before counting.
        t.wait(2)
        XrrPlayers():SetPeerVarOf(nick, INV, inventory_key(a))
        t.log("corpse inventory of a, bolt included: " .. inventory_key(a, true))

        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, DONE) == "done" end, 90, "the peer's checks")
        XrrPlayers():SetPeerVarOf(nick, VAR, "")
        XrrPlayers():SetPeerVarOf(nick, DONE, "")
        XrrPlayers():SetPeerVarOf(nick, INV, "")
    end,

    peer = function(t)
        local h = host_avatar()
        t.check(h ~= nil, "host avatar found", tostring(h))
        t.cmd("xrr_goto " .. h)

        local ids
        t.wait_until(function()
            local v = XrrPlayers():GetPeerVar(VAR)
            if v == "" then return false end
            ids = {}
            for n in v:gmatch("%d+") do ids[#ids + 1] = tonumber(n) end
            return #ids == 2
        end, 120, "the host's stalker ids")
        local a, b = ids[1], ids[2]

        t.wait_until(function() return alive(a) and in_roster(b) end, 60, "the companion in the roster")
        t.check(not in_roster(a), "a plain stalker is not a companion")
        t.log("live inventory of a: " .. inventory_key(a, true))
        XrrPlayers():SetPeerVar(DONE, "listed")

        t.wait_until(function() return dead(a) and dead(b) end, 30, "the host's kills to reach the mirrors")
        t.wait(3)
        t.check(not in_roster(b), "a dead companion leaves the roster")

        t.wait_until(function() return obj(a):has_info(HOST_INFO) end, 20, "the host's info on the corpse")
        t.check(true, "the host's npcx_ info reached the corpse")

        obj(a):give_info_portion(LOCAL_INFO)
        t.wait(1)
        t.check(not obj(a):has_info(LOCAL_INFO), "a local npcx_ write on the corpse is refused")

        obj(a):invulnerable(true)
        t.check(not obj(a):invulnerable(), "a local invulnerable flag on the corpse is refused")

        local st = db.storage[a]
        t.log("corpse logic scheme: " .. tostring(st and st.active_scheme) .. " section: " .. tostring(st and st.active_section))

        local want
        t.wait_until(function()
            want = XrrPlayers():GetPeerVar(INV)
            return want ~= ""
        end, 30, "the host's corpse inventory")
        local have = inventory_key(a)
        for _ = 1, 15 do
            if have == want then break end
            t.wait(1)
            have = inventory_key(a)
        end
        t.check(have == want, "the corpse holds the host's items", "host=" .. want .. " peer=" .. have)
        t.log("corpse inventory of a, bolt included: " .. inventory_key(a, true))

        XrrPlayers():SetPeerVar(DONE, "done")
        t.wait(3)
    end,
}
