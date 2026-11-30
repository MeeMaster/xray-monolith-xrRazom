-- Host + peer: a reliable send refused with a full send buffer (result 25) ends the link once;
-- 3, 8 and the legacy hook form leave it up. Every case forces PEER_VAR through
-- xrr_test_fail_send: its sends leave synchronously, so two can hit one connection in one tick.
--   controls   host, legacy / 3 / 8: no close, the peer still answers
--   host side  host, two 25s: one close, the peer's session ends with the reason, it rejoins live
--   peer side  peer, two 25s: it ends its own session once with a lingering close, so the var it
--              set just before still reaches the host; the host sees it leave, it rejoins
local CTL    = "xrr_t_sbf_ctl"      -- host -> peer: "<run>:<seq>|<step>"
local ACK    = "xrr_t_sbf_ack"      -- peer -> host: "<run>:<seq>|<reply>"
local PROBE  = "xrr_t_sbf_probe"    -- the key the forced sends carry, both ways
local BEFORE = "xrr_t_sbf_before"   -- peer -> host: set right before its refused send

local REASON       = "ui_xrr_connection_lost"
local ARMED        = "[xrRazom][test] send failure on: "
local FORCED       = "[xrRazom][test] send of PEER_VAR failed by test"
local SEND_FAILED  = "[xrRazom][RPC] RELIABLE SEND FAILED "
local RELAY_FAILED = "[xrRazom][RPC] RELIABLE RELAY FAILED "
local VAR_REFUSED  = "[xrRazom][RPC] RELIABLE SEND FAILED PEER_VAR ("
local BUFFER_FULL  = "send buffer full"
local CLOSING      = "closing the connection"
local ENDING       = "ending the session"
local DISCONNECTED = "[xrRazom] Disconnected from host: "
local SESSION_LOST = "running end_session on main thread (reason: " .. REASON .. ")"
local LEFT         = "[xrRazom] Peer disconnected: netid="
local ACCEPTED     = "[xrRazom] HELLO accepted: peer_id="
local PEER_CLOSED  = "end_reason=1000 end_dbg='send buffer full'"
local HOST_MARK    = "send_buffer_full: host-side close next"
local PEER_MARK    = "send_buffer_full: peer-side close next"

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

-- flush() only asks the logger thread; the wait lets it write before the read. The
-- file is named for the Windows user at startup; user_name() can change later.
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

local function has_all(line, needles)
    for _, needle in ipairs(needles) do
        if not line:find(needle, 1, true) then return false end
    end
    return true
end

