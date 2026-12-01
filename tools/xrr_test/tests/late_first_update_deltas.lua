-- Host + peer: actor-state deltas that reach a peer between its level going ready and its
-- binder's first update are held and applied in order after it. The peer ends its session and
-- the runner rejoins it, so the host's own join path sends it the LOAD_LEVEL while the host's
-- world keeps ticking; an actor_on_update driver gives and disables actor info portions every
-- 250 ms through the rejoin, each op on its own id. The window is hit by spread, not pinned. A
-- give the join snapshot repeats would heal a dropped give, so the disables carry the test: a
-- disable dropped or applied ahead of the snapshot leaves the info set.
local OPS     = 240
local STEP_MS = 250

local PRE   = "xrr_t_lfud_pre"     -- peer -> host: "<run>:1" once it holds every pre-given info
local LEAVE = "xrr_t_lfud_leave"   -- host -> peer: "<run>:1" once the driver runs
local OPSV  = "xrr_t_lfud_ops"     -- host -> peer: "<run>:<ops done>"
local DONE  = "xrr_t_lfud_done"    -- peer -> host: "<run>:ok" or "<run>:<what failed>"

local MARK     = "late_first_update_deltas: peer rejoining"
local SENT     = "late_first_update_deltas: driver started, the peer leaves"
local DRAIN    = "[xrRazom] Peer disconnected: netid="
local REPLAYED = "[xrRazom] actor-state hold: replayed "
local RAISED   = "[xrRazom] set_game_loaded(true)  was=false"

-- give: present; give + disable: absent; disable + give of a pre-given: present; disable of a
-- pre-given: absent.
local KINDS = { [0] = "g", [1] = "gd", [2] = "dg", [3] = "d" }
local function info_id(op) return "xrr_t_lfud_" .. KINDS[op % 4] .. op end
local function pre_given(op) return op % 4 >= 2 end
local function expected(op) return op % 4 == 0 or op % 4 == 2 end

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

-- The runner loads this file from an actor_on_first_update listener: the line marks the
-- first-update readers, which the replay precedes and the world going live follows.
local READER = "late_first_update_deltas: first-update reader"
log(READER)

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

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then return i end
    end
end

local function peer_nick_and_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

-- Host: one op per step until OPS, from the main thread's actor update.
local driver = { done = 0 }
local function drive()
    if time_global() < (driver.next_at or 0) then return end
    driver.next_at = time_global() + STEP_MS
    local op = driver.done + 1
    local id, kind = info_id(op), KINDS[op % 4]
    if kind == "g" then
        db.actor:give_info_portion(id)
    elseif kind == "gd" then
        db.actor:give_info_portion(id)
        db.actor:disable_info_portion(id)
    elseif kind == "dg" then
        db.actor:disable_info_portion(id)
        db.actor:give_info_portion(id)
    else
        db.actor:disable_info_portion(id)
    end
    driver.done = op
    if op >= OPS then UnregisterScriptCallback("actor_on_update", drive) end
end

return {
    save         = "29",
    timeout      = 360,
    join_timeout = 300,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function() nick, netid = peer_nick_and_netid(); return nick and nick ~= "" end, 120, "the peer")
        t.defer(function()
            UnregisterScriptCallback("actor_on_update", drive)
            for op = 1, OPS do
                if db.actor:has_info(info_id(op)) then db.actor:disable_info_portion(info_id(op)) end
            end
            for _, key in ipairs({ PRE, LEAVE, OPSV, DONE }) do players:SetPeerVarOf(nick, key, "") end
        end)
        local entered = last_index(log_lines(t), RAISED)
        t.wait_until(function() return first_after(log_lines(t), entered, "HOST: peer " .. netid .. " is live") ~= nil end,
                     120, "the peer's PEER_LIVE")

        for op = 1, OPS do
            if pre_given(op) then db.actor:give_info_portion(info_id(op)) end
        end
        t.wait_until(function() return players:GetPeerVarOf(nick, PRE) == stamped("1") end, 60, "the pre-given infos on the peer")

        t.log(SENT)
        RegisterScriptCallback("actor_on_update", drive)
        players:SetPeerVarOf(nick, LEAVE, stamped("1"))
        t.wait_until(function() return driver.done >= OPS end, OPS * STEP_MS / 1000 + 60, "the driver's ops")

        local sent = last_index(log_lines(t), SENT)
        local drained
        t.wait_until(function() drained = first_after(log_lines(t), sent, DRAIN .. netid); return drained ~= nil end,
                     60, "the peer to leave")
        t.wait_until(function() return first_after(log_lines(t), drained, "HOST: peer " .. netid .. " is live") ~= nil end,
                     240, "the peer live after its rejoin")
        players:SetPeerVarOf(nick, OPSV, stamped(tostring(driver.done)))
        t.wait_until(function() return (unstamp(players:GetPeerVarOf(nick, DONE)) or "") ~= "" end, 120, "the peer's verdict")
        t.check(unstamp(players:GetPeerVarOf(nick, DONE)) == "ok", "every delta through the reload applied in order",
                unstamp(players:GetPeerVarOf(nick, DONE)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local mark = last_index(lines, MARK)
        if not mark then
            t.wait_until(function()
                for op = 1, OPS do
                    if pre_given(op) and not db.actor:has_info(info_id(op)) then return false end
                end
                return true
            end, 60, "the host's pre-given infos")
            players:SetPeerVar(PRE, stamped("1"))
            t.wait_until(function() return players:GetPeerVar(LEAVE) == stamped("1") end, 60, "the host's driver")
            t.log(MARK)
            XrrNet():EndSession()
            t.cmd("disconnect")
            t.wait(1e6)   -- this VM dies; the runner rejoins from the menu
        end

        local ops
        t.wait_until(function() ops = tonumber(unstamp(players:GetPeerVar(OPSV)) or ""); return ops ~= nil end,
                     300, "the host's op count")
        t.wait(3)   -- the last deltas land

        local wrong = {}
        for op = 1, OPS do
            local want = op <= ops and expected(op) or (op > ops and pre_given(op))
            if db.actor:has_info(info_id(op)) ~= want then wrong[#wrong + 1] = info_id(op) end
        end
        local failed = {}
        local function check(cond, what, detail)
            if not cond then failed[#failed + 1] = what end
            t.check(cond and true or false, what, detail)
        end
        check(#wrong == 0, "every info matches the host's ops", #wrong .. " wrong, first: " .. tostring(wrong[1]))

        lines = log_lines(t)
        local moved    = first_after(lines, mark, "[xrRazom] LOAD_LEVEL | target=")
        local replayed = moved and first_after(lines, moved, REPLAYED)
        local reader   = replayed and first_after(lines, replayed, READER)
        local raised   = moved and first_after(lines, moved, RAISED)
        local held     = replayed and tonumber(lines[replayed]:match("replayed (%d+) before"))
        check(replayed ~= nil and reader ~= nil and raised ~= nil and replayed < reader and reader < raised,
              "the hold replayed ahead of the rejoined world's first-update readers, and it went live behind them",
              string.format("replayed=%s reader=%s raised=%s", tostring(replayed), tostring(reader), tostring(raised)))
        local raises = 0
        for i = (moved or #lines) + 1, #lines do
            if lines[i]:find(RAISED, 1, true) then raises = raises + 1 end
        end
        check(raises == 1, "the rejoined world went live once", raises .. " raises")
        check(held ~= nil and held > 0, "the hold carried messages into the first update", tostring(held))

        players:SetPeerVar(DONE, stamped(#failed == 0 and "ok" or table.concat(failed, "; ")))
        t.wait(3)
    end,
}
