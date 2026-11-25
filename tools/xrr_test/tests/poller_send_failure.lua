-- Host + peer: a poller whose reliable send failed re-reports on its next poll. Each case
-- forces one failure with xrr_test_fail_send, makes one change, sees the forced-failure line
-- and then the change arriving on the other side.
--   pstor     peer PEER_PSTOR delta: the host logs a "stored" line for the written keys
--   progress  peer PEER_PROGRESS: the host's avatar takes the peer's new rank (money rides the
--             same message, but the host keeps it only in PeerDb, which Lua cannot read)
--   equip     host PLAYER_EQUIPPED: a head-torch toggle arrives in the peer's [RPC-stats]; an
--             unarmed toggle first proves one toggle is one send
local GO   = "xrr_t_psf_go"     -- host -> peer: the step to run
local DONE = "xrr_t_psf_done"   -- peer -> host: "<step>:<result>"
local FAILED    = "[xrRazom][test] send of %s failed by test"
local STATS     = "[xrRazom][RPC-stats]"
local STORED    = "%[xrRazom%]%[PeerPstor%] .+: stored (%d+) keys"
local PSTOR_KEYS, PSTOR_TRIES = 7, 3
local RANK_GAIN   = 23
local TORCH_SLOT  = 10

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

-- The index of the forced-failure line for `name` after `from`, waited for up to `sec`.
local function failure_line(t, name, from, sec)
    local needle = FAILED:format(name)
    for _ = 1, sec do
        local lines = log_lines(t)
        local at = first_index(lines, needle, from)
        if at then return at, lines end
    end
end

-- A bounded wait that reports instead of failing the test, so the later cases still run.
local function eventually(t, pred, sec)
    for _ = 1, sec * 2 do
        if pred() then return true end
        t.wait(0.5)
    end
    return pred()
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

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

local function pstor_key(i) return string.format("xrr_t_psf_%d", i) end