local function first_after(lines, from, ...)
    local needles = { ... }
    for i = (from or 0) + 1, #lines do
        if has_all(lines[i], needles) then return i end
    end
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- Lines in (from, to] holding every needle.
local function count_between(lines, from, to, ...)
    local needles, count = { ... }, 0
    for i = (from or 0) + 1, math.min(to or #lines, #lines) do
        if has_all(lines[i], needles) then count = count + 1 end
    end
    return count
end

local function failed_sends(lines, from, to)
    return count_between(lines, from, to, SEND_FAILED) + count_between(lines, from, to, RELAY_FAILED)
end

-- res=25 lines in (from, to] beyond the ones the hook forced there.
local function unforced_refusals(lines, from, to)
    return count_between(lines, from, to, SEND_FAILED, "res=25") + count_between(lines, from, to, RELAY_FAILED, "res=25")
         - count_between(lines, from, to, "[xrRazom][test] send of ", "failed by test")
end

-- A bounded wait that reports instead of failing the test, so the later cases still run.
local function eventually(t, pred, sec)
    for _ = 1, sec * 2 do
        if pred() then return true end
        t.wait(0.5)
    end
    return pred()
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

-- Peer, after the rejoin: the host closed it with REASON, and it did not end the session itself.
local function judge_host_close(lines)
    local mark = last_index(lines, HOST_MARK)
    if not mark then return { "no host-side marker in this log" } end
    local problems = {}
    local closed = first_after(lines, mark, DISCONNECTED .. REASON)
    local lost = first_after(lines, mark, SESSION_LOST)
    if not closed then problems[#problems + 1] = "no 'Disconnected from host: " .. REASON .. "'" end
    if not lost then problems[#problems + 1] = "no session-lost line with " .. REASON end
    if closed and lost and lost < closed then problems[#problems + 1] = "the session ended before the host's close" end
    if lost and count_between(lines, mark, lost, BUFFER_FULL, ENDING) > 0 then
        problems[#problems + 1] = "the peer ended the session itself"
    end
    return problems
end

-- Peer, after the rejoin: one forced 25 on its own push ended its session once; the second
-- push found no link and never reached the hook.
local function judge_peer_close(lines)
    local mark = last_index(lines, PEER_MARK)
    if not mark then return { "no peer-side marker in this log" } end
    local own = XrrNet():GetMySNETID()
    local problems = {}
    local function expect(cond, what) if not cond then problems[#problems + 1] = what end end
    local lost = first_after(lines, mark, SESSION_LOST)
    expect(lost ~= nil, "no session-lost line with " .. REASON)
    local to = lost or #lines
    expect(first_after(lines, mark, ARMED, "of PEER_VAR", "reported as res=25") ~= nil, "the hook did not arm with res=25")
    local forced = count_between(lines, mark, to, FORCED)
    expect(forced == 1, forced .. " forced failure(s), want 1")
    local refused = count_between(lines, mark, to, VAR_REFUSED, "res=25")
    expect(refused == 1, refused .. " res=25 line(s), want 1")
    local ending = count_between(lines, mark, to, "[xrRazom][net] peer " .. own .. ": PEER_VAR to host refused, ", BUFFER_FULL, ENDING)
    expect(ending == 1, ending .. " 'ending the session' line(s) for " .. own .. ", want 1")
    expect(count_between(lines, mark, to, DISCONNECTED) == 0, "a 'Disconnected from host' line: the host closed it")
    return problems
end

return {
    save         = "29",
    timeout      = 900,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        -- Kept while the peer is away, so the defer still clears its vars.
        local function peer_here()
            local slot_nick, slot_netid, slot_avatar = peer_slot()
            if not (slot_nick and slot_nick ~= "" and slot_netid ~= "" and level.object_by_id(slot_avatar)) then return false end
            nick, netid, avatar = slot_nick, slot_netid, slot_avatar
            return true
        end
        t.wait_until(peer_here, 90, "the peer's avatar")
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            for _, key in ipairs({ CTL, ACK, PROBE, BEFORE }) do players:SetPeerVarOf(nick, key, "") end
        end)

        local seq = 0
        local function post(step)
            seq = seq + 1
            players:SetPeerVarOf(nick, CTL, stamped(seq .. "|" .. step))
            return seq
        end
        local function reply(at, sec, what)
            local text
            t.wait_until(function()
                local seen, body = (unstamp(players:GetPeerVarOf(nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == at then text = body end
                return text ~= nil
            end, sec, what)
            return text
        end
        local function ask(step, sec) return reply(post(step), sec or 60, "the peer's " .. step) end

        -- controls: the forced push is lost, the link stays
        local function control(label, args, result)
            local mark = #log_lines(t)
            t.cmd("xrr_test_fail_send PEER_VAR " .. args)
            players:SetPeerVarOf(nick, PROBE, label)
            local lines = log_lines(t)
            local armed = first_after(lines, mark, ARMED, "of PEER_VAR")
            local reported = armed and lines[armed]:find("reported as res=", 1, true) ~= nil
            t.check(armed ~= nil and reported == (result ~= nil)
                    and (not result or lines[armed]:find("reported as res=" .. result, 1, true) ~= nil),
                    label .. ": the hook armed", armed and lines[armed] or "no arm line")
            t.check(first_after(lines, mark, FORCED) ~= nil, label .. ": the push was failed by the test")
            local refused = first_after(lines, mark, VAR_REFUSED)
            if result then
                t.check(refused ~= nil and lines[refused]:find("res=" .. result, 1, true) ~= nil,
                        label .. ": the forced result went through the send path", refused and lines[refused] or "no line")
            else
                t.check(refused == nil, label .. ": nothing reached the network library", refused and lines[refused])
            end
            t.wait(3)
            local answer = ask("ping", 30)
            lines = log_lines(t)
            t.check(count_between(lines, mark, #lines, BUFFER_FULL) == 0, label .. ": no buffer-full close")
            t.check(first_after(lines, mark, LEFT .. netid) == nil, label .. ": the peer was not disconnected")
            t.check(answer == "ok" and players:GetPeerCount() >= 1, label .. ": the peer still answers",
                    tostring(answer) .. ", " .. players:GetPeerCount() .. " peer(s)")
        end
        control("legacy", "1")
        control("res 3", "1 0 any 3", 3)
        control("res 8", "1 0 any 8", 8)

        -- host side
        ask("host_mark", 30)
        local mark = #log_lines(t)
        t.cmd("xrr_test_fail_send PEER_VAR 2 0 any 25")
        players:SetPeerVarOf(nick, PROBE, "first")
        players:SetPeerVarOf(nick, PROBE, "second")
        t.wait_until(function() return players:GetPeerCount() == 0 end, 30, "the host to drop the peer")
        -- Before anything else: a fast rejoin must not read the mark step again.
        local host_check = post("host_check")
        local lines = log_lines(t)
        t.check(first_after(lines, mark, ARMED, "of PEER_VAR", "reported as res=25") ~= nil, "host side: the hook armed with res=25")
        local forced = count_between(lines, mark, #lines, FORCED)
        t.check(forced == 2, "host side: both pushes were failed by the test", forced .. " forced")
        local first_refused = first_after(lines, mark, VAR_REFUSED, "res=25")
        local second_refused = first_refused and first_after(lines, first_refused, VAR_REFUSED, "res=25")
        t.check(second_refused ~= nil, "host side: both pushes logged res=25")
        local close = "[xrRazom][net] peer " .. netid .. ": PEER_VAR refused, "
        local closed = first_after(lines, mark, close, BUFFER_FULL, CLOSING)
        t.check(closed ~= nil and first_refused ~= nil and closed > first_refused
                and (not second_refused or closed < second_refused),
                "host side: the first refusal closed the peer", closed and lines[closed] or "no close line")
        local left = closed and first_after(lines, closed, LEFT .. netid)
        t.check(left ~= nil, "host side: the peer's disconnect was processed")
        -- Until the drain the peer stays listed, so each send to it meets the closed handle
        -- (res=8); the drain is the bound, and only the hook's own second 25 may follow the close.
        if closed and left then
            local before_drain = failed_sends(lines, closed, left)
            t.log("send_buffer_full: failed sends between the close and the disconnect drain: " .. before_drain)
            local unforced = unforced_refusals(lines, closed, left)
            t.check(unforced == 0, "host side: no real res=25 after the close", unforced .. " line(s)")
        end

        t.wait_until(peer_here, 240, "the peer to rejoin")
        local verdict = reply(host_check, 180, "the peer's host-side verdict")
        t.check(verdict == "ok", "host side: the peer's session ended with " .. REASON, verdict)
        local live = left and eventually(t, function()
            lines = log_lines(t)
            return first_after(lines, left, "HOST: peer " .. netid .. " is live") ~= nil
        end, 60)
        t.check(live, "host side: the rejoined peer went live")
        if left then
            local accepted = first_after(lines, left, ACCEPTED) or #lines
            local after_drain = failed_sends(lines, left, accepted)
            t.check(after_drain == 0, "host side: no failed send after the disconnect drained",
                    after_drain .. " line(s) before the rejoin's HELLO")
        end
        local closes = count_between(lines, mark, #lines, BUFFER_FULL, CLOSING)
        t.check(closes == 1, "host side: one buffer-full close in all", closes .. " close line(s)")
        t.check(ask("ping", 30) == "ok", "host side: the rejoined peer answers")

        -- peer side
        local own = ask("peer_mark", 30)
        t.check(own == netid, "peer side: the peer's own netid is the host's", tostring(own) .. " vs " .. netid)
        mark = #log_lines(t)
        post("peer_go")
        t.wait_until(function() return players:GetPeerCount() == 0 end, 60, "the peer to end its session")
        local peer_check = post("peer_check")
        lines = log_lines(t)
        local ended = first_after(lines, mark, PEER_CLOSED)
        t.check(ended ~= nil, "peer side: the host saw the peer's own close", "no " .. PEER_CLOSED)
        t.check(ended ~= nil and first_after(lines, ended, LEFT .. netid) ~= nil, "peer side: then the peer's disconnect")
        t.check(count_between(lines, mark, #lines, BUFFER_FULL, CLOSING) == 0, "peer side: the host closed nothing itself")
        local sent_before = stamped(own)
        t.check(eventually(t, function() return players:GetPeerVarOf(nick, BEFORE) == sent_before end, 10),
                "peer side: the var set just before the refusal reached the host",
                "'" .. players:GetPeerVarOf(nick, BEFORE) .. "'")

        t.wait_until(peer_here, 240, "the peer to rejoin")
        verdict = reply(peer_check, 180, "the peer's peer-side verdict")
        t.check(verdict == "ok", "peer side: the peer ended its own session once", verdict)
        t.check(ask("ping", 30) == "ok", "peer side: the rejoined peer answers")

        ask("finish", 30)
    end,

    peer = function(t)
        local players = XrrPlayers()
        -- The entry before a loss never runs its defer, so a leftover arm is cleared here too.
        t.cmd("xrr_test_fail_send off")
        t.defer(function() t.cmd("xrr_test_fail_send off") end)

        local function verdict(label, problems)
            t.check(#problems == 0, label, table.concat(problems, "; "))
            return #problems == 0 and "ok" or table.concat(problems, "; ")
        end

        -- nil: no reply, the session is about to end.
        local function step(name)
            if name == "ping" then return "ok" end
            if name == "host_mark" or name == "peer_mark" then
                XrrNet():ClearPendingError()
                t.log((name == "host_mark" and HOST_MARK or PEER_MARK) .. " (run " .. RUN .. ")")
                return name == "host_mark" and "ok" or XrrNet():GetMySNETID()
            end
            if name == "host_check" then
                t.log("send_buffer_full: pending error after the rejoin: '" .. XrrNet():PendingError() .. "'")
                return verdict("host side: closed by the host with " .. REASON, judge_host_close(log_lines(t)))
            end
            if name == "peer_go" then
                players:SetPeerVar(BEFORE, stamped(XrrNet():GetMySNETID()))
                t.cmd("xrr_test_fail_send PEER_VAR 2 0 any 25")
                players:SetPeerVar(PROBE, "first")
                players:SetPeerVar(PROBE, "second")
                return nil
            end
            if name == "peer_check" then
                return verdict("peer side: ended its own session once", judge_peer_close(log_lines(t)))
            end
            if name == "finish" then
                players:SetPeerVar(PROBE, "")
                players:SetPeerVar(BEFORE, "")
                return "ok"
            end
            return "unknown step " .. name
        end

        -- Each loss rebuilds this VM, which re-enters here and takes the host's newest step.
        local last = 0
        while true do
            local seq, name
            t.wait_until(function()
                local seen, body = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) > last then seq, name = tonumber(seen), body end
                return seq ~= nil
            end, 300, "the host's next step")
            last = seq
            local answer = step(name)
            if answer then players:SetPeerVar(ACK, stamped(seq .. "|" .. answer)) end
            if name == "finish" then
                t.wait(3)
                return
            end
        end
    end,
}
