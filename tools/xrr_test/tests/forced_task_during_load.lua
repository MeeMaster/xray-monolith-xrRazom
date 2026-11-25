-- Host + peer, save "test_place" (Zaton) -> Jupiter: a task the host ends while the peer is
-- world-reachable but not Ready is closed on the peer (FORCED_TASK, reach WORLD). On Jupiter the
-- held CLIENT_READY leaves the peer without an avatar, so the runner's wait for one blocks host(t):
-- an actor_on_update callback this file registers on the host's Jupiter load cancels the task,
-- waits for the verdict's send and releases the hold. The peer judges that the verdict applied
-- after its world went live and that the task left its journal.
local TID        = "simulation_task_1"
local GIVER      = "bar_dolg_general_petrenko_stalker"
local DEST_LEVEL = "jupiter"
local DEST_SMART = "jup_b1"
-- The cap is a backstop at any framerate; the driver's wall-clock budgets release the hold first.
local HOLD_FRAMES = 20000
local HELD_SEC    = 180   -- the host's first update to the held CLIENT_READY: the peer's load
local SEND_SEC    = 30    -- the held CLIENT_READY to the verdict's send

local HAS  = "xrr_t_ftdl_has"    -- peer -> host: "<run>:1" the task is in the peer's journal
local DONE = "xrr_t_ftdl_done"   -- peer -> host: "<run>:ok" / "<run>:fail"
local KEYS = { HAS, DONE }

local CHANGING  = "forced_task_during_load: changing level with the CLIENT_READY hold armed"
local HOLD_ON   = "[xrRazom][test] CLIENT_READY hold on"
local HELD      = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF  = "[xrRazom][test] CLIENT_READY hold off"
local PROCESSED = "[xrRazom][Server] Client ready: id="
local SENT      = "[xrRazom][quest] task_callback FAIL id=" .. TID .. " "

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
    return nil
end

local function read_log()
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    return read_log()
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function first_after(lines, from, ...)
    local needles = { ... }
    for i = (from or 0) + 1, #lines do
        local all = true
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then all = false break end
        end
        if all then return i end
    end
end

local function peer_nick()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i) end
    end
end

local function peer_holds_task()
    local tsk = task_manager.get_task_manager().task_info[TID]
    return tsk ~= nil and tsk.stage ~= 255 and db.actor:get_task(TID, true) ~= nil
end

-- Host, destination level: written by drive_window, read by host(t) once the peer is Ready.
local window = {}

local next_poll = 0
local function drive_window()
    if time_global() < next_poll then return end
    next_poll = time_global() + 500
    -- The previous poll's flush has been written by now.
    local lines = read_log()
    flush()
    local function stop(why)
        window.error = why
        window.done = true
        exec_console_cmd("xrr_test_hold_client_ready 0")
        UnregisterScriptCallback("actor_on_update", drive_window)
    end
    window.started = window.started or time_global()
    local mark = last_index(lines, CHANGING)
    if not mark then
        if time_global() - window.started > 5000 then stop("no transition marker in this launch") end
        return
    end
    if not window.held_at then
        window.held_at = first_after(lines, mark, HELD, " held until frame ")
        if not window.held_at then
            if time_global() - window.started > HELD_SEC * 1000 then stop("no CLIENT_READY was held") end
            return
        end
        window.held_time = time_global()
        window.processed_before = first_after(lines, mark, PROCESSED) ~= nil
        window.avatars = XrrPlayers():GetPeerCount()
        local tm = task_manager.get_task_manager()
        window.had_task = tm.task_info[TID] ~= nil and db.actor:get_task(TID, true) ~= nil
        tm:set_task_cancelled(TID)
        return
    end
    if first_after(lines, window.held_at, SENT) then return stop(nil) end
    if time_global() - window.held_time > SEND_SEC * 1000 then stop("the verdict was never sent") end
end

