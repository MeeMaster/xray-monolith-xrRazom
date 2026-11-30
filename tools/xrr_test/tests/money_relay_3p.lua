-- Host + two peers (-Peer -Peer2 peer2), save "test_place": peer sends money to peer2 through the host.
--   relay    peer -N, peer2 +N, the host's money unchanged, one "relayed" line
--   refund   the host's relay to peer2 fails (xrr_test_fail_send MONEY_XFER armed for peer2's
--            connection): the host refunds, peer ends where it began, peer2 unchanged
--   held     peer2 leaves and rejoins with its CLIENT_READY held; inside the hold peer sends to it.
--            peer2 parks the transfer before its progress restore and ends +N, once
local CTL  = "xrr_t_mr3_ctl"    -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK  = "xrr_t_mr3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_mr3_role"   -- peer -> host: "<run>:<its -xrr_role>"
local KEYS = { CTL, ACK, ROLE }
local AMOUNT = 100
local HOLD_FRAMES = 20000

local LEAVING  = "money_relay_3p: leaving at step "
local HOLD_ON  = "[xrRazom][test] CLIENT_READY hold on"
local HELD     = "[xrRazom][test] CLIENT_READY from peer "
local ARMED    = "[xrRazom][test] send failure on: "
local FORCED   = "[xrRazom][test] send of MONEY_XFER failed by test"
local RELAYED  = "[xrRazom][money] relayed " .. AMOUNT .. ": "
local REFUNDED = "refunded " .. AMOUNT .. " to "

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

local function count_between(lines, from, to, ...)
    local count, at = 0, from or 0
    while true do
        at = first_after(lines, at, ...)
        if not at or (to and at > to) then return count end
        count = count + 1
    end
end

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
end

