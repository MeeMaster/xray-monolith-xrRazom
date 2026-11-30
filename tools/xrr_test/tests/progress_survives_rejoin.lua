-- Host + peer, save "29" (its sidecar is skipped, so the peer creates a character): the peer
-- moves its money, rank and reputation by known amounts, leaves and rejoins. After the rejoin its
-- totals equal the ones it left with, and so does the host's restore line (the record echoed back).
-- The host's CLIENT_READY progress line says "taken (new character)" for the first join after the
-- character select, and "ignored" for the rejoin. A fresh base Anomaly actor carries rank 0 and
-- reputation 0, which a CLIENT_READY never wrote into the record, so the totals alone cannot show a
-- CLIENT_READY overwrite there; the logged rank= value shows what the rejoin carried.
local STAGE  = "xrr_t_psr_stage"    -- host -> peer: "<run>:leave"
local LEFT   = "xrr_t_psr_left"     -- peer -> host, read back after the rejoin: "<run>:<money>,<rank>,<rep>"
local DONE   = "xrr_t_psr_done"     -- peer -> host: "<run>:ok" / "<run>:fail"
local KEYS = { STAGE, LEFT, DONE }

local MONEY_GAIN = 678
local RANK_GAIN  = 123
local REP_GAIN   = 45

local LEAVING     = "progress_survives_rejoin: leaving"
local HOST_LEFT   = "progress_survives_rejoin: the peer left"
local PROGRESS    = "[xrRazom][progress] CLIENT_READY rank="
local CLIENT_READY = "[xrRazom][Server] Client ready: id="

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

local function last_index(lines, needle, before)
    for i = math.min(before or #lines, #lines), 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- The progress lines of `netid`'s CLIENT_READYs after `from`: the progress line comes right before
-- its "Client ready" line, which names the peer.
local function progress_lines(lines, from, netid)
    local out = {}
    local at = from or 0
    while true do
        at = first_after(lines, at, PROGRESS)
        if not at then return out end
        local ready = first_after(lines, at, CLIENT_READY)
        if ready and lines[ready]:find(CLIENT_READY .. netid .. " ", 1, true) then out[#out + 1] = lines[at] end
    end
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function own_totals()
    return { db.actor:money(), db.actor:character_rank(), db.actor:character_reputation() }
end

return {
    save         = "29",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            return nick and nick ~= "" and netid ~= "" and level.object_by_id(avatar)
        end, 120, "the peer's avatar")
        t.defer(function() for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end end)
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        players:SetPeerVarOf(nick, STAGE, stamped("leave"))
        t.wait_until(function() return players:GetPeerCount() == 0 end, 120, "the peer to leave")
        -- Stored, not pushed: the rejoin must not run the leave again.
        players:SetPeerVarOf(nick, STAGE, "")
        t.log(HOST_LEFT)
        t.wait_until(function()
            local again, again_netid, again_avatar = peer_slot()
            return again and again:lower() == nick:lower() and again_netid == netid and level.object_by_id(again_avatar)
        end, 300, "the peer to rejoin")

        local lines = log_lines(t)
        local left = last_index(lines, HOST_LEFT) or #lines
        local selected
        for i = left, 1, -1 do
            if lines[i]:lower():find(("PEER_CHARACTER_SELECT: nick=" .. nick .. " "):lower(), 1, true) then selected = i break end
        end
        t.check(selected ~= nil, "the peer created its character in this world (save 29)", "no PEER_CHARACTER_SELECT line")
        local first = progress_lines(lines, selected, netid)[1]
        t.check(first ~= nil and first:find("taken (new character)", 1, true) ~= nil,
                "the first join after the character select took the CLIENT_READY rank", tostring(first))
        local rejoin = progress_lines(lines, left, netid)
        t.check(#rejoin == 1 and rejoin[1]:find(" ignored -> record ", 1, true) ~= nil,
                "the rejoin's CLIENT_READY rank was ignored", #rejoin .. " line(s): " .. tostring(rejoin[1]))
        if rejoin[1] then t.log("the rejoin carried " .. (rejoin[1]:match("CLIENT_READY (rank=%-?%d+ rep=%-?%d+)") or "?")) end

        t.wait_until(function() return hear(DONE) ~= nil and hear(DONE) ~= "" end, 180, "the peer's verdict")
        t.check(hear(DONE) == "ok", "the peer's totals survived the rejoin", tostring(hear(DONE)))
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end
        local lines = log_lines(t)
        local left = last_index(lines, LEAVING)

        if not left then
            t.wait_until(function() return hear(STAGE) == "leave" end, 120, "the host's go to leave")
            db.actor:give_money(MONEY_GAIN)
            db.actor:change_character_rank(RANK_GAIN)
            db.actor:change_character_reputation(REP_GAIN)
            -- The polls report every half second; the session end flushes once more.
            t.wait(3)
            players:SetPeerVar(LEFT, stamped(table.concat(own_totals(), ",")))
            t.wait(2)
            t.log(LEAVING)
            XrrNet():EndSession()
            t.cmd("disconnect")
            t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
        end

        local all_ok = true
        local function check(cond, what, detail)
            if not cond then all_ok = false end
            t.check(cond and true or false, what, detail)
        end
        local want = numbers(hear(LEFT))
        check(#want == 3, "the totals it left with came back from PeerDb", tostring(hear(LEFT)))
        local restore = first_after(lines, left, "[xrRazom][progress] restore rank=")
        local deadline = time_global() + 20000
        while not restore and time_global() < deadline do
            lines = log_lines(t)
            restore = first_after(lines, left, "[xrRazom][progress] restore rank=")
        end
        local echoed = restore and numbers(lines[restore]:match("restore (rank=.*)$")) or {}
        check(#want == 3 and echoed[1] == want[2] and echoed[2] == want[3] and echoed[3] == want[1],
              "the host's record came back as it was left", restore and lines[restore] or "no restore line")
        local now = own_totals()
        check(#want == 3 and now[1] == want[1] and now[2] == want[2] and now[3] == want[3],
              "money, rank and reputation as they were left",
              table.concat(now, ",") .. ", want " .. tostring(hear(LEFT)))
        players:SetPeerVar(DONE, stamped(all_ok and "ok" or "fail"))
        t.wait(3)
    end,
}
