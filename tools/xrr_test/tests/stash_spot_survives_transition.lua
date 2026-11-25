-- Host + peer, save "test_place" (Zaton) -> Jupiter: a stash spot survives the peer's own level
-- change, and a remove the host sends while the peer is not Ready still reaches it (MAP_SPOT_DELTA
-- reaches WORLD), since the join bulk only adds.
-- The host marks two Zaton treasure boxes: KEPT stays marked, GONE is unmarked on Jupiter while the
-- held CLIENT_READY leaves the peer not Ready, by a callback this file registers on the host's
-- Jupiter load. Both checks read the peer's log after its LOAD_LEVEL, where `placed host=<id>` means
-- the spot was absent and the bulk re-added it.
--   "the stash spot survived the peer's level change": PASS = KEPT is on the map, never re-placed.
--   "a stash spot the host removed during the peer's load is gone on the peer": PASS = GONE is off
--   the map; judged only when KEPT survived.
local CHANGING = "stash_spot_survives_transition: changing level with the CLIENT_READY hold armed"
local DEST_LEVEL = "jupiter"
local DEST_SMART = "jup_b1"
local SPOT = "treasure"
local HOLD_FRAMES = 20000
local HELD_SEC   = 180   -- the host's first update to the held CLIENT_READY: the peer's load
local SENT_SEC   = 5     -- the remove to the hold's release

local READY = "xrr_t_ssst_ready"   -- peer -> host: "<run>:1" live on Zaton
local BOXES = "xrr_t_ssst_boxes"   -- host -> peer: "<run>:<kept>,<gone>"
local SEEN  = "xrr_t_ssst_seen"    -- peer -> host: "<run>:1" both marks arrived
local DONE  = "xrr_t_ssst_done"    -- peer -> host: "<run>:<verdict>"
local KEYS  = { READY, BOXES, SEEN, DONE }

local HOLD_ON   = "[xrRazom][test] CLIENT_READY hold on"
local HELD      = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF  = "[xrRazom][test] CLIENT_READY hold off"
local PROCESSED = "[xrRazom][Server] Client ready: id="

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

local function has_spot(id) return id ~= nil and level.map_has_object_spot(id, SPOT) ~= 0 end
local function sent_needle(id)    return "[xrRazom][PDA] send STASH_REMOVE srv=" .. id .. " spot=" .. SPOT .. " " end
local function placed_needle(id)  return "apply_stash_add: placed host=" .. id .. " spot=" .. SPOT .. " " end
local function parked_needle(id)  return "apply_stash_add: parked host=" .. id .. " spot=" .. SPOT .. " " end
local function removed_needle(id) return "apply_stash_remove: marker removed host=" .. id .. " spot=" .. SPOT end
local function pruned_needle(id)  return "stash anchor pruned: host=" .. id .. " spot=" .. SPOT .. " " end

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

local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function peer_nick()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i) end
    end
end