local function listed(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return players:GetPeerLocalIdAt(i) end
    end
end

-- The money once it has held still for a second.
local function settled_money(t)
    local last = db.actor:money()
    for _ = 1, 10 do
        t.wait(1)
        if db.actor:money() == last then return last end
        last = db.actor:money()
    end
    return last
end

local function wait_money(t, want, sec)
    local deadline = time_global() + sec * 1000
    while db.actor:money() ~= want and time_global() < deadline do t.wait(0.5) end
    return settled_money(t)
end

-- Peer steps; each returns its reply.
local handlers = {}

function handlers.money(t) return tostring(settled_money(t)) end

function handlers.mark(t, ctx)
    ctx.mark = #log_lines(t)
    return "ok"
end

-- payload "<target netid>"; replies "<returned>,<money before>,<money after>"
function handlers.send(t, ctx, payload)
    local before = settled_money(t)
    local sent = XrrPlayers():SendMoneyTransfer(payload, AMOUNT)
    return string.format("%d,%d,%d", sent, before, db.actor:money())
end

-- payload "<money wanted>"; replies "<money>,<received lines>,<refunded lines>" since the last mark
function handlers.expect(t, ctx, payload)
    local now = wait_money(t, tonumber(payload), 15)
    local lines = log_lines(t)
    return string.format("%d,%d,%d", now, count_between(lines, ctx.mark, nil, "[xrRazom][money] received " .. AMOUNT .. " from "),
                         count_between(lines, ctx.mark, nil, "[xrRazom][money] refunded " .. AMOUNT .. " (target "))
end

function handlers.leave(t, ctx, payload, seq)
    t.log(LEAVING .. seq)
    XrrNet():EndSession()
    t.cmd("disconnect")
    t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
end

-- peer2 after its rejoin: payload "<money wanted>"; judged from its own log since it left.
function handlers.rejoined(t, ctx, payload)
    local now = wait_money(t, tonumber(payload), 30)
    t.wait(2)
    local lines = log_lines(t)
    local from = ctx.left or 0
    local problems = {}
    local function expect(cond, what) if not cond then problems[#problems + 1] = what end end
    local restored = first_after(lines, from, "[xrRazom][credit] progress latch set (PEER_STATS restore)")
    local replayed = restored and first_after(lines, restored, "[xrRazom][credit] replayed ")
    local parked = count_between(lines, from, replayed or restored, "[xrRazom][credit] parked MONEY_XFER ")
    local parked_all = count_between(lines, from, replayed or restored, "[xrRazom][credit] parked ")
    local replay_count = replayed and tonumber(lines[replayed]:match("replayed (%d+) parked credits"))
    local received = first_after(lines, from, "[xrRazom][money] received " .. AMOUNT .. " from ")
    expect(restored ~= nil, "no latch-set line")
    expect(parked == 1, parked .. " MONEY_XFER park line(s)")
    expect(replay_count == parked_all, "replayed " .. tostring(replay_count) .. " of " .. parked_all .. " parked")
    expect(received ~= nil and replayed ~= nil and restored < received and received < replayed, "the receipt is not in the replay")
    expect(count_between(lines, from, nil, "[xrRazom][money] received " .. AMOUNT .. " from ") == 1, "received more than once")
    expect(now == tonumber(payload), "money " .. now .. ", want " .. payload)
    return #problems == 0 and "ok" or table.concat(problems, "; ")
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

local function parse(reply)
    local out = {}
    for digits in (reply or ""):gmatch("%-?%d+") do out[#out + 1] = tonumber(digits) end
    return out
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
        local who, seq = {}, 0

        t.wait_until(function()
            for i = 1, players:GetPeerCount() do
                local nick = players:GetPeerNicknameAt(i)
                local role = unstamp(players:GetPeerVarOf(nick, ROLE))
                if role == "peer" or role == "peer2" then who[role] = { nick = nick, netid = players:GetPeerNetidAt(i) } end
            end
            return who.peer ~= nil and who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.defer(function()
            t.cmd("xrr_test_hold_client_ready 0")
            t.cmd("xrr_test_fail_send off")
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)
        t.log(string.format("roles: peer=%s (%s) peer2=%s (%s)", who.peer.nick, who.peer.netid,
                            who.peer2.nick, who.peer2.netid))
        local sender, target = who.peer.netid, who.peer2.netid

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
        local function ask(role, step, payload)
            seq = seq + 1
            send(role, step, payload)
            return reply_of(role, seq, step)
        end

        local host_start = settled_money(t)
        local sender_money = tonumber(ask("peer", "money"))
        local target_money = tonumber(ask("peer2", "money"))
        if not sender_money or sender_money < 3 * AMOUNT then t.fail("peer needs " .. 3 * AMOUNT .. ": " .. tostring(sender_money)) end

        -- relay
        ask("peer2", "mark")
        local mark = #log_lines(t)
        local result = parse(ask("peer", "send", target))
        t.check(result[1] == AMOUNT and result[3] == result[2] - AMOUNT, "relay: peer paid once", table.concat(result, ","))
        result = parse(ask("peer2", "expect", tostring(target_money + AMOUNT)))
        t.check(result[1] == target_money + AMOUNT and result[2] == 1, "relay: peer2 received it once",
                table.concat(result, ","))
        local lines = log_lines(t)
        t.check(count_between(lines, mark, nil, RELAYED .. sender .. " -> " .. target) == 1, "relay: the host relayed once")
        t.check(settled_money(t) == host_start, "relay: the host's money unchanged", host_start .. " -> " .. db.actor:money())
        sender_money = sender_money - AMOUNT
        target_money = target_money + AMOUNT

        -- refund
        ask("peer", "mark")
        ask("peer2", "mark")
        mark = #log_lines(t)
        t.cmd("xrr_test_fail_send MONEY_XFER 1 0 " .. target)
        result = parse(ask("peer", "send", target))
        t.check(result[1] == AMOUNT, "refund: peer's send went", table.concat(result, ","))
        result = parse(ask("peer", "expect", tostring(sender_money)))
        t.check(result[1] == sender_money and result[3] == 1, "refund: peer got its money back once", table.concat(result, ","))
        result = parse(ask("peer2", "expect", tostring(target_money)))
        t.check(result[1] == target_money and result[2] == 0, "refund: peer2 unchanged", table.concat(result, ","))
        t.cmd("xrr_test_fail_send off")
        lines = log_lines(t)
        t.check(first_after(lines, mark, ARMED, "of MONEY_XFER", "to peer " .. target) ~= nil, "refund: the hook armed for peer2")
        t.check(count_between(lines, mark, nil, FORCED, "to peer " .. target) == 1, "refund: the relay to peer2 was failed by the test")
        t.check(count_between(lines, mark, nil, "[xrRazom][money] target " .. target .. " unreachable", REFUNDED .. sender) == 1,
                "refund: the host refunded peer once")
        t.check(count_between(lines, mark, nil, RELAYED) == 0, "refund: no relayed line")
        t.check(count_between(lines, mark, nil, "the money is lost") == 0, "refund: the refund's own send went")
        t.check(settled_money(t) == host_start, "refund: the host's money unchanged", host_start .. " -> " .. db.actor:money())

        -- held
        ask("peer", "mark")
        mark = #log_lines(t)
        t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
        t.wait_until(function() return first_after(log_lines(t), mark, HOLD_ON) ~= nil end, 10,
                     "the CLIENT_READY hold (is the hook registered?)")
        seq = seq + 1
        send("peer2", "leave")
        t.wait_until(function() return not listed(who.peer2.nick) end, 120, "peer2 to leave")
        -- Stored, not pushed: the rejoin must not run the leave again.
        players:SetPeerVarOf(who.peer2.nick, CTL, "")
        local held
        t.wait_until(function()
            lines = log_lines(t)
            held = first_after(lines, mark, HELD .. target .. " held until frame ")
            return held ~= nil
        end, 300, "peer2's rejoin CLIENT_READY held")
        result = parse(ask("peer", "send", target))
        t.check(result[1] == AMOUNT and result[3] == result[2] - AMOUNT, "held: peer paid once", table.concat(result, ","))
        lines = log_lines(t)
        local relayed = first_after(lines, held, RELAYED .. sender .. " -> " .. target)
        t.check(relayed ~= nil and first_after(lines, mark, "[xrRazom][Server] Client ready: id=" .. target .. " ") == nil,
                "held: the host relayed it before peer2's CLIENT_READY was processed", tostring(relayed))
        t.check(count_between(lines, held, nil, "[xrRazom][money] target " .. target .. " unreachable", REFUNDED) == 0,
                "held: no refund")
        t.cmd("xrr_test_hold_client_ready 0")
        t.wait_until(function() return listed(who.peer2.nick) and level.object_by_id(listed(who.peer2.nick)) end, 180,
                     "peer2's avatar after the release")
        target_money = target_money + AMOUNT
        local verdict = ask("peer2", "rejoined", tostring(target_money))
        t.check(verdict == "ok", "held: peer2 parked the transfer and applied it once after its restore", verdict)
        result = parse(ask("peer", "expect", tostring(sender_money - AMOUNT)))
        t.check(result[1] == sender_money - AMOUNT, "held: peer is the amount poorer, once", table.concat(result, ","))
        t.check(settled_money(t) == host_start, "held: the host's money unchanged", host_start .. " -> " .. db.actor:money())

        seq = seq + 1
        send("peer", "finish")
        send("peer2", "finish")
        reply_of("peer", seq, "finish")
        reply_of("peer2", seq, "finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local ctx = {}
        local lines = log_lines(t)
        local left = last_index(lines, LEAVING)
        if left then
            ctx.left = left
            return peer_loop(t, ctx, tonumber(lines[left]:match("leaving at step (%d+)")))
        end
        players:SetPeerVar(ROLE, stamped(me))
        return peer_loop(t, ctx, 0)
    end,
}
