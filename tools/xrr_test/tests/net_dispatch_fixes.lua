-- Host + peer. (1) The host walks a straight line while the peer's transport reorders
-- what it receives; the host's avatar on the peer must never step back along it.
-- (2) When the peer leaves, the host's teardown sends nothing to the closed
-- connection and drains that disconnect once.
local PHASE = "xrr_t_net_phase"    -- host -> peer: "walk|<sx>|<sz>|<dx>|<dz>", "walked", "done"
local ACK   = "xrr_t_net_ack"      -- peer -> host: "ready", "walked"
local WALK_M      = 25             -- asked for; the navmesh may cut it short
local MIN_WALK_M  = 5
local SPEED       = 4              -- m/s of real time: a 300 ms stale sample lands ~1.2 m back
local BACKSTEP_M  = 0.5
local REORDER     = "0 0 30 300"   -- lag, loss %, reorder %, reorder ms

local function log_lines(t)
    flush()
    t.wait(1)
    local path = getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log")
    local f, err = io.open(path, "r")
    if not f then
        t.log("cannot read " .. tostring(path) .. ": " .. tostring(err))
        return {}
    end
    local out = {}
    for l in f:lines() do out[#out + 1] = l end
    f:close()
    return out
end

local function hits(lines, from, needle)
    local n = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then n = n + 1 end
    end
    return n
end

local function guest_nick()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i) end
    end
end

local function host_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if p:IsPeerHostAt(i) then return level.object_by_id(p:GetPeerLocalIdAt(i)) end
    end
end

-- vertex_in_direction stops at the navmesh edge, so take the longest of four directions.
local function walk_target()
    local from, best = db.actor:position(), nil
    for _, dir in ipairs({ vector():set(1, 0, 0), vector():set(-1, 0, 0),
                           vector():set(0, 0, 1), vector():set(0, 0, -1) }) do
        local p = level.vertex_position(level.vertex_in_direction(db.actor:level_vertex_id(), dir, WALK_M))
        if not best or p:distance_to(from) > best:distance_to(from) then best = p end
    end
    return from, best
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local p = XrrPlayers()
        local nick
        t.wait_until(function()
            nick = guest_nick()
            return nick and nick ~= ""
        end, 90, "the peer's nick")
        t.wait_until(function() return p:GetPeerVarOf(nick, ACK) == "ready" end, 90, "the peer's reorder on")

        local from, to = walk_target()
        local len = from:distance_to(to)
        t.check(len > MIN_WALK_M, "a walk path of over " .. MIN_WALK_M .. " m", string.format("%.1f m", len))
        local dir = vector():set(to.x - from.x, 0, to.z - from.z):normalize()
        p:SetPeerVarOf(nick, PHASE, string.format("walk|%.3f|%.3f|%.4f|%.4f", from.x, from.z, dir.x, dir.z))
        t.wait(2)

        local done, last_ms = 0, time_global()
        t.wait_until(function()
            local now = time_global()
            done = math.min(done + SPEED * (now - last_ms) / 1000, len)
            last_ms = now
            local k = done / len
            db.actor:set_actor_position(vector():set(from.x + (to.x - from.x) * k,
                                                     from.y + (to.y - from.y) * k,
                                                     from.z + (to.z - from.z) * k))
            return done >= len
        end, 60, "the walk")
        p:SetPeerVarOf(nick, PHASE, "walked")
        t.wait_until(function() return p:GetPeerVarOf(nick, ACK) == "walked" end, 60, "the peer's samples")

        local mark = #log_lines(t)
        p:SetPeerVarOf(nick, PHASE, "done")
        t.wait_until(function() return p:GetPeerCount() == 0 end, 90, "the peer to leave")
        t.wait(3)
        local lines = log_lines(t)
        t.check(hits(lines, mark, "[xrRazom] Peer disconnected: netid=") == 1, "the leaver's disconnect drained",
                hits(lines, mark, "[xrRazom] Peer disconnected: netid=") .. " lines")
        -- From the drain on: the transport closes the handle up to a frame before it.
        local drained = mark
        for i = mark + 1, #lines do
            if lines[i]:find("[xrRazom] Peer disconnected: netid=", 1, true) then drained = i break end
        end
        t.check(hits(lines, drained, "RELIABLE SEND FAILED") == 0, "the teardown sends nothing to the leaver",
                hits(lines, drained, "RELIABLE SEND FAILED") .. " failures")
        t.check(hits(lines, mark, "(unregistered)") == 0, "the closed connection is not drained twice",
                hits(lines, mark, "(unregistered)") .. " lines")
        p:SetPeerVarOf(nick, PHASE, "")
        p:SetPeerVarOf(nick, ACK, "")
    end,

    peer = function(t)
        local p = XrrPlayers()
        t.cmd("xrr_net_sim " .. REORDER)
        local ok, err = pcall(function()
            p:SetPeerVar(ACK, "ready")
            local sx, sz, dx, dz
            t.wait_until(function()
                sx, sz, dx, dz = p:GetPeerVar(PHASE):match("^walk|([^|]+)|([^|]+)|([^|]+)|([^|]+)$")
                return sx ~= nil
            end, 90, "the host's walk")
            sx, sz, dx, dz = tonumber(sx), tonumber(sz), tonumber(dx), tonumber(dz)

            local host
            t.wait_until(function()
                host = host_avatar()
                return host ~= nil
            end, 30, "the host's avatar")

            local function along()
                local pos = host:position()
                return (pos.x - sx) * dx + (pos.z - sz) * dz
            end
            -- Samples every frame until a second after the host reports the walk over.
            local best, worst_back, backs, settle_until = along(), 0, 0, nil
            t.wait_until(function()
                local a = along()
                if best - a > BACKSTEP_M then
                    backs = backs + 1
                    worst_back = math.max(worst_back, best - a)
                end
                best = math.max(best, a)
                if not settle_until and p:GetPeerVar(PHASE) == "walked" then
                    settle_until = time_global() + 1000
                end
                return settle_until ~= nil and time_global() >= settle_until
            end, 90, "the host's walk to end")
            t.check(best > MIN_WALK_M, "the host's avatar walked on the peer", string.format("%.1f m", best))
            t.check(backs == 0, "the host's avatar never stepped back under reorder",
                    string.format("%d step-backs, worst %.2f m", backs, worst_back))
            p:SetPeerVar(ACK, "walked")
            t.wait_until(function() return p:GetPeerVar(PHASE) == "done" end, 60, "the host's done")
        end)
        t.cmd("xrr_net_sim off")
        if not ok then error(err, 0) end
    end,
}
