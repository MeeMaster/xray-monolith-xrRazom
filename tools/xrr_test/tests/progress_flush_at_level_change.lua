-- Host + peer, save "test_place" (Zaton) -> Jupiter: money a peer gains in its last moments on a
-- level is reported by the flush at LOAD_LEVEL. The peer gives itself 1 money every update until
-- its LOAD_LEVEL calls xrr_release_level_shadows, which runs after the flush in the same handler;
-- a wrapper logs the money there. On Jupiter the host's restore, the peer's money and the host's
-- record (its "record peer=" line) must all equal that value. The half-second poll alone misses up to
-- 30 updates of gains; when it happens to run after the last one, this passes without the flush too.
local READY  = "xrr_t_pfl_ready"    -- peer -> host: "<run>:1" giving
local TOTALS = "xrr_t_pfl_totals"   -- peer -> host: "<run>:<money>,<rank>,<rep>"
local DONE   = "xrr_t_pfl_done"     -- peer -> host: "<run>:ok" / "<run>:fail"
local KEYS = { READY, TOTALS, DONE }

local DEST_LEVEL  = "jupiter"
local DEST_SMART  = "jup_b1"
local AT_LOAD     = "progress_flush_at_level_change: money at LOAD_LEVEL="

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

local function numbers(text)
    local out = {}
    for digits in (text or ""):gmatch("%-?%d+") do out[#out + 1] = tonumber(digits) end
    return out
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

-- The host's last record line for `netid`, waited for until it shows `want`.
local function host_record(t, netid, want)
    local progress
    for _ = 1, 10 do
        local lines = log_lines(t)
        local line = last_index(lines, "[xrRazom][progress] record peer=" .. netid .. " ")
        local money, rank, rep = (line and lines[line] or ""):match("money=(%-?%d+) rank=(%-?%d+) rep=(%-?%d+)")
        progress = money and (money .. "," .. rank .. "," .. rep)
        if progress == table.concat(want, ",") then break end
        t.wait(1)
    end
    return progress or "no record line"
end

local function own_totals()
    return { db.actor:money(), db.actor:character_rank(), db.actor:character_reputation() }
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid
        t.wait_until(function()
            nick, netid = peer_slot()
            return nick and nick ~= "" and netid ~= ""
        end, 120, "the peer's nickname")
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if level.name() == "zaton" then
            t.wait_until(function() return hear(READY) == "1" end, 60, "the peer giving itself money")
            -- Several poll cycles of gains, so the last one's window is real.
            t.wait(2)
            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local se = target and alife_object(target.id)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.defer(function() for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end end)
        t.wait_until(function() return hear(DONE) ~= nil and hear(DONE) ~= "" end, 180, "the peer's verdict")
        t.check(hear(DONE) == "ok", "the peer's last gains survived the move", tostring(hear(DONE)))
        local totals = numbers(hear(TOTALS))
        if #totals == 3 then
            local record = host_record(t, netid, totals)
            t.check(record == table.concat(totals, ","), "the host's record equals the peer's totals",
                    "record " .. tostring(record) .. ", peer " .. table.concat(totals, ","))
        else
            t.check(false, "the peer reported its totals", tostring(hear(TOTALS)))
        end
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()

        if level.name() == "zaton" then
            local given = 0
            local function give()
                db.actor:give_money(1)
                given = given + 1
            end
            local release_shadows = _G.xrr_release_level_shadows
            _G.xrr_release_level_shadows = function(...)
                UnregisterScriptCallback("actor_on_update", give)
                log("[xrr_test][peer] " .. AT_LOAD .. tostring(db.actor and db.actor:money()) .. " given=" .. given)
                _G.xrr_release_level_shadows = release_shadows
                return release_shadows(...)
            end
            RegisterScriptCallback("actor_on_update", give)
            players:SetPeerVar(READY, stamped("1"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        local all_ok = true
        local function check(cond, what, detail)
            if not cond then all_ok = false end
            t.check(cond and true or false, what, detail)
        end
        check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        local lines = log_lines(t)
        local at_load = last_index(lines, AT_LOAD)
        local flushed = at_load and tonumber(lines[at_load]:match("money at LOAD_LEVEL=(%d+)"))
        check(flushed ~= nil, "the wrapper logged the money at LOAD_LEVEL", at_load and lines[at_load] or "no line")
        if at_load then t.log("gains before the move: " .. (lines[at_load]:match("given=(%d+)") or "?")) end
        local restore = at_load and first_after(lines, at_load, "[xrRazom][progress] restore rank=")
        local restored = restore and tonumber(lines[restore]:match(" money=(%d+)"))
        check(flushed ~= nil and restored == flushed, "the host's restore carried the money at LOAD_LEVEL",
              string.format("restore %s, at LOAD_LEVEL %s", tostring(restored), tostring(flushed)))
        check(flushed ~= nil and db.actor:money() == flushed, "the peer's money is the money at LOAD_LEVEL",
              string.format("%d, at LOAD_LEVEL %s", db.actor:money(), tostring(flushed)))

        players:SetPeerVar(TOTALS, stamped(table.concat(own_totals(), ",")))
        players:SetPeerVar(DONE, stamped(all_ok and "ok" or "fail"))
        t.wait(3)
    end,
}
