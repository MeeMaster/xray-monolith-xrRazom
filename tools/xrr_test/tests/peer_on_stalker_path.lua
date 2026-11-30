-- Host + peer: a hostile stalker's "player on the path" evaluator counts the peer
-- (CStalkerPropertyEvaluatorPlayerOnThePath). The host walks away so only the peer can be on
-- the path; the peer keeps itself just ahead of the stalker while it moves in combat.
-- The evaluator's id is not exported; it sits right before property_critically_wounded.
local PHASE = "xrr_t_path_phase"   -- host -> peer: "block:<id>" | "end"
local FAR_M = 60
local AHEAD_M = 1.2
local WATCH_SEC = 60

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), level.object_by_id(players:GetPeerLocalIdAt(i))
        end
    end
end

local function move_away_from(t, anchor)
    for _ = 1, 6 do
        if db.actor:position():distance_to(anchor) >= FAR_M then return end
        local best, best_distance
        for k = 0, 7 do
            local angle = k * math.pi / 4
            local dir = vector():set(math.cos(angle), 0, math.sin(angle))
            local pos = level.vertex_position(level.vertex_in_direction(db.actor:level_vertex_id(), dir, 50))
            local distance = pos:distance_to(anchor)
            if not best_distance or distance > best_distance then best, best_distance = pos, distance end
        end
        db.actor:set_actor_position(best)
        t.wait(0.5)
    end
end

return {
    save    = "test_place",
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, home
        local spawned = {}
        t.defer(function()
            for _, id in ipairs(spawned) do
                if alife_object(id) then xrr_release_entity(id) end
            end
            if home then db.actor:set_actor_position(home) end
            if nick then players:SetPeerVarOf(nick, PHASE, "") end
        end)
        t.wait_until(function()
            nick, avatar = peer_slot()
            return nick and nick ~= "" and avatar ~= nil
        end, 90, "the peer's avatar")
        t.clear_hostiles()
        home = db.actor:position()
        move_away_from(t, avatar:position())

        local lvid = level.vertex_in_direction(avatar:level_vertex_id(), avatar:direction(), 10)
        local se = alife_create("sim_default_bandit_0", level.vertex_position(lvid), lvid, avatar:game_vertex_id())
        spawned[1] = se.id
        t.wait_until(function() return level.object_by_id(se.id) ~= nil end, 60, "the stalker online")
        local npc = level.object_by_id(se.id)
        npc:force_set_goodwill(-5000, avatar)

        local combat = cast_planner(npc:motivation_action_manager():action(stalker_ids.action_combat_planner))
        if not combat then t.fail("no combat planner") end
        local evaluator = combat:evaluator(stalker_ids.property_critically_wounded - 1)
        players:SetPeerVarOf(nick, PHASE, "block:" .. se.id)

        local on_path, samples, moved, near, saw, nearest_host = 0, 0, 0, 0, 0, 1e9
        local last = npc:position()
        local stop = time_global() + WATCH_SEC * 1000
        while time_global() < stop and npc:alive() and on_path < 3 do
            t.wait(0.1)
            samples = samples + 1
            local enemy = npc:best_enemy()
            local pos = npc:position()
            if pos:distance_to(last) > 0.02 then moved = moved + 1 end
            last = vector():set(pos)
            if pos:distance_to(avatar:position()) < 2.5 then near = near + 1 end
            if npc:see(avatar) then saw = saw + 1 end
            nearest_host = math.min(nearest_host, pos:distance_to(db.actor:position()))
            if enemy and evaluator:evaluate() then on_path = on_path + 1 end
        end
        t.log(string.format("%d samples: moving %d, peer within 2.5 m %d, peer seen %d, on the path %d; host never nearer than %.0f m",
                            samples, moved, near, saw, on_path, nearest_host))
        t.check(nearest_host > 5, "the host was never on the path itself", string.format("%.1f m", nearest_host))
        -- A hit proves itself; only a miss needs the premise.
        if on_path == 0 and (moved < 10 or near < 5 or saw < 5) then
            t.check(false, "the stalker moved with the visible peer ahead of it",
                    string.format("moving %d, near %d, seen %d", moved, near, saw))
        else
            t.check(on_path > 0, "the peer counts as on the stalker's path")
        end
        players:SetPeerVarOf(nick, PHASE, "end")
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        while true do
            local phase = players:GetPeerVar(PHASE)
            if phase == "end" then break end
            local npc = level.object_by_id(tonumber(phase:match("^block:(%d+)$")) or -1)
            if npc and npc:alive() then
                local pos, dir = npc:position(), npc:direction()
                local ahead = vector():set(pos.x + dir.x * AHEAD_M, pos.y, pos.z + dir.z * AHEAD_M)
                if db.actor:position():distance_to(ahead) > 0.5 then db.actor:set_actor_position(ahead) end
            end
            t.wait(0.1)
        end
    end,
}
