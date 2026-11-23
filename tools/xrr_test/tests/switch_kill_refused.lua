-- Host + peer: the peer's script writes to the switch flags of what the host pins are
-- refused, and its kill_entity on a host creature is refused; a peer-held box takes the
-- same writes. Run with -Peer.
--   pins  peer: alife():set_switch_offline / set_switch_online on an online stalker mirror
--         leave its flags as pinned and the mirror online; those two and the se setters
--         se:can_switch_online / can_switch_offline leave the host's avatar's flags as
--         they were; each write leaves its refusal line; on a box the host created,
--         alife():set_switch_* and se:can_switch_offline change its flags
--   kill  host: its own flags take the stalker offline here, and the peer's record goes
--         offline with it; peer: the three kill_entity overloads on that offline record
--         leave it alive where it was, each with its refusal line; host: still alive, offline
-- No script call reaches the se setters on a stalker: se_stalker overrides both names with
-- its getter, and a class-table call raises "pure virtual function called" for an overload
-- with no static default. They are written where a method call reaches the C++ setter: on
-- the avatar, which has no Lua class, and on the box's offline name (se_invbox overrides
-- the online one).
local PHASE  = "xrr_skr_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_skr_result"   -- peer -> host: "<name>|ok", "<name>|fail" or "<name>|aborted"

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

local function peer_present(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:GetPeerNicknameAt(i) == nick then return true end
    end
    return false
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

-- The raw flags, through the getters' static defaults: a Lua se class overrides the
-- getters, and a method call would find the override.
local function stalker_flags(se)
    return cse_alife_human_stalker.can_switch_online(se), cse_alife_human_stalker.can_switch_offline(se)
end

-- One flag written to its opposite and read back; a write that went through is put
-- back in the same resume, so no switch pass sees it.
local function flip(read, write)
    local before = read()
    write(not before)
    local after = read()
    if after ~= before then write(before) end
    return before, after
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    -- Run alone, a peer's abort reaches the host only as its leaving.
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil or not peer_present(nick)
    end, timeout or 120, "the peer's verdict on " .. name)
    local verdict = players:GetPeerVarOf(nick, RESULT)
    if not peer_present(nick) or verdict == name .. "|aborted" then
        t.fail("the peer ended during " .. name .. ": '" .. verdict .. "'")
    end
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

local function peer_report(name, verdict)
    XrrPlayers():SetPeerVar(RESULT, name .. "|" .. verdict)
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

-- id -> what puts its flags back; settled when its check ends, and by the peer's defer
-- after an abort in between.
local restores = {}

local function guard_flags(id, read_online, read_offline)
    local online, offline = read_online(), read_offline()
    restores[id] = function()
        if not alife_object(id) then return end
        if read_online() ~= online then alife():set_switch_online(id, online) end
        if read_offline() ~= offline then alife():set_switch_offline(id, offline) end
    end
    return online, offline
end

local function settle_flags(id)
    local restore = restores[id]
    restores[id] = nil
    if restore then restore() end
end

local function peer_pins_stalker(t, npc)
    local sim = alife()
    local online_before, offline_before = guard_flags(npc,
        function() return (stalker_flags(alife_object(npc))) end,
        function() return select(2, stalker_flags(alife_object(npc))) end)
    local ok = t.check(online_before and not offline_before, "pins: the online mirror's flags are pinned",
        string.format("online=%s offline=%s", tostring(online_before), tostring(offline_before)))
    ok = refused_writes(t, npc, {
        { kind = "alife():set_switch_offline", call = function() sim:set_switch_offline(npc, true) end },
        { kind = "alife():set_switch_online",  call = function() sim:set_switch_online(npc, false) end },
    }) and ok
    t.wait(3)
    local se = alife_object(npc)
    local online_after, offline_after = stalker_flags(se)
    ok = t.check(online_after == online_before and offline_after == offline_before,
        "pins: the mirror's flags are unchanged",
        string.format("online %s -> %s, offline %s -> %s", tostring(online_before), tostring(online_after),
            tostring(offline_before), tostring(offline_after))) and ok
    ok = t.check(se.online and obj(npc) ~= nil, "pins: the mirror is still online") and ok
    settle_flags(npc)
    return ok
