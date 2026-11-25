-- Host + peer, save "29": a role mark the peer tracked before a host save load is shown
-- again after it. The host spawns a stalker by the actor and puts a role spot on it; once
-- the peer shows it, the host saves and loads. The stalker's logic setup drops the spot on
-- the host, so the host marks it again in the new world, and the peer, rejoined into a
-- world with no spot, must apply that mark although the same id was tracked before.
-- A plain sim stalker has no level_spot: the peer's mirror cannot place the spot itself.
-- Each role tells its entries apart by its own marker lines: the log is per launch.
local IDS       = "xrr_t_rmark_ids"    -- host -> peer: "<run>:<npc id>,<squad id>"
local DONE      = "xrr_t_rmark_done"   -- peer -> host: "<run>:ok" / "<run>:<what failed>"
local HOST_MARK = "xrr_t_rmark_host"   -- host -> peer: "<run>:delta" / "<run>:kept", the host's mark after the load
local SAVE = "xrr_test_role_marks"
local SPOT = "ui_pda2_special_location"
local SQUAD_SECTION = "stalker_sim_squad_novice_3_4"

local LOADING = "[xrr_test][host] role_marks_after_save_load: loading"
local MARKED  = "[xrr_test][peer] role_marks_after_save_load: mark shown"

local LOAD_LEVEL   = "[xrRazom] LOAD_LEVEL | target="
local JOIN_SPOTS   = "[xrRazom][PDA] JOIN_MAP_SPOTS recv: count="
local SESSION_END  = "[xrRazom][PDA] session end"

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

local function obj(id) return id and level.object_by_id(id) end
local function has_spot(id) return id and level.map_has_object_spot(id, SPOT) ~= 0 end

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

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function split_ids(text)
    local npc, squad = (text or ""):match("^(%d+),(%d+)$")
    return tonumber(npc), tonumber(squad)
end

