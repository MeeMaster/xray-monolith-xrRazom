-- Host + peer, save "test_place" (Zaton) -> Jupiter: a DROP the host reads in a world where the peer's
-- gear has no entity yet, as one sent just before the host's level change is. With the peer's
-- CLIENT_READY held on Jupiter (no avatar, its recorded ids only marked), an actor_on_update callback
-- on the peer drops a bandage the host gave it. The host must answer that it stays the peer's, not
-- retire it: the peer still holds it, and it is in the avatar once the hold ends.
local DEST_LEVEL = "jupiter"
local DEST_SMART = "jup_b1"
local HOLD_FRAMES = 20000
local HELD_SEC   = 180   -- the host's first Jupiter update to the peer's DROP: the peer's load
local GIFT_KEY   = "xrr_t_dbr_gift"   -- host -> peer: "<run>:<bandage id>"
local DONE       = "xrr_t_dbr_done"   -- peer -> host: "<run>:ok" / "<run>:fail"
local KEYS = { GIFT_KEY, DONE }

local CHANGING = "drop_before_ready: changing level with gift "   -- host log
local HOLDING  = "drop_before_ready: holding gift "               -- peer log
local HOLD_ON  = "[xrRazom][test] CLIENT_READY hold on"
local KEPT     = "is the sender's gear, not materialised yet"

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist in a save's sidecar: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local ROLE = cli_arg("xrr_role") or "host"
local function stamped(value) return RUN .. ":" .. value end
local function unstamp(value)
    local prefix = RUN .. ":"
    if value and value:sub(1, #prefix) == prefix then return value:sub(#prefix + 1) end
end

local function read_log()
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function log_lines(t)
    flush()
    t.wait(1)
    return read_log()
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- Skips the test's own lines: they quote the lines they report.
local function count_after(lines, from, needle)
    local count = 0
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then count = count + 1 end
    end
    return count
end

local function logged_id(lines, prefix)
    local at = last_index(lines, prefix)
    return at and tonumber(lines[at]:sub(select(2, lines[at]:find(prefix, 1, true)) + 1):match("^(%d+)")), at
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function held_by_actor(id)
    local object = id and level.object_by_id(id)
    local parent = object and object:parent()
    return parent ~= nil and parent:id() == db.actor:id()
end

-- Host, Jupiter: the runner's wait for the avatar blocks host(t) while the hold is on, so the hold is
-- lifted from here, once the DROP is answered or its time is up.
local started, next_poll = nil, 0
local function lift_hold()
    if time_global() < next_poll then return end
    next_poll = time_global() + 500
    started = started or time_global()
    local lines = read_log()
    flush()
    local gift, mark = logged_id(lines, CHANGING)
    local answered = gift and count_after(lines, mark, "drop: DROP of bandage(" .. gift .. ")") > 0
    if not answered and time_global() - started < HELD_SEC * 1000 then return end
    exec_console_cmd("xrr_test_hold_client_ready 0")
    UnregisterScriptCallback("actor_on_update", lift_hold)
end

-- Peer, Jupiter: the peer vars come back only with the held CLIENT_READY, so the id is read off the log.
local function drop_gift()
    if time_global() < next_poll then return end
    next_poll = time_global() + 200
    local gift = logged_id(read_log(), HOLDING)
    if not held_by_actor(gift) then return end
    UnregisterScriptCallback("actor_on_update", drop_gift)
    db.actor:drop_item(level.object_by_id(gift))
end

if level.present() and level.name() == DEST_LEVEL then
    RegisterScriptCallback("actor_on_update", ROLE == "host" and lift_hold or drop_gift)
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        t.defer(function() t.cmd("xrr_test_hold_client_ready 0") end)
        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, HELD_SEC + 60, "the peer's avatar")

        if level.name() == "zaton" then
            local se = alife_create_item("bandage", db.actor)
            if not se then t.fail("bandage not created") end
            local gift = se.id
            t.wait_until(function() return held_by_actor(gift) end, 10, "the bandage in the host's inventory")
            players:SendGiveItem(tostring(netid), gift)
            t.wait_until(function() return parent_of(gift) == avatar end, 10, "the gift in the avatar")
            local before = #log_lines(t)
            players:SetPeerVarOf(nick, GIFT_KEY, stamped(tostring(gift)))
            t.wait_until(function() return unstamp(players:GetPeerVarOf(nick, DONE)) == "holding" end, 60, "the peer holding it")
            t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
            t.wait_until(function() return count_after(log_lines(t), before, HOLD_ON) > 0 end, 10, "the CLIENT_READY hold")
            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local target_se = target and alife_object(target.id)
            if not target_se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            t.log(CHANGING .. gift)
            ChangeLevel(target_se.position, target_se.m_level_vertex_id, target_se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.defer(function() for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end end)
        local lines = log_lines(t)
        local gift, mark = logged_id(lines, CHANGING)
        if not gift then t.fail("no transition marker in this launch") end
        local ready
        for i = mark + 1, #lines do
            if lines[i]:find("[xrRazom][Server] Client ready: id=", 1, true) then ready = i break end
        end
        local answered = last_index(lines, "drop: id " .. gift .. " (bandage) " .. KEPT)
        t.check(count_after(lines, mark, "drop: DROP of bandage(" .. gift .. ")") == 1, "the DROP reached the host once")
        t.check(answered ~= nil and answered > mark and ready ~= nil and answered < ready,
                "it was answered as the peer's, before its CLIENT_READY", string.format("answered=%s ready=%s", tostring(answered), tostring(ready)))
        t.check(count_after(lines, mark, "drop: id " .. gift .. " (bandage) is absent on the host") == 0, "no RETIRE answered it")
        t.wait_until(function() return parent_of(gift) == avatar end, 30, "the bandage in the new avatar")
        t.wait_until(function()
            local verdict = unstamp(players:GetPeerVarOf(nick, DONE))
            return verdict == "ok" or verdict == "fail"
        end, 120, "the peer's verdict")
        t.check(unstamp(players:GetPeerVarOf(nick, DONE)) == "ok", "the peer kept its bandage")
        t.check(parent_of(gift) == avatar, "and the avatar still holds it", tostring(parent_of(gift)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        if level.name() == "zaton" then
            local gift
            t.wait_until(function() gift = tonumber(unstamp(players:GetPeerVar(GIFT_KEY)) or ""); return gift ~= nil end, 120, "the gift")
            t.wait_until(function() return held_by_actor(gift) end, 20, "the gift in our inventory")
            t.log(HOLDING .. gift)
            flush()
            players:SetPeerVar(DONE, stamped("holding"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        t.wait(5)   -- a RETIRE, had the host sent one, would have applied by now
        local lines = log_lines(t)
        local gift, mark = logged_id(lines, HOLDING)
        local sent = gift ~= nil and count_after(lines, mark, "[xrRazom][route] DROP sent: bandage(" .. gift .. ")") == 1
        local kept = held_by_actor(gift)
        local free = gift ~= nil and not XrrWorld():IsItemIntentPending(gift)
        t.check(sent, "our DROP went out on Jupiter")
        t.check(kept, "we still hold the bandage")
        t.check(free, "the answer ended its busy mark")
        players:SetPeerVar(DONE, stamped(sent and kept and free and "ok" or "fail"))
        t.wait(3)
    end,
}
