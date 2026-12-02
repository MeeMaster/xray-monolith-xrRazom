-- Host + peer: a host save load is a cut for the peer's own reports. The peer sets
-- KEY1, the host saves, the peer sets KEY2 and the host loads at once, so KEY2 rides
-- the peer's flush at the DETACH LOAD_LEVEL. Back in the loaded world the host's
-- record must hold KEY1 and not KEY2. The host's log shows the gate: this load's
-- "reports from the discarded timeline were dropped" line for the peer counts at least
-- 1, normally exactly 1, the flush (stream samples are dropped uncounted). After the load no
-- leased id may be logged "already taken AT ALIFE LOAD".
-- The peer's pstor report leaves on a 5 s tick; KEY2 is set just after one, so the next
-- is seconds behind the host's load and only the flush can carry it.
local LOADING = "save_load_cut: loading with KEY2 unreported"   -- host log
local TICKED  = "[xrRazom][PeerPstor] report(tick): "           -- peer log
local KEY1  = "xrr_t_cut_1"        -- peer actor pstor, in the save
local KEY2  = "xrr_t_cut_2"        -- peer actor pstor, set after the save
local TICK  = "xrr_t_cut_tick"     -- peer actor pstor, set after the save so a tick reports it
local PHASE = "xrr_test_phase"     -- host-only marker, "saved" inside the test save
local STEP  = "xrr_test_step"      -- peer -> host: "key1" / "key2"
local GO    = "xrr_test_go"        -- host -> peer: "1" = set KEY2 now
local CHECK = "xrr_test_check"     -- host -> peer: "1" = run the post-load checks
local DONE  = "xrr_test_done"      -- peer -> host: "ok" or what failed
local SAVE_CUT   = "xrr_test_cut"
local SAVE_AFTER = "xrr_test_cut_after"

local function obj(id) return id and level.object_by_id(id) end

-- The roster calls are 1-based.
local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i), players:GetPeerNetidAt(i)
        end
    end
end

-- The peer's count of this test's load, nil without its line. 0 means KEY2 left on the
-- 5 s period ahead of the DETACH, so the run proved nothing about the gate.
-- flush() only asks the logger thread to write.
local function discarded_reports(t, netid)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return nil end
    local ended = "peer " .. netid .. " CLIENT_READY for the loaded world"
    local count
    for line in file:lines() do
        if line:find(LOADING, 1, true) then
            count = nil
        elseif not count and line:find(ended, 1, true) then
            count = tonumber(line:match("(%d+) reports from the discarded timeline were dropped"))
        end
    end
    file:close()
    return count
end

-- Leased ids re-taken against the loaded world since this test's load. The [possess] gear-id
-- lines of the same text come from the fixture's own records.
local function lost_leases_since_load(t)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return nil end
    local count
    for line in file:lines() do
        if line:find(LOADING, 1, true) then
            count = 0
        elseif count and line:find("[xrRazom][idspace] lease id ", 1, true)
               and line:find("already taken AT ALIFE LOAD", 1, true) then
            count = count + 1
        end
    end
    file:close()
    return count
end

local function log_path()
    return getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log")
end

local function log_size()
    local file = io.open(log_path(), "r")
    if not file then return 0 end
    local size = file:seek("end")
    file:close()
    return size
end

-- flush() only asks the logger thread: a line shows up a tick or so after it was logged.
local function log_since(offset)
    flush()
    local file = io.open(log_path(), "r")
    if not file then return "" end
    file:seek("set", offset)
    local text = file:read("*a") or ""
    file:close()
    return text
end

local function read_sidecar(save)
    local file = io.open(getFS():update_path("$game_saves$", "") .. save .. ".xrr_peers", "rb")
    if not file then return nil end
    local data = file:read("*a")
    file:close()
    return data
end

return {
    save         = "29",
    timeout      = 400,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, netid
        t.wait_until(function()
            nick, avatar, netid = peer_slot()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")

        if players:GetPeerVarOf(nick, PHASE) ~= "saved" then
            t.wait_until(function() return players:GetPeerVarOf(nick, STEP) == "key1" end, 60, "the peer's KEY1")
            t.wait(12)   -- past the peer's 5 s pstor report period
            players:SetPeerVarOf(nick, PHASE, "saved")
            t.cmd("save " .. SAVE_CUT)
            players:SetPeerVarOf(nick, GO, "1")
            t.wait_until(function() return players:GetPeerVarOf(nick, STEP) == "key2" end, 60, "the peer's KEY2")
            t.log(LOADING)
            t.cmd("load " .. SAVE_CUT)
            t.wait(1e6)   -- this VM dies with the load
        end

        -- The avatar is back, so the peer's DETACH flush, ahead of its CLIENT_READY
        -- on the wire, has been handled.
        local dropped = discarded_reports(t, netid)
        t.check((dropped or 0) >= 1, "the gate dropped the peer's discarded-timeline reports", tostring(dropped) .. " dropped")
        local lost = lost_leases_since_load(t)
        t.check(lost == 0, "no leased id lost at the load", tostring(lost) .. " lines")
        t.cmd("save " .. SAVE_AFTER)
        local data = read_sidecar(SAVE_AFTER)
        t.check(data ~= nil, "post-load sidecar readable", SAVE_AFTER .. ".xrr_peers")
        if data then
            t.check(data:find(KEY1, 1, true) ~= nil, "loaded record keeps KEY1")
            t.check(data:find(KEY2, 1, true) == nil, "discarded KEY2 not stored over the loaded record")
        end

        players:SetPeerVarOf(nick, CHECK, "1")
        t.wait_until(function() return players:GetPeerVarOf(nick, DONE) ~= "" end, 90, "the peer's verdict")
        t.check(players:GetPeerVarOf(nick, DONE) == "ok", "peer's pstor follows the loaded save", players:GetPeerVarOf(nick, DONE))
        for _, key in ipairs({ PHASE, STEP, GO, CHECK, DONE }) do players:SetPeerVarOf(nick, key, "") end
    end,

    -- KEY1 tells the entries apart: the fixture lacks it, the loaded save restores it.
    peer = function(t)
        local players = XrrPlayers()
        if load_var(db.actor, KEY1) == nil then
            save_var(db.actor, KEY1, "a")
            players:SetPeerVar(STEP, "key1")
            t.wait_until(function() return players:GetPeerVar(GO) == "1" end, 120, "the host's save")
            flush()
            t.wait(1)
            local offset = log_size()
            save_var(db.actor, TICK, "1")
            t.wait_until(function() return log_since(offset):find(TICKED, 1, true) ~= nil end, 15,
                         "the report tick carrying " .. TICK)
            save_var(db.actor, KEY2, "b")
            players:SetPeerVar(STEP, "key2")
            t.wait(1e6)   -- the host loads; this VM dies with the DETACH
        end

        t.wait_until(function() return players:GetPeerVar(CHECK) == "1" end, 120, "the host's post-load check")
        local v1, v2 = load_var(db.actor, KEY1), load_var(db.actor, KEY2)
        local verdict = (v1 == "a" and v2 == nil) and "ok"
            or string.format("KEY1=%s KEY2=%s", tostring(v1), tostring(v2))
        t.check(verdict == "ok", "peer restored from the loaded save", verdict)
        save_var(db.actor, KEY1, nil)
        save_var(db.actor, TICK, nil)
        players:SetPeerVar(DONE, verdict)
        t.wait(3)
    end,
}
