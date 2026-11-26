-- Host + two peers (-Peer -Peer2 peer2), save "29": one npc-info remove applied through both paths.
-- The host gives a lone stalker npcx_is_companion, takes it offline, brings it back, gives the flag
-- again and removes it. peer holds its dispatch across the online edge and the remove, so its mirror is still offline
-- when the remove is dispatched (the registry path); peer2 holds nothing and its mirror is online
-- (the object path). Both end without the flag in the a-life registry and on the object.
-- peer's window is judged as companion_flag_dismiss.lua judges it: missed, its verdict is "void".
local CTL  = "xrr_t_cf3_ctl"    -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK  = "xrr_t_cf3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_cf3_role"   -- peer -> host: "<run>:<its -xrr_role>"
local KEYS = { CTL, ACK, ROLE }

local FLAG    = "npcx_is_companion"
local STALKER = "sim_default_stalker_0"
local SWITCH_DISTANCE = 40
local HOLD_FRAMES = 20000
local HOLD_SEC    = 20   -- peer's dispatch hold; the host must bring the stalker home and remove inside it
local HOME_SEC    = 30
local STRIP_SEC   = 10
local HOLD_ON = "[xrRazom][test] dispatch hold on"

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist in a save's sidecar: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local function stamped(value) return RUN .. ":" .. value end
local function unstamp(value)
    local prefix = RUN .. ":"
    if value and value:sub(1, #prefix) == prefix then return value:sub(#prefix + 1) end
end

local function obj(id) return id and level.object_by_id(id) end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then return i end
    end
end

-- True once `pred()` holds, false at the deadline; never fails the test.
local function within(t, sec, pred)
    local deadline = time_global() + sec * 1000
    local hit = false
    t.wait_until(function()
        hit = pred() and true or false
        return hit or time_global() >= deadline
    end, sec + 10, "a bounded poll")
    return hit
end

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
end

local function avatar_of(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return obj(players:GetPeerLocalIdAt(i)) end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

-- The nearest smart terrain on this level at least `dist` metres away: a straight-line probe stops at a wall.
local function far_smart(from_obj, dist)
    local graph = game_graph()
    local here = graph:vertex(from_obj:game_vertex_id()):level_id()
    local best, best_distance
    for id in pairs(SIMBOARD.smarts) do
        local se = alife_object(id)
        if se and graph:vertex(se.m_game_vertex_id):level_id() == here then
            local distance = level.vertex_position(se.m_level_vertex_id):distance_to(from_obj:position())
            if distance >= dist and (not best_distance or distance < best_distance) then best, best_distance = se, distance end
        end
    end
    return best
end

local function flag_state(id)
    return string.format("object=%s registry=%s", tostring(obj(id) ~= nil and obj(id):has_info(FLAG)),
                         tostring(alife():has_info(id, FLAG)))
end

local function parse(reply)
    local out = {}
    for key, value in (reply or ""):gmatch("([%w_]+)=([%w_]+)") do out[key] = tonumber(value) or value end
    return out
end

local function next_step(t, after)
    local seq, name, payload
    t.wait_until(function()
        local seen, step, text = (unstamp(XrrPlayers():GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|(.*)$")
        if seen and tonumber(seen) > after then seq, name, payload = tonumber(seen), step, text end
        return seq ~= nil
    end, 400, "the host's next step")
    return seq, name, payload
end

local function ack(seq, reply) XrrPlayers():SetPeerVar(ACK, stamped(seq .. "|" .. reply)) end

-- Peer steps; a handler that answers a later step itself returns that step's seq too.
local handlers = {}

function handlers.home(t, ctx)
    local home = host_avatar()
    if not home then t.fail("no host avatar") end
    t.cmd("xrr_goto " .. home)
    return "ok"
end

function handlers.given(t, ctx, payload)
    local lone = tonumber(payload)
    t.wait_until(function() return obj(lone) and obj(lone):has_info(FLAG) end, 60, "the flag on the lone stalker's mirror")
    return "ok"
end

-- peer: holds its dispatch, acks, and judges the host's next step once the hold ends.
function handlers.away(t, ctx, payload, seq)
    local lone, holder = payload:match("^(%d+)|(%w+)$")
    lone = tonumber(lone)
    t.wait_until(function() return not obj(lone) end, 30, "the lone stalker's mirror offline here")
    if alife_object(lone) == nil then return "no record of the offline mirror" end
    t.log("companion_flag_split_3p: registry holds " .. FLAG .. " while the mirror is offline: "
          .. tostring(alife():has_info(lone, FLAG)))
    if ctx.me ~= holder then return "ok" end

    local mark = #log_lines(t)
    t.cmd("xrr_test_hold_dispatch " .. HOLD_FRAMES)
    t.wait_until(function() return first_after(log_lines(t), mark, HOLD_ON) ~= nil end, 10,
                 "the dispatch hold (is the hook registered?)")
    -- Sends still go up while held; nothing the host sends is dispatched until the release.
    ack(seq, "held")
    t.wait(HOLD_SEC)
    t.cmd("xrr_test_hold_dispatch 0")

    -- The host's "removed" step follows its remove on the stream: heard on an earlier tick than the
    -- mirror's spawn, the remove was dispatched while the mirror was offline.
    local tick, heard_tick, online_tick, registry_at_heard, removed_seq = 0, nil, nil, nil, nil
    t.wait_until(function()
        tick = tick + 1
        if not online_tick and obj(lone) then online_tick = tick end
        if not heard_tick then
            local seen, step = (unstamp(XrrPlayers():GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|")
            if seen and tonumber(seen) > seq and step == "removed" then
                heard_tick, removed_seq = tick, tonumber(seen)
                if not online_tick then registry_at_heard = alife():has_info(lone, FLAG) end
            end
        end
        return heard_tick ~= nil and online_tick ~= nil
    end, 90, "the host's remove and the mirror's online")
    t.wait(3)
    local window = heard_tick < online_tick
    local on_object, in_registry = obj(lone):has_info(FLAG), alife():has_info(lone, FLAG)
    local verdict = (on_object or in_registry) and "fail" or (window and "ok" or "void")
    return string.format("path=registry window=%s heard_tick=%d online_tick=%d registry_at_heard=%s object=%s registry=%s verdict=%s",
        tostring(window), heard_tick, online_tick, tostring(registry_at_heard), tostring(on_object), tostring(in_registry),
        verdict), removed_seq
end

function handlers.online(t, ctx, payload)
    local lone = tonumber(payload)
    t.wait_until(function() return obj(lone) ~= nil end, 30, "the lone stalker's mirror back online here")
    -- The spawned mirror can read its infos a few frames after it appears.
    local flagged = within(t, 5, function() return obj(lone) ~= nil and obj(lone):has_info(FLAG) end)
    return "flag=" .. tostring(flagged) .. " registry=" .. tostring(alife():has_info(lone, FLAG))
end

-- peer2: the remove reaches its online mirror.
function handlers.removed(t, ctx, payload)
    local lone = tonumber(payload)
    local stripped = within(t, STRIP_SEC, function()
        return obj(lone) ~= nil and not obj(lone):has_info(FLAG) and not alife():has_info(lone, FLAG)
    end)
    return string.format("path=object online=%s stripped=%s %s", tostring(obj(lone) ~= nil), tostring(stripped),
                         flag_state(lone))
end

function handlers.final(t, ctx, payload)
    local lone = tonumber(payload)
    t.wait_until(function() return obj(lone) ~= nil end, 30, "the lone stalker's mirror online here")
    t.wait(3)
    return flag_state(lone)
end

function handlers.finish() return "ok" end

return {
    save         = "29",
    timeout      = 700,
    join_timeout = 600,

    host = function(t)
        local peers = tonumber(cli_arg("xrr_peers"))
        if peers ~= 2 then t.fail("needs two peers (-Peer -Peer2 peer2), launched with " .. tostring(peers)) end
        local players = XrrPlayers()
        local who, seq = {}, 0

        t.wait_until(function()
            for i = 1, players:GetPeerCount() do
                local nick = players:GetPeerNicknameAt(i)
                local role = unstamp(players:GetPeerVarOf(nick, ROLE))
                if role == "peer" or role == "peer2" then who[role] = { nick = nick, netid = players:GetPeerNetidAt(i) } end
            end
            return who.peer ~= nil and who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.wait_until(function() return avatar_of(who.peer.nick) and avatar_of(who.peer2.nick) end, 90, "both avatars")
        t.log(string.format("roles: peer=%s peer2=%s", who.peer.nick, who.peer2.nick))

        local switch_was = alife():switch_distance()
        local lone
        t.defer(function()
            alife():set_switch_distance(switch_was)
            if lone and alife_object(lone) then xrr_release_entity(lone) end
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)

        local function send(role, step, payload)
            players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step .. "|" .. (payload or "")))
        end
        local function reply_of(role, at, what, sec)
            local reply
            t.wait_until(function()
                local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == at then reply = text end
                return reply ~= nil
            end, sec or 240, role .. "'s " .. what)
            return reply
        end
        local function ask(roles, step, payload)
            seq = seq + 1
            for _, role in ipairs(roles) do send(role, step, payload) end
            local replies = {}
            for _, role in ipairs(roles) do replies[role] = reply_of(role, seq, step) end
            return replies
        end
        local BOTH = { "peer", "peer2" }

        ask(BOTH, "home")
        t.wait_until(function()
            return t.flat_distance(avatar_of(who.peer.nick):position(), db.actor:position()) < 15
               and t.flat_distance(avatar_of(who.peer2.nick):position(), db.actor:position()) < 15
        end, 120, "both peers' avatars next to the host")
        t.clear_hostiles()

        local actor = db.actor
        local home_lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 8)
        local home = level.vertex_position(home_lvid)
        local se = alife():create(STALKER, home, home_lvid, actor:game_vertex_id())
        if not se then t.fail(STALKER .. " not created") end
        lone = se.id
        t.wait_until(function() return obj(lone) ~= nil end, 60, "the lone stalker online here")
        obj(lone):force_set_goodwill(5000, actor)
        for _, role in ipairs(BOTH) do obj(lone):force_set_goodwill(5000, avatar_of(who[role].nick)) end
        obj(lone):give_info_portion(FLAG)
        ask(BOTH, "given", tostring(lone))

        -- A short switch distance lets the stalker go offline within the level.
        alife():set_switch_distance(SWITCH_DISTANCE)
        local far = far_smart(actor, SWITCH_DISTANCE * 3)
        if not far then t.fail("no smart terrain " .. SWITCH_DISTANCE * 3 .. " m away") end
        alife():teleport_object(lone, far.m_game_vertex_id, far.m_level_vertex_id, level.vertex_position(far.m_level_vertex_id))
        t.wait_until(function() return not obj(lone) and not alife_object(lone).online end, 30, "the lone stalker offline here")

        local away = ask(BOTH, "away", lone .. "|peer")
        if away.peer ~= "held" or away.peer2 ~= "ok" then
            t.fail(string.format("the offline split was not set up: peer=%s peer2=%s", away.peer, away.peer2))
        end
        local held_at = time_global()
        alife():teleport_object(lone, actor:game_vertex_id(), home_lvid, home)
        t.wait_until(function() return obj(lone) ~= nil end, HOME_SEC, "the lone stalker back online here")
        -- Back to the default so the stalker stays online through peer's hold.
        alife():set_switch_distance(switch_was)
        -- xr_motivator's net_spawn strips the flag from a non-companion: given again, peer2's online
        -- mirror holds it when the judged remove goes out.
        t.log("companion_flag_split_3p: host flag after its own online edge: " .. tostring(obj(lone):has_info(FLAG)))
        obj(lone):give_info_portion(FLAG)
        local online = ask({ "peer2" }, "online", tostring(lone)).peer2
        t.check(online:find("^flag=true") ~= nil, "peer2's mirror came back online with the flag before the remove", online)
        obj(lone):disable_info_portion(FLAG)
        local inside = time_global() - held_at
        t.log(string.format("companion_flag_split_3p: remove %d ms after peer's hold was confirmed", inside))
        t.check(not obj(lone):has_info(FLAG), "host: " .. FLAG .. " removed from the lone stalker")
        t.check(inside < HOLD_SEC * 1000, "the remove went in while peer still held its dispatch",
                inside .. " ms of " .. HOLD_SEC * 1000)

        local removed = ask(BOTH, "removed", tostring(lone))
        t.log("companion_flag_split_3p: peer " .. removed.peer .. " | peer2 " .. removed.peer2)
        local offline_peer, online_peer = parse(removed.peer), parse(removed.peer2)
        t.check(online_peer.online == "true" and online_peer.stripped == "true",
                "peer2: the remove stripped its online mirror, object and registry", removed.peer2)
        if t.check(offline_peer.window == "true", "peer: the remove was dispatched while its mirror was offline",
                   removed.peer) then
            t.check(offline_peer.registry_at_heard == "false",
                    "peer: the remove cleared the offline mirror's flag in its registry", removed.peer)
        end
        if offline_peer.verdict == "void" then
            t.log("peer: the flag stays removed after the mirror's online: not judged, the window was missed")
        else
            t.check(offline_peer.verdict == "ok", "peer: the flag stays removed after its mirror came back online",
                    removed.peer)
        end

        local final = ask(BOTH, "final", tostring(lone))
        t.log("companion_flag_split_3p: final peer " .. final.peer .. " | peer2 " .. final.peer2)
        for _, role in ipairs(BOTH) do
            t.check(final[role] == "object=false registry=false", role .. " ends without the flag", final[role])
        end
        t.check(not alife():has_info(lone, FLAG), "host ends without the flag", flag_state(lone))

        ask(BOTH, "finish")
    end,

    peer = function(t)
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local ctx = { me = me }
        t.defer(function() t.cmd("xrr_test_hold_dispatch 0") end)
        XrrPlayers():SetPeerVar(ROLE, stamped(me))
        local last = 0
        while true do
            local seq, name, payload = next_step(t, last)
            local handler = handlers[name]
            if not handler then t.fail("unknown step " .. tostring(name)) end
            local reply, answered = handler(t, ctx, payload, seq)
            last = answered or seq
            ack(last, reply)
            if name == "finish" then
                t.wait(6)
                return
            end
        end
    end,
}