if (cli_arg("xrr_role") or "host") == "host" and level.present() and level.name() == DEST_LEVEL then
    RegisterScriptCallback("actor_on_update", drive_window)
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick
        t.wait_until(function() nick = peer_nick(); return nick and nick ~= "" end, 120, "the peer's nickname")
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end
        t.defer(function() t.cmd("xrr_test_hold_client_ready 0") end)

        if level.name() == "zaton" then
            -- What the task's job setup stores: an item nobody holds 99 of keeps it open.
            save_var(db.actor, TID .. "_fetch", "af_fire")
            save_var(db.actor, TID .. "_fetch_count", 99)
            local tm = task_manager.get_task_manager()
            local giver = get_story_object_id(GIVER)
            if not giver then t.fail("no " .. GIVER .. " in this save") end
            tm:give_task(TID, giver)
            t.wait_until(function() return tm.task_info[TID] ~= nil and db.actor:get_task(TID, true) ~= nil end,
                         10, "the task given on the host")
            t.wait_until(function() return hear(HAS) == "1" end, 60, "the task in the peer's journal")

            local before = #log_lines(t)
            t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
            t.wait_until(function() return first_after(log_lines(t), before, HOLD_ON) ~= nil end, 10,
                         "the CLIENT_READY hold (is the hook registered?)")

            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local se = target and alife_object(target.id)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            t.log(CHANGING)
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.defer(function()
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
            save_var(db.actor, TID .. "_fetch", nil)
            save_var(db.actor, TID .. "_fetch_count", nil)
        end)
        t.wait_until(function() return window.done end, 30, "the window driver")
        t.check(window.error == nil, "the window driver ran to the end", window.error)
        t.check(window.processed_before == false, "no CLIENT_READY processed before the hold",
                tostring(window.processed_before))
        t.check(window.avatars == 0, "the peer had no avatar here inside the window", tostring(window.avatars))
        t.check(window.had_task == true, "the host still held the task inside the window", tostring(window.had_task))

        local lines = log_lines(t)
        local mark = last_index(lines, CHANGING) or 0
        local held = first_after(lines, mark, HELD, " held until frame ")
        local sent = held and first_after(lines, held, SENT)
        local released = sent and first_after(lines, sent, HOLD_OFF)
        local processed = first_after(lines, mark, PROCESSED)
        t.check(released ~= nil and processed ~= nil and released < processed,
                "the verdict went out inside the window, the CLIENT_READY was processed after it",
                string.format("held=%s sent=%s released=%s processed=%s",
                              tostring(held), tostring(sent), tostring(released), tostring(processed)))

        t.wait_until(function() return hear(DONE) ~= nil and hear(DONE) ~= "" end, 180, "the peer's verdict")
        t.check(hear(DONE) == "ok", "the peer judged the verdict", tostring(hear(DONE)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()

        if level.name() == "zaton" then
            t.wait_until(peer_holds_task, 60, "the host's task here")
            players:SetPeerVar(HAS, stamped("1"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        local all_ok = true
        local function check(cond, what, detail)
            if not cond then all_ok = false end
            t.check(cond and true or false, what, detail)
        end

        check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        local lines = log_lines(t)
        local from = last_index(lines, "[xrRazom] LOAD_LEVEL | target=" .. DEST_LEVEL .. " lvid=")
        check(from ~= nil, "the transition's LOAD_LEVEL is in the log", "no LOAD_LEVEL line")
        from = from or 0
        local live = first_after(lines, from, "[xrRazom] set_game_loaded(true)")

        local verdict
        local deadline = time_global() + 30000
        repeat
            lines = log_lines(t)
            verdict = first_after(lines, from, "OnForcedTaskState player=", "task=" .. TID .. " state=")
        until verdict or time_global() > deadline
        live = live or first_after(lines, from, "[xrRazom] set_game_loaded(true)")
        check(verdict ~= nil, "the host's verdict arrived", "no OnForcedTaskState line for " .. TID)
        check(verdict and live and live < verdict, "the verdict applied after this world went live",
              string.format("live=%s verdict=%s", tostring(live), tostring(verdict)))
        check(verdict and lines[verdict]:find("state=fail cancelled=true", 1, true) ~= nil,
              "the verdict is the host's cancel", verdict and lines[verdict] or "no line")

        deadline = time_global() + 20000
        while db.actor:get_task(TID, true) ~= nil and time_global() < deadline do t.wait(0.5) end
        check(db.actor:get_task(TID, true) == nil, "the task left the peer's journal")
        lines = log_lines(t)
        -- known=true: the record the peer carried through its own load was still there.
        local closed = verdict and first_after(lines, verdict,
            "task_callback PEER id=" .. TID .. " state=" .. tostring(task.fail) .. " known=true")
        check(closed ~= nil, "the peer's held task closed with a fail", "no task_callback PEER known=true line")
        local record = task_manager.get_task_manager().task_info[TID]
        check(record == nil or record.stage == 255, "the task record closed",
              record and ("stage " .. tostring(record.stage)) or "gone")

        players:SetPeerVar(DONE, stamped(all_ok and "ok" or "fail"))
        t.wait(3)
    end,
}
