-- Host + two peers (-Peer -Peer2 peer2), save "test_place": FORCED_TASK with one peer Ready and one not.
--   A  peer2 leaves and rejoins with its CLIENT_READY held; inside the hold the host cancels a task both
--      peers held. peer (Ready) gets the verdict once and closes the task; peer2 gets it once in its
--      rejoined world and ends without the task.
--   B  all Ready: peer cancels a second task. The host relays it to both peers; each peer's task
--      callback runs once, the originator's echo included, and the task leaves every journal.
local CTL  = "xrr_t_ft3_ctl"    -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK  = "xrr_t_ft3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_ft3_role"   -- peer -> host: "<run>:<its -xrr_role>"
local KEYS = { CTL, ACK, ROLE }

local TID_A   = "simulation_task_1"
local TIDS_B  = { "simulation_task_2", "simulation_task_3", "simulation_task_4", "simulation_task_5" }
local GIVER   = "bar_dolg_general_petrenko_stalker"
local HOLD_FRAMES = 20000

local LEAVING   = "forced_task_mixed_ready_3p: leaving at step "
local HOLD_ON   = "[xrRazom][test] CLIENT_READY hold on"
local HELD      = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF  = "[xrRazom][test] CLIENT_READY hold off"
local PROCESSED = "[xrRazom][Server] Client ready: id="
local function sent_needle(tid) return "[xrRazom][quest] task_callback FAIL id=" .. tid .. " " end
local function recv_needle(tid) return "task=" .. tid .. " state=" end
local RECV = "[xrRazom] OnForcedTaskState player="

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

-- Skips the test's own lines: they quote the lines they report.
local function first_after(lines, from, ...)
    local needles = { ... }
    for i = (from or 0) + 1, #lines do
        local all = not lines[i]:find("[xrr_test]", 1, true)
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then all = false break end
        end
        if all then return i end
    end
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function count_after(lines, from, ...)
    local count, at = 0, from or 0
    while true do
        at = first_after(lines, at, ...)
        if not at then return count end
        count = count + 1
    end
end

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
end

