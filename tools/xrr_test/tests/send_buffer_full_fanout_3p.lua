-- Host + two peers (-Peer -Peer2 peer2): a fan-out whose copy to one peer is refused with a full
-- send buffer (25) closes only that peer. A head-torch toggle's PLAYER_EQUIPPED is forced to 25
-- for peer, armed for two failures: peer is closed once and rejoins, peer2 gets the toggle and
-- stays, and a second toggle reaches peer2 with no failed send and leaves the second failure unused.
local CTL  = "xrr_t_sbf3_ctl"    -- host -> peer: "<run>:<seq>|<step>"
local ACK  = "xrr_t_sbf3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_sbf3_role"   -- peer -> host: "<run>:<its -xrr_role>"

local REASON       = "ui_xrr_connection_lost"
local STATS        = "[xrRazom][RPC-stats]"
local ARMED        = "[xrRazom][test] send failure on: "
local FORCED       = "[xrRazom][test] send of PLAYER_EQ failed by test"
local SEND_FAILED  = "[xrRazom][RPC] RELIABLE SEND FAILED "
local RELAY_FAILED = "[xrRazom][RPC] RELIABLE RELAY FAILED "
local EQ_REFUSED   = "[xrRazom][RPC] RELIABLE SEND FAILED PLAYER_EQ ("
local BUFFER_FULL  = "send buffer full"
local CLOSING      = "closing the connection"
local DISCONNECTED = "[xrRazom] Disconnected from host: "
local SESSION_LOST = "running end_session on main thread (reason: " .. REASON .. ")"
local LEFT         = "[xrRazom] Peer disconnected: netid="
local MARK         = "send_buffer_full_fanout_3p: armed round next"
local TORCH_SLOT   = 10
local WATCH_SEC    = 3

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

