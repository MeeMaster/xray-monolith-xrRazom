-- Host + peer: an NPC's child row whose claim waits is parked as a creation row
-- (MirrorRegistry::register_child_rows), held open by xrr_test_claim_hold on the item's
-- section. Run with -Peer. The host gives an offline stalker the item, so only the
-- stalker's online edge carries it, then teleports the stalker beside both players.
--   create   a stalker new to the peer: its mirror comes online without the item, which
--            lands in its inventory once the hold clears, with the condition the host set
--            while it was parked
--   refresh  the same stalker offline again, two more items: the refreshed mirror parks
--            both; the one the host releases never lands, the other does
--   parent   a second stalker released by the host while its item is parked: the item
--            never lands and nothing is left at either id
local PHASE  = "xrr_ccp_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_ccp_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local STALKER = "sim_default_stalker_0"
local HELD = "af_medusa"          -- rare in NPC loot, so a hold on it parks little else
local CONDITION = 0.37
local SWITCH_DISTANCE = 40
local ABSENT_MS = 3000

local function obj(id) return id and level.object_by_id(id) end

local function holds_section(id, section)
    local se = id and alife_object(id)
    return se ~= nil and se:section_name() == section
end

local function se_parent(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function split_ids(text)
    local ids = {}
    for digits in (text or ""):gmatch("%d+") do ids[#ids + 1] = tonumber(digits) end
    return ids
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

-- The nearest smart terrain on this level at least `dist` metres from `from`: a
-- straight-line probe stops at the first wall.
local function far_smart(from_obj, dist)
    local gg = game_graph()
    local here = gg:vertex(from_obj:game_vertex_id()):level_id()
    local best, best_d
    for id in pairs(SIMBOARD.smarts) do
        local se = alife_object(id)
        if se and gg:vertex(se.m_game_vertex_id):level_id() == here then
            local distance = level.vertex_position(se.m_level_vertex_id):distance_to(from_obj:position())
            if distance >= dist and (not best_d or distance < best_d) then best, best_d = se, distance end
        end
    end
    return best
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
local function logged_since(lines, from, ...)
    local needles = { ... }
    for i = from + 1, #lines do
        local hit = true
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then hit = false break end
        end
        if hit then return true end
    end
    return false
end

local function wait_logged(t, from, sec, what, ...)
    local deadline = time_global() + sec * 1000
    while not logged_since(log_lines(t), from, ...) do
        if time_global() > deadline then t.fail("no log line: " .. what) end
    end
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 90, "the peer's verdict on " .. name)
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

-- Every frame for ABSENT_MS: false if `present()` was ever true.
local function stays_absent(t, present, what)
    local from = time_global()
    local seen = false
    t.wait_until(function()
        if present() then seen = true end
        return time_global() - from >= ABSENT_MS
    end, 30, what)
    return not seen
end

-- The item's record and client object both sit in the stalker.
local function in_stalker(t, item, stalker, what)
    t.wait_until(function() return holds_section(item, HELD) end, 15, what .. ": the item landed")
    local ok = t.check(se_parent(item) == stalker, what .. ": the item's record is in the stalker",
        tostring(se_parent(item)))
    t.wait_until(function() return obj(item) ~= nil end, 30, what .. ": the item online here")
    local holder = obj(item):parent()
    return t.check(holder ~= nil and holder:id() == stalker, what .. ": the item is in the mirror's inventory",
        tostring(holder and holder:id())) and ok
end

return {
    save    = "test_place",
    timeout = 600,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local stalkers = {}
        local switch_was = alife():switch_distance()
        t.defer(function()
            for _, id in ipairs(stalkers) do
                if holds_section(id, STALKER) then xrr_release_entity(id) end
            end
            alife():set_switch_distance(switch_was)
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

        -- A short switch distance lets a stalker stay offline within the level.
        alife():set_switch_distance(SWITCH_DISTANCE)
        local actor = db.actor
        local far = far_smart(actor, SWITCH_DISTANCE * 3)
        if not far then t.fail("no smart terrain " .. SWITCH_DISTANCE * 3 .. " m away") end

        local function send_away(id)
            alife():teleport_object(id, far.m_game_vertex_id, far.m_level_vertex_id, level.vertex_position(far.m_level_vertex_id))
            t.wait_until(function() return not obj(id) and not alife_object(id).online end, 30, "stalker " .. id .. " offline here")
        end
        local function bring_home(id, angle)
            local lvid = level.vertex_in_direction(actor:level_vertex_id(), vector_rotate_y(actor:direction(), angle), 6)
            alife():teleport_object(id, actor:game_vertex_id(), lvid, level.vertex_position(lvid))
            t.wait_until(function() return obj(id) ~= nil end, 60, "stalker " .. id .. " online here")
            obj(id):force_set_goodwill(5000, db.actor)
            obj(id):force_set_goodwill(5000, obj(avatar))
        end
        local function offline_stalker()
            local se = alife():create(STALKER, level.vertex_position(far.m_level_vertex_id), far.m_level_vertex_id,
                far.m_game_vertex_id)
            if not se then t.fail(STALKER .. " not created") end
            stalkers[#stalkers + 1] = se.id
            t.wait(1)
            t.check(not se.online, "host: the new stalker is offline", tostring(se.id))
            return se.id
        end
        -- Into the offline record: the creation rows leave it to the stalker's online edge.
        local function give_item(stalker)
            local se = alife():create(HELD, alife_object(stalker).position, far.m_level_vertex_id, far.m_game_vertex_id, stalker)
            if not se then t.fail(HELD .. " not created") end
            t.check(se.parent_id == stalker and not alife_object(stalker).online, "host: the item went into the offline stalker")
            return se.id
        end

        -- create
        host_phase(t, nick, "hold")
        local first = offline_stalker()
        local item = give_item(first)
        bring_home(first, -30)
        host_phase(t, nick, "create_held", first .. "," .. item, 120)
        t.wait_until(function() return obj(item) ~= nil end, 15, "the item online here")
        t.check(XrrAlife():SetItemCondition(item, CONDITION), "host: SetItemCondition took the item")
        t.check(math.abs(obj(item):condition() - CONDITION) < 0.01, "host: the item's own condition",
            tostring(obj(item):condition()))
        t.wait(1)
        host_phase(t, nick, "create_land", first .. "," .. item, 120)

        -- refresh
        send_away(first)
        host_phase(t, nick, "away", tostring(first), 60)
        host_phase(t, nick, "hold")
        local kept, dropped = give_item(first), give_item(first)
        bring_home(first, -30)
        host_phase(t, nick, "refresh_held", first .. "," .. kept .. "," .. dropped, 120)
        alife_release_id(dropped)
        t.wait_until(function() return alife_object(dropped) == nil end, 10, "the dropped item released here")
        host_phase(t, nick, "refresh_land", first .. "," .. kept .. "," .. dropped, 120)

        -- parent
        host_phase(t, nick, "hold")
        local second = offline_stalker()
        local orphan = give_item(second)
        bring_home(second, 30)
        host_phase(t, nick, "parent_held", second .. "," .. orphan, 120)
        xrr_release_entity(second)
        t.wait_until(function() return alife_object(second) == nil end, 30, "the second stalker released here")
        t.wait(2)
        -- A survivor would fall to the ground and land on the peer through another channel.
        if not t.check(alife_object(orphan) == nil, "host: the item went with its stalker") then
            alife_release_id(orphan)
        end
        host_phase(t, nick, "parent_gone", second .. "," .. orphan, 120)
    end,

    peer = function(t)
        t.defer(function() t.cmd("xrr_test_claim_hold off") end)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        local mark = 0
        local function hold()
            peer_wait_phase(t, "hold")
            mark = #log_lines(t)
            t.cmd("xrr_test_claim_hold " .. HELD)
            wait_logged(t, mark, 5, "the claim hold (is the hook registered?)", "[xrRazom][test] claim hold on " .. HELD)
            peer_report("hold", true)
        end
        local function held_item_present(...)
            local ids = { ... }
            return function()
                for _, id in ipairs(ids) do
                    if holds_section(id, HELD) or (obj(id) and obj(id):section() == HELD) then return true end
                end
                return false
            end
        end

        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "create_held"))
            local stalker, item = ids[1], ids[2]
            t.wait_until(function() return obj(stalker) ~= nil end, 60, "the stalker's mirror online here")
            wait_logged(t, mark, 15, "the created mirror's parked child",
                "[xrRazom][rows] creature created: id=" .. stalker .. " ", "1 parked)")
            local ok = t.check(stays_absent(t, held_item_present(item), "the held child"),
                "create: the mirror is online without the held item")
            peer_report("create_held", ok)
        end
        do
            local ids = split_ids(peer_wait_phase(t, "create_land"))
            local stalker, item = ids[1], ids[2]
            t.log("create: state held line " .. tostring(logged_since(log_lines(t), mark,
                "ItemState id=" .. item .. " ", "held with its parked row")))
            t.cmd("xrr_test_claim_hold off")
            local ok = in_stalker(t, item, stalker, "create")
            local condition = obj(item):condition()
            ok = t.check(math.abs(condition - CONDITION) < 0.01, "create: the held condition is on the landed item",
                tostring(condition)) and ok
            peer_report("create_land", ok)
        end

        do
            local stalker = tonumber(peer_wait_phase(t, "away"))
            t.wait_until(function() return not obj(stalker) end, 30, "the stalker's mirror offline here")
            peer_report("away", t.check(holds_section(stalker, STALKER), "refresh: the offline mirror's record is kept"))
        end
        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "refresh_held"))
            local stalker, kept, dropped = ids[1], ids[2], ids[3]
            t.wait_until(function() return obj(stalker) ~= nil end, 60, "the stalker's mirror online again here")
            wait_logged(t, mark, 15, "the refreshed mirror's parked children",
                "[xrRazom][rows] creature refreshed: id=" .. stalker .. " ", "parked=2")
            local ok = t.check(stays_absent(t, held_item_present(kept, dropped), "the held children"),
                "refresh: the mirror is online without either held item")
            peer_report("refresh_held", ok)
        end
        do
            local ids = split_ids(peer_wait_phase(t, "refresh_land"))
            local stalker, kept, dropped = ids[1], ids[2], ids[3]
            t.wait(2)
            t.log("refresh: release line " .. tostring(logged_since(log_lines(t), mark,
                "[xrRazom][creation] id=" .. dropped .. " released by the host before it landed")))
            t.cmd("xrr_test_claim_hold off")
            local ok = in_stalker(t, kept, stalker, "refresh")
            ok = t.check(stays_absent(t, held_item_present(dropped), "the released child"),
                "refresh: the released item never landed") and ok
            peer_report("refresh_land", ok)
        end

        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "parent_held"))
            local stalker, orphan = ids[1], ids[2]
            t.wait_until(function() return obj(stalker) ~= nil end, 60, "the second stalker's mirror online here")
            wait_logged(t, mark, 15, "the second mirror's parked child",
                "[xrRazom][rows] creature created: id=" .. stalker .. " ", "1 parked)")
            local ok = t.check(stays_absent(t, held_item_present(orphan), "the orphan held"),
                "parent: the mirror is online without the held item")
            peer_report("parent_held", ok)
        end
        do
            local ids = split_ids(peer_wait_phase(t, "parent_gone"))
            local stalker, orphan = ids[1], ids[2]
            t.wait_until(function() return not holds_section(stalker, STALKER) end, 30, "the second stalker released here")
            t.wait(1)
            t.cmd("xrr_test_claim_hold off")
            local orphan_present = held_item_present(orphan)
            local ok = t.check(stays_absent(t, function() return orphan_present() or holds_section(stalker, STALKER) end,
                "the released parent"), "parent: neither the stalker nor its item is left at their ids")
            peer_report("parent_gone", ok)
        end
        t.wait(3)
    end,
}