local function avatar_of(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return level.object_by_id(players:GetPeerLocalIdAt(i)) end
    end
end

local function listed(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return true end
    end
    return false
end

local function in_journal(tid)
    local tsk = task_manager.get_task_manager().task_info[tid]
    return tsk ~= nil and tsk.stage ~= 255 and db.actor:get_task(tid, true) ~= nil
end

local function wait_gone(t, tid, sec)
    local deadline = time_global() + sec * 1000
    while db.actor:get_task(tid, true) ~= nil and time_global() < deadline do t.wait(0.5) end
    return db.actor:get_task(tid, true) == nil
end

-- What a peer saw of `tid` since log line `from`.
local function receipts(lines, from, tid)
    return string.format("recv=%d cb=%d cb_known=%d sent=%d",
        count_after(lines, from, RECV, recv_needle(tid)),
        count_after(lines, from, "task_callback PEER id=" .. tid .. " "),
        count_after(lines, from, "task_callback PEER id=" .. tid .. " state=" .. tostring(task.fail) .. " known=true"),
        count_after(lines, from, "[xrRazom][quest] set_task_cancelled id=" .. tid .. " -> host"))
end

local function parse(reply)
    local out = {}
    for key, value in (reply or ""):gmatch("([%w_]+)=([%w_]+)") do out[key] = tonumber(value) or value end
    return out
end

-- An echo reaching a closed record leaves forced_status behind; reported, not judged.
local function record_state(tid)
    local tsk = task_manager.get_task_manager().task_info[tid]
    if not tsk then return "record=gone" end
    return string.format("record_stage=%s record_forced=%s", tostring(tsk.stage), tostring(tsk.forced_status))
end

-- Peer steps
local handlers = {}

function handlers.has(t, ctx, tid)
    t.wait_until(function() return in_journal(tid) end, 60, "the host's " .. tid .. " here")
    return "ok"
end

function handlers.mark(t, ctx)
    ctx.mark = #log_lines(t)
    return "ok"
end

function handlers.judge(t, ctx, tid)
    local gone = wait_gone(t, tid, 20)
    t.wait(2)
    return receipts(log_lines(t), ctx.mark, tid) .. " gone=" .. tostring(gone) .. " " .. record_state(tid)
end

function handlers.cancel(t, ctx, tid)
    task_manager.get_task_manager():set_task_cancelled(tid)
    return "ok"
end

function handlers.leave(t, ctx, payload, seq)
    t.log(LEAVING .. seq)
    XrrNet():EndSession()
    t.cmd("disconnect")
    t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
end

-- peer2 after its rejoin: what of TID_A reached it since it left, from its own log.
function handlers.rejoined(t, ctx)
    return ctx.rejoin_verdict or "not rejoined"
end

function handlers.finish() return "ok" end

local function peer_loop(t, ctx, after_seq)
    local players = XrrPlayers()
    local last = after_seq
    while true do
        local seq, name, payload
        t.wait_until(function()
            local seen, step, text = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|(.*)$")
            if seen and tonumber(seen) > last then seq, name, payload = tonumber(seen), step, text end
            return seq ~= nil
        end, 400, "the host's next step")
        last = seq
        local handler = handlers[name]
        if not handler then t.fail("unknown step " .. tostring(name)) end
        players:SetPeerVar(ACK, stamped(seq .. "|" .. handler(t, ctx, payload, seq)))
        if name == "finish" then
            t.wait(6)
            return
        end
    end
end

local function judge_rejoin(t, from)
    local lines
    t.wait_until(function()
        lines = log_lines(t)
        return first_after(lines, from, "[xrRazom] JOIN_PRE_COMPLETE received") ~= nil
    end, 180, "the rejoin's JOIN_PRE_COMPLETE")
    t.wait(3)
    lines = log_lines(t)
    local load = first_after(lines, from, "[xrRazom] LOAD_LEVEL | target=")
    local recv = first_after(lines, from, RECV, recv_needle(TID_A))
    local joined = first_after(lines, from, "[xrRazom] JOIN_PRE_COMPLETE received")
    t.log("forced_task_mixed_ready_3p: rejoin order: " .. (load and lines[load] or "no LOAD_LEVEL") .. " || "
          .. (recv and lines[recv] or "no receipt") .. " || " .. lines[joined])
    return string.format("%s after_load=%s before_join=%s journal=%s", receipts(lines, from, TID_A),
                         tostring(load ~= nil and recv ~= nil and load < recv), tostring(recv ~= nil and recv < joined),
                         tostring(db.actor:get_task(TID_A, true) ~= nil))
end

return {
    save         = "test_place",
    timeout      = 900,
    join_timeout = 600,
    reloads      = true,

    host = function(t)
        local peers = tonumber(cli_arg("xrr_peers"))
        if peers ~= 2 then t.fail("needs two peers (-Peer -Peer2 peer2), launched with " .. tostring(peers)) end
        local players = XrrPlayers()
        local tm = task_manager.get_task_manager()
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
        t.log(string.format("roles: peer=%s (%s) peer2=%s (%s)", who.peer.nick, who.peer.netid,
                            who.peer2.nick, who.peer2.netid))

        local tid_b
        for _, tid in ipairs(TIDS_B) do
            if not tm.task_info[tid] then tid_b = tid break end
        end
        -- give_task silently skips a task still in task_info.
        if tm.task_info[TID_A] or not tid_b then t.fail("the save already holds " .. TID_A .. " or every B task") end
        t.defer(function()
            t.cmd("xrr_test_hold_client_ready 0")
            for _, tid in ipairs({ TID_A, tid_b }) do
                if tm.task_info[tid] and db.actor:get_task(tid, true) then tm:set_task_cancelled(tid) end
                save_var(db.actor, tid .. "_fetch", nil)
                save_var(db.actor, tid .. "_fetch_count", nil)
            end
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)

        local function send(role, step, payload)
            players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step .. "|" .. (payload or "")))
        end
        local function reply_of(role, at, what)
            local reply
            t.wait_until(function()
                local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == at then reply = text end
                return reply ~= nil
            end, 240, role .. "'s " .. what)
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

        -- An item nobody holds 99 of keeps a fetch task open.
        local giver = get_story_object_id(GIVER)
        if not giver then t.fail("no " .. GIVER .. " in this save") end
        local function give(tid)
            save_var(db.actor, tid .. "_fetch", "af_fire")
            save_var(db.actor, tid .. "_fetch_count", 99)
            tm:give_task(tid, giver)
            t.wait_until(function() return tm.task_info[tid] ~= nil and db.actor:get_task(tid, true) ~= nil end,
                         10, tid .. " given on the host")
            ask(BOTH, "has", tid)
        end

        -- A
        give(TID_A)
        ask({ "peer" }, "mark")
        local mark = #log_lines(t)
        t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
        t.wait_until(function() return first_after(log_lines(t), mark, HOLD_ON) ~= nil end, 10,
                     "the CLIENT_READY hold (is the hook registered?)")
        seq = seq + 1
        send("peer2", "leave")
        t.wait_until(function() return not listed(who.peer2.nick) end, 120, "peer2 to leave")
        -- Stored, not pushed: the rejoin must not run the leave again.
        players:SetPeerVarOf(who.peer2.nick, CTL, "")

        local lines, held
        t.wait_until(function()
            lines = log_lines(t)
            held = first_after(lines, mark, HELD .. who.peer2.netid .. " held until frame ")
            return held ~= nil
        end, 300, "peer2's rejoin CLIENT_READY held")
        local peer_ready = avatar_of(who.peer.nick) ~= nil
        local peer2_avatar = avatar_of(who.peer2.nick) ~= nil
        local processed_before = first_after(lines, mark, PROCESSED .. who.peer2.netid .. " ") ~= nil
        local other_held = first_after(lines, mark, HELD .. who.peer.netid .. " ") ~= nil
        tm:set_task_cancelled(TID_A)
        local sent
        t.wait_until(function()
            lines = log_lines(t)
            sent = first_after(lines, held, sent_needle(TID_A))
            return sent ~= nil
        end, 30, "the host's verdict on " .. TID_A)
        t.log("forced_task_mixed_ready_3p: A sent: " .. lines[sent])

        t.check(peer_ready and not other_held, "A: peer was Ready when the verdict went out",
                string.format("avatar=%s its CLIENT_READY held=%s", tostring(peer_ready), tostring(other_held)))
        t.check(not peer2_avatar and not processed_before, "A: peer2 was not Ready when the verdict went out",
                string.format("avatar=%s processed=%s", tostring(peer2_avatar), tostring(processed_before)))
        local judged = ask({ "peer" }, "judge", TID_A).peer
        t.log("forced_task_mixed_ready_3p: A peer " .. judged)
        local peer_a = parse(judged)
        t.check(peer_a.recv == 1, "A: the Ready peer received the verdict once", tostring(peer_a.recv))
        t.check(peer_a.cb == 1 and peer_a.cb_known == 1, "A: the Ready peer closed its held task once, as a fail",
                string.format("cb=%s known=%s", tostring(peer_a.cb), tostring(peer_a.cb_known)))
        t.check(peer_a.gone == "true", "A: the task left the Ready peer's journal", tostring(peer_a.gone))

        t.cmd("xrr_test_hold_client_ready 0")
        t.wait_until(function() return avatar_of(who.peer2.nick) ~= nil end, 180, "peer2's avatar after the release")
        lines = log_lines(t)
        local released = first_after(lines, sent, HOLD_OFF)
        local processed = first_after(lines, mark, PROCESSED .. who.peer2.netid .. " ")
        t.check(released and processed and sent < released and released < processed,
                "A: the verdict went out inside the hold, peer2's CLIENT_READY was processed after it",
                string.format("held=%s sent=%s released=%s processed=%s", tostring(held), tostring(sent),
                              tostring(released), tostring(processed)))
        t.check(count_after(lines, mark, sent_needle(TID_A)) == 1, "A: the host sent the verdict once",
                tostring(count_after(lines, mark, sent_needle(TID_A))))
        local rejoin = ask({ "peer2" }, "rejoined").peer2
        t.log("forced_task_mixed_ready_3p: A peer2 " .. rejoin)
        local peer2_a = parse(rejoin)
        t.check(peer2_a.recv == 1 and peer2_a.after_load == "true",
                "A: peer2 received the verdict once, after its rejoin's LOAD_LEVEL", rejoin)
        -- The join bulk carries only open engine tasks: without TID_A in it the journal check proves nothing.
        local bulked = count_after(log_lines(t), mark, "[xrRazom] SyncJoinTasks: task=" .. TID_A .. " ")
        if bulked > 0 then
            t.check(peer2_a.journal == "false", "A: peer2 ended without the cancelled task its join bulk carried",
                    tostring(peer2_a.journal))
        else
            t.log("A: peer2 ended without the cancelled task: not judged, its join bulk did not carry it (journal="
                  .. tostring(peer2_a.journal) .. ")")
        end

        -- B
        give(tid_b)
        ask(BOTH, "mark")
        local mark_b = #log_lines(t)
        ask({ "peer" }, "cancel", tid_b)
        local relayed, resent
        t.wait_until(function()
            lines = log_lines(t)
            relayed = first_after(lines, mark_b, RECV .. who.peer.netid .. " ", recv_needle(tid_b))
            resent = relayed and first_after(lines, relayed, sent_needle(tid_b))
            return resent ~= nil
        end, 30, "the host's relay of peer's cancel")
        t.wait(3)
        lines = log_lines(t)
        t.check(count_after(lines, mark_b, RECV, recv_needle(tid_b)) == 1 and count_after(lines, mark_b, sent_needle(tid_b)) == 1,
                "B: the host took peer's cancel once and closed its own task once",
                string.format("recv=%d callback=%d", count_after(lines, mark_b, RECV, recv_needle(tid_b)),
                              count_after(lines, mark_b, sent_needle(tid_b))))
        t.check(db.actor:get_task(tid_b, true) == nil, "B: the task left the host's journal")
        local replies = ask(BOTH, "judge", tid_b)
        t.log("forced_task_mixed_ready_3p: B peer " .. replies.peer .. " | peer2 " .. replies.peer2)
        local origin, other = parse(replies.peer), parse(replies.peer2)
        t.check(origin.sent == 1 and other.sent == 0, "B: only peer sent the cancel up",
                string.format("peer=%s peer2=%s", tostring(origin.sent), tostring(other.sent)))
        t.check((other.recv or 0) >= 1, "B: the cancel peer originated reached peer2", tostring(other.recv))
        t.check(other.cb == 1 and other.cb_known == 1, "B: peer2 closed its task once, as a fail",
                string.format("cb=%s known=%s", tostring(other.cb), tostring(other.cb_known)))
        if t.check((origin.recv or 0) >= 1, "B: the host's echo reached the originator", tostring(origin.recv)) then
            t.check(origin.cb == 1 and origin.cb_known == 1, "B: the originator's own echo did not close its task again",
                    string.format("recv=%s cb=%s known=%s", tostring(origin.recv), tostring(origin.cb),
                                  tostring(origin.cb_known)))
        end
        t.check(origin.gone == "true" and other.gone == "true", "B: the task left both peers' journals",
                string.format("peer=%s peer2=%s", tostring(origin.gone), tostring(other.gone)))

        ask(BOTH, "finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local ctx = {}
        local lines = log_lines(t)
        local left = last_index(lines, LEAVING)
        if left then
            ctx.rejoin_verdict = judge_rejoin(t, left)
            return peer_loop(t, ctx, tonumber(lines[left]:match("leaving at step (%d+)")))
        end
        players:SetPeerVar(ROLE, stamped(me))
        peer_loop(t, ctx, 0)
    end,
}
