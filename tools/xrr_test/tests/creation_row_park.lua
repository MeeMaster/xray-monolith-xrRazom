-- Host + peer: the peer's creation-row park, held open by xrr_test_claim_hold on the
-- box section. Run with -Peer. Before each case the peer holds; the host then creates.
--   long     a box with a gun and a filler in one entry, held 15 s and 120+ frames: it lands,
--            and the park's still-waiting trace logged exactly one line for it, at 10 s or later
--   state    the host sets the parked gun's condition: the landed gun has it
--   child    the host releases the parked filler: it is skipped at landing
--   parent   an item made into the parked box a few frames later, a second entry: both land
--   child_wait  only the child's claim waits (its section held): the whole entry waits
--   root     the host releases the parked box: neither it nor its content ever lands
--   refused  the parked box's id is reserved here with no entity: the entry is dropped
local PHASE  = "xrr_crp_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_crp_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local BOX    = "inventory_box"
local GUN    = "wpn_pm"
local FILLER = "bandage"
local HELD_CHILD = "af_medusa"   -- rare in NPC loot, so a hold on it parks little else
local CONDITION = 0.37
-- A park that gave up after 10 s and 120 frames fails the long case.
local HOLD_MS, HOLD_FRAMES = 15000, 120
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

return {
    save    = "test_place",
    timeout = 600,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local boxes = {}
        t.defer(function()
            for _, id in ipairs(boxes) do
                if holds_section(id, BOX) then alife_release_id(id) end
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
        local function make_box(dx)
            local pos = actor:position()
            local se = alife_create(BOX, vector():set(pos.x + dx, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
            if not se then t.fail("box not created") end
            boxes[#boxes + 1] = se.id
            return se.id
        end
        local function make_item(section, box)
            local se = alife():create(section, actor:position(), actor:level_vertex_id(), actor:game_vertex_id(), box)
            if not se then t.fail(section .. " not created") end
            return se.id
        end

        -- long, state, child: one entry. The gun's client object means the row has left.
        host_phase(t, nick, "hold")
        local box = make_box(1.5)
        local gun = make_item(GUN, box)
        local filler = make_item(FILLER, box)
        t.wait_until(function() return obj(box) and obj(gun) and obj(filler) end, 30, "the box and its contents online here")
        t.wait(1)
        t.check(XrrAlife():SetItemCondition(gun, CONDITION), "host: SetItemCondition took the gun")
        t.check(math.abs(obj(gun):condition() - CONDITION) < 0.01, "host: the gun's own condition",
            tostring(obj(gun):condition()))
        alife_release_id(filler)
        t.wait_until(function() return alife_object(filler) == nil end, 10, "the filler released here")
        host_phase(t, nick, "long", box .. "," .. gun .. "," .. filler, 180)

        -- parent: the box's row drains in the frame after its create, so the item is its own entry.
        host_phase(t, nick, "hold")
        local outer = make_box(2.5)
        local frame = device().frame
        t.wait_until(function() return device().frame > frame + 2 end, 10, "two frames")
        local inner = make_item(FILLER, outer)
        t.wait(1)
        host_phase(t, nick, "parent", outer .. "," .. inner, 90)

        -- child_wait: the peer holds the child's section, so only the child's claim waits.
        host_phase(t, nick, "hold")
        local waiting = make_box(3.5)
        local held_child = make_item(HELD_CHILD, waiting)
        t.wait(1)
        host_phase(t, nick, "child_wait", waiting .. "," .. held_child, 90)

        -- root
        host_phase(t, nick, "hold")
        local doomed = make_box(-1.5)
        local content = make_item(FILLER, doomed)
        t.wait_until(function() return obj(doomed) ~= nil end, 30, "the doomed box online here")
        alife_release_id(doomed)
        t.wait_until(function() return alife_object(doomed) == nil end, 10, "the doomed box released here")
        host_phase(t, nick, "root", doomed .. "," .. content, 90)

        -- refused
        host_phase(t, nick, "hold")
        local stuck = make_box(-2.5)
        t.wait(1)
        host_phase(t, nick, "refused", tostring(stuck), 90)
        t.check(holds_section(stuck, BOX), "host: the refused box is still the host's")
    end,

    peer = function(t)
        local reserved
        t.defer(function()
            t.cmd("xrr_test_claim_hold off")
            if reserved then t.cmd("xrr_test_free_id " .. reserved) end
        end)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        local mark = 0
        local function hold(section)
            section = section or BOX
            peer_wait_phase(t, "hold")
            mark = #log_lines(t)
            t.cmd("xrr_test_claim_hold " .. section)
            wait_logged(t, mark, 5, "the claim hold (is the hook registered?)", "[xrRazom][test] claim hold on " .. section)
            peer_report("hold", true)
        end

        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "long"))
            local box, gun, filler = ids[1], ids[2], ids[3]
            local from_ms, from_frame = time_global(), device().frame
            local seen = false
            t.wait_until(function()
                if alife_object(box) or alife_object(gun) then seen = true end
                return time_global() - from_ms >= HOLD_MS and device().frame - from_frame > HOLD_FRAMES
            end, 90, "the long hold")
            t.log(string.format("long: held %d ms, %d frames", time_global() - from_ms, device().frame - from_frame))
            local ok = t.check(not seen, "long: nothing at the box or gun ids while held")
            local lines = log_lines(t)
            ok = t.check(logged_since(lines, mark, "child id=" .. filler .. " of " .. box .. " released by the host before it landed"),
                "child: the filler's release reached the parked entry") and ok
            t.log("state: held line " .. tostring(logged_since(lines, mark, "ItemState id=" .. gun .. " ", "held with its parked row")))
            -- The entry waits from its arrival, before this phase: 10 s have passed by now.
            local waiting, after_s = waiting_lines(lines, mark,
                "[xrRazom][creation] id=" .. box .. " sec=" .. BOX .. " still waiting after ")
            ok = t.check(waiting == 1 and after_s ~= nil and after_s >= 10,
                "long: the still-waiting trace logged one line for the box, at 10 s or later",
                waiting .. " lines, the first after " .. tostring(after_s) .. " s") and ok

            t.cmd("xrr_test_claim_hold off")
            t.wait_until(function() return holds_section(box, BOX) end, 15, "the box landed")
            ok = t.check(holds_section(gun, GUN) and se_parent(gun) == box, "long: the gun landed in the box",
                tostring(se_parent(gun))) and ok
            ok = t.check(not (holds_section(filler, FILLER) and se_parent(filler) == box),
                "child: the released filler was skipped") and ok
            t.wait_until(function() return obj(gun) ~= nil end, 60, "the gun online here")
            local condition = obj(gun):condition()
            ok = t.check(math.abs(condition - CONDITION) < 0.01, "state: the held condition is on the landed gun",
                tostring(condition)) and ok
            peer_report("long", ok)
        end

        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "parent"))
            local outer, inner = ids[1], ids[2]
            local ok = stays_absent(t, function() return alife_object(outer) or alife_object(inner) end, "the parent hold")
            ok = t.check(ok, "parent: neither entry landed while held") and ok
            t.cmd("xrr_test_claim_hold off")
            t.wait_until(function() return holds_section(outer, BOX) and holds_section(inner, FILLER) end, 15,
                "both entries landed")
            ok = t.check(se_parent(inner) == outer, "parent: the item landed in the box", tostring(se_parent(inner))) and ok
            ok = t.check(logged_since(log_lines(t), mark, "created: id=" .. outer .. " sec=" .. BOX .. " parent=65535, 0 children"),
                "parent: the box landed as its own entry") and ok
            peer_report("parent", ok)
        end

        hold(HELD_CHILD)
        do
            local ids = split_ids(peer_wait_phase(t, "child_wait"))
            local box, child = ids[1], ids[2]
            local ok = t.check(stays_absent(t, function() return alife_object(box) or alife_object(child) end,
                "the child's wait"), "child_wait: the box waits with its child")
            t.cmd("xrr_test_claim_hold off")
            t.wait_until(function() return holds_section(box, BOX) and holds_section(child, HELD_CHILD) end, 15,
                "the box and its child landed")
            ok = t.check(se_parent(child) == box, "child_wait: the child landed in the box", tostring(se_parent(child))) and ok
            peer_report("child_wait", ok)
        end

        hold()
        do
            local ids = split_ids(peer_wait_phase(t, "root"))
            local doomed, content = ids[1], ids[2]
            wait_logged(t, mark, 10, "the root's release", "[xrRazom][creation] id=" .. doomed .. " released by the host before it landed")
            t.cmd("xrr_test_claim_hold off")
            local ok = t.check(stays_absent(t, function() return holds_section(doomed, BOX) or holds_section(content, FILLER) end,
                "the released root"), "root: the released box and its content never landed")
            peer_report("root", ok)
        end

        hold()
        do
            local stuck = tonumber(peer_wait_phase(t, "refused"))
            t.wait(2)
            t.cmd("xrr_test_reserve_id " .. stuck)
            wait_logged(t, mark, 5, "the reserve", "[xrRazom][test] id=" .. stuck .. " reserved")
            reserved = stuck
            t.wait(2)
            local ok = t.check(logged_since(log_lines(t), mark, "id=" .. stuck .. " sec=" .. BOX,
                "reserved here with no entity and no lease, refused"), "refused: the refusal line")
            t.cmd("xrr_test_claim_hold off")
            t.cmd("xrr_test_free_id " .. stuck)
            wait_logged(t, mark, 5, "the free", "[xrRazom][test] id=" .. stuck .. " freed")
            reserved = nil
            ok = t.check(stays_absent(t, function() return holds_section(stuck, BOX) end, "the refused box"),
                "refused: the entry was dropped, not held") and ok
            peer_report("refused", ok)
        end
        t.wait(3)
    end,
}
