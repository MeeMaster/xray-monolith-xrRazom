-- Host + peer: two item facts for entities the a-life registry never holds.
-- Run with -Peer. The host kills a stalker by the peer and drops its engine bolt
-- (unregistered, like Painter of the Zone's gore debris) out of the corpse: the peer's
-- copy must land on the ground at the host's id. Then the peer, inside the chain
-- window, creates an ammo box straight into that corpse (Craft From Stashes'
-- remainder): the host must hold it at the peer's id, in the corpse, with its count.
local VAR = "xrr_test_ids"     -- host -> peer: "stalker,bolt"
local DONE = "xrr_test_peer"   -- peer -> host: "held", then "ammo:<id>"
local AMMO = "ammo_9x18_fmj"
local AMMO_COUNT = 7

local function obj(id) return id and level.object_by_id(id) end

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

local function held_bolt(id)
    local o = obj(id)
    if not o then return end
    local found
    o:iterate_inventory(function(_, item)
        if not found and item:section() == "bolt" then found = item:id() end
    end, o)
    return found
end

local function parent_id(id)
    local o = obj(id)
    local p = o and o:parent()
    return p and p:id()
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local o = obj(avatar)
            return o and t.flat_distance(o:position(), db.actor:position()) < 15
        end, 90, "the peer's avatar next to the host")

        local npc = spawn_ahead("sim_default_stalker_0", 6, 0)
        if not npc then t.fail("stalker spawn failed") end
        local bolt
        t.wait_until(function()
            bolt = obj(npc) and obj(npc):alive() and held_bolt(npc)
            return bolt ~= nil
        end, 30, "the stalker online with its engine bolt")
        t.check(alife_object(bolt) == nil, "the engine bolt has no registry row", tostring(bolt))
        XrrPlayers():SetPeerVarOf(nick, VAR, npc .. "," .. bolt)
        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, DONE) == "held" end, 90,
            "the peer to hold the bolt in its mirror")

        obj(npc):kill(db.actor)
        t.wait_until(function() return obj(npc) and not obj(npc):alive() end, 10, "the kill")
        t.wait(2)

        local p = parent_id(bolt)
        t.log("bolt " .. bolt .. " parent after death: " .. tostring(p))
        if p == npc then obj(npc):drop_item(obj(bolt)) end
        t.wait_until(function() return obj(bolt) ~= nil and parent_id(bolt) == nil end, 10, "the bolt on the ground here")

        local ammo
        t.wait_until(function()
            ammo = tonumber(XrrPlayers():GetPeerVarOf(nick, DONE):match("^ammo:(%d+)$"))
            return ammo ~= nil
        end, 60, "the peer's window create")
        t.wait_until(function() return obj(ammo) ~= nil end, 15, "the peer's ammo box on the host")
        local o = obj(ammo)
        t.check(o:section() == AMMO, "the promoted entity is the peer's section", o:section())
        t.check(parent_id(ammo) == npc, "the promoted box sits in the corpse", tostring(parent_id(ammo)))
        t.check(o:ammo_get_count() == AMMO_COUNT, "the promoted box keeps its count", tostring(o:ammo_get_count()))

        XrrPlayers():SetPeerVarOf(nick, VAR, "")
        XrrPlayers():SetPeerVarOf(nick, DONE, "")
    end,

    peer = function(t)
        local h = host_avatar()
        t.check(h ~= nil, "host avatar found", tostring(h))
        t.cmd("xrr_goto " .. h)

        local npc, bolt
        t.wait_until(function()
            local a, b = XrrPlayers():GetPeerVar(VAR):match("^(%d+),(%d+)$")
            npc, bolt = tonumber(a), tonumber(b)
            return npc ~= nil
        end, 150, "the host's stalker and bolt ids")

        t.wait_until(function() return parent_id(bolt) == npc end, 30, "the bolt in the live mirror")
        XrrPlayers():SetPeerVar(DONE, "held")

        t.wait_until(function() return obj(bolt) ~= nil and parent_id(bolt) == nil end, 15,
            "the dropped bolt on the ground here")
        t.check(true, "the host's dropped bolt left the corpse here")

        local c = obj(npc)
        t.check(c ~= nil and not c:alive(), "the corpse is here")
        XrrNet():SetPeerChainWindow(true)
        local ok, se = pcall(alife().create_ammo, alife(), AMMO, c:position(), c:level_vertex_id(),
                             c:game_vertex_id(), npc, AMMO_COUNT)
        XrrNet():SetPeerChainWindow(false)
        t.check(ok and se ~= nil, "the window create went through", tostring(se))
        if not (ok and se) then return end

        t.wait_until(function() return obj(se.id) ~= nil end, 10, "the local ammo box")
        t.check(parent_id(se.id) == npc, "the local box sits in the corpse", tostring(parent_id(se.id)))
        XrrPlayers():SetPeerVar(DONE, "ammo:" .. se.id)
        t.wait(5)
    end,
}
