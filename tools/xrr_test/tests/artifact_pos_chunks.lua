-- Host + peer: ARTIFACT_POS stays one packet per message and nothing past the 255th starves.
-- The host spawns 300 artefacts bound, through bind_anomaly_zone's tables, to an anomaly path
-- 25+ m away, so every one is due on every tick of the flight.
--   chunks  [RPC-out]: no ART_POS/u window averages past one chunk; one holds more sends than ticks
--   track   every artefact that moved on the host stands where the host's does on the peer, which
--           has no path for them: only ARTIFACT_POS moves its copies
local GO   = "xrr_t_apc_go"     -- host -> peer: "<step>|<payload>"
local DONE = "xrr_t_apc_done"   -- peer -> host: "<step>|<result>"
local POS  = "xrr_t_apc_pos"    -- host -> peer: snapshot parts, POS .. 1 .. n
local SECTION   = "af_pin"      -- af_base: can_be_controlled, so CanBeInvisible() holds
local ARTEFACTS = 300           -- more due entries than one u8 count holds
local GRID_ROW  = 20
local GRID_STEP = 0.6
local MIN_TRAVEL, MAX_TRAVEL = 25, 120
local MOVED_M   = 10            -- a host copy this far from its spawn spot discriminates
-- More than ARTEFACTS - 255 checked ids: a tick capped at 255 entries would leave some of them out.
local MOVED_NEEDED = 270
local TRACK_M   = 3
local CHUNK_WIRE_BYTES = 1100 + 1   -- XRR_BULK_CHUNK_BYTES + the type byte [RPC-out] counts
-- 25 ticks per 5 s window; a hitch drains the tick accumulator once per frame, hence the slack.
local TICKS_PER_WINDOW = 60
local PART_CHARS = 4000
local STATS = "[xrRazom][RPC-out]"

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

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

