-- Host + peer: after a pstor report whose chunk 1 went and chunk 2 failed, the peer's baseline is
-- what the host holds. One report deletes a seeded key, gives another a value over the chunk
-- threshold and adds a third; deletes, then updates, then new keys, so the third rides chunk 2.
-- PEER_PSTOR 100 1 lets chunk 1 through and fails the rest; the peer puts both seeded keys back
-- and turns the hook off. The host must end with both at their seeded values.
local GO   = "xrr_t_ppr_go"     -- host -> peer: the step to run
local DONE = "xrr_t_ppr_done"   -- peer -> host: "<step>:<result>"
local TRIES = 3
local SAVE  = "xrr_test_ppr"
local FAILED = "[xrRazom][test] send of PEER_PSTOR failed by test"
local REPORT = "[xrRazom][PeerPstor] report("

local function del_key(i)  return "xrr_t_ppr_" .. i .. "_a" end
local function chg_key(i)  return "xrr_t_ppr_" .. i .. "_b" end
local function tail_key(i) return "xrr_t_ppr_" .. i .. "_c" end
local function del_value(i)  return "ppr_del_" .. i end
local function old_value(i)  return "ppr_old_" .. i end
local function new_marker(i) return "ppr_new_" .. i end
local function tail_value(i) return "ppr_tail_" .. i end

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

local function read_sidecar(save)
    local file = io.open(getFS():update_path("$game_saves$", "") .. save .. ".xrr_peers", "rb")
    if not file then return nil end
    local data = file:read("*a")
    file:close()
    return data
end

local function peer_nick()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i) end
    end
end

-- The line names the PeerDb record, whose nickname case varies between runs.
local function stored_after(lines, nick, from)
    local needle = ("[xrRazom][PeerPstor] " .. nick .. ": stored "):lower()
    for i = from + 1, #lines do
        if lines[i]:lower():find(needle, 1, true) then return true end
    end
    return false
end

return {
    save    = "29",
    timeout = 480,

    host = function(t)
        local players = XrrPlayers()
        local nick
        t.wait_until(function()
            nick = peer_nick()
            return nick and nick ~= ""
        end, 90, "the peer in the roster")
        t.defer(function()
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

        local hit
        for i = 1, TRIES do
            ask("seed_" .. i, 40)
            local broke = ask("break_" .. i, 60)
            -- Saved while every send still fails: an m_data sweep that took the let-through
            -- leaves the record without the big value, a chunk 2 that went leaves the tail in it.
            t.cmd("save " .. SAVE)
            local held = read_sidecar(SAVE) or ""
            local chunk1 = held:find(new_marker(i), 1, true) ~= nil
                and held:find(del_value(i), 1, true) == nil and held:find(tail_value(i), 1, true) == nil
            local heal_mark = #log_lines(t)
            local healed = ask("heal_" .. i, 60)
            if broke == "failed" and chunk1 then
                hit = i
                t.check(healed == "ok", "the report after the hook was off went out", healed)
                local landed = false
                for _ = 1, 10 do
                    landed = stored_after(log_lines(t), nick, heal_mark)
                    if landed then break end
                end
                t.check(landed, "the host stored the report after the hook was off")
                break
            end
            t.log(string.format("try %d: precondition not met (peer %s, chunk 1 on the host %s)",
                                i, tostring(broke), tostring(chunk1)))
        end
        if not hit then t.fail("no try had chunk 1 sent and chunk 2 failed") end

        t.cmd("save " .. SAVE)
        local record = read_sidecar(SAVE) or ""
        t.check(record:find(del_value(hit), 1, true) ~= nil,
                "a key deleted in the sent chunk and put back is stored again", del_key(hit))
        t.check(record:find(old_value(hit), 1, true) ~= nil and record:find(new_marker(hit), 1, true) == nil,
                "a key changed in the sent chunk and put back holds its old value", chg_key(hit))
        t.check(record:find(tail_value(hit), 1, true) ~= nil,
                "the failed chunk's key reached the host on a later report", tail_key(hit))

        ask("end", 30)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local pst = xrr_get_actor_pstor()
        if not pst then t.fail("no actor pstor") end
        local function restore()
            t.cmd("xrr_test_fail_send off")
            for i = 1, TRIES do
                pst[del_key(i)], pst[chg_key(i)], pst[tail_key(i)] = nil, nil, nil
            end
        end
        t.defer(restore)

        local function seed(i)
            pst[del_key(i)] = del_value(i)
            pst[chg_key(i)] = old_value(i)
            t.wait(12)   -- past two of the 5 s report periods
            return "ok"
        end

        -- Armed and written in one tick, so the next report is the first send the hook sees.
        local function break_report(i)
            local mark = #log_lines(t)
            t.cmd("xrr_test_fail_send PEER_PSTOR 100 1")
            pst[del_key(i)] = nil
            pst[chg_key(i)] = new_marker(i) .. string.rep("w", 900)
            pst[tail_key(i)] = tail_value(i)
            local lines, at
            for _ = 1, 15 do
                lines = log_lines(t)
                at = first_index(lines, FAILED, mark)
                if at then break end
            end
            if not at then return "no forced failure" end
            -- Every send still fails, so no report can land before the put-back.
            pst[del_key(i)] = del_value(i)
            pst[chg_key(i)] = old_value(i)
            lines = log_lines(t)
            local report = first_index(lines, REPORT, mark)
            local text = report and lines[report]
            t.log("break " .. i .. ": " .. tostring(text))
            return text and text:find("send failed", 1, true) and "failed" or "report not failed"
        end

        local function heal(i)
            local mark = #log_lines(t)
            t.cmd("xrr_test_fail_send off")
            for _ = 1, 20 do
                local lines = log_lines(t)
                for at = mark + 1, #lines do
                    if lines[at]:find(REPORT, 1, true) and not lines[at]:find("send failed", 1, true) then
                        t.log("heal " .. i .. ": " .. lines[at])
                        return "ok"
                    end
                end
            end
            return "no report after the hook was off"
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
                t.wait(6)   -- the deletes reach the host before the test ends
                return
            end
            local verb, i = name:match("^(%a+)_(%d+)$")
            i = tonumber(i)
            local result = "unknown step"
            if verb == "seed" then result = seed(i)
            elseif verb == "break" then result = break_report(i)
            elseif verb == "heal" then result = heal(i) end
            players:SetPeerVar(DONE, name .. ":" .. result)
        end
    end,
}
