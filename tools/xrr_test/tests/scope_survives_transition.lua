-- Host + peer, save "test_place" (Zaton) -> Jupiter: the scope column of net/xrr_msg_table.h at
-- a cross-level LOAD_LEVEL. The peer holds its non-join-flow dispatch (xrr_test_hold_dispatch),
-- so what the host sends before its ChangeLevel is still queued when LOAD_LEVEL moves the drop
-- watermark. The peer's "dropped ... preceded LOAD_LEVEL" line must name CONT_READY dropped and
-- FORCED_TASK, MAP_SPOT_D, SQUAD_REG, ACHV_EARN and Q_REWARD kept; on Jupiter the kept ones have
-- applied, the reward's item landing once. The verdict names a task id nobody holds, so
-- OnForcedTaskState logs and returns: a real task ending on the peer is not judged here.
local READY  = "xrr_t_scope_ready"   -- peer -> host: "<run>:1" live on Zaton
local STASH  = "xrr_t_scope_stash"   -- host -> peer: "<run>:<box id>", marked
local SPOT   = "xrr_t_scope_spot"    -- peer -> host: "<run>:1" the mark arrived
local PHASE  = "xrr_t_scope_phase"   -- host -> peer: "<run>:hold"
local HELD   = "xrr_t_scope_held"    -- peer -> host: "<run>:1" holding, box requested
local SQUAD  = "xrr_t_scope_squad"   -- host -> peer (via PeerDb across the move): "<run>:<squad id>"
local DONE   = "xrr_t_scope_done"    -- peer -> host: "<run>:ok" / "<run>:fail"
local CARRIED = "xrr_t_scope_carried" -- peer, read back on Jupiter: "<run>:<reward items held>"
local KEYS   = { READY, STASH, SPOT, PHASE, HELD, SQUAD, DONE, CARRIED }

local SPOT_TYPE   = "treasure"
local TASK_ID     = "xrr_test_scope_task"
local REWARD_TASK = "xrr_test_scope_reward"
local REWARD_ITEM = "bandage"
local ACHIEVEMENT = "invictus"
local HOLD_FRAMES = 20000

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

local function first_index_after(lines, from, needle)
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- Sums the dropped and kept counts of every drop line after `from`.
local function drop_counts(lines, from)
    local dropped, kept = {}, {}
    local function add(into, list)
        for name, count in list:gmatch("([%w_]+):(%d+)") do
            into[name] = (into[name] or 0) + tonumber(count)
        end
    end
    for i = from + 1, #lines do
        local rest = lines[i]:match("inbound queue: dropped %d+ messages that preceded LOAD_LEVEL on the wire:(.*)$")
        if rest then
            local drop_part, kept_part = rest:match("^(.-)|%s*kept %d+:(.*)$")
            add(dropped, drop_part or rest)
            if kept_part then add(kept, kept_part) end
        end
    end
    return dropped, kept
end

-- A treasure box both worlds hold (non-creatures ride the save) and nothing marks yet.
local function unmarked_stash_box()
    for id in pairs(treasure_manager.caches or {}) do
        if alife_object(id) and level.map_has_object_spot(id, SPOT_TYPE) == 0 then return id end
    end
end

