-- Host + peer: a burer raises its shield only against a player that sees it
-- (CMonsterEnemyManager::enemy_see_me_now), the peer included. The host walks away, spawns a
-- burer in front of the peer, and wounds it in the avatar's name; a wound that costs no health
-- is the shield. Facing it must bring the shield up, facing away must not.
local PHASE = "xrr_t_seen_phase"   -- host -> peer: "facing:<id>" | "away:<id>" | "end"
local FAR_M = 60
local SPAWN_M = 12
local HIT_BONE = "bip01_spine"
local SPELL_SEC = 35
local WOUND_MS = 400
local UNSEEN_MS = 1500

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

local function wound(obj, by)
    local hit_data = hit()
    hit_data.draftsman = by
    -- Not fire_wound: the skin armour takes a script hit, which has no armour piercing.
    hit_data.type = hit.shock
    hit_data.power = 0.1
    hit_data.impulse = 1
    hit_data.direction = vector():sub(obj:position(), by:position()):normalize()
    hit_data:bone(HIT_BONE)
    obj:hit(hit_data)
end

return {
    save    = "test_place",
    timeout = 300,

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
        t.check(db.actor:position():distance_to(avatar:position()) >= FAR_M - 10, "the host is out of the fight",
                string.format("%.0f m", db.actor:position():distance_to(avatar:position())))

        -- A shield raised while the avatar has not seen the burer for UNSEEN_MS is raised "blind".
        local function spell(name)
            local lvid = level.vertex_in_direction(avatar:level_vertex_id(), avatar:direction(), SPAWN_M)
            local se = alife_create("burer_normal", level.vertex_position(lvid), lvid, avatar:game_vertex_id())
            spawned[#spawned + 1] = se.id
            t.wait_until(function() return level.object_by_id(se.id) ~= nil end, 60, name .. ": the burer online")
            local burer = level.object_by_id(se.id)
            players:SetPeerVarOf(nick, PHASE, name .. ":" .. se.id)
            t.wait(3)
            local fought, raised, blind, unseen, samples = 0, 0, 0, 0, 0
            local last_seen, shielded = time_global(), false
            local trace = {}
            local stop = time_global() + SPELL_SEC * 1000
            while time_global() < stop and burer:alive() do
                if burer.health < 0.3 then burer:set_health_ex(1) end
                local enemy = burer:get_enemy()
                local before = burer.health
                wound(burer, avatar)
                local settle = time_global() + WOUND_MS
                while time_global() < settle do
                    if avatar:see(burer) then last_seen = time_global() end
                    t.wait(0.05)
                end
                samples = samples + 1
                local out_of_sight = time_global() - last_seen > UNSEEN_MS
                if out_of_sight then unseen = unseen + 1 end
                if enemy and enemy:id() == avatar:id() then fought = fought + 1 end
                local blocked = burer.health >= before - 0.0005
                if blocked and not shielded then
                    raised = raised + 1
                    if out_of_sight then blind = blind + 1 end
                end
                shielded = blocked
                trace[#trace + 1] = (blocked and "B" or "h") .. (out_of_sight and "-" or "+")
            end
            t.log(string.format("%s: %d samples, %d with the peer as enemy, %d out of sight; shield raised %d times, %d blind; health %.2f",
                                name, samples, fought, unseen, raised, blind, burer.health))
            t.log(name .. ": " .. table.concat(trace, " ") .. "   (B blocked, h hurt, - unseen)")
            xrr_release_entity(se.id)
            t.wait(2)
            return fought, raised, blind, unseen
        end

        local fought, raised, blind, unseen = spell("facing")
        t.check(fought >= 5, "facing: the burer fought the peer", tostring(fought))
        t.check(raised > 0, "facing: the shield went up")

        fought, raised, blind, unseen = spell("away")
        t.check(fought >= 5, "away: the burer fought the peer", tostring(fought))
        t.check(unseen >= 10, "away: the peer kept the burer out of sight", unseen .. " samples")
        t.check(blind == 0, "away: no shield raised unseen", blind .. " of " .. raised)
        players:SetPeerVarOf(nick, PHASE, "end")
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function turn(dir)
            db.actor:set_actor_direction(-dir:getH())
        end
        local home, logged
        while true do
            local phase = players:GetPeerVar(PHASE)
            if phase == "end" then break end
            local side, id = phase:match("^(%a+):(%d+)$")
            local burer = id and level.object_by_id(tonumber(id))
            if burer then
                home = home or db.actor:position()
                -- Its gravity wave throws the player about.
                db.actor:set_actor_position(home)
                local dir = vector():sub(burer:position(), db.actor:position()):normalize()
                if side == "away" then dir = vector():set(-dir.x, 0, -dir.z) end
                turn(dir)
            end
            t.wait(0.1)
            if burer and logged ~= side then
                logged = side
                local cam = device().cam_dir
                local to = vector():sub(burer:position(), db.actor:position()):normalize()
                t.log(string.format("%s: camera against the burer %.2f (1 = at it)", side, cam.x * to.x + cam.z * to.z))
            end
        end
    end,
}