return {
    save    = "29",
    timeout = 360,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 90, "the peer's avatar")
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            players:SetPeerVarOf(nick, GO, "")
            players:SetPeerVarOf(nick, DONE, "")
        end)

        local function ask(step, sec)
            players:SetPeerVarOf(nick, GO, step)
            local result
            t.wait_until(function()
                result = players:GetPeerVarOf(nick, DONE):match("^" .. step:gsub("%p", "%%%0") .. ":(.*)$")
                return result ~= nil
            end, sec or 60, "the peer's " .. step)
            return result
        end

        -- pstor: every try but the failed one was delivered, so a re-report makes it one line per try.
        local mark = #log_lines(t)
        local tries = tonumber(ask("pstor", 30 * PSTOR_TRIES))
        t.check(tries ~= nil, "pstor: the peer's forced failure hit its pstor delta", tostring(tries))
        if tries then
            local stored = 0
            eventually(t, function()
                local lines = log_lines(t)
                stored = 0
                for i = mark + 1, #lines do
                    local keys = tonumber(lines[i]:match(STORED))
                    if keys and keys >= PSTOR_KEYS then stored = stored + 1 end
                end
                return stored >= tries
            end, 30)
            t.check(stored >= tries, "pstor: the failed delta reached the host on a later report",
                    string.format("%d stored line(s) of %d+ keys for %d tries", stored, PSTOR_KEYS, tries))
        end

        -- progress
        local want = tonumber(ask("progress", 30))
        t.check(want ~= nil, "progress: the peer's forced failure hit its progress report", tostring(want))
        if want then
            local av = level.object_by_id(avatar)
            t.check(eventually(t, function() return av:character_rank() == want end, 20),
                    "progress: the failed rank reached the host's avatar on a later poll",
                    string.format("avatar=%d peer=%d", av:character_rank(), want))
        end

        -- equip: item_device's binder owns the torch and reverts a raw enable_torch, so
        -- the toggle goes through its own switch, as the player's key does.
        local torch = db.actor:item_in_slot(TORCH_SLOT)
        if not torch then t.fail("no head torch in the host's torch slot") end
        local was_on = torch:torch_enabled()
        t.defer(function()
            if (item_device.is_torch_active() == torch:id()) ~= was_on then item_device.toggle_torch() end
        end)

        ask("eq_mark_1")
        item_device.toggle_torch()
        if not eventually(t, function() return torch:torch_enabled() ~= was_on end, 3) then
            t.fail(string.format("item_device did not switch %s (condition %.3f)", torch:section(), torch:condition()))
        end
        t.wait(3)
        local unarmed = tonumber(ask("eq_count_1", 45))
        t.check(unarmed == 1, "equip: one torch toggle is one PLAYER_EQUIPPED", tostring(unarmed))

        ask("eq_mark_2")
        local host_mark = #log_lines(t)
        t.cmd("xrr_test_fail_send PLAYER_EQUIPPED 1")
        item_device.toggle_torch()
        local failed = failure_line(t, "PLAYER_EQ", host_mark, 10)
        t.check(failed ~= nil, "equip: the toggle's send was failed by the test")
        t.wait(3)
        local armed = tonumber(ask("eq_count_2", 45))
        t.check(armed ~= nil and armed >= 1, "equip: the failed toggle reached the peer on a later poll",
                tostring(armed) .. " arrival(s)")

        ask("end", 30)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local pst = xrr_get_actor_pstor()
        if not pst then t.fail("no actor pstor") end
        local rank_owed = 0
        local read_ok, stats_value = pcall(function() return get_console():get_integer("xrr_rpc_stats") end)
        local stats_were = read_ok and tonumber(stats_value) or 0
        local function restore()
            t.cmd("xrr_test_fail_send off")
            for i = 1, PSTOR_KEYS do pst[pstor_key(i)] = nil end
            if rank_owed ~= 0 then db.actor:change_character_rank(-rank_owed) rank_owed = 0 end
        end
        t.defer(function()
            restore()
            t.cmd("xrr_rpc_stats " .. stats_were)
        end)
        t.cmd("xrr_rpc_stats 1")

        -- The m_data sweep sends under PEER_PSTOR too; the log line after the failure tells which send took it.
        local function pstor_step()
            for try = 1, PSTOR_TRIES do
                local mark = #log_lines(t)
                t.cmd("xrr_test_fail_send PEER_PSTOR 1")
                for i = 1, PSTOR_KEYS do pst[pstor_key(i)] = try end
                local at, lines = failure_line(t, "PEER_PSTOR", mark, 15)
                if not at then return "no forced failure" end
                local delta = first_index(lines, "[xrRazom][PeerPstor] report(", at)
                local sweep = first_index(lines, "[xrRazom][PeerMData] sweep(", at)
                if delta and (not sweep or delta < sweep) then return tostring(try) end
                t.log("pstor try " .. try .. ": the forced failure took an m_data sweep")
                -- This try's keys must leave as their own delta before the next try overwrites them.
                eventually(t, function()
                    return first_index(log_lines(t), "[xrRazom][PeerPstor] report(", mark) ~= nil
                end, 4)
            end
            return "every failure took an m_data sweep"
        end

        local function progress_step()
            local mark = #log_lines(t)
            t.cmd("xrr_test_fail_send PEER_PROGRESS 1")
            db.actor:change_character_rank(RANK_GAIN)
            rank_owed = rank_owed + RANK_GAIN
            if not failure_line(t, "PEER_PROG", mark, 10) then return "no forced failure" end
            return tostring(db.actor:character_rank())
        end

        local eq_mark = {}
        local function step(name)
            if name == "pstor" then return pstor_step() end
            if name == "progress" then return progress_step() end
            local round = name:match("^eq_mark_(%d+)$")
            if round then
                eq_mark[round] = #log_lines(t)
                return "ok"
            end
            round = name:match("^eq_count_(%d+)$")
            if round then
                local asked = #log_lines(t)
                local lines, at
                t.wait_until(function()
                    lines = log_lines(t)
                    at = first_index(lines, STATS, asked)
                    return at ~= nil
                end, 30, "a stats line after the host's toggle")
                return tostring(arrived(lines, eq_mark[round], at, "PLAYER_EQ"))
            end
            return "unknown step"
        end

        local last = ""
        while true do
            local name
            t.wait_until(function()
                name = players:GetPeerVar(GO)
                return name ~= "" and name ~= last
            end, 180, "the host's next step")
            last = name
            if name == "end" then
                restore()
                players:SetPeerVar(DONE, "end:ok")
                t.wait(6)
                return
            end
            players:SetPeerVar(DONE, name .. ":" .. step(name))
        end
    end,
}