local function count_item(section)
    local count = 0
    db.actor:iterate_inventory(function(_, item) if item:section() == section then count = count + 1 end end, db.actor)
    return count
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and level.object_by_id(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if level.name() == "zaton" then
            t.wait_until(function() return hear(READY) == "1" end, 120, "the peer live on Zaton")

            local box = unmarked_stash_box()
            if not box then t.fail("no unmarked treasure box in this save") end
            level.map_add_object_spot_ser(box, SPOT_TYPE, "xrr_test scope stash")
            say(STASH, stamped(tostring(box)))
            t.wait_until(function() return hear(SPOT) == "1" end, 60, "the mark on the peer's map")

            say(PHASE, stamped("hold"))
            t.wait_until(function() return hear(HELD) == "1" end, 60, "the peer's hold and box request")
            local reply = "send_container_ready: id=" .. box .. " kind=0 "
            t.wait_until(function() return last_index(log_lines(t), reply) ~= nil end, 30,
                         "the CONTAINER_READY reply to the peer")

            -- Everything below lands in the peer's held queue, ahead of LOAD_LEVEL.
            XrrAlife():SendForcedTaskState(TASK_ID, 1)
            level.map_remove_object_spot(box, SPOT_TYPE)
            XrrPda():SendAchievementEarned(ACHIEVEMENT)
            -- Money 0: the CLIENT_READY restore overwrites a late credit, so only the item is judged.
            XrrAlife():SendQuestReward(REWARD_TASK, 0, REWARD_ITEM)
            local before = #log_lines(t)
            local smart = SIMBOARD.smarts_by_names["zat_sim_8"]
            local squad = smart and SIMBOARD:create_squad(smart, "stalker_sim_squad_novice")
            if not squad then t.fail("no squad created at zat_sim_8") end
            say(SQUAD, stamped(tostring(squad.id)))
            t.wait_until(function()
                local lines = log_lines(t)
                for i = before + 1, #lines do
                    local upserts = lines[i]:match("%[xrRazom%]%[SQD%] scan t=%d+: (%d+) upsert")
                    if upserts and tonumber(upserts) > 0 then return true end
                end
                return false
            end, 30, "a squad registry upsert after the new squad")

            local target = SIMBOARD.smarts_by_names["jup_b1"]
            local se = target and alife_object(target.id)
            if not se then t.fail("no jup_b1 smart terrain") end
            t.log("changing level to Jupiter with the peer's dispatch held")
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == "jupiter", "host on Jupiter", level.name())
        t.defer(function() for _, key in ipairs(KEYS) do say(key, "") end end)
        t.wait_until(function() return hear(DONE) ~= nil and hear(DONE) ~= "" end, 180, "the peer's verdict")
        t.check(hear(DONE) == "ok", "the peer judged the scope marks", tostring(hear(DONE)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end

        if level.name() == "zaton" then
            players:SetPeerVar(READY, stamped("1"))
            local box
            t.wait_until(function() box = tonumber(hear(STASH) or ""); return box ~= nil end, 120, "the host's stash box")
            t.wait_until(function() return level.map_has_object_spot(box, SPOT_TYPE) ~= 0 end, 30, "the stash mark")
            players:SetPeerVar(SPOT, stamped("1"))
            t.wait_until(function() return hear(PHASE) == "hold" end, 60, "the host's cue to hold")
            players:SetPeerVar(CARRIED, stamped(tostring(count_item(REWARD_ITEM))))
            t.cmd("xrr_test_hold_dispatch " .. HOLD_FRAMES)
            XrrWorld():RequestContainerContents(box, 0)
            players:SetPeerVar(HELD, stamped("1"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        local all_ok = true
        local function check(cond, what, detail)
            if not cond then all_ok = false end
            t.check(cond and true or false, what, detail)
        end

        check(level.name() == "jupiter", "peer on Jupiter", level.name())
        local box = tonumber(hear(STASH) or "")
        local squad
        t.wait_until(function() squad = tonumber(hear(SQUAD) or ""); return squad ~= nil end, 60,
                     "the squad id, restored from PeerDb")

        local lines = log_lines(t)
        local hold_on = last_index(lines, "[xrRazom][test] dispatch hold on")
        check(hold_on ~= nil, "the dispatch hold was set", "no hold line")
        hold_on = hold_on or 0
        local released = first_index_after(lines, hold_on, "dispatch hold released: LOAD_LEVEL moved the drop watermark")
        check(released ~= nil, "the hold ended at LOAD_LEVEL, not at its frame cap", "no release line")

        local dropped, kept = drop_counts(lines, hold_on)
        check((dropped.CONT_READY or 0) >= 1, "CONTAINER_READY dropped (LEVEL)", tostring(dropped.CONT_READY))
        check((kept.CONT_READY or 0) == 0, "CONTAINER_READY not kept", tostring(kept.CONT_READY))
        for _, name in ipairs({ "FORCED_TASK", "MAP_SPOT_D", "SQUAD_REG", "ACHV_EARN", "Q_REWARD" }) do
            check((kept[name] or 0) >= 1, name .. " kept (WORLD)", tostring(kept[name]))
            check((dropped[name] or 0) == 0, name .. " not dropped", tostring(dropped[name]))
        end

        -- Applied after the load, not before it.
        local verdict = first_index_after(lines, released or hold_on, "OnForcedTaskState player=")
        check(verdict ~= nil and lines[verdict]:find("task=" .. TASK_ID, 1, true) ~= nil,
              "the verdict applied on Jupiter", verdict and lines[verdict] or "no line")
        local deadline = time_global() + 20000
        while box and level.map_has_object_spot(box, SPOT_TYPE) ~= 0 and time_global() < deadline do t.wait(0.5) end
        check(box and level.map_has_object_spot(box, SPOT_TYPE) == 0, "the stash mark removed on Jupiter",
              "box " .. tostring(box))
        local anchor = squad and XrrAlife():SquadAnchor(squad)
        check(anchor ~= nil and anchor ~= 65535, "the new squad is in the peer's registry", tostring(anchor))

        local live = first_index_after(lines, released or hold_on, "[xrRazom] set_game_loaded(true)")
        local reward = live and first_index_after(lines, live, "OnQuestReward task=" .. REWARD_TASK)
        check(reward ~= nil, "the reward applied after the peer went live on Jupiter",
              live and "no reward line" or "no live line")
        local carried = tonumber(hear(CARRIED) or "")
        deadline = time_global() + 20000
        while carried and count_item(REWARD_ITEM) < carried + 1 and time_global() < deadline do t.wait(0.5) end
        check(carried ~= nil and count_item(REWARD_ITEM) == carried + 1, "the reward's " .. REWARD_ITEM .. " arrived once",
              tostring(carried) .. " -> " .. tostring(count_item(REWARD_ITEM)))

        for _, needle in ipairs({ "has no case on the", "Malformed message", "[xrRazom][SQD] unknown sub-action" }) do
            local hits = 0
            for i = hold_on + 1, #lines do
                if lines[i]:find(needle, 1, true) then hits = hits + 1 end
            end
            check(hits == 0, "no '" .. needle .. "' line since the hold", hits .. " line(s)")
        end

        players:SetPeerVar(DONE, stamped(all_ok and "ok" or "fail"))
        t.wait(3)
    end,
}
