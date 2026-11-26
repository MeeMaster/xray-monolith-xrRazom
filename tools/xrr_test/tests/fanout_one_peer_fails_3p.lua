-- Host + two peers (-Peer -Peer2 peer2): a host fan-out one peer accepted counts as sent, so a
-- poller does not resend it while another peer's copy keeps failing.
--   control  each unarmed head-torch toggle, both ways, is one PLAYER_EQUIPPED on each peer
--   armed    host PLAYER_EQUIPPED to peer fails: peer2 gets a toggle once, peer never, and the
--            host logs one forced failure, since each resend would fail to peer again
--   after    with the hook off, the toggle back reaches both
local CTL  = "xrr_t_f3_ctl"    -- host -> peer: "<run>:<seq>|<step>"
local ACK  = "xrr_t_f3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_f3_role"   -- peer -> host: "<run>:<its -xrr_role>"

local STATS      = "[xrRazom][RPC-stats]"
local FAILED     = "[xrRazom][test] send of PLAYER_EQ failed by test"
local ARMED      = "[xrRazom][test] send failure on: "
local TORCH_SLOT = 10
local FAIL_COUNT = 1000   -- outlasts the armed window at four polls a second
local WATCH_SEC  = 3      -- twelve 250 ms polls of poll_equipped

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

local function first_index(lines, needle, from)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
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
        at = first_index(lines, STATS, after)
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

-- Peer steps: "mark" opens a count at a fresh stats line, "count" closes it at the next one.
local function peer_step(t, ctx, name)
    if name == "mark" then
        ctx.mark = fresh_stats_line(t, #log_lines(t), "a stats line to open the count")
        return "ok"
    end
    if name == "count" then
        local to, lines = fresh_stats_line(t, #log_lines(t), "a stats line to close the count")
        return tostring(arrived(lines, ctx.mark, to, "PLAYER_EQ"))
    end
    if name == "finish" then return "ok" end
    return "unknown step"
end

return {
    save         = "29",
    timeout      = 540,
    join_timeout = 600,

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
        t.log(string.format("roles: peer=%s (%s) peer2=%s (%s)", who.peer.nick, who.peer.netid,
                            who.peer2.nick, who.peer2.netid))
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs({ CTL, ACK, ROLE }) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)

        -- Runs `step` on both peers and returns their replies.
        local function ask_both(step)
            seq = seq + 1
            for _, role in ipairs({ "peer", "peer2" }) do
                players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step))
            end
            local replies = {}
            for _, role in ipairs({ "peer", "peer2" }) do
                t.wait_until(function()
                    local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                    if seen and tonumber(seen) == seq then replies[role] = text end
                    return replies[role] ~= nil
                end, 90, role .. "'s " .. step)
            end
            return replies
        end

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

        -- control, both ways: the armed round and the round after it each take one
        for _, want_on in ipairs({ not was_on, was_on }) do
            ask_both("mark")
            toggle(want_on)
            t.wait(WATCH_SEC)
            local control = ask_both("count")
            for _, role in ipairs({ "peer", "peer2" }) do
                t.check(tonumber(control[role]) == 1, string.format("control: one toggle %s is one PLAYER_EQUIPPED on %s",
                        want_on and "on" or "off", role), tostring(control[role]))
            end
        end

        -- armed
        ask_both("mark")
        local host_mark = #log_lines(t)
        t.cmd(string.format("xrr_test_fail_send PLAYER_EQUIPPED %d 0 %s", FAIL_COUNT, who.peer.netid))
        local lines = log_lines(t)
        local armed = first_index(lines, ARMED, host_mark)
        if not (armed and lines[armed]:find(", to peer " .. who.peer.netid, 1, true)) then
            t.fail("the send-failure hook did not arm for peer " .. who.peer.netid .. ": "
                   .. (armed and lines[armed] or "no arm line"))
        end
        toggle(not was_on)
        local failed
        eventually(t, function()
            lines = log_lines(t)
            failed = first_index(lines, FAILED, armed)
            return failed ~= nil
        end, 10)
        t.check(failed ~= nil and lines[failed]:find(" to peer " .. who.peer.netid, 1, true) ~= nil,
                "armed: the host's toggle to peer was failed by the test", failed and lines[failed] or "no failure line")
        t.wait(WATCH_SEC)
        lines = log_lines(t)
        local failures = 0
        for i = armed + 1, #lines do
            if lines[i]:find(FAILED, 1, true) then failures = failures + 1 end
        end
        local counts = ask_both("count")
        local to_peer, to_peer2 = tonumber(counts.peer), tonumber(counts.peer2)
        t.check(to_peer2 ~= nil and to_peer2 >= 1, "armed: peer2 received the toggle", tostring(counts.peer2))
        t.check(failures == 1, "armed: the host did not resend it once peer2 had taken it",
                failures .. " forced failure(s) over " .. WATCH_SEC .. " s of polls")
        t.check(to_peer2 == 1, "armed: peer2 received it once", tostring(counts.peer2))
        t.check(to_peer == 0, "armed: peer's copy was the one failed", tostring(counts.peer))

        -- after: a send still owed (a resending build) drains before the count opens.
        t.cmd("xrr_test_fail_send off")
        t.wait(1.5)
        ask_both("mark")
        toggle(was_on)
        t.wait(WATCH_SEC)
        local after = ask_both("count")
        for _, role in ipairs({ "peer", "peer2" }) do
            t.check((tonumber(after[role]) or 0) >= 1, "after off: the next toggle reaches " .. role,
                    tostring(after[role]))
        end

        ask_both("finish")
    end,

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