return {
    save         = "29",
    timeout      = 500,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if not last_index(log_lines(t), LOADING) then
            t.wait_until(function()
                return t.flat_distance(obj(avatar):position(), db.actor:position()) < 15
            end, 120, "the peer's avatar next to the host")
            local squad, npc
            t.defer(function()
                if has_spot(npc) then level.map_remove_object_spot(npc, SPOT) end
                if squad then squad:remove_squad() end
            end)
            local actor = db.actor
            local lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 8)
            squad = alife_create(SQUAD_SECTION, level.vertex_position(lvid), lvid, actor:game_vertex_id())
            if not squad then t.fail("squad create failed") end
            -- Targeting itself keeps the squad where it spawned (sim_squad_scripted:get_script_target).
            squad.scripted_target = tostring(squad.id)
            squad:create_npc(nil, level.vertex_position(lvid), lvid, actor:game_vertex_id())
            for member in squad:squad_members() do npc = npc or member.id end
            if not npc then t.fail("the squad has no member") end
            t.wait_until(function() return obj(npc) ~= nil and squad.online end, 60, "the squad online on the host")
            obj(npc):force_set_goodwill(5000, db.actor)
            obj(npc):force_set_goodwill(5000, obj(avatar))

            level.map_add_object_spot_ser(npc, SPOT, "")
            say(IDS, stamped(npc .. "," .. squad.id))
            t.wait_until(function() return last_index(log_lines(t), "send ROLE_ADD srv=" .. npc .. " ") ~= nil end, 30,
                         "the host's ROLE_ADD")
            t.wait_until(function() return hear(DONE) == "marked" end, 60, "the mark on the peer's map")
            say(DONE, "")

            t.cmd("save " .. SAVE)
            t.log("role_marks_after_save_load: loading " .. SAVE)
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        local npc, squad_id = split_ids(hear(IDS))
        t.defer(function()
            if npc and has_spot(npc) then level.map_remove_object_spot(npc, SPOT) end
            local squad = squad_id and alife_object(squad_id)
            if squad then squad:remove_squad() end
            say(IDS, "")
            say(DONE, "")
            say(HOST_MARK, "")
        end)
        if not npc then t.fail("the ids did not survive the load") end

        t.wait_until(function() return obj(npc) ~= nil end, 60, "the stalker online on the host")
        -- stalker_generic.reset_show_spot, run by the logic setup at net_spawn, removes the
        -- stored spot and re-adds only a level_spot; the wait lets it run first.
        t.wait(3)
        local route = "kept"
        if not has_spot(npc) then
            route = "delta"
            level.map_add_object_spot_ser(npc, SPOT, "")
            t.wait_until(function()
                local lines = log_lines(t)
                local loading = last_index(lines, LOADING)
                return loading and first_index_after(lines, loading, "send ROLE_ADD srv=" .. npc .. " ") ~= nil
            end, 30, "the host's ROLE_ADD after the load")
        end
        -- A miss here is a host-side failure: the peer's verdict would prove nothing.
        if not has_spot(npc) then t.fail("the host has no role spot on npc " .. npc .. " after the load") end
        t.log("role_marks_after_save_load: host mark after the load via " .. route)
        say(HOST_MARK, stamped(route))

        t.wait_until(function()
            local verdict = hear(DONE)
            return verdict ~= nil and verdict ~= "" and verdict ~= "marked"
        end, 180, "the peer's verdict")
        t.check(has_spot(npc), "the host kept the role spot until the peer's verdict", "npc " .. npc)
        t.check(hear(DONE) == "ok", "the peer shows the mark after the load", tostring(hear(DONE)))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end
        local npc
        t.wait_until(function() npc = split_ids(hear(IDS)); return npc ~= nil end, 180, "the host's stalker")

        local lines = log_lines(t)
        local marked = last_index(lines, MARKED)
        if not marked then
            t.wait_until(function() return has_spot(npc) end, 60, "the role mark before the save")
            t.log("role_marks_after_save_load: mark shown on " .. npc)
            players:SetPeerVar(DONE, stamped("marked"))
            t.wait(1e6)   -- the host loads; this VM dies with the DETACH
        end

        local failed
        local function check(cond, what, detail)
            if not cond then failed = failed or what end
            t.check(cond and true or false, what, detail)
        end
        local function verdict()
            players:SetPeerVar(DONE, stamped(failed or "ok"))
            t.wait(3)
        end

        -- A session end clears every tracked set, the old one too: a pass would prove nothing.
        check(first_index_after(lines, marked, SESSION_END) == nil, "the session lasted through the load")
        local load_level = first_index_after(lines, marked, LOAD_LEVEL)
        check(load_level ~= nil, "the host's load reached the peer as LOAD_LEVEL")
        if failed then return verdict() end

        -- Where the rejoin lands the peer is not pinned; the stalker stands by the host.
        local host_avatar
        for i = 1, players:GetPeerCount() do
            if players:IsPeerHostAt(i) then host_avatar = obj(players:GetPeerLocalIdAt(i)) end
        end
        if host_avatar and t.flat_distance(host_avatar:position(), db.actor:position()) > 30 then
            t.cmd("xrr_goto " .. host_avatar:id())
        end
        t.wait_until(function() return obj(npc) ~= nil end, 90, "the stalker's mirror after the rejoin")
        t.wait_until(function()
            return first_index_after(log_lines(t), load_level, JOIN_SPOTS) ~= nil
        end, 90, "the join bulk's map spots")
        local route
        t.wait_until(function() route = hear(HOST_MARK); return route ~= nil and route ~= "" end, 90,
                     "the host's mark after the load")

        local deadline = time_global() + 20000
        while not has_spot(npc) and time_global() < deadline do t.wait(0.5) end
        -- A mirror's logic setup could strip the spot again right after the apply.
        if has_spot(npc) then t.wait(3) end
        lines = log_lines(t)
        if route == "delta" then
            check(first_index_after(lines, load_level, "MAP_SPOT_DELTA ROLE_ADD srv=" .. npc .. " ") ~= nil,
                  "the host's ROLE_ADD after the load reached the peer")
        end
        check(first_index_after(lines, load_level, "gave up on role srv=" .. npc .. " ") == nil,
              "the mark did not expire parked")
        check(has_spot(npc), "the role mark is back after the load", "npc " .. npc .. " via " .. route)
        verdict()
    end,
}