local function count_between(lines, from, to, ...)
    local needles, count = { ... }, 0
    for i = (from or 0) + 1, math.min(to or #lines, #lines) do
        if has_all(lines[i], needles) then count = count + 1 end
    end
    return count
end

local function eventually(t, pred, sec)
    for _ = 1, sec * 2 do
        if pred() then return true end
        t.wait(0.5)
    end
    return pred()
end

-- The first stats line after `after`: everything counted in later lines arrived after it.
local function fresh_stats_line(t, after, what)
    local lines, at
    t.wait_until(function()
        lines = log_lines(t)
        at = first_after(lines, after, STATS)
        return at ~= nil
    end, 30, what)
    return at, lines
end

-- Arrivals of `name` in the inbound stats lines of (from, to]; ",dN" takes out the
-- recounts of a budget-deferred message.
local function arrived(lines, from, to, name)
    local sum = 0
    for i = from + 1, to do
        local body = lines[i]:find(STATS, 1, true) and lines[i]:match("| (.*)$")
        if body then
            for entry, count, inner in body:gmatch("([%w_]+):(%d+)%(([^%)]*)%)") do
                if entry == name then sum = sum + tonumber(count) - tonumber(inner:match(",d(%d+)") or 0) end
            end
        end
    end
    return sum
end

local function rpc_stats_now()
    local ok, value = pcall(function() return get_console():get_integer("xrr_rpc_stats") end)
    return ok and tonumber(value) or 0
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

-- Problems with this peer's own log since the armed round's marker; `closed` says which side it was.
local function judge_own_log(lines, closed)
    local mark = last_index(lines, MARK)
    if not mark then return { "no marker in this log" } end
    local problems = {}
    local dropped = first_after(lines, mark, DISCONNECTED .. REASON)
    local lost = first_after(lines, mark, SESSION_LOST)
    if closed then
        if not dropped then problems[#problems + 1] = "no 'Disconnected from host: " .. REASON .. "'" end
        if not lost then problems[#problems + 1] = "no session-lost line with " .. REASON end
        if dropped and lost and lost < dropped then problems[#problems + 1] = "the session ended before the host's close" end
    else
        if first_after(lines, mark, DISCONNECTED) then problems[#problems + 1] = "disconnected from the host" end
        if first_after(lines, mark, "running end_session on main thread") then problems[#problems + 1] = "the session ended" end
        if not XrrNet():IsConnected() then problems[#problems + 1] = "no link to the host" end
    end
    return problems
end

local function peer_step(t, ctx, name)
    if name == "mark_armed" or name == "mark" then
        if name == "mark_armed" then t.log(MARK .. " (run " .. RUN .. ")") end
        ctx.mark = fresh_stats_line(t, #log_lines(t), "a stats line to open the count")
        return "ok"
    end
    if name == "count" then
        local to, lines = fresh_stats_line(t, #log_lines(t), "a stats line to close the count")
        return tostring(arrived(lines, ctx.mark, to, "PLAYER_EQ"))
    end
    if name == "intact" or name == "rejoined" then
        local problems = judge_own_log(log_lines(t), name == "rejoined")
        local label = name == "rejoined" and "closed by the host with " .. REASON or "untouched by the other peer's close"
        t.check(#problems == 0, label, table.concat(problems, "; "))
        return #problems == 0 and "ok" or table.concat(problems, "; ")
    end
    if name == "finish" then return "ok" end
    return "unknown step " .. name
end

return {
    save         = "29",
    timeout      = 720,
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
                if role == "peer" or role == "peer2" then
                    who[role] = { nick = nick, netid = players:GetPeerNetidAt(i) }
                end
            end
            return who.peer ~= nil and who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.wait_until(function() return avatar_of(who.peer.nick) and avatar_of(who.peer2.nick) end, 90,
                     "both peers' avatars")
        local closed, kept = who.peer, who.peer2
        t.log(string.format("roles: closed peer=%s (%s), kept peer2=%s (%s)", closed.nick, closed.netid,
                            kept.nick, kept.netid))
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs({ CTL, ACK, ROLE }) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)

        local function post(roles, step)
            seq = seq + 1
            for _, role in ipairs(roles) do players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step)) end
            return seq
        end
        local function replies(roles, at, step, sec)
            local out = {}
            for _, role in ipairs(roles) do
                t.wait_until(function()
                    local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                    if seen and tonumber(seen) == at then out[role] = text end
                    return out[role] ~= nil
                end, sec or 90, role .. "'s " .. step)
            end
            return out
        end
        local function ask(roles, step, sec) return replies(roles, post(roles, step), step, sec) end

        -- item_device's binder owns the torch and reverts a raw enable_torch, so the toggle
        -- goes through its own switch, as the player's key does.
        local torch = db.actor:item_in_slot(TORCH_SLOT)
        if not torch then t.fail("no head torch in the host's torch slot") end
        local was_on = torch:torch_enabled()
        t.defer(function()
            if (item_device.is_torch_active() == torch:id()) ~= was_on then item_device.toggle_torch() end
        end)
        local function toggle(want_on)
            item_device.toggle_torch()
            if not eventually(t, function() return torch:torch_enabled() == want_on end, 3) then
                t.fail(string.format("item_device did not switch %s (condition %.3f)", torch:section(), torch:condition()))
            end
        end

        -- first fan-out: peer's copy refused with 25
        ask({ "peer", "peer2" }, "mark_armed")
        local host_mark = #log_lines(t)
        t.cmd("xrr_test_fail_send PLAYER_EQUIPPED 2 0 " .. closed.netid .. " 25")
        local lines = log_lines(t)
        local armed = first_after(lines, host_mark, ARMED, ", to peer " .. closed.netid, ", reported as res=25")
        if not armed then
            t.fail("the send-failure hook did not arm for peer " .. closed.netid .. " with res=25: "
                   .. (lines[first_after(lines, host_mark, ARMED) or 0] or "no arm line"))
        end
        toggle(not was_on)
        local close_needle = "[xrRazom][net] peer " .. closed.netid .. ": PLAYER_EQ refused, "
        local close_at, left_at
        eventually(t, function()
            lines = log_lines(t)
            close_at = first_after(lines, armed, close_needle, BUFFER_FULL, CLOSING)
            left_at = close_at and first_after(lines, close_at, LEFT .. closed.netid)
            return left_at ~= nil
        end, 30)
        t.check(close_at ~= nil, "first fan-out: peer was closed", "no close line for " .. closed.netid)
        t.check(left_at ~= nil, "first fan-out: peer's disconnect was processed")
        -- Before anything else: a fast rejoin must not read the mark step again.
        local rejoined_seq = post({ "peer" }, "rejoined")

        local first = replies({ "peer2" }, post({ "peer2" }, "count"), "count").peer2
        t.check(tonumber(first) == 1, "first fan-out: peer2 received the toggle once", tostring(first))

        -- second fan-out, with peer gone: one forced failure is still armed for it
        replies({ "peer2" }, post({ "peer2" }, "mark"), "mark")
        local second_mark = #log_lines(t)
        toggle(was_on)
        t.wait(WATCH_SEC)
        -- The unused failure stays tied to the old handle; off before a rejoin could reuse it.
        t.cmd("xrr_test_fail_send off")
        local second = replies({ "peer2" }, post({ "peer2" }, "count"), "count").peer2
        t.check((tonumber(second) or 0) >= 1, "second fan-out: peer2 received the toggle", tostring(second))
        lines = log_lines(t)
        local failed_after = count_between(lines, second_mark, #lines, SEND_FAILED)
                           + count_between(lines, second_mark, #lines, RELAY_FAILED)
        t.check(failed_after == 0, "second fan-out: no failed send", failed_after .. " line(s)")
        local forced = count_between(lines, host_mark, #lines, FORCED)
        t.check(forced == 1, "second fan-out: the closed peer was not sent to again", forced .. " forced failure(s) of 2 armed")
        local refused = count_between(lines, host_mark, #lines, EQ_REFUSED, "res=25")
        t.check(refused == 1, "one res=25 refusal", refused .. " line(s)")
        local closes = count_between(lines, host_mark, #lines, BUFFER_FULL, CLOSING)
        t.check(closes == 1, "one buffer-full close", closes .. " close line(s)")
        t.check(first_after(lines, host_mark, LEFT .. kept.netid) == nil and avatar_of(kept.nick) ~= nil,
                "peer2 stayed in the session")
        local intact = replies({ "peer2" }, post({ "peer2" }, "intact"), "intact").peer2
        t.check(intact == "ok", "peer2's log shows no loss", intact)

        t.wait_until(function() return avatar_of(closed.nick) ~= nil end, 240, "peer to rejoin")
        local verdict = replies({ "peer" }, rejoined_seq, "rejoined", 180).peer
        t.check(verdict == "ok", "peer's session ended with " .. REASON, verdict)

        ask({ "peer", "peer2" }, "finish")
    end,

    -- peer is rejoined by the runner after its close and re-enters here, taking its newest step.
    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local stats_were = rpc_stats_now()
        t.cmd("xrr_rpc_stats 1")
        t.defer(function() t.cmd("xrr_rpc_stats " .. stats_were) end)
        players:SetPeerVar(ROLE, stamped(me))

        local ctx, last = {}, 0
        while true do
            local seq, name
            t.wait_until(function()
                local seen, step = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) > last then seq, name = tonumber(seen), step end
                return seq ~= nil
            end, 300, "the host's next step")
            last = seq
            players:SetPeerVar(ACK, stamped(seq .. "|" .. peer_step(t, ctx, name)))
            if name == "finish" then
                t.wait(6)
                return
            end
        end
    end,
}
