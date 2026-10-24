-- Host + peer: the host ends the session with the peer connected, beside a live
-- stalker mirror and a corpse, then plays on solo. The peer must see the reset and
-- tear its world down without a crash; the host's avatar of the peer stays gated.
local IDS  = "xrr_test_ids"    -- host -> peer: "a,b"
local SEEN = "xrr_test_seen"   -- peer -> host: "1" once both mirrors are here

local function obj(id) return id and level.object_by_id(id) end

-- The roster calls are 1-based.
local function peer_nick_and_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i)
        end
    end
end

local function spawn_ahead(section, dist, angle)
    local a = db.actor
    local dir = vector_rotate_y(a:direction(), angle)
    local lvid = level.vertex_in_direction(a:level_vertex_id(), dir, dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, a:game_vertex_id())
    return se and se.id
end

return {
    save    = "test_place",
    timeout = 360,

    host = function(t)
        local p = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 90, "the peer's avatar")

        local a = spawn_ahead("sim_default_stalker_0", 7, 0)
        local b = spawn_ahead("flesh_weak", 9, 40)
        if not (a and b) then t.fail("spawn failed") end
        t.wait_until(function() return obj(a) and obj(b) end, 30, "the creatures online")
        obj(b):kill(db.actor)
        obj(a):force_set_goodwill(5000, db.actor)
        obj(a):force_set_goodwill(5000, obj(avatar))
        p:SetPeerVarOf(nick, IDS, a .. "," .. b)
        t.wait_until(function() return p:GetPeerVarOf(nick, SEEN) == "1" end, 90, "the peer to see both mirrors")
        p:SetPeerVarOf(nick, IDS, "")
        p:SetPeerVarOf(nick, SEEN, "")

        local av = obj(avatar)
        local av_pos = av and vector():set(av:position())
        XrrNet():EndSession()
        t.check(not XrrIsHosted(), "host no longer hosting")
        t.check(p:GetPeerCount() == 0, "no peers registered")

        t.wait(10)
        t.check(db.actor:alive() and level.present(), "host plays on solo")
        local sa = alife_object(a)
        t.check(obj(a) ~= nil and obj(a):alive(), "host's own stalker still runs",
                string.format("object=%s alive=%s record=%s online=%s",
                              tostring(obj(a) ~= nil), tostring(obj(a) and obj(a):alive()),
                              tostring(sa ~= nil), tostring(sa and sa.online)))
        local av_now = obj(avatar)
        if av_now and av_pos then
            t.log(string.format("avatar after the end: present, moved %.2f m", av_now:position():distance_to(av_pos)))
        else
            t.log("avatar after the end: gone")
        end
    end,

    peer = function(t)
        XrrNet():ClearPendingError()
        local p = XrrPlayers()
        local ids = {}
        t.wait_until(function()
            ids = {}
            for n in p:GetPeerVar(IDS):gmatch("%d+") do ids[#ids + 1] = tonumber(n) end
            return #ids == 2
        end, 90, "the host's creature ids")
        t.wait_until(function() return obj(ids[1]) and obj(ids[2]) end, 60, "both mirrors here")
        t.wait_until(function() return obj(ids[1]):alive() and not obj(ids[2]):alive() end, 20, "a live mirror and a corpse")
        t.check(true, "a live mirror and a corpse beside the peer")
        p:SetPeerVar(SEEN, "1")

        -- Every tick, never inside t.wait: the level unloads a frame or two after the reset.
        t.wait_until(function() return XrrNet():PendingError() ~= "" end, 90, "the host to end the session")
        t.check(true, "session reset seen: " .. XrrNet():PendingError())
    end,
}