-- The zone binders' own artefact paths on this level, with their first point.
local function anomaly_paths()
    local out, seen = {}, {}
    for _, binder in pairs(db.anomaly_by_name) do
        for _, names in pairs(binder.path_table or {}) do
            for _, name in ipairs(names) do
                if not seen[name] and level.patrol_path_exists(name) then
                    seen[name] = true
                    local path = patrol(name)
                    out[#out + 1] = { name = name, pos = path:point(0), lvid = path:level_vertex_id(0) }
                end
            end
        end
    end
    return out
end

-- A path MIN_TRAVEL..max from `origin`, the one nearest the middle of that band.
local function path_in_band(paths, origin, max)
    local best, best_off
    for _, path in ipairs(paths) do
        local dist = origin:distance_to_xz(path.pos)
        local off = math.abs(dist - (MIN_TRAVEL + max) / 2)
        if dist >= MIN_TRAVEL and dist <= max and (not best or off < best_off) then best, best_off = path, off end
    end
    return best
end

local function pack_snapshot(ids)
    local parts, part = {}, {}
    local size = 0
    for _, id in ipairs(ids) do
        local object = level.object_by_id(id)
        local pos = object and object:position()
        local entry = pos and string.format("%d:%.1f:%.1f", id, pos.x, pos.z) or string.format("%d:x:x", id)
        if size + #entry + 1 > PART_CHARS then
            parts[#parts + 1] = table.concat(part, ",")
            part, size = {}, 0
        end
        part[#part + 1] = entry
        size = size + #entry + 1
    end
    parts[#parts + 1] = table.concat(part, ",")
    return parts
end

return {
    save    = "test_place",
    timeout = 420,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        local ids, parts_sent = {}, 0
        local home
        local read_ok, stats_value = pcall(function() return get_console():get_integer("xrr_rpc_stats") end)
        local stats_were = read_ok and tonumber(stats_value) or 0
        t.defer(function()
            for _, id in ipairs(ids) do
                bind_anomaly_zone.artefact_ways_by_id[id] = nil
                bind_anomaly_zone.artefact_points_by_id[id] = nil
                bind_anomaly_zone.parent_zones_by_artefact_id[id] = nil
                if alife_object(id) then alife_release_id(id) end
            end
            if home then db.actor:set_actor_position(home) end
            t.cmd("xrr_rpc_stats " .. stats_were)
            if nick then
                players:SetPeerVarOf(nick, GO, "")
                players:SetPeerVarOf(nick, DONE, "")
                for part = 1, parts_sent do players:SetPeerVarOf(nick, POS .. part, "") end
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 120, "the peer's avatar")

        local function ask(step, payload, sec)
            players:SetPeerVarOf(nick, DONE, "")
            players:SetPeerVarOf(nick, GO, step .. "|" .. (payload or ""))
            local result
            t.wait_until(function()
                result = players:GetPeerVarOf(nick, DONE):match("^" .. step .. "|(.*)$")
                return result ~= nil
            end, sec or 90, "the peer's " .. step)
            return result
        end
        local function send_snapshot(list)
            local parts = pack_snapshot(list)
            for part = 1, #parts do players:SetPeerVarOf(nick, POS .. part, parts[part]) end
            parts_sent = math.max(parts_sent, #parts)
            return #parts
        end

        -- Where: from the host if a path is in the band, else from a point that far from the nearest path.
        local actor = db.actor
        local max_travel = math.min(MAX_TRAVEL, alife():switch_distance() * 0.6)
        local paths = anomaly_paths()
        if #paths == 0 then t.fail("no anomaly zone path on " .. level.name()) end
        local origin = vector():set(actor:position())
        local target = path_in_band(paths, origin, max_travel)
        if not target then
            local nearest
            for _, path in ipairs(paths) do
                if not nearest or origin:distance_to_xz(path.pos) < origin:distance_to_xz(nearest.pos) then nearest = path end
            end
            local away = vector():set(origin.x - nearest.pos.x, 0, origin.z - nearest.pos.z)
            local vertex = level.vertex_in_direction(nearest.lvid, away, (MIN_TRAVEL + max_travel) / 2)
            origin = level.vertex_position(vertex)
            target = path_in_band({ nearest }, origin, max_travel)
            if not target then
                t.fail(string.format("no point %d-%d m from path %s on %s", MIN_TRAVEL, max_travel, nearest.name, level.name()))
            end
            home = vector():set(actor:position())
            actor:set_actor_position(origin)
        end
        t.log(string.format("path %s, %.0f m from the spawn spot", target.name, origin:distance_to_xz(target.pos)))
        local verdict = ask("come")
        t.check(verdict == "ok", "peer: came to the host", verdict)

        t.cmd("xrr_rpc_stats 1")
        local mark = #log_lines(t)

        -- The grid starts 3 m short of the spawn spot, toward the path.
        local toward = vector():set(target.pos.x - origin.x, 0, target.pos.z - origin.z):normalize()
        local side = vector():set(-toward.z, 0, toward.x)
        local lvid, gvid = actor:level_vertex_id(), actor:game_vertex_id()
        -- A pickup (an NPC gathering one) calls the zone back.
        local zone = { applying_force_xz = 200, applying_force_y = 400 }
        function zone:on_artefact_take(item)
            local id = type(item.id) == "number" and item.id or item:id()
            bind_anomaly_zone.artefact_ways_by_id[id] = nil
            bind_anomaly_zone.artefact_points_by_id[id] = nil
            bind_anomaly_zone.parent_zones_by_artefact_id[id] = nil
        end
        local spawned_at = {}
        for i = 0, ARTEFACTS - 1 do
            local row, col = math.floor(i / GRID_ROW), i % GRID_ROW
            local pos = vector():set(origin):mad(toward, 3 + row * GRID_STEP):mad(side, (col - GRID_ROW / 2) * GRID_STEP)
            pos.y = pos.y + 1
            local se = alife():create(SECTION, pos, lvid, gvid)
            if not se then t.fail("artefact " .. i .. " not created") end
            ids[#ids + 1] = se.id
            spawned_at[se.id] = pos
            bind_anomaly_zone.artefact_ways_by_id[se.id] = target.name
            bind_anomaly_zone.artefact_points_by_id[se.id] = 0
            bind_anomaly_zone.parent_zones_by_artefact_id[se.id] = zone
        end
        t.wait_until(function()
            for _, id in ipairs(ids) do if not level.object_by_id(id) then return false end end
            return true
        end, 60, "every artefact online on the host")

        local seen = ask("seen", tostring(send_snapshot(ids)), 120)
        t.check(seen == "ok", "peer: every artefact online on the peer", seen)

        -- Taken mid-flight, while every artefact is due on every tick.
        local moved_ids
        t.wait_until(function()
            moved_ids = {}
            for _, id in ipairs(ids) do
                local object = level.object_by_id(id)
                if object and t.flat_distance(object:position(), spawned_at[id]) >= MOVED_M then moved_ids[#moved_ids + 1] = id end
            end
            return #moved_ids >= MOVED_NEEDED
        end, 90, string.format("%d artefacts %d m along on the host", MOVED_NEEDED, MOVED_M))
        local track = ask("check", tostring(send_snapshot(moved_ids)), 60)
        t.check(track == "0", "track: every moved artefact stands where the host's does on the peer",
            string.format("%d moved; peer: %s", #moved_ids, tostring(track)))

        -- The flight covered at least one whole 5 s stats window.
        t.wait(6)
        local peers = math.max(players:GetPeerCount(), 1)
        local windows, worst_avg, most_sends = 0, 0, 0
        local lines = log_lines(t)
        for i = mark + 1, #lines do
            if lines[i]:find(STATS, 1, true) then
                local count, bytes = lines[i]:match("ART_POS/u:(%d+)%((%d+)B%)")
                if count then
                    count, bytes = tonumber(count), tonumber(bytes)
                    windows = windows + 1
                    worst_avg = math.max(worst_avg, bytes / count)
                    most_sends = math.max(most_sends, count / peers)
                end
            end
        end
        t.check(windows > 0, "chunks: [RPC-out] logged ART_POS/u")
        t.check(worst_avg <= CHUNK_WIRE_BYTES, "chunks: no ART_POS window averages past one chunk",
            string.format("%.0f B per send over %d windows", worst_avg, windows))
        t.check(most_sends > TICKS_PER_WINDOW, "chunks: a window held more ART_POS sends than ticks",
            string.format("%.0f sends per peer at most", most_sends))

        ask("end", nil, 30)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function read_snapshot(parts)
            local out = {}
            for part = 1, parts do
                for id, east, north in players:GetPeerVar(POS .. part):gmatch("(%d+):([^:,]+):([^:,]+)") do
                    out[#out + 1] = { id = tonumber(id), east = tonumber(east), north = tonumber(north) }
                end
            end
            return out
        end

        local function step(name, payload)
            if name == "come" then
                local host_id = host_avatar()
                if not host_id then return "no host avatar" end
                t.cmd("xrr_goto " .. host_id)
                local near = false
                for _ = 1, 20 do
                    local object = level.object_by_id(host_id)
                    near = object and t.flat_distance(object:position(), db.actor:position()) < 15
                    if near then break end
                    t.wait(0.5)
                end
                return near and "ok" or "still far from the host"
            end
            if name == "seen" then
                local snapshot = read_snapshot(tonumber(payload))
                local missing = 0
                for _ = 1, 120 do
                    missing = 0
                    for _, entry in ipairs(snapshot) do
                        if not level.object_by_id(entry.id) then missing = missing + 1 end
                    end
                    if missing == 0 then break end
                    t.wait(0.5)
                end
                if #snapshot == 0 then return "empty snapshot" end
                return missing == 0 and "ok" or (missing .. " of " .. #snapshot .. " missing")
            end
            if name == "check" then
                local bad, first = 0, {}
                for _, entry in ipairs(read_snapshot(tonumber(payload))) do
                    local object = level.object_by_id(entry.id)
                    local off = object and entry.east and t.flat_distance(object:position(), vector():set(entry.east, 0, entry.north))
                    if not off or off > TRACK_M then
                        bad = bad + 1
                        if #first < 8 then first[#first + 1] = string.format("%d@%s", entry.id, off and string.format("%.1f", off) or "none") end
                    end
                end
                return bad == 0 and "0" or (bad .. " off: " .. table.concat(first, " "))
            end
            return "unknown step"
        end

        local last = ""
        while true do
            local value
            t.wait_until(function()
                value = players:GetPeerVar(GO)
                return value ~= "" and value ~= last
            end, 240, "the host's next step")
            last = value
            local name, payload = value:match("^([^|]+)|(.*)$")
            if name == "end" then
                players:SetPeerVar(DONE, "end|ok")
                return
            end
            players:SetPeerVar(DONE, name .. "|" .. step(name, payload))
        end
    end,
}
