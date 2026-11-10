-- Co-op frame cost by peer position, for tools\optick\gamma_coop_profile.ps1: P0 with no peer
-- (solo, before READY, so test.ps1 has not launched the peer yet), then P1 4 m, P2 ~150 m and
-- P3 ~600 m (the peer at smart terrains), P4 a round-trip level transition. 40 extra creatures
-- fight near the host for the whole run, so the host's own AI load stays put and only the peer's
-- situation changes. At each measure point the host writes a request file the script answers
-- with a 10 s Optick capture, while both roles time their own frames. The Lua VM restarts with
-- each load, so the host keeps its phase in a state file.
local RUN      = command_line():match("%-xrr_run%s+(%S+)") or "1"
local STRESS   = 40
local SETTLE   = 20
local WINDOW   = 10
local AWAY     = "jup_b1"
local PHASE    = "xrr_t_prof_phase"   -- host -> peer: "<seq>|go|x,y,z,fx,fz" / "<seq>|measure|<name>" / "<seq>|done"
local ACK      = "xrr_t_prof_ack"     -- peer -> host: the seq it finished
local RES      = "xrr_t_prof_res"     -- peer -> host: "<name>|frames|mean|worst|creatures|heap_kb"

local function logs_path(name) return getFS():update_path("$logs$", "") .. name end
local STATE = logs_path("xrr_prof_state_" .. RUN .. ".txt")

-- The game's Lua has no os.remove: an empty state file is a cleared one.
local function read_state()
    local f, s = io.open(STATE, "r"), {}
    if not f then return s end
    for l in f:lines() do
        local k, v = l:match("^([^=]+)=(.*)$")
        if k then s[k] = v end
    end
    f:close()
    return s
end

local function write_state(s)
    local f = io.open(STATE, "w")
    for k, v in pairs(s) do f:write(k, "=", v, "\n") end
    f:close()
end

local function exists(path)
    local f = io.open(path, "r")
    if f then f:close() end
    return f ~= nil
end

-- Frame count, mean and worst frame (ms) over sec: the predicate runs once per actor update.
local function frame_stats(t, sec)
    local last = time_global()
    local stop, n, worst = last + sec * 1000, 0, 0
    t.wait_until(function()
        local now = time_global()
        n, worst = n + 1, math.max(worst, now - last)
        last = now
        return now >= stop
    end, sec + 60, "the frame window")
    return n, sec * 1000 / math.max(n, 1), worst
end

local function creatures_online()
    local n = 0
    level.iterate_nearest(db.actor:position(), 1000, function(o)
        if (IsStalker(o) or IsMonster(o)) and o:alive() and o:id() ~= 0 then n = n + 1 end
    end)
    return n
end

local function grid_walk(vid, dir, dist)
    local v = level.vertex_in_direction(vid, dir, dist)
    return level.vertex_position(v), v
end

local function rotated(dir, deg)
    local r = math.rad(deg)
    local c, s = math.cos(r), math.sin(r)
    return vector():set(dir.x * c - dir.z * s, 0, dir.x * s + dir.z * c)
end

local function flat(v) return vector():set(v.x, 0, v.z):normalize() end

local function on_this_level(sm)
    local gg = game_graph()
    return gg:vertex(sm.m_game_vertex_id):level_id() == gg:vertex(db.actor:game_vertex_id()):level_id()
end

-- Close by: a grid step beside the host. Farther: the smart terrain on this level nearest to
-- dist, preferring one at or beyond it; a grid walk stops at the first obstacle.
local function spot_at(dist)
    local a = db.actor
    if dist < 20 then
        local pos = grid_walk(a:level_vertex_id(), rotated(flat(a:direction()), 90), dist)
        return pos, pos:distance_to(a:position()), "grid"
    end
    local best, best_err, name
    for n, sm in pairs(SIMBOARD.smarts_by_names) do
        if on_this_level(sm) then
            local pos = level.vertex_position(sm.m_level_vertex_id)
            local d = pos:distance_to(a:position())
            local err = d >= dist and d - dist or (dist - d) * 3
            if not best_err or err < best_err then best, best_err, name = pos, err, n end
        end
    end
    return best, best:distance_to(a:position()), name
end

-- Extra creatures 40 m ahead of the host, in three groups, kept topped up to STRESS alive.
local GROUPS = {
    { "sim_default_bandit_2", "sim_default_bandit_3" },
    { "sim_default_duty_2",   "sim_default_duty_3" },
    { "dog_normal", "pseudodog_normal", "flesh_normal", "boar_normal" },
}

-- File scope: solo(t) and host(t) share one VM until the first level change.
local stress = { ids = {}, spawned = 0 }

