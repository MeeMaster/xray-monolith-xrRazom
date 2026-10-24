-- Host + peer: the peer leaves, the host kills a stalker and a mutant where the peer
-- stood, and the peer rejoins beside the corpses. The peer's function runs once per
-- join; the host's phase var tells the two entries apart.
local PHASE  = "xrr_test_phase"    -- host -> peer: leave, wait, check
local IDS    = "xrr_test_ids"      -- host -> peer: "a,b"
local RESULT = "xrr_test_result"   -- peer -> host: ok / fail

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

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 300,

    host = function(t)
        local p = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 90, "the peer's avatar")
        local av = obj(avatar)
        local lvid, gvid = av:level_vertex_id(), av:game_vertex_id()

        p:SetPeerVarOf(nick, PHASE, "leave")
        t.wait_until(function() return p:GetPeerCount() == 0 end, 90, "the peer to leave")
        -- Before anything else: a fast rejoin must not read "leave" again.
        p:SetPeerVarOf(nick, PHASE, "wait")

        local ids = {}
        for i, sec in ipairs({ "sim_default_stalker_0", "flesh_weak" }) do
            local v = level.vertex_in_direction(lvid, vector():set(i == 1 and 1 or -1, 0, 0), 4)
            local se = alife():create(sec, level.vertex_position(v), v, gvid)
            ids[i] = se and se.id
        end
        if not (ids[1] and ids[2]) then t.fail("spawn failed") end
        t.wait_until(function() return obj(ids[1]) and obj(ids[2]) end, 30, "the creatures online")
        for _, id in ipairs(ids) do obj(id):kill(db.actor) end
        t.wait_until(function() return not obj(ids[1]):alive() and not obj(ids[2]):alive() end, 10, "the corpses")
        t.check(true, "killed a stalker and a mutant where the peer stood")

        p:SetPeerVarOf(nick, IDS, ids[1] .. "," .. ids[2])
        p:SetPeerVarOf(nick, PHASE, "check")
        t.wait_until(function() return p:GetPeerCount() >= 1 end, 240, "the peer to rejoin")
        t.wait_until(function() return p:GetPeerVarOf(nick, RESULT) ~= "" end, 180, "the peer's verdict")
        t.check(p:GetPeerVarOf(nick, RESULT) == "ok", "peer rejoined beside the corpses", p:GetPeerVarOf(nick, RESULT))

        for _, k in ipairs({ PHASE, IDS, RESULT }) do p:SetPeerVarOf(nick, k, "") end
    end,

    peer = function(t)
        local p = XrrPlayers()
        t.wait_until(function() return p:GetPeerVar(PHASE) ~= "" end, 90, "a phase from the host")
        if p:GetPeerVar(PHASE) == "leave" then
            t.log("leaving so the host can kill where we stood")
            _G.XrrPeerWorldOrphaned = true
            XrrNet():EndSession()
            t.cmd("disconnect")
            t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
        end

        -- The second join.
        t.wait_until(function() return p:GetPeerVar(PHASE) == "check" end, 120, "the host's corpses")
        local ids = {}
        for n in p:GetPeerVar(IDS):gmatch("%d+") do ids[#ids + 1] = tonumber(n) end
        if #ids ~= 2 then t.fail("bad ids: " .. p:GetPeerVar(IDS)) end

        t.wait_until(function() return obj(ids[1]) and obj(ids[2]) end, 60, "the corpses online here")
        local ok = true
        for i, id in ipairs(ids) do
            ok = t.check(not obj(id):alive(), "corpse " .. i .. " arrived dead") and ok
        end
        t.wait(5)
        for i, id in ipairs(ids) do
            ok = t.check(obj(id) ~= nil and not obj(id):alive(), "corpse " .. i .. " stays dead") and ok
        end
        p:SetPeerVar(RESULT, ok and "ok" or "fail")
        -- The var must reach the host before this machine quits.
        t.wait(3)
    end,
}
