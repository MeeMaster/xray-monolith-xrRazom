-- Host + peer: the peer's park for a WORLD_OBJECT_SPAWN, held open by xrr_test_claim_hold
-- on the prop's section. Run with -Peer. The host creates a physic prop beside both players
-- and marks it unsaved before its first frame, so the creation rows skip it and its online
-- edge sends a WORLD_OBJECT_SPAWN (xrr_on_world_object_online).
--   land    the parked spawn lands at the host's id near the host's pose once the hold
--           clears, not before
--   long    held 11 s from its parked line: the park's still-waiting trace logged exactly
--           one line for it, at 10 s or later, and it still lands once the hold clears
--   remove  a WORLD_OBJECT_REMOVE while parked ends the park: the prop never lands
local PHASE  = "xrr_wop_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_wop_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local PROP = "bidon"
local NOT_SAVE = 8                -- CSE_PHSkeleton::flNotSave
local ABSENT_MS = 3000
-- Past the trace's first line at 10 s, well short of its repeat a minute later.
local LONG_HOLD_MS = 11000

local function obj(id) return id and level.object_by_id(id) end

local function prop_here(id)
    local object = obj(id)
    local se = id and alife_object(id)
    return (object ~= nil and object:section() == PROP) or (se ~= nil and se:section_name() == PROP)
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

-- The lines after `from` that start with `prefix`, and the first one's "<n> s" wait.
local function waiting_lines(lines, from, prefix)
    local count, first = 0, nil
    for i = from + 1, #lines do
        local at = lines[i]:find(prefix, 1, true)
        if at then
            count = count + 1
            first = first or tonumber(lines[i]:match("^(%d+) s", at + #prefix))
        end
    end
    return count, first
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

local function not_saved(se)
    return math.floor(utils_stpk.get_physic_data(se).skeleton_flags / NOT_SAVE) % 2 == 1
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

-- Every frame for `ms`: false if `present()` was ever true.
local function absent_for(t, ms, present, what)
    local from = time_global()
    local seen = false
    t.wait_until(function()
        if present() then seen = true end
        return time_global() - from >= ms
    end, 30, what)
    return not seen
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local props = {}
        t.defer(function()
            for _, id in ipairs(props) do
                if prop_here(id) then alife_release_id(id) end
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
        -- The flag is set in the create's own resume: the creation-row drain and the
        -- online edge both read it on a later frame.
        local function place_prop(angle)
            local dir = vector_rotate_y(actor:direction(), angle)
            local lvid = level.vertex_in_direction(actor:level_vertex_id(), dir, 3)
            local se = alife():create(PROP, level.vertex_position(lvid), lvid, actor:game_vertex_id())
            if not se then t.fail(PROP .. " not created") end
            props[#props + 1] = se.id
            if not not_saved(se) then
                local data = utils_stpk.get_physic_data(se)
                data.skeleton_flags = data.skeleton_flags + NOT_SAVE
                utils_stpk.set_physic_data(data, se)
            end
            t.check(not_saved(se), "host: the prop is unsaved", tostring(utils_stpk.get_physic_data(se).skeleton_flags))
            t.wait_until(function() return obj(se.id) ~= nil end, 15, "the prop online here")
            return se.id
        end

        -- land
        host_phase(t, nick, "hold")
        local prop = place_prop(-40)
        local pos = obj(prop):position()
        host_phase(t, nick, "land", string.format("%d|%f,%f,%f", prop, pos.x, pos.y, pos.z), 90)

        -- long
        host_phase(t, nick, "hold")
        local waiting = place_prop(-80)
        host_phase(t, nick, "long", tostring(waiting), 90)

        -- remove
        host_phase(t, nick, "hold")
        local doomed = place_prop(40)
        t.wait(1)
        alife_release_id(doomed)
        t.wait_until(function() return obj(doomed) == nil and alife_object(doomed) == nil end, 10, "the prop released here")
        host_phase(t, nick, "remove", tostring(doomed), 90)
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
            t.cmd("xrr_test_claim_hold " .. PROP)
            wait_logged(t, mark, 5, "the claim hold (is the hook registered?)", "[xrRazom][test] claim hold on " .. PROP)
            peer_report("hold", true)
        end
        local function parked_line(id)
            return "[xrRazom] WorldObject " .. id .. " (" .. PROP .. ")", "id still being freed, parked"
        end

        hold()
        do
            local id_text, pos_x, pos_y, pos_z = peer_wait_phase(t, "land"):match("^(%d+)|([^,]+),([^,]+),([^,]+)$")
            local prop = tonumber(id_text)
            local host_pos = vector():set(tonumber(pos_x), tonumber(pos_y), tonumber(pos_z))
            wait_logged(t, mark, 10, "the parked spawn", parked_line(prop))
            local ok = t.check(absent_for(t, ABSENT_MS, function() return prop_here(prop) end, "the held spawn"),
                "land: no copy while held")
            t.cmd("xrr_test_claim_hold off")
            t.wait_until(function() return obj(prop) ~= nil end, 15, "the prop landed")
            local copy = obj(prop)
            ok = t.check(copy:section() == PROP and copy:parent() == nil, "land: the copy stands free at the host's id",
                copy:section()) and ok
            local distance = t.flat_distance(copy:position(), host_pos)
            ok = t.check(distance < 3, "land: the copy is at the host's pose", string.format("%.1f m", distance)) and ok
            peer_report("land", ok)
        end

        hold()
        do
            local prop = tonumber(peer_wait_phase(t, "long"))
            -- The park's clock starts at its parked line, so the hold counts from seeing it.
            wait_logged(t, mark, 10, "the parked spawn", parked_line(prop))
            local ok = t.check(absent_for(t, LONG_HOLD_MS, function() return prop_here(prop) end, "the long hold"),
                "long: no copy while held")
            local waiting, after_s = waiting_lines(log_lines(t), mark,
                "[xrRazom] WorldObject " .. prop .. " (" .. PROP .. ") still waiting after ")
            ok = t.check(waiting == 1 and after_s ~= nil and after_s >= 10,
                "long: the still-waiting trace logged one line for the prop, at 10 s or later",
                waiting .. " lines, the first after " .. tostring(after_s) .. " s") and ok
            t.cmd("xrr_test_claim_hold off")
            t.wait_until(function() return obj(prop) ~= nil end, 15, "the long-held prop landed")
            local copy = obj(prop)
            ok = t.check(copy:section() == PROP and copy:parent() == nil, "long: the copy stands free at the host's id",
                copy:section()) and ok
            peer_report("long", ok)
        end

        hold()
        do
            local doomed = tonumber(peer_wait_phase(t, "remove"))
            wait_logged(t, mark, 10, "the parked spawn", parked_line(doomed))
            t.wait(2)
            t.cmd("xrr_test_claim_hold off")
            local ok = t.check(absent_for(t, ABSENT_MS, function() return prop_here(doomed) end, "the removed spawn"),
                "remove: the removed prop never landed")
            peer_report("remove", ok)
        end
        t.wait(3)
    end,
}