local function stress_centers()
    local a = db.actor
    local fwd = flat(a:direction())
    local _, mid = grid_walk(a:level_vertex_id(), fwd, 40)
    local side = vector():set(-fwd.z, 0, fwd.x)
    local centers = {}
    for g, off in ipairs({ -25, 25, 0 }) do
        local _, v = grid_walk(mid, off < 0 and vector():set(-side.x, 0, -side.z) or side, math.abs(off))
        centers[g] = v
    end
    return centers
end

local function stress_alive()
    local n = 0
    for _, id in ipairs(stress.ids) do
        local se = alife():object(id)
        if se and se:alive() then n = n + 1 end
    end
    return n
end

local function stress_top_up()
    for _ = stress_alive() + 1, STRESS do
        if stress.spawned >= 4 * STRESS then return end
        stress.spawned = stress.spawned + 1
        local g = (stress.spawned - 1) % #GROUPS + 1
        local sec = GROUPS[g][math.random(#GROUPS[g])]
        if ini_sys:section_exist(sec) then
            local pos, v = grid_walk(stress.centers[g], rotated(vector():set(1, 0, 0), math.random(0, 359)), math.random(2, 15))
            local se = alife_create(sec, pos, v, db.actor:game_vertex_id())
            if se then stress.ids[#stress.ids + 1] = se.id end
        end
    end
end

-- Waits sec, topping the creatures up every 5 s while they can be (the home level, same VM).
local function stress_wait(t, sec)
    for _ = 1, math.ceil(sec / 5) do
        if stress.centers then stress_top_up() end
        t.wait(5)
    end
end

local function stress_release(t)
    local sim, n = alife(), 0
    for _, id in ipairs(stress.ids) do
        local se = sim:object(id)
        if se then sim:release(se, true); n = n + 1 end
    end
    t.log("stress: released " .. n .. " of " .. #stress.ids)
end

local function peer_nick()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i) end
    end
end

-- One measure point: an Optick capture the script takes on request, the host's own frames
-- over the same window, and the peer's when one is in.
local function measure(t, name, ctl)
    local req = logs_path("xrr_prof_req_" .. RUN .. "_" .. name)
    local started = logs_path("xrr_prof_started_" .. RUN .. "_" .. name)
    local done = logs_path("xrr_prof_done_" .. RUN .. "_" .. name)
    local f = io.open(req, "w"); f:write(name); f:close()
    t.wait_until(function() return exists(started) end, 60, "the capture of " .. name .. " to start")
    if ctl then ctl.send("measure|" .. name) end
    local n, mean, worst = frame_stats(t, WINDOW)
    t.log(string.format("MEASURE %s host frames %d mean %.2f ms worst %d ms creatures %d lua_heap_kb %d",
                        name, n, mean, worst, creatures_online(), collectgarbage("count")))
    t.wait_until(function() return exists(done) end, 240, "the capture of " .. name .. " to be saved")
    if ctl then
        ctl.wait_ack(120)
        t.log("MEASURE " .. name .. " peer " .. XrrPlayers():GetPeerVarOf(ctl.nick, RES))
    end
end

-- Host -> peer commands, each acknowledged by its sequence number.
local function peer_control(t)
    local p, nick = XrrPlayers(), nil
    t.wait_until(function() nick = peer_nick() return nick ~= nil and nick ~= "" end, 120, "the peer's name")
    local seq = 0
    local ctl = { nick = nick }
    function ctl.send(cmd)
        seq = seq + 1
        p:SetPeerVarOf(nick, PHASE, seq .. "|" .. cmd)
    end
    function ctl.wait_ack(sec)
        t.wait_until(function() return p:GetPeerVarOf(nick, ACK) == tostring(seq) end, sec, "the peer's ack " .. seq)
    end
    function ctl.clear()
        for _, k in ipairs({ PHASE, ACK, RES }) do p:SetPeerVarOf(nick, k, "") end
    end
    ctl.clear()
    return ctl
end

local function place_peer(t, ctl, dist)
    local spot, d, where = spot_at(dist)
    local face = flat(vector():set(db.actor:position().x - spot.x, 0, db.actor:position().z - spot.z))
    ctl.send(string.format("go|%.2f,%.2f,%.2f,%.3f,%.3f", spot.x, spot.y, spot.z, face.x, face.z))
    ctl.wait_ack(60)
    t.log(string.format("peer placed %.0f m from the host (asked %d) at %s", d, dist, where))
end

local function change_level(t, s, pos, lvid, gvid, label)
    s.changed_at = tostring(time_global())
    s.ids = table.concat(stress.ids, ",")
    write_state(s)
    t.log("changing level for " .. label)
    ChangeLevel(pos, lvid, gvid, vector():set(0, 0, 0))
    t.wait(1e6)   -- this VM dies with the load
end

-- The run is minutes long among fighting creatures. g_god exists only with -dbg (GAMMA's MO2
-- profile passes it); a role that cannot be made immune says so in its log.
local function god_mode(t)
    t.cmd("g_god on")
    local ok, on = pcall(function() return get_console():get_bool("g_god") end)
    t.log("god mode " .. ((ok and on) and "on" or "NOT available"))
end

local function arrival(t, s, ctl, name)
    t.log(string.format("ARRIVAL %s on %s: %.1f s from the level change to the peer joined",
                        name, level.name(), (time_global() - tonumber(s.changed_at)) / 1000))
    measure(t, name, ctl)
end

return {
    save         = "test_place",
    timeout      = 900,
    join_timeout = 600,

    solo = function(t)
        god_mode(t)
        if read_state().step then return end   -- a later level entry: P0 was taken on the first
        local a = db.actor
        local s = {
            step = "coop",
            home_level = level.name(),
            home = string.format("%.2f,%.2f,%.2f,%d,%d", a:position().x, a:position().y, a:position().z,
                                 a:level_vertex_id(), a:game_vertex_id()),
        }
        stress.centers = stress_centers()
        stress_wait(t, SETTLE)
        t.log(string.format("stress: %d alive near the host on %s", stress_alive(), level.name()))
        measure(t, "P0_solo", nil)
        s.ids = table.concat(stress.ids, ",")
        write_state(s)
    end,

    host = function(t)
        local s = read_state()
        if #stress.ids == 0 then
            for id in (s.ids or ""):gmatch("%d+") do stress.ids[#stress.ids + 1] = tonumber(id) end
        end
        local ctl = peer_control(t)

        if s.step == "coop" then
            for _, ph in ipairs({ { "P1_near", 4 }, { "P2_150m", 150 }, { "P3_far", 600 } }) do
                place_peer(t, ctl, ph[2])
                stress_wait(t, SETTLE)
                measure(t, ph[1], ctl)
            end
            ctl.clear()
            local smart = SIMBOARD.smarts_by_names[AWAY]
            local se = smart and alife_object(smart.id)
            if not se then return t.fail("no " .. AWAY .. " smart terrain") end
            s.step = "away"
            change_level(t, s, se.position, se.m_level_vertex_id, se.m_game_vertex_id, "P4a")
        elseif s.step == "away" then
            arrival(t, s, ctl, "P4a_arrive_" .. level.name())
            ctl.clear()
            t.wait(SETTLE)
            local x, y, z, lvid, gvid = s.home:match("^([^,]+),([^,]+),([^,]+),(%d+),(%d+)$")
            s.step = "back"
            change_level(t, s, vector():set(tonumber(x), tonumber(y), tonumber(z)), tonumber(lvid), tonumber(gvid), "P4b")
        elseif s.step == "back" then
            t.check(level.name() == s.home_level, "back on the home level", level.name())
            arrival(t, s, ctl, "P4b_arrive_" .. level.name())
            stress_release(t)
            ctl.send("done")
            ctl.wait_ack(60)
            ctl.clear()
            write_state({})
        else
            t.fail("no profile state: " .. STATE)
        end
    end,

    peer = function(t)
        god_mode(t)
        local p, seen = XrrPlayers(), ""
        while true do
            local v
            t.wait_until(function() v = p:GetPeerVar(PHASE) return v ~= "" and v ~= seen end, 900, "the host's next step")
            seen = v
            local seq, cmd, arg = v:match("^(%d+)|(%a+)|?(.*)$")
            if cmd == "done" then
                p:SetPeerVar(ACK, seq)
                break
            elseif cmd == "go" then
                local x, y, z, fx, fz = arg:match("^([^,]+),([^,]+),([^,]+),([^,]+),([^,]+)$")
                db.actor:set_actor_position(vector():set(tonumber(x), tonumber(y), tonumber(z)))
                db.actor:set_actor_direction(-vector():set(tonumber(fx), 0, tonumber(fz)):getH())
                t.wait(2)
            elseif cmd == "measure" then
                local n, mean, worst = frame_stats(t, WINDOW)
                local res = string.format("%s|frames %d|mean %.2f ms|worst %d ms|creatures %d|lua_heap_kb %d",
                                          arg, n, mean, worst, creatures_online(), collectgarbage("count"))
                t.log("MEASURE " .. res)
                p:SetPeerVar(RES, res)
            end
            p:SetPeerVar(ACK, seq)
        end
    end,
}