end

local function peer_pins_avatar(t, avatar)
    local sim = alife()
    local function online() return cse_alife_object.can_switch_online(alife_object(avatar)) end
    local function offline() return cse_alife_object.can_switch_offline(alife_object(avatar)) end
    guard_flags(avatar, online, offline)
    local changed = {}
    local function flipped(kind, read, write)
        return { kind = kind, call = function()
            local before, after = flip(read, write)
            if after ~= before then changed[#changed + 1] = kind end
        end }
    end
    local ok = refused_writes(t, avatar, {
        flipped("alife():set_switch_online",  online,  function(value) sim:set_switch_online(avatar, value) end),
        flipped("alife():set_switch_offline", offline, function(value) sim:set_switch_offline(avatar, value) end),
        flipped("se:can_switch_online",       online,  function(value) alife_object(avatar):can_switch_online(value) end),
        flipped("se:can_switch_offline",      offline, function(value) alife_object(avatar):can_switch_offline(value) end),
    })
    settle_flags(avatar)
    return t.check(#changed == 0, "pins: the avatar's flags are unchanged", "written: " .. table.concat(changed, ", ")) and ok
end

local function peer_box(t, box)
    local sim = alife()
    local function online() return cse_alife_inventory_box.can_switch_online(alife_object(box)) end
    local function offline() return cse_alife_inventory_box.can_switch_offline(alife_object(box)) end
    local online_before, offline_before = guard_flags(box, online, offline)
    local ok = true
    for _, write in ipairs({
        { kind = "alife():set_switch_online",  read = online,  write = function(value) sim:set_switch_online(box, value) end },
        { kind = "alife():set_switch_offline", read = offline, write = function(value) sim:set_switch_offline(box, value) end },
        { kind = "se:can_switch_offline",      read = offline, write = function(value) alife_object(box):can_switch_offline(value) end },
    }) do
        local before, after = flip(write.read, write.write)
        ok = t.check(after ~= before, "pins: " .. write.kind .. " changes a peer-held box's flag",
            string.format("%s -> %s", tostring(before), tostring(after))) and ok
    end
    ok = t.check(online() == online_before and offline() == offline_before, "pins: the box's flags are put back",
        string.format("online %s -> %s, offline %s -> %s", tostring(online_before), tostring(online()),
            tostring(offline_before), tostring(offline()))) and ok
    settle_flags(box)
    return ok
end

local function peer_pins(t, npc, box)
    t.wait_until(function() return obj(npc) ~= nil end, 60, "the stalker's mirror online")
    t.wait_until(function() return alife_object(box) ~= nil end, 60, "the box's record")
    local ok = peer_pins_stalker(t, npc)

    local avatar = host_avatar()
    local has_record = avatar ~= nil and alife_object(avatar) ~= nil
    ok = t.check(has_record, "pins: the host's avatar has a record here", tostring(avatar)) and ok
    if has_record then ok = peer_pins_avatar(t, avatar) and ok end

    return peer_box(t, box) and ok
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
        local open_phase
        t.defer(function()
            if open_phase then peer_report(open_phase, "aborted") end
            for id in pairs(restores) do settle_flags(id) end
        end)
        local function phase(name, run)
            local payload = peer_wait_phase(t, name)
            open_phase = name
            local ok = run(payload)
            open_phase = nil
            peer_report(name, ok and "ok" or "fail")
        end

        local host_avatar_id = host_avatar()
        if not host_avatar_id then t.fail("host avatar not found") end
        t.cmd("xrr_goto " .. host_avatar_id)

        phase("pins", function(payload)
            local npc, box = payload:match("^(%d+),(%d+)$")
            return peer_pins(t, tonumber(npc), tonumber(box))
        end)
        phase("kill", function(payload) return peer_kill(t, tonumber(payload)) end)
        t.wait(2)
    end,
}
