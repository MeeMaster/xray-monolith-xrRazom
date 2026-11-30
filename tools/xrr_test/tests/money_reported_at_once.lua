-- Host + peer: a peer reports its money right behind a transfer, not at the next poll, so a link lost
-- there cannot restore what it paid. xrr_test_fail_send stands for the lost link: it fails every later
-- PEER_PROGRESS from the moment the transfer call returns, so only a report made inside it arrives.
--   send    peer -> host: the host's record holds the peer's reduced money
--   refund  peer -> a netid nobody has: the hook arms in OnMoneyRefunded, and the record is back
-- The host is the judge, from its "[progress] record" lines. A received transfer is not covered: its
-- report follows OnMoneyReceived, so nothing can be armed between the two.
local CTL  = "xrr_t_mro_ctl"   -- host -> peer: "<run>:<seq>|<step>"
local ACK  = "xrr_t_mro_ack"   -- peer -> host: "<run>:<seq>|<reply>"
local KEYS = { CTL, ACK }
local AMOUNT = 250
local NOBODY = "76561190000000001"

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
local function count_after(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then count = count + 1 end
    end
    return count
end

local function recorded_money(lines, netid)
    for i = #lines, 1, -1 do
        local money = lines[i]:match("%[xrRazom%]%[progress%] record peer=" .. netid .. " money=(%d+)")
        if money then return tonumber(money), i end
    end
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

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
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function()
            nick, netid = peer_slot()
            return nick and nick ~= "" and netid ~= ""
        end, 90, "the peer in the roster")
        t.defer(function() for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end end)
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

        -- A report moves the record off whatever the join left, so both ends start from a known line.
        local start = tonumber(ask("money"))
        if not start or start < AMOUNT then t.fail("the peer needs " .. AMOUNT .. ", has " .. tostring(start)) end

        local mark = #log_lines(t)
        local reply = ask("send " .. own)
        t.check(reply == "ok", "send: the peer's side", reply)
        local lines = log_lines(t)
        local record, at = recorded_money(lines, netid)
        t.check(record == start - AMOUNT and at > mark, "send: the record holds the paid-down money with every later report failed",
                string.format("record %s, want %d", tostring(record), start - AMOUNT))
        t.check(count_after(lines, mark, "[xrRazom][money] received " .. AMOUNT .. " from " .. netid) == 1, "send: the host got the transfer")

        start = start - AMOUNT
        mark = #log_lines(t)
        reply = ask("refund " .. NOBODY)
        t.check(reply == "ok", "refund: the peer's side", reply)
        lines = log_lines(t)
        record, at = recorded_money(lines, netid)
        t.check(record == start and at > mark, "refund: the record is back with every later report failed",
                string.format("record %s, want %d", tostring(record), start))
        t.check(count_after(lines, mark, "refunded " .. AMOUNT .. " to " .. netid) == 1, "refund: the host refunded it")

        -- Give the peer its money back, with nothing armed.
        players:SendMoneyTransfer(netid, AMOUNT)
        reply = ask("expect " .. (start + AMOUNT))
        t.check(reply == "ok", "control: the peer received the repayment", reply)
        ask("finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local ARM = "xrr_test_fail_send PEER_PROG 1000 0 any"
        local on_refunded = _G.OnMoneyRefunded
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            _G.OnMoneyRefunded = on_refunded
        end)

        local function step(name)
            local verb, arg = name:match("^(%S+)%s*(.*)$")
            if verb == "money" then
                t.cmd("xrr_test_fail_send off")
                return tostring(settled_money(t))
            end
            if verb == "send" then
                local before = settled_money(t)
                local sent = players:SendMoneyTransfer(arg, AMOUNT)
                t.cmd(ARM)
                t.wait(4)
                t.cmd("xrr_test_fail_send off")
                if sent ~= AMOUNT then return "SendMoneyTransfer returned " .. tostring(sent) end
                return db.actor:money() == before - AMOUNT and "ok" or "money " .. before .. " -> " .. db.actor:money()
            end
            if verb == "refund" then
                local before, refunded = settled_money(t), false
                _G.OnMoneyRefunded = function(...)
                    t.cmd(ARM)
                    refunded = true
                    return on_refunded(...)
                end
                local sent = players:SendMoneyTransfer(arg, AMOUNT)
                t.wait(5)
                t.cmd("xrr_test_fail_send off")
                _G.OnMoneyRefunded = on_refunded
                if sent ~= AMOUNT or not refunded then return string.format("sent %s, refunded %s", tostring(sent), tostring(refunded)) end
                return db.actor:money() == before and "ok" or "money " .. before .. " -> " .. db.actor:money()
            end
            if verb == "expect" then
                local want = tonumber(arg)
                local deadline = time_global() + 10000
                while db.actor:money() ~= want and time_global() < deadline do t.wait(0.5) end
                return db.actor:money() == want and "ok" or (db.actor:money() .. ", want " .. want)
            end
            return verb == "finish" and "ok" or ("unknown step " .. name)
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
            players:SetPeerVar(ACK, stamped(seq .. "|" .. step(name)))
            if name == "finish" then
                t.wait(3)
                return
            end
        end
    end,
}
