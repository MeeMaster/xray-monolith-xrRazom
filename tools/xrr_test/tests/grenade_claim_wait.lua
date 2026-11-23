-- Host + peer: the peer's copy of a grenade the host throws waits out a claim that is
-- still busy (MirrorRegistry::drain_grenades), held by xrr_test_claim_hold on the
-- grenade's section. Run with -Peer. The host throws a smoke grenade, which does no damage.
--   land  the hold clears inside the wait: the copy flies at the host's id, not before
--   late  the hold outlasts the 2 s and 60 frames: the copy never appears
--   blast the peer runs slow frames, so 60 of them outlast the section's destroy_time: the
--         wait gives up at the fuse, the hold clears under 60 frames, and no copy appears
--         through the host's release of its missile and 3 s after
local PHASE  = "xrr_gcw_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_gcw_result"   -- peer -> host: "<name>|ok" or "<name>|fail"
local SMOKE = "grenade_smoke"
local LAND_HOLD_MS = 500
local LATE_HOLD_MS, LATE_HOLD_FRAMES = 4000, 90
local ABSENT_MS = 3000
-- The hold clears this long past the fuse, within BLAST_MAX_FRAMES of the waiting line:
-- short of the wait's 60-frame bound by more than a log poll's lag.
local BLAST_SLACK_MS = 1000
local BLAST_FRAMES = 30
local BLAST_MAX_FRAMES = 45
local LAST_SLOT = 13
local DETECTOR_SLOT = 9
local HUD_IDLE, HUD_HIDDEN = 0, 3   -- CHUDState::eIdle, eHidden

local function obj(id) return id and level.object_by_id(id) end

local function hands_state(actor)
    local active, detector = actor:active_item(), actor:item_in_slot(DETECTOR_SLOT)
    return string.format("active slot %d item %s state %s, detector %s, hud_motion=%s allow_anim=%s",
        actor:active_slot(), active and active:section() or "none", active and tostring(active:get_state()) or "-",
        detector and tostring(detector:get_state()) or "none", tostring(game.hud_motion_allowed()),
        tostring(actor_effects.allow_animation()))
end

local function free_smoke(id)
    local object = obj(id)
    return object ~= nil and object:section() == SMOKE and object:parent() == nil
end

-- Every parentless smoke grenade: the host's thrown missile is one, and it is never
-- an alife record, so only the client objects show it.
local function free_smokes()
    local found = {}
    for id = 1, 65534 do
        if free_smoke(id) then found[id] = true end
    end
    return found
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

local function log_path()
    return getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log")
end

-- One frame that lasts at least `ms`.
local function burn(ms)
    local start = os.clock()
    while (os.clock() - start) * 1000 < ms do end
end

local function log_size()
    local file = io.open(log_path(), "rb")
    if not file then return 0 end
    local size = file:seek("end")
    file:close()
    return size
end

-- Read every few slow frames: the tail since `from_byte`, not the whole suite's log.
local function log_tail(from_byte)
    local file = io.open(log_path(), "rb")
    if not file then return "" end
    file:seek("set", from_byte)
    local text = file:read("*a") or ""
    file:close()
    return text
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    local file = io.open(log_path(), "r")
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

