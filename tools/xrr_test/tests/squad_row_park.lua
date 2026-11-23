-- Host + peer: the peer's squad-row park, held open by xrr_test_claim_hold on the squad
-- section. Run with -Peer. Before each case the peer holds; the host then spawns a squad
-- beside both players and waits for its own "squad sent" line.
--   park      the row held for over 11 s of half-second frames lands, every member linked,
--             and the park's still-waiting trace logged exactly one line for it, at 10 s or later
--   newer     a member dies while the row is held: the newer row lands, survivors only
--   released  the host removes the squad while its row is held: it never lands
local PHASE  = "xrr_srp_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_srp_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local SQUAD_SECTION = "stalker_sim_squad_novice_3_4"
-- A park that gave up after 5 s fails the park case; the trace's first line comes at 10 s.
local HOLD_MS  = 11500
local BURN_MS  = 500
local ABSENT_MS = 3000

local function obj(id) return id and level.object_by_id(id) end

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

local function member_ids(squad)
    local ids = {}
    for member in squad:squad_members() do ids[#ids + 1] = member.id end
    table.sort(ids)
    return ids
end

local function squad_at(sid)
    local se = alife_object(sid)
    return se ~= nil and se:section_name() == SQUAD_SECTION and se or nil
end

-- One frame that lasts at least `ms`.
local function burn(ms)
    local t0 = os.clock()
    while (os.clock() - t0) * 1000 < ms do end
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

local function wait_count(t, from, needle, want, sec, what)
    local deadline = time_global() + sec * 1000
    while count_since(log_lines(t), from, needle) < want do
        if time_global() > deadline then t.fail("no log line: " .. what) end
    end
end

-- The "<n> s" wait of the first line after `from` that starts with `prefix`.
local function first_wait_s(lines, from, prefix)
    for i = from + 1, #lines do
        local at = lines[i]:find(prefix, 1, true)
        if at then return tonumber(lines[i]:match("^(%d+) s", at + #prefix)) end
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

local function sent_needle(sid)
    return "squad sent: id=" .. sid .. " sec=" .. SQUAD_SECTION .. " online"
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

-- "<sid>:<id,id,...>"
local function parse(payload)
    local sid, rest = payload:match("^(%d+):(.*)$")
    return tonumber(sid), split_ids(rest)
end

-- The record at sid is a host squad listing exactly `want` (sorted), each linked.
local function check_linked(t, sid, want, what)
    local squad = squad_at(sid)
    local ok = t.check(squad ~= nil, what .. ": squad record held", tostring(sid))
    if not squad then return false end
    ok = t.check(xrr_is_host_owned(sid), what .. ": squad is the host's") and ok
    local have = member_ids(squad)
    ok = t.check(table.concat(have, ",") == table.concat(want, ","), what .. ": member list",
        "have " .. table.concat(have, ",") .. " want " .. table.concat(want, ",")) and ok
    for _, member in ipairs(want) do
        local se = alife_object(member)
        ok = t.check(se and se.group_id == sid, what .. ": member " .. member .. " group_id",
            tostring(se and se.group_id)) and ok
        local object = obj(member)
        if object then
            local member_squad = get_object_squad(object)
            ok = t.check(member_squad and member_squad.id == sid, what .. ": get_object_squad(" .. member .. ")",
                tostring(member_squad and member_squad.id)) and ok
        end
    end
    ok = t.check(squad:commander_id() == want[1], what .. ": commander", tostring(squad:commander_id())) and ok
    return ok
end

local function absent_for(t, sid, ms, each_frame, what)
    local from = time_global()
    local seen = false
    t.wait_until(function()
        if each_frame then each_frame() end
        if squad_at(sid) then seen = true end
        return time_global() - from >= ms
    end, 60, what)
    return not seen
end

return {
    save    = "test_place",
    timeout = 600,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local squads, corpses = {}, {}
        t.defer(function()
            for _, sid in ipairs(squads) do
                local squad = squad_at(sid)
                if squad then squad:remove_squad() end
            end
            for _, id in ipairs(corpses) do
                if alife_object(id) then xrr_release_entity(id) end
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

        local actor = db.actor
        -- After the peer holds: a squad beside both players, online, its row sent.
        local function held_squad()
            host_phase(t, nick, "hold")
            local mark = #log_lines(t)
            local lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 8)
            local sq = alife_create(SQUAD_SECTION, level.vertex_position(lvid), lvid, actor:game_vertex_id())
            if not sq then t.fail("squad create failed") end
            sq:create_npc(nil, level.vertex_position(lvid), lvid, actor:game_vertex_id())
            local sid = sq.id
            squads[#squads + 1] = sid
            local members = member_ids(sq)
            t.check(#members >= 2, "host squad has members", tostring(#members))
            t.wait_until(function()
                for _, member in ipairs(members) do if not obj(member) then return false end end
                return sq.online
            end, 60, "the squad online on the host")
            for _, member in ipairs(members) do
                obj(member):force_set_goodwill(5000, db.actor)
                obj(member):force_set_goodwill(5000, obj(avatar))
            end
            wait_count(t, mark, sent_needle(sid), 1, 30, "squad " .. sid .. " sent")
            return sq, sid, members, mark
        end
        local function remove(sq, sid)
            sq:remove_squad()
            t.wait_until(function() return alife_object(sid) == nil end, 30, "the squad released on the host")
        end

        do
            local sq, sid, members = held_squad()
            host_phase(t, nick, "park", sid .. ":" .. table.concat(members, ","), 120)
            remove(sq, sid)
        end

        do
            local sq, sid, members, mark = held_squad()
            local victim = members[#members]
            corpses[#corpses + 1] = victim
            local sent_before = count_since(log_lines(t), mark, sent_needle(sid))
            obj(victim):kill(db.actor)
            t.wait_until(function() return sq:npc_count() == #members - 1 end, 20, "the member out of the host squad")
            wait_count(t, mark, sent_needle(sid), sent_before + 1, 30, "squad " .. sid .. " sent again")
            host_phase(t, nick, "newer", sid .. ":" .. table.concat(member_ids(sq), ","), 120)
            remove(sq, sid)
        end

        do
            local sq, sid, members = held_squad()
            remove(sq, sid)
            host_phase(t, nick, "released", sid .. ":" .. table.concat(members, ","), 120)
        end
    end,

    peer = function(t)
        t.defer(function() t.cmd("xrr_test_claim_hold off") end)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        local function hold()
            peer_wait_phase(t, "hold")
            local mark = #log_lines(t)
            t.cmd("xrr_test_claim_hold " .. SQUAD_SECTION)
            wait_count(t, mark, "[xrRazom][test] claim hold on " .. SQUAD_SECTION, 1, 5,
                "the claim hold (is the hook registered?)")
            peer_report("hold", true)
            return mark
        end
        local function landed(sid, members)
            t.wait_until(function()
                local squad = squad_at(sid)
                return squad ~= nil and squad:npc_count() == #members
            end, 30, "the squad landed with " .. #members .. " members")
        end

        do
            local mark = hold()
            local sid, members = parse(peer_wait_phase(t, "park"))
            local frames = 0
            local ok = absent_for(t, sid, HOLD_MS, function() burn(BURN_MS) frames = frames + 1 end, "the slow hold")
            t.log("park: held " .. HOLD_MS .. " ms in " .. frames .. " frames")
            ok = t.check(ok, "park: no squad at the id while held") and ok
            -- The row waits from its arrival, before this phase: 10 s have passed by now.
            local lines = log_lines(t)
            local prefix = "[xrRazom][rows] squad row id=" .. sid .. " sec=" .. SQUAD_SECTION .. " still waiting after "
            local waiting, after_s = count_since(lines, mark, prefix), first_wait_s(lines, mark, prefix)
            ok = t.check(waiting == 1 and after_s ~= nil and after_s >= 10,
                "park: the still-waiting trace logged one line for the row, at 10 s or later",
                waiting .. " lines, the first after " .. tostring(after_s) .. " s") and ok
            t.cmd("xrr_test_claim_hold off")
            landed(sid, members)
            ok = check_linked(t, sid, members, "park") and ok
            peer_report("park", ok)
        end

        do
            local mark = hold()
            local sid, left = parse(peer_wait_phase(t, "newer"))
            local ok = t.check(absent_for(t, sid, 2000, nil, "the newer hold"), "newer: no squad at the id while held")
            t.cmd("xrr_test_claim_hold off")
            landed(sid, left)
            ok = check_linked(t, sid, left, "newer") and ok
            -- A refresh after the older row landed would end with the same list.
            local created = "squad created: id=" .. sid .. " sec=" .. SQUAD_SECTION .. " "
            local lines = log_lines(t)
            local listed
            for i = mark + 1, #lines do
                if lines[i]:find(created, 1, true) then listed = lines[i]:match(" of (%d+) linked") end
            end
            ok = t.check(tonumber(listed) == #left and count_since(lines, mark, "squad refreshed: id=" .. sid .. " ") == 0,
                "newer: the squad was created from the newer row", "listed " .. tostring(listed)) and ok
            peer_report("newer", ok)
        end

        hold()
        do
            local sid, members = parse(peer_wait_phase(t, "released"))
            t.wait(2)
            t.cmd("xrr_test_claim_hold off")
            local ok = t.check(absent_for(t, sid, ABSENT_MS, nil, "the released squad"), "released: the squad never landed")
            t.wait_until(function()
                for _, member in ipairs(members) do
                    local se = alife_object(member)
                    if se and se.group_id == sid then return false end
                end
                return true
            end, 30, "the members released here")
            peer_report("released", ok)
        end
        t.wait(3)
    end,
}