-- Two unmarked treasure boxes on the level being left; non-creatures ride the cut and the peer's save.
local function unmarked_boxes_here()
    local graph = game_graph()
    local here = graph:vertex(db.actor:game_vertex_id()):level_id()
    local found = {}
    for id in pairs(treasure_manager.caches or {}) do
        local se = alife_object(id)
        if se and graph:vertex(se.m_game_vertex_id):level_id() == here and not has_spot(id) then
            found[#found + 1] = id
            if #found == 2 then return found[1], found[2] end
        end
    end
end

-- Host, destination level: written by drive_window, read by host(t) once the peer is Ready.
-- The peer has no avatar inside the window, so the box ids come from the marker line.
local window = {}

local next_poll = 0
local function drive_window()
    if time_global() < next_poll then return end
    next_poll = time_global() + 500
    -- The previous poll's flush has been written by now.
    local lines = read_log()
    flush()
    local function stop(why)
        window.error = why
        window.done = true
        exec_console_cmd("xrr_test_hold_client_ready 0")
        UnregisterScriptCallback("actor_on_update", drive_window)
    end
    window.started = window.started or time_global()
    local mark = last_index(lines, CHANGING)
    if not mark then
        if time_global() - window.started > 5000 then stop("no transition marker in this launch") end
        return
    end
    if not window.gone then
        window.kept, window.gone = lines[mark]:match("kept=(%d+) gone=(%d+)")
        window.kept, window.gone = tonumber(window.kept), tonumber(window.gone)
        if not window.gone then return stop("no box ids in the transition marker") end
    end
    if not window.held_at then
        window.held_at = first_after(lines, mark, HELD)
        if not window.held_at then
            if time_global() - window.started > HELD_SEC * 1000 then stop("no CLIENT_READY was held") end
            return
        end
        window.processed_before = first_after(lines, mark, PROCESSED) ~= nil
        window.avatars = XrrPlayers():GetPeerCount()
        window.kept_on_host = has_spot(window.kept)
        window.had_gone = has_spot(window.gone)
        level.map_remove_object_spot(window.gone, SPOT)
        window.removed = not has_spot(window.gone)
        window.removed_time = time_global()
        return
    end
    -- Logged inside map_remove_object_spot, before the reach fan-out: the hook ran, not a delivery.
    window.sent = first_after(lines, window.held_at, sent_needle(window.gone)) ~= nil
    if window.sent or time_global() - window.removed_time > SENT_SEC * 1000 then stop(nil) end
end

if (cli_arg("xrr_role") or "host") == "host" and level.present() and level.name() == DEST_LEVEL then
    RegisterScriptCallback("actor_on_update", drive_window)
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick
        t.wait_until(function() nick = peer_nick(); return nick and nick ~= "" end, 120, "the peer's nickname")
        local function say(key, value) players:SetPeerVarOf(nick, key, stamped(value)) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end
        t.defer(function() t.cmd("xrr_test_hold_client_ready 0") end)

        if level.name() == "zaton" then
            t.wait_until(function() return hear(READY) == "1" end, 120, "the peer live on Zaton")
            local kept, gone = unmarked_boxes_here()
            if not gone then t.fail("fewer than two unmarked treasure boxes on Zaton in this save") end
            t.defer(function()
                for _, id in ipairs({ kept, gone }) do
                    if has_spot(id) then level.map_remove_object_spot(id, SPOT) end
                end
            end)
            level.map_add_object_spot_ser(kept, SPOT, "xrr_test kept stash")
            level.map_add_object_spot_ser(gone, SPOT, "xrr_test removed stash")
            say(BOXES, kept .. "," .. gone)
            t.wait_until(function() return hear(SEEN) == "1" end, 60, "both marks on the peer's map")

            local before = #log_lines(t)
            t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
            t.wait_until(function() return first_after(log_lines(t), before, HOLD_ON) ~= nil end, 10,
                         "the CLIENT_READY hold (is the hook registered?)")

            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local se = target and alife_object(target.id)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            t.log(string.format("%s kept=%d gone=%d", CHANGING, kept, gone))
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        t.defer(function()
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
            for _, id in ipairs({ window.kept, window.gone }) do
                if id and has_spot(id) then level.map_remove_object_spot(id, SPOT) end
            end
        end)
        t.wait_until(function() return window.done end, 30, "the window driver")
        t.check(window.error == nil, "the window driver ran to the end", window.error)
        -- Without these the peer's verdict proves nothing.
        t.check(window.processed_before == false, "no CLIENT_READY processed before the hold",
                tostring(window.processed_before))
        t.check(window.avatars == 0, "the peer had no avatar here inside the window", tostring(window.avatars))
        t.check(window.kept_on_host == true and window.had_gone == true, "host: both marks crossed its own level change",
                string.format("kept=%s gone=%s", tostring(window.kept_on_host), tostring(window.had_gone)))
        t.check(window.removed == true, "host: the mark came off inside the window", tostring(window.removed))
        t.log("stash_spot_survives_transition: the remove's MAP_SPOT_DELTA hook ran inside the window: "
              .. tostring(window.sent))

        local lines = log_lines(t)
        local mark = last_index(lines, CHANGING) or 0
        local held = first_after(lines, mark, HELD)
        local released = held and first_after(lines, held, HOLD_OFF)
        local processed = first_after(lines, mark, PROCESSED)
        t.check(released ~= nil and processed ~= nil and released < processed,
                "the remove went in inside the window, the CLIENT_READY was processed after it",
                string.format("held=%s released=%s processed=%s", tostring(held), tostring(released), tostring(processed)))

        t.wait_until(function() return hear(DONE) ~= nil and hear(DONE) ~= "" end, 180, "the peer's verdict")
        t.log("stash_spot_survives_transition: peer verdict " .. hear(DONE))
        -- Re-adding GONE before its remove reaches the peer as an add and a remove: a stale copy there goes too.
        if window.gone and not has_spot(window.gone) then
            level.map_add_object_spot_ser(window.gone, SPOT, "")
            level.map_remove_object_spot(window.gone, SPOT)
        end
        if window.kept and has_spot(window.kept) then level.map_remove_object_spot(window.kept, SPOT) end
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end

        if level.name() == "zaton" then
            players:SetPeerVar(READY, stamped("1"))
            local ids
            t.wait_until(function()
                ids = hear(BOXES)
                return ids ~= nil and ids:find("^%d+,%d+$") ~= nil
            end, 120, "the host's boxes")
            local kept, gone = ids:match("^(%d+),(%d+)$")
            kept, gone = tonumber(kept), tonumber(gone)
            t.wait_until(function() return has_spot(kept) and has_spot(gone) end, 30, "both stash marks")
            players:SetPeerVar(SEEN, stamped("1"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        -- Never unmark a box here: a peer's stash remove reports a pack-up to the host.
        local failed
        local function check(cond, what, detail)
            if not cond then failed = failed or what end
            return t.check(cond and true or false, what, detail)
        end

        check(level.name() == DEST_LEVEL, "peer on " .. DEST_LEVEL, level.name())
        local kept, gone = (hear(BOXES) or ""):match("^(%d+),(%d+)$")
        kept, gone = tonumber(kept), tonumber(gone)
        if not gone then t.fail("the box ids did not survive the level change") end

        local lines = log_lines(t)
        local from = last_index(lines, "[xrRazom] LOAD_LEVEL | target=" .. DEST_LEVEL .. " lvid=")
        if not from then t.fail("the transition's LOAD_LEVEL is not in the log") end
        t.wait_until(function()
            lines = log_lines(t)
            return first_after(lines, from, "[xrRazom][PDA] JOIN_STASH_SPOTS recv: count=") ~= nil
        end, 60, "the join's stash bulk")
        -- A parked add lands on the stash tick.
        t.wait(3)
        lines = log_lines(t)

        local function facts(id)
            return {
                present = has_spot(id),
                placed  = first_after(lines, from, placed_needle(id)),
                parked  = first_after(lines, from, parked_needle(id)),
                removed = first_after(lines, from, removed_needle(id)),
                pruned  = first_after(lines, from, pruned_needle(id)),
            }
        end
        local function describe(name, id, fact)
            return string.format("%s=%d present=%s placed=%s parked=%s removed=%s pruned=%s", name, id,
                tostring(fact.present), tostring(fact.placed), tostring(fact.parked), tostring(fact.removed),
                tostring(fact.pruned))
        end
        local kept_fact, gone_fact = facts(kept), facts(gone)
        local detail = describe("kept", kept, kept_fact) .. " | " .. describe("gone", gone, gone_fact)
        t.log("stash_spot_survives_transition: " .. detail)

        local survived = kept_fact.present and not kept_fact.placed
        check(survived, "the stash spot survived the peer's level change", detail)
        local verdict = "survived=" .. tostring(survived)
        -- An add for the removed box after LOAD_LEVEL means the host still sent it: no stale case.
        local resent = gone_fact.placed or gone_fact.parked
        if survived and not resent then
            check(not gone_fact.present, "a stash spot the host removed during the peer's load is gone on the peer", detail)
            verdict = verdict .. " removed_gone=" .. tostring(not gone_fact.present)
        else
            t.log("a stash spot the host removed during the peer's load is gone on the peer: not judged, "
                  .. (resent and "the host re-sent the removed box" or "the kept spot did not survive"))
            verdict = verdict .. " removed_gone=not_judged"
        end
        players:SetPeerVar(DONE, stamped(verdict))
        t.wait(3)
    end,
}