-- Every frame until both bounds pass: false if `present()` was ever true.
local function absent_for(t, ms, frames, present, what)
    local from_ms, from_frame = time_global(), device().frame
    local seen = false
    t.wait_until(function()
        if present() then seen = true end
        return time_global() - from_ms >= ms and device().frame - from_frame >= frames
    end, 60, what)
    return not seen
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local actor = db.actor
        local given = {}
        local slot_before = {}
        for slot = 1, LAST_SLOT do
            local item = actor:item_in_slot(slot)
            slot_before[slot] = item and item:id()
        end
        local active_before = actor:active_slot()
        local function held_by_actor(item) return item and item:parent() and item:parent():id() == actor:id() end
        local function in_slot(slot, id)
            local item = actor:item_in_slot(slot)
            return item ~= nil and item:id() == id
        end
        local restored = false
        local function put_back()
            for _, id in ipairs(given) do
                if held_by_actor(obj(id)) then alife_release_id(id) end
            end
            -- make_item_active sends a slot's occupant to the ruck; which slot is not
            -- known when the grenade never got there, so every slot is checked.
            for slot = 1, LAST_SLOT do
                local displaced = obj(slot_before[slot])
                if held_by_actor(displaced) and not in_slot(slot, displaced:id()) then
                    actor:move_to_slot(displaced, slot, true)
                end
            end
        end
        -- Asynchronous: the active item first hides (CInventory::Update).
        local function switch_back()
            if actor:active_slot() ~= active_before then actor:activate_slot(active_before) end
        end
        local function restore()
            restored = true
            put_back()
            switch_back()
        end
        -- The body's end waits for the switch; a failure path only issues it, since a
        -- deferred restore runs after the test's coroutine is done.
        t.defer(function()
            if not restored then
                restore()
                t.log("cleanup on a failure path, switch issued, not awaited: " .. hands_state(actor)
                    .. ", active before " .. active_before)
            end
            if nick then
                players:SetPeerVarOf(nick, PHASE, "")
                players:SetPeerVarOf(nick, RESULT, "")
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), actor:position()) < 15
        end, 120, "the peer's avatar next to the host")
        t.clear_hostiles()

        -- A shown detector can refuse a grenade the right hand (player_hud::allow_activation),
        -- and the active item deactivates only from idle (CInventory::Update).
        local function hands_ready()
            local detector = actor:item_in_slot(DETECTOR_SLOT)
            if detector and detector:get_state() ~= HUD_HIDDEN then actor:hide_detector(true) end
            local function idle()
                local shown = actor:item_in_slot(DETECTOR_SLOT)
                local active = actor:active_item()
                return (not shown or shown:get_state() == HUD_HIDDEN) and (not active or active:get_state() == HUD_IDLE)
            end
            local deadline = time_global() + 10000
            t.wait_until(function() return idle() or time_global() > deadline end, 15, "idle hands")
            if not idle() then t.fail("the hands never went idle in 10 s: " .. hands_state(actor)) end
        end
        -- Inherited, not made here: a test before this one left the slots refusing a switch.
        local function slots_switch()
            if actor:active_item() then return end
            for _, slot in ipairs({ 2, 3, 1 }) do
                if actor:item_in_slot(slot) then
                    actor:activate_slot(slot)
                    local deadline = time_global() + 5000
                    t.wait_until(function() return actor:active_slot() == slot or time_global() > deadline end, 10,
                        "slot " .. slot)
                    if actor:active_slot() ~= slot then
                        t.fail("the slots refuse a switch before this test touched them: slot " .. slot
                            .. " not activated in 5 s, " .. hands_state(actor))
                    end
                    return
                end
            end
        end
        local function smoke_in_hand()
            hands_ready()
            local se = alife():create(SMOKE, actor:position(), actor:level_vertex_id(), actor:game_vertex_id(), actor:id())
            if not se then t.fail(SMOKE .. " not created") end
            given[#given + 1] = se.id
            t.wait_until(function() return held_by_actor(obj(se.id)) end, 10, "the smoke grenade in the inventory")
            actor:make_item_active(obj(se.id))
            local deadline = time_global() + 10000
            t.wait_until(function()
                local active = actor:active_item()
                return (active ~= nil and active:id() == se.id) or time_global() > deadline
            end, 15, "the smoke grenade in hand")
            local active = actor:active_item()
            if not (active and active:id() == se.id) then
                t.fail("the smoke grenade never reached the hand in 10 s: " .. hands_state(actor))
            end
            -- Its show animation ends in eIdle, the only state a fire press throws from.
            t.wait_until(function() return active:get_state() == HUD_IDLE end, 10, "the grenade idle in hand")
        end
        -- The missile that flies is the fake the grenade spawns at eThrowStart, so its id
        -- is known only once it is free.
        local function throw()
            local before = free_smokes()
            local fire = bind_to_dik(key_bindings.kWPN_FIRE)
            level.press_action(fire)
            t.wait(0.3)
            level.release_action(fire)
            local thrown
            t.wait_until(function()
                for id in pairs(free_smokes()) do
                    if not before[id] then thrown = id return true end
                end
                return false
            end, 10, "the thrown smoke grenade")
            return thrown
        end

        slots_switch()
        for _, name in ipairs({ "land", "late", "blast" }) do
            smoke_in_hand()
            host_phase(t, nick, "hold")
            local thrown = throw()
            host_phase(t, nick, name, tostring(thrown), 60)
            if name == "blast" then
                -- Its fuse, then the smoke's explode_duration.
                t.wait_until(function() return not free_smoke(thrown) end, 60, "the host's thrown missile released")
                host_phase(t, nick, "blast_gone", tostring(thrown), 60)
            end
        end

        -- The throw drew the next grenade from the ruck into the hands; putting the original
        -- back takes that active item out of its slot, which cancels a switch issued with it.
        switch_back()
        local deadline = time_global() + 10000
        t.wait_until(function() return actor:active_slot() == active_before or time_global() > deadline end, 15,
            "the active slot restored")
        restored = true
        put_back()
        t.wait(1)
        t.log("cleanup: " .. hands_state(actor) .. ", active before " .. active_before)
        t.check(actor:active_slot() == active_before, "cleanup: the active slot is the original",
            hands_state(actor) .. ", active before " .. active_before)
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
            t.cmd("xrr_test_claim_hold " .. SMOKE)
            wait_logged(t, mark, 5, "the claim hold (is the hook registered?)", "[xrRazom][test] claim hold on " .. SMOKE)
            peer_report("hold", true)
        end
        local function waiting_line(id)
            return "[xrRazom][grenade] host id " .. id .. " (" .. SMOKE .. ") still being freed here"
        end

        hold()
        do
            local thrown = tonumber(peer_wait_phase(t, "land", 60))
            local ok = t.check(absent_for(t, LAND_HOLD_MS, 0, function() return free_smoke(thrown) end, "the held throw"),
                "land: no copy while held")
            t.cmd("xrr_test_claim_hold off")
            local landed = false
            t.wait_until(function()
                landed = free_smoke(thrown)
                return landed
            end, 5, "the copy at the host's id")
            ok = t.check(landed, "land: the copy flies at the host's id once the hold clears") and ok
            ok = t.check(logged_since(log_lines(t), mark, waiting_line(thrown)), "land: the copy waited for its claim") and ok
            peer_report("land", ok)
        end

        hold()
        do
            local thrown = tonumber(peer_wait_phase(t, "late", 60))
            local present = function() return free_smoke(thrown) end
            local ok = t.check(absent_for(t, LATE_HOLD_MS, LATE_HOLD_FRAMES, present, "the long hold"),
                "late: no copy while held")
            t.cmd("xrr_test_claim_hold off")
            ok = t.check(absent_for(t, ABSENT_MS, 0, present, "after the long hold"),
                "late: the copy never appears once the wait gave up") and ok
            ok = t.check(logged_since(log_lines(t), mark,
                "[xrRazom][grenade] host id " .. thrown .. " (" .. SMOKE .. ") not claimed here in time"),
                "late: the wait gave up") and ok
            peer_report("late", ok)
        end

        hold()
        do
            local destroy_ms = ini_sys:r_u32(SMOKE, "destroy_time")
            local burn_ms = math.ceil((destroy_ms + BLAST_SLACK_MS) / BLAST_FRAMES)
            local from_byte = log_size()
            local thrown, waiting_needle, gave_up_needle
            local waiting_ms, waiting_frame, gave_up_ms, cleared_frame, flushed_frame
            local copy_seen = false
            -- Slow from the hold on, so the frames before the waiting line is read are slow too.
            t.wait_until(function()
                burn(burn_ms)
                local frame = device().frame
                if not thrown then
                    local phase_name, rest = XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|(.*)$")
                    if phase_name ~= "blast" then return false end
                    thrown = tonumber(rest)
                    waiting_needle = waiting_line(thrown)
                    gave_up_needle = "[xrRazom][grenade] host id " .. thrown .. " (" .. SMOKE .. ") not claimed here in time"
                end
                if free_smoke(thrown) then copy_seen = true end
                if not flushed_frame then
                    flush()
                    flushed_frame = frame
                elseif frame - flushed_frame >= 2 then
                    flushed_frame = nil
                    local text = log_tail(from_byte)
                    if not waiting_ms and text:find(waiting_needle, 1, true) then
                        waiting_ms, waiting_frame = time_global(), frame
                    end
                    if not gave_up_ms and text:find(gave_up_needle, 1, true) then gave_up_ms = time_global() end
                end
                if waiting_ms and time_global() - waiting_ms >= destroy_ms + BLAST_SLACK_MS then
                    cleared_frame = frame
                    t.cmd("xrr_test_claim_hold off")
                    return true
                end
                return false
            end, 60, "the blast's fuse window")
            t.log(string.format("blast: destroy_time %d ms, %d ms frames, gave up %s ms and cleared %d frames after the waiting line",
                destroy_ms, burn_ms, gave_up_ms and tostring(gave_up_ms - waiting_ms) or "never", cleared_frame - waiting_frame))
            -- Under 60 frames and no copy after the clear, only the fuse can have written it.
            local ok = t.check(logged_since(log_lines(t), mark, gave_up_needle),
                "blast: the wait gave up at the fuse, before the hold cleared")
            ok = t.check(cleared_frame - waiting_frame <= BLAST_MAX_FRAMES,
                "blast: the hold cleared before the wait's 60-frame bound, so only the fuse ended it",
                tostring(cleared_frame - waiting_frame) .. " frames") and ok
            ok = t.check(not copy_seen, "blast: no copy while held") and ok
            peer_report("blast", ok)

            t.wait_until(function()
                if free_smoke(thrown) then copy_seen = true end
                return XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|") == "blast_gone"
            end, 90, "the host's blast_gone phase")
            local after = absent_for(t, ABSENT_MS, 0, function() return free_smoke(thrown) end, "after the host's release")
            peer_report("blast_gone", t.check(not copy_seen and after,
                "blast: no copy through the host's release of its missile and 3 s after"))
        end
        t.wait(3)
    end,
}
