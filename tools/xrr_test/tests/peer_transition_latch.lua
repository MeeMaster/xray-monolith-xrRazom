-- Host + peer: a transition the peer asked for leaves the host's notice latch clear.
-- Zaton: the live peer calls ChangeLevel to Jupiter; the host accepts and moves both.
-- Jupiter: the host changes back to Zaton with its Lua notice suppressed, as an engine
-- changer does, so only on_host_level_change can announce it, and does only with the
-- latch clear. Each role tells its entries apart by its own marker lines: the log is
-- per launch.
local GO     = "xrr_t_ptl_go"       -- host -> peer: "gvid|lvid|x|y|z" of the Jupiter target
local LANDED = "xrr_t_ptl_landed"   -- peer -> host: "1" on Jupiter

local ASKED  = "[xrr_test][peer] peer_transition_latch: asking for Jupiter"
local BACK   = "[xrr_test][host] peer_transition_latch: unannounced change to Zaton"
local SEAM_C = "[xrRazom] transition pending (seam C"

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

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function last_of(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function peer_nick_and_netid()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

local function smart_target(t, name)
    local smart = SIMBOARD.smarts_by_names[name]
    local se = smart and alife_object(smart.id)
    if not se then t.fail("no " .. name .. " smart terrain") end
    return se
end

-- The barrier counts the requester too: a request before its PEER_LIVE is refused.
local function wait_peer_live(t, netid, from)
    local live = "HOST: peer " .. netid .. " is live"
    t.wait_until(function() return first_after(log_lines(t), from, live) ~= nil end, 120, "the peer's PEER_LIVE")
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
            nick, netid = peer_nick_and_netid()
            return nick and nick ~= ""
        end, 120, "the peer")
        local lines = log_lines(t)
        local back_at = last_of(lines, BACK)

        if back_at then
            t.check(level.name() == "zaton", "host back on Zaton", level.name())
            t.check(first_after(lines, back_at, SEAM_C) ~= nil,
                    "the unannounced change announced itself: the peer-led transition left no latch")
            return
        end

        if level.name() == "zaton" then
            wait_peer_live(t, netid, last_of(lines, "[xrRazom] set_game_loaded(true)"))
            local se = smart_target(t, "jup_b1")
            players:SetPeerVarOf(nick, GO, string.format("%d|%d|%.3f|%.3f|%.3f", se.m_game_vertex_id,
                se.m_level_vertex_id, se.position.x, se.position.y, se.position.z))
            t.wait(1e6)   -- the peer's request moves this VM's world away
        end

        t.check(level.name() == "jupiter", "host on Jupiter", level.name())
        players:SetPeerVarOf(nick, GO, "")
        t.check(last_of(lines, "Received PEER_LEVEL_REQUEST: level=jupiter") ~= nil,
                "the move to Jupiter was the peer's request")
        t.wait_until(function() return players:GetPeerVarOf(nick, LANDED) == "1" end, 120, "the peer on Jupiter")
        players:SetPeerVarOf(nick, LANDED, "")
        wait_peer_live(t, netid, last_of(lines, "[xrRazom] Host level change -> "))

        local se = smart_target(t, "zat_stalker_base_smart")
        t.log("peer_transition_latch: unannounced change to Zaton")
        _G.XrrSuppressTransitionNotice = true
        ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
        t.wait(1e6)   -- this VM dies with the load
    end,

    peer = function(t)
        local players = XrrPlayers()
        if not last_of(log_lines(t), ASKED) then
            t.check(level.name() == "zaton", "peer on Zaton", level.name())
            local gvid, lvid, pos_x, pos_y, pos_z
            t.wait_until(function()
                gvid, lvid, pos_x, pos_y, pos_z = players:GetPeerVar(GO):match("^(%d+)|(%d+)|([^|]+)|([^|]+)|([^|]+)$")
                return gvid ~= nil
            end, 180, "the host's go")
            t.log("peer_transition_latch: asking for Jupiter")
            ChangeLevel(vector():set(tonumber(pos_x), tonumber(pos_y), tonumber(pos_z)), tonumber(lvid), tonumber(gvid),
                        vector():set(0, 0, 0))
            t.wait(1e6)   -- the host's LOAD_LEVEL ends this VM
        end

        if level.name() == "jupiter" then
            players:SetPeerVar(LANDED, "1")
            t.wait(1e6)   -- the host changes level back; this VM dies with the load
        end

        t.check(level.name() == "zaton", "peer back on Zaton", level.name())
        t.wait(3)
    end,
}
