-- Host + peer: the peer's script writes to the switch flags of what the host pins are
-- refused, and its kill_entity on a host creature is refused; a peer-held box takes the
-- same writes. Run with -Peer.
--   pins  peer: alife():set_switch_offline / set_switch_online and se:can_switch_offline /
--         can_switch_online on an online mirror leave its flags as pinned and the mirror
--         online, each with its refusal line; the same on the host's avatar; the same
--         four writes on a box the host created change its flags
--   kill  host: its own flags take the stalker offline here, and the peer's record goes
--         offline with it; peer: the three kill_entity overloads on that offline record
--         leave it alive where it was, each with its refusal line; host: still alive, offline
local PHASE  = "xrr_skr_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_skr_result"   -- peer -> host: "<name>|ok" or "<name>|fail"

local function obj(id) return id and level.object_by_id(id) end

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
local function count_since(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
end

local function refusal(kind, id)
    return "[xrRazom][authority] " .. kind .. " blocked on peer: id=" .. id .. " "
end

-- The refusal log names three per frame: one write per frame keeps every line.
local function next_frame(t)
    local frame = device().frame
    t.wait_until(function() return device().frame > frame end, 5, "the next frame")
end

-- The raw flags, read through the C++ getters. The Lua se classes override the getters
-- (se_stalker both, se_invbox the online one), and a method call finds the override first,
-- so the setters are reached through the class table as well.
local function stalker_flags(se)
    return cse_alife_human_stalker.can_switch_online(se), cse_alife_human_stalker.can_switch_offline(se)
end

local function box_flags(se)
    return cse_alife_inventory_box.can_switch_online(se), cse_alife_inventory_box.can_switch_offline(se)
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

-- Each write in its own frame; every one must leave its own refusal line.
local function refused_writes(t, id, writes)
    local mark = #log_lines(t)
    local expected = {}
    for _, write in ipairs(writes) do
        write.call()
        expected[write.kind] = (expected[write.kind] or 0) + 1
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

local function peer_pins(t, npc, box)
    local sim = alife()
    t.wait_until(function() return obj(npc) ~= nil end, 60, "the stalker's mirror online")
    t.wait_until(function() return alife_object(box) ~= nil end, 60, "the box's record")

    local se = alife_object(npc)
    local online_before, offline_before = stalker_flags(se)
    local ok = t.check(online_before and not offline_before, "pins: the online mirror's flags are pinned",
        string.format("online=%s offline=%s", tostring(online_before), tostring(offline_before)))
    ok = refused_writes(t, npc, {
        { kind = "alife():set_switch_offline", call = function() sim:set_switch_offline(npc, true) end },
        { kind = "alife():set_switch_online",  call = function() sim:set_switch_online(npc, false) end },
        { kind = "se:can_switch_offline",      call = function() cse_alife_object.can_switch_offline(alife_object(npc), true) end },
        { kind = "se:can_switch_online",       call = function() cse_alife_object.can_switch_online(alife_object(npc), false) end },
    }) and ok
    t.wait(3)
    se = alife_object(npc)
    local online_after, offline_after = stalker_flags(se)
    ok = t.check(online_after == online_before and offline_after == offline_before,
        "pins: the mirror's flags are unchanged",
        string.format("online %s -> %s, offline %s -> %s", tostring(online_before), tostring(online_after),
            tostring(offline_before), tostring(offline_after))) and ok
    ok = t.check(se.online and obj(npc) ~= nil, "pins: the mirror is still online") and ok

    local avatar = host_avatar()
    local avatar_se = avatar and alife_object(avatar)
    ok = t.check(avatar_se ~= nil, "pins: the host's avatar has a record here", tostring(avatar)) and ok
    if avatar_se then
        -- Read and put back in the same resume: a write that went through must not
        -- reach a switch pass, or the avatar would leave the level.
        local avatar_offline = cse_alife_object.can_switch_offline(avatar_se)
        local after
        ok = refused_writes(t, avatar, {
            { kind = "alife():set_switch_offline", call = function()
                sim:set_switch_offline(avatar, not avatar_offline)
                after = cse_alife_object.can_switch_offline(alife_object(avatar))
                sim:set_switch_offline(avatar, avatar_offline)
            end },
        }) and ok
        ok = t.check(after == avatar_offline, "pins: the avatar's offline flag is unchanged",
            string.format("%s -> %s", tostring(avatar_offline), tostring(after))) and ok
    end

    -- One resume, written and put back: no switch pass sees the flipped flags.
    local box_se = alife_object(box)
    local box_online, box_offline = box_flags(box_se)
    sim:set_switch_online(box, not box_online)
    sim:set_switch_offline(box, not box_offline)
    local via_alife_online, via_alife_offline = box_flags(box_se)
    cse_alife_object.can_switch_online(box_se, box_online)
    cse_alife_object.can_switch_offline(box_se, box_offline)
    local via_se_online, via_se_offline = box_flags(box_se)
    ok = t.check(via_alife_online == not box_online and via_alife_offline == not box_offline,
        "pins: alife():set_switch_* changes a peer-held box's flags",
        string.format("online %s -> %s, offline %s -> %s", tostring(box_online), tostring(via_alife_online),
            tostring(box_offline), tostring(via_alife_offline))) and ok
    ok = t.check(via_se_online == box_online and via_se_offline == box_offline,
        "pins: se:can_switch_* changes a peer-held box's flags back",
        string.format("online %s, offline %s", tostring(via_se_online), tostring(via_se_offline))) and ok
    return ok
end

local function peer_kill(t, npc)
    local sim = alife()
    t.wait_until(function()
        local se = alife_object(npc)
        return se ~= nil and not se.online and obj(npc) == nil
    end, 60, "the peer's record offline")
    local se = alife_object(npc)
    local pos, gvid = vector():set(se.position), se.m_game_vertex_id
    local ok = refused_writes(t, npc, {
        { kind = "alife():kill_entity", call = function() sim:kill_entity(alife_object(npc)) end },
        { kind = "alife():kill_entity", call = function() sim:kill_entity(alife_object(npc), gvid) end },
        { kind = "alife():kill_entity", call = function() sim:kill_entity(alife_object(npc), gvid, nil) end },
    })
    se = alife_object(npc)
    ok = t.check(se ~= nil and se:alive(), "kill: the record is still alive") and ok
    if se then
        ok = t.check(se.position:distance_to(pos) < 0.01 and se.m_game_vertex_id == gvid,
            "kill: the record did not move",
            string.format("moved %.2f m, gvid %s -> %s", se.position:distance_to(pos), tostring(gvid),
                tostring(se.m_game_vertex_id))) and ok
        ok = t.check(not se.online, "kill: the record is still offline") and ok
    end
    return ok
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, npc, box
        t.defer(function()
            if npc and alife_object(npc) then xrr_release_entity(npc) end
            if box and alife_object(box) then alife_release_id(box) end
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

        local actor = db.actor
        local pos = actor:position()
        local lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 4)
        local npc_se = alife():create("sim_default_stalker_0", level.vertex_position(lvid), lvid, actor:game_vertex_id())
        if not npc_se then t.fail("stalker not created") end
        npc = npc_se.id
        local box_se = alife_create("inventory_box", vector():set(pos.x + 1.5, pos.y, pos.z),
                                    actor:level_vertex_id(), actor:game_vertex_id())
        if not box_se then t.fail("box not created") end
        box = box_se.id
        t.wait_until(function() return obj(npc) and obj(box) end, 30, "the stalker and the box online")
        obj(npc):force_set_goodwill(5000, actor)
        obj(npc):force_set_goodwill(5000, obj(avatar))

        host_phase(t, nick, "pins", npc .. "," .. box)
        local se = alife_object(npc)
        t.check(se:alive() and se.online and obj(npc) ~= nil, "host: the stalker is alive and online after the peer's writes")

        alife():set_switch_online(npc, false)
        alife():set_switch_offline(npc, true)
        t.wait_until(function() return obj(npc) == nil and not alife_object(npc).online end, 30, "the stalker offline here")
        t.check(true, "host: its own set_switch_* takes its stalker offline")

        host_phase(t, nick, "kill", tostring(npc))
        se = alife_object(npc)
        t.check(se ~= nil and se:alive(), "host: the stalker is alive after the peer's kill_entity")
        t.check(se ~= nil and not se.online and obj(npc) == nil, "host: the stalker stays offline as the host set it")
    end,

    peer = function(t)
        local host_avatar_id = host_avatar()
        if not host_avatar_id then t.fail("host avatar not found") end
        t.cmd("xrr_goto " .. host_avatar_id)

        local npc, box = peer_wait_phase(t, "pins"):match("^(%d+),(%d+)$")
        peer_report("pins", peer_pins(t, tonumber(npc), tonumber(box)))

        peer_report("kill", peer_kill(t, tonumber(peer_wait_phase(t, "kill"))))
        t.wait(2)
    end,
}
