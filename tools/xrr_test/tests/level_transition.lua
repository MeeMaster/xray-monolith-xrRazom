-- Host + peer: Zaton -> Jupiter with a peer connected. Both functions run once per
-- level (the VM restarts with each load); level.name() tells the entries apart.
-- On Jupiter the host kills a stalker by the peer, which must see a corpse: the
-- peer's mirrors are gated again on the new level.
local READY = "xrr_test_ready"   -- peer -> host: "1" on Zaton
local IDS   = "xrr_test_ids"     -- host -> peer: the Jupiter stalker
local DONE  = "xrr_test_done"    -- peer -> host: ok / fail

local function obj(id) return id and level.object_by_id(id) end

local function peer_nick_and_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i)
        end
    end
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,

    host = function(t)
        local p = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")

        if level.name() == "zaton" then
            t.wait_until(function() return p:GetPeerVarOf(nick, READY) == "1" end, 120, "the peer live on Zaton")
            p:SetPeerVarOf(nick, READY, "")
            local smart = SIMBOARD.smarts_by_names["jup_b1"]
            local se = smart and alife_object(smart.id)
            if not se then t.fail("no jup_b1 smart terrain") end
            t.log("changing level to Jupiter")
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == "jupiter", "host on Jupiter", level.name())
        t.wait_until(function() local o = obj(avatar) return o and o:position():distance_to(db.actor:position()) < 60 end,
                     60, "the peer's avatar near the host")
        local a = db.actor
        local lvid = level.vertex_in_direction(a:level_vertex_id(), a:direction(), 6)
        local se = alife():create("sim_default_stalker_0", level.vertex_position(lvid), lvid, a:game_vertex_id())
        t.wait_until(function() return se and obj(se.id) end, 30, "the stalker online")
        p:SetPeerVarOf(nick, IDS, tostring(se.id))
        t.wait(6)
        obj(se.id):kill(db.actor)
        t.wait_until(function() return p:GetPeerVarOf(nick, DONE) ~= "" end, 120, "the peer's verdict")
        t.check(p:GetPeerVarOf(nick, DONE) == "ok", "peer saw the Jupiter kill", p:GetPeerVarOf(nick, DONE))
        for _, k in ipairs({ IDS, DONE }) do p:SetPeerVarOf(nick, k, "") end
    end,

    peer = function(t)
        local p = XrrPlayers()
        if level.name() == "zaton" then
            p:SetPeerVar(READY, "1")
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        t.check(level.name() == "jupiter", "peer on Jupiter", level.name())
        local id
        t.wait_until(function() id = tonumber(p:GetPeerVar(IDS)); return id ~= nil end, 120, "the host's Jupiter stalker")
        t.wait_until(function() return obj(id) ~= nil end, 60, "the stalker mirror")
        t.wait_until(function() local o = obj(id) return o and not o:alive() end, 30, "the host's kill")
        t.check(true, "mirror died with the host's kill on the new level")
        p:SetPeerVar(DONE, "ok")
        t.wait(3)
    end,
}
