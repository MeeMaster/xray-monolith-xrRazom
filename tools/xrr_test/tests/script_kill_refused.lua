-- Host + peer: the peer's script kills of what is the host's are refused, its kill of
-- its own record still works, and the host's own kill reaches the peer. Run with -Peer.
--   online   peer: npc:kill(npc) and npc:kill(db.actor) on an online stalker mirror, and
--            kill on the host's avatar, leave both alive, each with its refusal line;
--            se:kill on its own task shadow kills the shadow with no refusal line;
--            host: the stalker and its actor are alive
--   offline  host: its own flags take the stalker offline; peer: se:kill on that offline
--            record leaves its health as it was, with its refusal line
--   host     host: npc:kill(npc) on a second stalker kills it; peer: its mirror dies, and
--            the peer's [RPC-out] lines count no PEER_NPC_K
local PHASE  = "xrr_sckr_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_sckr_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local SHADOW_KEY = 65011           -- the shadow's dedup key; no host id is this high here
local peer_shadow                  -- set while the peer's task shadow exists, for the defer

local function obj(id) return id and level.object_by_id(id) end

local function alive(id)
    local object = obj(id)
    return object ~= nil and object:alive()
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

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

-- One launch log spans the suite and ids recycle, so only lines after `from` count.
local function count_since(lines, from, needle, also)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and (not also or lines[i]:find(also, 1, true)) then
            count = count + 1
        end
    end
    return count
end

local function refusal(kind, id)
    return "[xrRazom][authority] " .. kind .. " blocked on peer: id=" .. id .. " "
end

-- The refusal log names three per frame: one call per frame keeps every line.
local function next_frame(t)
    local frame = device().frame
    t.wait_until(function() return device().frame > frame end, 5, "the next frame")
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 120, "the peer's verdict on " .. name)
    local verdict = players:GetPeerVarOf(nick, RESULT)
    t.check(verdict == name .. "|ok", "peer: " .. name, verdict)
end

local function spawn_ahead(section, dist, angle)
    local actor = db.actor
    local lvid = level.vertex_in_direction(actor:level_vertex_id(), vector_rotate_y(actor:direction(), angle), dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, actor:game_vertex_id())
    return se and se.id
end

-- Peer

local function peer_wait_phase(t, name, timeout)
    local payload
    t.wait_until(function()
        local phase_name, rest = XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|(.*)$")
        if phase_name == name then payload = rest return true end
        return false
    end, timeout or 180, "the host's " .. name .. " phase")
    return payload
end

local function peer_report(name, ok)
    XrrPlayers():SetPeerVar(RESULT, name .. "|" .. (ok and "ok" or "fail"))
end

-- Each call in its own frame; every one must leave its own refusal line.
local function refused_calls(t, id, calls)
    local mark = #log_lines(t)
    local expected = {}
    for _, call in ipairs(calls) do
        call.call()
        expected[call.kind] = (expected[call.kind] or 0) + 1
        next_frame(t)
    end
    local lines = log_lines(t)
    local ok = true
    for kind, want in pairs(expected) do
        local got = count_since(lines, mark, refusal(kind, id))
        ok = t.check(got >= want, "peer: " .. kind .. " refusal logged",
            string.format("%d of %d '%s' lines", got, want, refusal(kind, id))) and ok
    end
    return ok
end

local function peer_online(t, npc)
    t.wait_until(function() return alive(npc) end, 60, "the stalker's mirror online")
    local ok = refused_calls(t, npc, {
        { kind = "obj:kill", call = function() obj(npc):kill(obj(npc)) end },
        { kind = "obj:kill", call = function() obj(npc):kill(db.actor) end },
    })

    local avatar = host_avatar()
    ok = t.check(alive(avatar), "online: the host's avatar is alive here", tostring(avatar)) and ok
    if alive(avatar) then
        ok = refused_calls(t, avatar, {
            { kind = "obj:kill", call = function() obj(avatar):kill(obj(avatar)) end },
        }) and ok
    end

    t.wait(3)
    ok = t.check(alive(npc), "online: the mirror is alive after the kills") and ok
    local se = alife_object(npc)
    ok = t.check(se ~= nil and se:alive(), "online: the mirror's record is alive") and ok
    ok = t.check(alive(avatar), "online: the host's avatar is alive after the kill") and ok

    local pos = db.actor:position()
    local shadow = xrr_net_client.xrr_create_shadow_npc(SHADOW_KEY, "sim_default_stalker_0", pos.x, pos.y, pos.z,
        db.actor:level_vertex_id(), db.actor:game_vertex_id())
    peer_shadow = shadow
    local shadow_se = shadow and alife_object(shadow)
    ok = t.check(shadow_se ~= nil, "online: a task shadow is created here", tostring(shadow)) and ok
    if shadow_se then
        local mark = #log_lines(t)
        shadow_se:kill()
        next_frame(t)
        local refused = count_since(log_lines(t), mark, refusal("se:kill", shadow))
        ok = t.check(not alife_object(shadow):alive(), "online: se:kill kills the peer's own task shadow",
            string.format("health %.2f", alife_object(shadow):health())) and ok
        ok = t.check(refused == 0, "online: no refusal line for the own shadow", refused .. " lines") and ok
        xrr_release_direct(shadow)
        peer_shadow = nil
    end
    return ok
