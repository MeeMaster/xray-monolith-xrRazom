-- Measurement, host + peer: what xr_combat_ignore.is_enemy costs for each target kind.
-- 1. Micro-benchmark over every online stalker, made hostile to both players for the
--    synchronous loop: host as enemy (vanilla body), avatar (identity path), and the old
--    avatar path (on_enemy_eval + relation test) re-created here. Time and Lua garbage.
-- 2. Live: the stalkers nearest the avatar turn hostile to both players for LIVE_SEC; a
--    counting wrapper outside every patch records calls and time per target kind.
-- Logs numbers only. Both players refill their own health meanwhile.
local ROUNDS   = 50
local LIVE_SEC = 25
local FIGHTERS = 4
local DONE     = "xrr_t_cost_done"

local function peer_entry()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            local obj = level.object_by_id(p:GetPeerLocalIdAt(i))
            if obj then return p:GetPeerNicknameAt(i), obj end
        end
    end
end

-- A fixture with few stalkers near the players (GAMMA's test_place) gets two squads in
-- front of the host, friendly until the live phase makes the nearest hostile.
local SQUAD_SECTION = "monolith_sim_squad_novice"
local function spawn_nearby(t, av)
    local near = 0
    for i = 1, 65534 do
        local o = level.object_by_id(i)
        if o and IsStalker(o) and o:alive() and i ~= av:id()
            and o:position():distance_to(av:position()) < 60 then near = near + 1 end
    end
    if near >= FIGHTERS then return {} end
    local a, squads = db.actor, {}
    for k = 1, 2 do
        local lvid = level.vertex_in_direction(a:level_vertex_id(), a:direction(), 15 + 10 * k)
        local sq = alife_create(SQUAD_SECTION, level.vertex_position(lvid), lvid, a:game_vertex_id())
        if sq then
            sq:create_npc(nil, level.vertex_position(lvid), lvid, a:game_vertex_id())
            squads[#squads + 1] = sq
        end
    end
    t.wait_until(function()
        for _, sq in ipairs(squads) do
            if not sq.online then return false end
            for m in sq:squad_members() do if not level.object_by_id(m.id) then return false end end
        end
        return true
    end, 60, "the nearby squads online")
    for _, sq in ipairs(squads) do
        for m in sq:squad_members() do
            local o = level.object_by_id(m.id)
            o:force_set_goodwill(5000, db.actor)
            o:force_set_goodwill(5000, av)
        end
    end
    t.log(string.format("%d stalkers within 60 m: spawned %d squads", near, #squads))
    return squads
end

local function stalkers(av)
    local out = {}
    for i = 1, 65534 do
        local o = level.object_by_id(i)
        if o and IsStalker(o) and o:alive() and i ~= av:id() then out[#out + 1] = o end
    end
    return out
end

local function old_avatar_path(o, av)
    local flags = { override = false, result = false }
    XrrAvatarAwareCall(SendScriptCallback, "on_enemy_eval", o, av, flags)
    if flags.override then return flags.result end
    return o:alive() and av:alive() and o:relation(av) >= 2
end

local function set_hostile(list, av, saved)
    for _, o in ipairs(list) do
        saved[o:id()] = { o:goodwill(db.actor), o:goodwill(av) }
        o:force_set_goodwill(-5000, db.actor)
        o:force_set_goodwill(-5000, av)
    end
end

local function restore(list, av, saved)
    for _, o in ipairs(list) do
        local s = saved[o:id()]
        if s and o:alive() then
            o:force_set_goodwill(s[1], db.actor)
            o:force_set_goodwill(s[2], av)
        end
    end
end

local function bench(list, fn, target)
    local timer = profile_timer()
    collectgarbage("collect")
    collectgarbage("stop")
    local kb0 = collectgarbage("count")
    timer:start()
    for _ = 1, ROUNDS do
        for _, o in ipairs(list) do fn(o, target) end
    end
    timer:stop()
    local kb = collectgarbage("count") - kb0
    collectgarbage("restart")
    local calls = ROUNDS * #list
    return timer:time() / calls, kb * 1024 / calls
end

local function refill()
    if db.actor:alive() then db.actor:set_health_ex(1) end
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local nick, av
        t.wait_until(function() nick, av = peer_entry() return av ~= nil end, 90, "the peer's avatar")
        local squads = spawn_nearby(t, av)
        local all = stalkers(av)
        local is_enemy = xr_combat_ignore.is_enemy

        local saved = {}
        set_hostile(all, av, saved)
        local us_h, b_h = bench(all, is_enemy, db.actor)
        local us_p, b_p = bench(all, is_enemy, av)
        local us_o, b_o = bench(all, old_avatar_path, av)
        restore(all, av, saved)
        t.log(string.format("bench (%d stalkers x %d): host %.2f us %.0f B/call | avatar now %.2f us %.0f B/call"
            .. " | avatar old %.2f us %.0f B/call", #all, ROUNDS, us_h, b_h, us_p, b_p, us_o, b_o))

        table.sort(all, function(a, b)
            return a:position():distance_to_sqr(av:position()) < b:position():distance_to_sqr(av:position())
        end)
        local fighters = {}
        for i = 1, math.min(FIGHTERS, #all) do fighters[i] = all[i] end

        local stats = { host = { 0, profile_timer() }, avatar = { 0, profile_timer() }, other = { 0, profile_timer() } }
        local inner = xr_combat_ignore.is_enemy
        xr_combat_ignore.is_enemy = function(obj, enemy, no_memory)
            local id = enemy and enemy:id()
            local s = id == 0 and stats.host or (id == av:id() and stats.avatar or stats.other)
            s[1] = s[1] + 1
            s[2]:start()
            local r = inner(obj, enemy, no_memory)
            s[2]:stop()
            return r
        end

        local fsaved = {}
        set_hostile(fighters, av, fsaved)
        local frames, stop = 0, time_global() + LIVE_SEC * 1000
        while time_global() < stop do
            refill()
            frames = frames + 1
            t.wait(0.02)
        end
        xr_combat_ignore.is_enemy = inner
        for _, o in ipairs(fighters) do
            local be = o:alive() and o:best_enemy()
            t.log(string.format("fighter %s: alive=%s sees host=%s peer=%s best_enemy=%s rel host=%d peer=%d",
                o:name(), tostring(o:alive()), tostring(o:alive() and o:see(db.actor)),
                tostring(o:alive() and o:see(av)), be and be:name() or "none",
                o:relation(db.actor), o:relation(av)))
        end
        restore(fighters, av, fsaved)

        for _, k in ipairs({ "host", "avatar", "other" }) do
            local n, tm = stats[k][1], stats[k][2]:time()
            t.log(string.format("live %ds, %d fighters, %d frames: %-6s %5d calls (%.1f/s)  %.0f us total"
                .. "  %.2f us/call  %.3f ms/s", LIVE_SEC, #fighters, frames, k, n, n / LIVE_SEC, tm,
                n > 0 and tm / n or 0, tm / 1000 / LIVE_SEC))
        end
        for _, sq in ipairs(squads) do sq:remove_squad() end
        t.wait_until(function()
            for _, sq in ipairs(squads) do if alife_object(sq.id) then return false end end
            return true
        end, 30, "the spawned squads released")
        XrrPlayers():SetPeerVarOf(nick, DONE, "1")
        t.wait(3)
        XrrPlayers():SetPeerVarOf(nick, DONE, "")
        t.check(true, "measured")
    end,

    peer = function(t)
        local p = XrrPlayers()
        local stop = time_global() + 200000
        while p:GetPeerVar(DONE) ~= "1" and time_global() < stop do
            refill()
            t.wait(0.02)
        end
        t.wait(2)
    end,
}
