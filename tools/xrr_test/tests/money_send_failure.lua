-- Host + peer: a money transfer whose send fails costs its sender nothing. xrr_test_fail_send
-- MONEY_XFER fails the next send on the machine it is armed on.
--   host fails  host -> peer: SendMoneyTransfer returns 0, "nothing deducted", the host's
--               money unchanged, nothing reaches the peer
--   peer fails  peer -> host: likewise on the peer, nothing reaches the host
--   controls    unarmed host -> peer and back: each side moves by the amount once, ending where it began
local CTL  = "xrr_t_msf_ctl"    -- host -> peer: "<run>:<seq>|<step>"
local ACK  = "xrr_t_msf_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local KEYS = { CTL, ACK }
local AMOUNT = 250

local ARMED  = "[xrRazom][test] send failure on: "
local FORCED = "[xrRazom][test] send of MONEY_XFER failed by test"
local NOTHING_DEDUCTED = " nothing deducted"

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
local function count_after(lines, from, ...)
    local needles, count = { ... }, 0
    for i = (from or 0) + 1, #lines do
        local all = not lines[i]:find("[xrr_test]", 1, true)
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then all = false break end
        end
        if all then count = count + 1 end
    end
    return count
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

local function host_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerNetidAt(i) end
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

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function()
            nick, netid = peer_slot()
            return nick and nick ~= "" and netid ~= ""
        end, 90, "the peer in the roster")
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
        end)
        local own = XrrNet():GetMySNETID()

        local seq = 0
        local function ask(step)
            seq = seq + 1
            players:SetPeerVarOf(nick, CTL, stamped(seq .. "|" .. step))
            local text
            t.wait_until(function()
                local seen, body = (unstamp(players:GetPeerVarOf(nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == seq then text = body end
                return text ~= nil
            end, 60, "the peer's " .. step)
            return text
        end

        local ready = ask("ready")
        if ready ~= "ok" then t.fail("the peer cannot send: " .. tostring(ready)) end
        local host_start = settled_money(t)
        local peer_start = tonumber(ask("money"))
        if host_start < AMOUNT or not peer_start or peer_start < AMOUNT then
            t.fail(string.format("each side needs %d: host %d, peer %s", AMOUNT, host_start, tostring(peer_start)))
        end

        -- host fails
        local mark = #log_lines(t)
        t.cmd("xrr_test_fail_send MONEY_XFER 1 0 any")
        local sent = players:SendMoneyTransfer(netid, AMOUNT)
        local lines = log_lines(t)
        t.check(count_after(lines, mark, ARMED, "of MONEY_XFER") == 1, "host fails: the hook armed")
        t.check(sent == 0, "host fails: SendMoneyTransfer returned 0", tostring(sent))
        t.check(count_after(lines, mark, FORCED) == 1, "host fails: the send was failed by the test")
        t.check(count_after(lines, mark, "[xrRazom][money] send of " .. AMOUNT .. " to peer " .. netid .. " ", NOTHING_DEDUCTED) == 1,
                "host fails: logged as nothing deducted")
        t.check(count_after(lines, mark, "[xrRazom][money] sent " .. AMOUNT .. " to peer ") == 0, "host fails: no sent line")
        t.check(db.actor:money() == host_start, "host fails: the host's money unchanged",
                host_start .. " -> " .. db.actor:money())
        t.cmd("xrr_test_fail_send off")
        local peer_now = tonumber(ask("money"))
        t.check(peer_now == peer_start, "host fails: nothing reached the peer", tostring(peer_start) .. " -> " .. tostring(peer_now))

        -- peer fails
        mark = #log_lines(t)
        local reply = ask("fail_send " .. own)
        t.check(reply == "ok", "peer fails: the peer's side", reply)
        t.wait(3)
        lines = log_lines(t)
        t.check(count_after(lines, mark, "[xrRazom][money] received " .. AMOUNT .. " from ") == 0, "peer fails: nothing reached the host")
        t.check(db.actor:money() == host_start, "peer fails: the host's money unchanged", host_start .. " -> " .. db.actor:money())

        -- controls
        mark = #log_lines(t)
        sent = players:SendMoneyTransfer(netid, AMOUNT)
        t.check(sent == AMOUNT and db.actor:money() == host_start - AMOUNT, "control: the host paid once",
                string.format("sent=%s money %d -> %d", tostring(sent), host_start, db.actor:money()))
        reply = ask("expect " .. (peer_start + AMOUNT))
        t.check(reply == "ok", "control: the peer received it once", reply)
        reply = ask("send " .. own)
        t.check(reply == "ok", "control: the peer paid once", reply)
        local deadline = time_global() + 10000
        while db.actor:money() ~= host_start and time_global() < deadline do t.wait(0.5) end
        lines = log_lines(t)
        t.check(db.actor:money() == host_start, "control: the host got it back once", host_start .. " -> " .. db.actor:money())
        t.check(count_after(lines, mark, "[xrRazom][money] received " .. AMOUNT .. " from " .. netid) == 1,
                "control: the host received the peer's transfer once")
        t.check(count_after(lines, mark, NOTHING_DEDUCTED) == 0, "control: no failed send")
        ask("finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.cmd("xrr_test_fail_send off")
        t.defer(function() t.cmd("xrr_test_fail_send off") end)

        local function step(name)
            local verb, arg = name:match("^(%S+)%s*(.*)$")
            if verb == "ready" then
                local lines = log_lines(t)
                return count_after(lines, 0, "[xrRazom][credit] progress latch set (") > 0 and "ok" or "no progress latch line"
            end
            if verb == "money" then return tostring(settled_money(t)) end
            if verb == "expect" then
                local want = tonumber(arg)
                local deadline = time_global() + 10000
                while db.actor:money() ~= want and time_global() < deadline do t.wait(0.5) end
                local now = settled_money(t)
                return now == want and "ok" or (now .. ", want " .. want)
            end
            if verb == "fail_send" or verb == "send" then
                local target = arg ~= "" and arg or host_netid()
                local before = settled_money(t)
                local mark = #log_lines(t)
                if verb == "fail_send" then t.cmd("xrr_test_fail_send MONEY_XFER 1 0 any") end
                local sent = players:SendMoneyTransfer(target, AMOUNT)
                local after = db.actor:money()
                local lines = log_lines(t)
                t.cmd("xrr_test_fail_send off")
                local problems = {}
                local function expect(cond, what) if not cond then problems[#problems + 1] = what end end
                if verb == "fail_send" then
                    expect(sent == 0, "SendMoneyTransfer returned " .. tostring(sent))
                    expect(after == before, "money " .. before .. " -> " .. after)
                    expect(count_after(lines, mark, FORCED) == 1, "the send was not failed by the test")
                    expect(count_after(lines, mark, "[xrRazom][money] send of " .. AMOUNT .. " to " .. target .. " ", NOTHING_DEDUCTED) == 1,
                           "no 'nothing deducted' line")
                    expect(count_after(lines, mark, "[xrRazom][money] sent " .. AMOUNT .. " to ") == 0, "a sent line")
                else
                    expect(sent == AMOUNT, "SendMoneyTransfer returned " .. tostring(sent))
                    expect(after == before - AMOUNT, "money " .. before .. " -> " .. after)
                    expect(count_after(lines, mark, "[xrRazom][money] sent " .. AMOUNT .. " to " .. target .. " (via host)") == 1,
                           "no sent line")
                end
                return #problems == 0 and "ok" or table.concat(problems, "; ")
            end
            if verb == "finish" then return "ok" end
            return "unknown step " .. name
        end

        local last = 0
        while true do
            local seq, name
            t.wait_until(function()
                local seen, body = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) > last then seq, name = tonumber(seen), body end
                return seq ~= nil
            end, 120, "the host's next step")
            last = seq
            local answer = step(name)
            players:SetPeerVar(ACK, stamped(seq .. "|" .. answer))
            if name == "finish" then
                t.wait(3)
                return
            end
        end
    end,
}