end

local function peer_offline(t, npc)
    t.wait_until(function()
        local se = alife_object(npc)
        return se ~= nil and not se.online and obj(npc) == nil
    end, 60, "the peer's record offline")
    local health = alife_object(npc):health()
    local ok = refused_calls(t, npc, {
        { kind = "se:kill", call = function() alife_object(npc):kill() end },
    })
    local se = alife_object(npc)
    ok = t.check(se ~= nil and se:alive(), "offline: the record is still alive") and ok
    if se then
        ok = t.check(math.abs(se:health() - health) < 0.001, "offline: the record's health is unchanged",
            string.format("%.3f -> %.3f", health, se:health())) and ok
    end
    return ok
end

local function peer_host_kill(t, npc, mark)
    t.wait_until(function() local mirror = obj(npc) return mirror ~= nil and not mirror:alive() end, 30, "the host's kill on the mirror")
    -- The [RPC-out] summary logs every 5 s.
    t.wait(7)
    local lines = log_lines(t)
    local summaries = count_since(lines, mark, "[xrRazom][RPC-out]")
    local reports = count_since(lines, mark, "[xrRazom][RPC-out]", "PEER_NPC_K:")
    local ok = t.check(summaries > 0, "host kill: an RPC-out summary was logged here", summaries .. " lines")
    return t.check(reports == 0, "host kill: no PEER_NPC_KILLED sent for the host's kill", reports .. " lines") and ok
end

return {
    save    = "test_place",
    timeout = 360,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, npc, victim
        t.defer(function()
            for _, id in ipairs({ npc, victim }) do
                if id and alife_object(id) then xrr_release_entity(id) end
            end
            if nick then
                players:SetPeerVarOf(nick, PHASE, "")
                players:SetPeerVarOf(nick, RESULT, "")
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), db.actor:position()) < 15
        end, 120, "the peer's avatar next to the host")
        t.clear_hostiles()

        npc = spawn_ahead("sim_default_stalker_0", 4, -30)
        victim = spawn_ahead("sim_default_stalker_0", 4, 30)
        if not (npc and victim) then t.fail("stalkers not created: " .. tostring(npc) .. "," .. tostring(victim)) end
        t.wait_until(function() return alive(npc) and alive(victim) end, 30, "the stalkers online")
        for _, id in ipairs({ npc, victim }) do
            obj(id):force_set_goodwill(5000, db.actor)
            obj(id):force_set_goodwill(5000, obj(avatar))
        end

        host_phase(t, nick, "online", tostring(npc))
        t.check(alive(npc), "host: the stalker is alive after the peer's kills")
        t.check(db.actor:alive(), "host: its actor is alive after the peer's kill of its avatar")

        alife():set_switch_online(npc, false)
        alife():set_switch_offline(npc, true)
        t.wait_until(function() return obj(npc) == nil and not alife_object(npc).online end, 30, "the stalker offline here")
        host_phase(t, nick, "offline", tostring(npc))
        local se = alife_object(npc)
        t.check(se ~= nil and se:alive(), "host: the stalker is alive after the peer's se:kill")

        host_phase(t, nick, "arm", tostring(victim))
        obj(victim):kill(obj(victim))
        t.wait_until(function() local stalker = obj(victim) return stalker ~= nil and not stalker:alive() end, 10, "the host's own kill")
        t.check(true, "host: npc:kill(npc) kills its own stalker")
        host_phase(t, nick, "host", tostring(victim))
    end,

    peer = function(t)
        t.defer(function()
            if peer_shadow and alife_object(peer_shadow) then xrr_release_direct(peer_shadow) end
            peer_shadow = nil
            if _G.xrr_shadow_dedup then _G.xrr_shadow_dedup[SHADOW_KEY] = nil end
            exec_console_cmd("xrr_rpc_stats 0")
        end)
        local host_avatar_id = host_avatar()
        if not host_avatar_id then t.fail("host avatar not found") end
        t.cmd("xrr_goto " .. host_avatar_id)
        t.cmd("xrr_rpc_stats 1")

        peer_report("online", peer_online(t, tonumber(peer_wait_phase(t, "online"))))

        peer_report("offline", peer_offline(t, tonumber(peer_wait_phase(t, "offline"))))

        local victim = tonumber(peer_wait_phase(t, "arm"))
        t.wait_until(function() return alive(victim) end, 60, "the second stalker's mirror online")
        local mark = #log_lines(t)
        peer_report("arm", true)

        peer_wait_phase(t, "host")
        peer_report("host", peer_host_kill(t, victim, mark))
        t.wait(2)
    end,
}
