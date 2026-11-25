-- Host + peer, save "29": evidence on whether a companion flag the host removes leaves the mirror.
--   A  a squad stalker recruited and dismissed by the vanilla dialog actions, mirror online. PASS: the gate holds.
--   B  a lone stalker's raw flag, removed while its mirror is offline here. The mirror only follows the host's
--      edges and an offline host NPC's info change sends nothing, so the peer holds its dispatch across the
--      host's online edge and remove: both dispatch before the mirror spawns. FAIL of "the flag stays removed"
--      means the remove missed the peer's info registry; its PASS counts only with the window check's PASS,
--      else it is logged as not judged.
--   C  after a host save load, the sets the join builds on the mirrors equal the ones the deltas built.
local IDS         = "xrr_t_cfd_ids"         -- host -> peer: "<run>:<npc>,<squad>,<lone>"
local PHASE       = "xrr_t_cfd_phase"       -- host -> peer: "<run>:<name>|<payload>"
local RESULT      = "xrr_t_cfd_result"      -- peer -> host: "<run>:<name>|ok/fail/void"
local PEER_SET    = "xrr_t_cfd_peer_set"    -- peer -> host: "<run>:<npc set>;<lone set>", before the load
local HOST_BEFORE = "xrr_t_cfd_host_before" -- host: "<run>:<npc set>;<lone set>", before the save
local HOST_SET    = "xrr_t_cfd_host_set"    -- host -> peer: the same, after the load
local KEYS = { IDS, PHASE, RESULT, PEER_SET, HOST_BEFORE, HOST_SET }
local ABORTED = "aborted"   -- the PHASE name the host's defer leaves when it ends early

local FLAG      = "npcx_is_companion"
local KEEP_FLAG = "npcx_beh_distance_far"   -- read only for companions: keeps the recruit's set non-empty
local SAVE          = "xrr_test_companion_flags"
local SQUAD_SECTION = "stalker_sim_squad_novice"
local STALKER       = "sim_default_stalker_0"
local SWITCH_DISTANCE = 40
local HOLD_FRAMES = 20000
local HOLD_SEC    = 45   -- the peer's dispatch hold; the host must bring the stalker home inside it
local HOME_SEC    = 30
local STRIP_SEC   = 10

local LOADING = "[xrr_test][host] companion_flag_dismiss: loading"
local MARKED  = "[xrr_test][peer] companion_flag_dismiss: sets recorded"
local HOLD_ON = "[xrRazom][test] dispatch hold on"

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

local function split_ids(text)
    local ids = {}
    for digits in (text or ""):gmatch("%d+") do ids[#ids + 1] = tonumber(digits) end
    return ids
end

local function split_sets(text)
    return (text or ""):match("^([^;]*);(.*)$")
end

-- The a-life info registry: the store an online object's has_info reads too.
local function npcx_set(id)
    local names = {}
    alife():iterate_info(id, function(_, name)
        if name:sub(1, 5) == "npcx_" then names[#names + 1] = name end
    end)
    table.sort(names)
    return table.concat(names, ",")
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

local function wait_logged(t, from, sec, what, needle)
    local deadline = time_global() + sec * 1000
    while not first_index_after(log_lines(t), from, needle) do
        if time_global() > deadline then t.fail("no log line: " .. what) end
    end
end

-- True once `pred()` holds, false at the deadline; never fails the test.
local function within(t, sec, pred)
    local deadline = time_global() + sec * 1000
    local hit = false
    t.wait_until(function()
        hit = pred() and true or false
        return hit or time_global() >= deadline
    end, sec + 10, "a bounded poll")
    return hit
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

-- The nearest smart terrain on this level at least `dist` metres from `from`: a
-- straight-line probe stops at the first wall.
local function far_smart(from_obj, dist)
    local graph = game_graph()
    local here = graph:vertex(from_obj:game_vertex_id()):level_id()
    local best, best_distance
    for id in pairs(SIMBOARD.smarts) do
        local se = alife_object(id)
        if se and graph:vertex(se.m_game_vertex_id):level_id() == here then
            local distance = level.vertex_position(se.m_level_vertex_id):distance_to(from_obj:position())
            if distance >= dist and (not best_distance or distance < best_distance) then best, best_distance = se, distance end
        end
    end
    return best
end

-- Peer

local function phase_is(name)
    return (unstamp(XrrPlayers():GetPeerVar(PHASE)) or ""):match("^([^|]+)|") == name
end

-- Run alone, a peer hears the host's abort only through this phase.
local function peer_wait_phase(t, name, timeout)
    local payload
    t.wait_until(function()
        local phase_name, rest = (unstamp(XrrPlayers():GetPeerVar(PHASE)) or ""):match("^([^|]+)|(.*)$")
        if phase_name == ABORTED then t.fail("the host aborted before the " .. name .. " phase") end
        if phase_name == name then payload = rest return true end
        return false
    end, timeout or 180, "the host's " .. name .. " phase")
    return payload
end

local function peer_report(name, verdict)
    XrrPlayers():SetPeerVar(RESULT, stamped(name .. "|" .. verdict))
end

local function peer_first_entry(t)
    t.defer(function() t.cmd("xrr_test_hold_dispatch 0") end)
    local home = host_avatar()
    if not home then t.fail("no host avatar") end
    t.cmd("xrr_goto " .. home)

    -- A
    local npc = tonumber(peer_wait_phase(t, "A_given"))
    t.wait_until(function() return obj(npc) and obj(npc):has_info(FLAG) end, 30, "the recruit's flag on its mirror")
    peer_report("A_given", "ok")
    peer_wait_phase(t, "A_removed")
    local stripped = within(t, STRIP_SEC, function() return obj(npc) and not obj(npc):has_info(FLAG) end)
    local ok = t.check(stripped and not alife():has_info(npc, FLAG), "A: the dismiss strips the flag from the online mirror",
        string.format("object=%s registry=%s", tostring(obj(npc) and obj(npc):has_info(FLAG)),
            tostring(alife():has_info(npc, FLAG))))
    peer_report("A_removed", ok and "ok" or "fail")

    -- B
    local lone = tonumber(peer_wait_phase(t, "B_given"))
    t.wait_until(function() return obj(lone) and obj(lone):has_info(FLAG) end, 60, "the flag on the lone stalker's mirror")
    peer_report("B_given", "ok")
    peer_wait_phase(t, "B_away")
    t.wait_until(function() return not obj(lone) end, 30, "the lone stalker's mirror offline here")
    t.check(alife_object(lone) ~= nil, "B: the offline mirror's record is kept here")
    t.log("B: this peer's registry holds " .. FLAG .. " while the mirror is offline: "
        .. tostring(alife():has_info(lone, FLAG)))
    local mark = #log_lines(t)
    t.cmd("xrr_test_hold_dispatch " .. HOLD_FRAMES)
    wait_logged(t, mark, 10, "the dispatch hold (is the hook registered?)", HOLD_ON)
    -- Sends still go up while held; nothing the host sends is dispatched until the release.
    peer_report("B_away", "ok")
    t.wait(HOLD_SEC)
    t.cmd("xrr_test_hold_dispatch 0")

    -- The host's B_sent phase follows its remove on the stream: heard on an earlier tick than
    -- the mirror's spawn, the remove was dispatched while the mirror was offline.
    local tick, sent_tick, online_tick, registry_at_sent = 0, nil, nil, nil
    t.wait_until(function()
        tick = tick + 1
        if not online_tick and obj(lone) then online_tick = tick end
        if not sent_tick and phase_is("B_sent") then
            sent_tick = tick
            if not online_tick then registry_at_sent = alife():has_info(lone, FLAG) end
        end
        return sent_tick ~= nil and online_tick ~= nil
    end, 90, "the host's remove and the mirror's online")
    t.wait(3)
    local window = sent_tick < online_tick
    local on_object = obj(lone) ~= nil and obj(lone):has_info(FLAG)
    local in_registry = alife():has_info(lone, FLAG)
    local detail = string.format("sent at tick %d, mirror online at tick %d, registry at the remove=%s, object=%s registry=%s",
        sent_tick, online_tick, tostring(registry_at_sent), tostring(on_object), tostring(in_registry))
    t.check(window, "B: the remove was dispatched while the mirror was offline here", detail)
    if registry_at_sent ~= nil then
        t.check(not registry_at_sent, "B: the remove cleared the offline mirror's flag in this peer's registry", detail)
    end
    local verdict = "void"
    if on_object or in_registry then
        t.check(false, "B: the flag stays removed after the mirror comes back online", detail)
        verdict = "fail"
    elseif window then
        t.check(true, "B: the flag stays removed after the mirror comes back online", detail)
        verdict = "ok"
    else
        t.log("B: the flag stays removed after the mirror comes back online: not judged, the remove landed after the mirror's online")
    end
    peer_report("B_sent", verdict)

    -- C, before the load
    local ids = split_ids(peer_wait_phase(t, "record"))
    npc, lone = ids[1], ids[2]
    t.wait_until(function() return obj(npc) and obj(npc):has_info(KEEP_FLAG) end, 30, "the kept flag on the recruit's mirror")
    local sets = npcx_set(npc) .. ";" .. npcx_set(lone)
    XrrPlayers():SetPeerVar(PEER_SET, stamped(sets))
    t.log("companion_flag_dismiss: sets recorded " .. sets)
    peer_report("record", "ok")
    peer_wait_phase(t, "never", 1e6)   -- the host loads; this VM dies with the DETACH
end

local function peer_after_load(t, marked, lines)
    local players = XrrPlayers()
    local function hear(key) return unstamp(players:GetPeerVar(key)) end
    local failed
    local function check(cond, what, detail)
        if not cond then failed = failed or what end
        return t.check(cond and true or false, what, detail)
    end

    -- A session end clears XrrNpcInfoSync's map with the world: a pass would prove nothing.
    check(first_index_after(lines, marked, "[xrRazom][PDA] session end") == nil, "the session lasted through the load")
    check(first_index_after(lines, marked, "[xrRazom] LOAD_LEVEL | target=") ~= nil,
        "the host's load reached the peer as LOAD_LEVEL")
    peer_wait_phase(t, "check", 240)
    local ids = split_ids(hear(IDS))
    local npc, lone = ids[1], ids[3]
    if not (npc and lone) then t.fail("the ids did not survive the load") end

    local home = host_avatar()
    if home and obj(home) and t.flat_distance(obj(home):position(), db.actor:position()) > 30 then
        t.cmd("xrr_goto " .. home)
    end
    t.wait_until(function() return obj(npc) ~= nil and obj(lone) ~= nil end, 90, "both mirrors after the rejoin")
    t.wait(3)
    local joined_npc, joined_lone = npcx_set(npc), npcx_set(lone)
    local deltas_npc, deltas_lone = split_sets(hear(PEER_SET))
    local host_npc, host_lone = split_sets(hear(HOST_SET))
    check(joined_npc == deltas_npc, "join equals deltas: the recruit's mirror",
        string.format("deltas=[%s] join=[%s] host=[%s]", tostring(deltas_npc), joined_npc, tostring(host_npc)))
    check(joined_lone == deltas_lone, "join equals deltas: the lone stalker's mirror (a phase B failure shows here too)",
        string.format("deltas=[%s] join=[%s] host=[%s]", tostring(deltas_lone), joined_lone, tostring(host_lone)))
    check(joined_npc == host_npc and joined_lone == host_lone, "the rejoined mirrors carry the host's sets",
        string.format("join=[%s];[%s] host=[%s];[%s]", joined_npc, joined_lone, tostring(host_npc), tostring(host_lone)))
    peer_report("check", failed and "fail" or "ok")
    t.wait(3)
end

return {
    save         = "29",
    timeout      = 700,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, stamped(value)) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end
        local function phase(name, payload, timeout)
            players:SetPeerVarOf(nick, RESULT, "")
            say(PHASE, name .. "|" .. (payload or ""))
            local verdict
            t.wait_until(function()
                verdict = hear(RESULT)
                return verdict ~= nil and verdict:find("^" .. name .. "|") ~= nil
            end, timeout or 90, "the peer's verdict on " .. name)
            return verdict:match("|(.*)$")
        end

        if not last_index(log_lines(t), LOADING) then
            t.wait_until(function()
                return t.flat_distance(obj(avatar):position(), db.actor:position()) < 15
            end, 120, "the peer's avatar next to the host")
            t.clear_hostiles()
            local switch_was = alife():switch_distance()
            local squad, npc, lone
            t.defer(function()
                alife():set_switch_distance(switch_was)
                if squad then
                    axr_companions.companion_squads[squad.id] = nil
                    if npc then axr_companions.non_task_companions[npc] = nil end
                    squad:remove_squad()
                end
                if lone and alife_object(lone) then xrr_release_entity(lone) end
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
                say(PHASE, ABORTED .. "|")   -- runs only on an abort: the load ends this VM first
            end)

            local actor = db.actor
            local home_lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 8)
            local home = level.vertex_position(home_lvid)
            squad = alife_create(SQUAD_SECTION, home, home_lvid, actor:game_vertex_id())
            if not squad then t.fail("squad create failed") end
            -- Targeting itself keeps the squad where it spawned (sim_squad_scripted:get_script_target).
            squad.scripted_target = tostring(squad.id)
            npc = squad:add_squad_member(STALKER, home, home_lvid, actor:game_vertex_id())
            if not npc then t.fail("the squad has no member") end
            t.wait_until(function() return obj(npc) ~= nil and squad.online end, 60, "the squad online on the host")
            obj(npc):force_set_goodwill(5000, db.actor)
            obj(npc):force_set_goodwill(5000, obj(avatar))

            -- A: the dialog actions bind the companion scheme's callbacks, hence the main thread.
            t.main(function() dialogs_axr_companion.become_actor_companion(db.actor, obj(npc)) end)
            if not obj(npc):has_info(FLAG) then t.fail("host: the vanilla recruit gave no " .. FLAG) end
            t.check(phase("A_given", tostring(npc)) == "ok", "peer: the recruit's flag reached the online mirror")
            t.main(function() dialogs_axr_companion.remove_companions_from_squad(db.actor, obj(npc)) end)
            squad.scripted_target = tostring(squad.id)
            t.check(not obj(npc):has_info(FLAG), "host: the vanilla dismiss took " .. FLAG)
            local verdict = phase("A_removed", tostring(npc))
            t.check(verdict == "ok", "peer: the dismiss stripped the online mirror", verdict)

            -- B: a short switch distance lets the stalker go offline within the level.
            alife():set_switch_distance(SWITCH_DISTANCE)
            local far = far_smart(actor, SWITCH_DISTANCE * 3)
            if not far then t.fail("no smart terrain " .. SWITCH_DISTANCE * 3 .. " m away") end
            local se = alife():create(STALKER, home, home_lvid, actor:game_vertex_id())
            if not se then t.fail(STALKER .. " not created") end
            lone = se.id
            t.wait_until(function() return obj(lone) ~= nil end, 60, "the lone stalker online here")
            obj(lone):force_set_goodwill(5000, db.actor)
            obj(lone):force_set_goodwill(5000, obj(avatar))
            obj(lone):give_info_portion(FLAG)
            t.check(phase("B_given", tostring(lone)) == "ok", "peer: the raw flag reached the lone stalker's mirror")

            alife():teleport_object(lone, far.m_game_vertex_id, far.m_level_vertex_id, level.vertex_position(far.m_level_vertex_id))
            t.wait_until(function() return not obj(lone) and not alife_object(lone).online end, 30, "the lone stalker offline here")
            if phase("B_away", tostring(lone), 60) ~= "ok" then t.fail("the peer did not hold its dispatch") end
            alife():teleport_object(lone, actor:game_vertex_id(), home_lvid, home)
            local started = time_global()
            t.wait_until(function() return obj(lone) ~= nil end, HOME_SEC, "the lone stalker back online here")
            obj(lone):disable_info_portion(FLAG)
            t.log(string.format("companion_flag_dismiss: B remove %d ms after the peer's hold was confirmed",
                time_global() - started))
            t.check(not obj(lone):has_info(FLAG), "host: " .. FLAG .. " removed from the lone stalker")
            verdict = phase("B_sent", tostring(lone), 180)
            if verdict == "void" then
                t.log("peer: an offline remove holds after the mirror's online: not judged, the window was missed")
            else
                t.check(verdict == "ok", "peer: an offline remove holds after the mirror's online", verdict)
            end
            alife():set_switch_distance(switch_was)

            -- C: B's short switch distance can leave the dismissed recruit offline here.
            t.wait_until(function() return obj(npc) ~= nil and obj(lone) ~= nil end, 60,
                "both stalkers online on the host before the save")
            obj(npc):give_info_portion(KEEP_FLAG)
            say(IDS, npc .. "," .. squad.id .. "," .. lone)
            local before = npcx_set(npc) .. ";" .. npcx_set(lone)
            say(HOST_BEFORE, before)
            t.log("companion_flag_dismiss: host sets before the save " .. before)
            t.check(phase("record", npc .. "," .. lone) == "ok", "peer: recorded its sets before the load")
            t.cmd("save " .. SAVE)
            t.log("companion_flag_dismiss: loading " .. SAVE)
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        local ids = split_ids(hear(IDS))
        local npc, squad_id, lone = ids[1], ids[2], ids[3]
        local peer_finished = false
        t.defer(function()
            local squad = squad_id and alife_object(squad_id)
            if squad then squad:remove_squad() end
            if lone and alife_object(lone) then xrr_release_entity(lone) end
            for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
            if not peer_finished then say(PHASE, ABORTED .. "|") end
        end)
        if not (npc and lone) then t.fail("the ids did not survive the load") end
        t.wait_until(function() return obj(npc) ~= nil and obj(lone) ~= nil end, 60, "both stalkers online on the host")
        t.wait(3)
        local after = npcx_set(npc) .. ";" .. npcx_set(lone)
        -- A miss here is a host-side failure: the peer's comparison would prove nothing.
        t.check(after == hear(HOST_BEFORE), "host: the npcx sets survived its own save load",
            "before=" .. tostring(hear(HOST_BEFORE)) .. " after=" .. after)
        say(HOST_SET, after)
        local verdict = phase("check", "", 240)
        t.check(verdict == "ok", "peer: the rejoined mirrors carry the sets the deltas built", verdict)
        t.peers_done()
        peer_finished = true
    end,

    peer = function(t)
        local lines = log_lines(t)
        local marked = last_index(lines, MARKED)
        if not marked then return peer_first_entry(t) end
        peer_after_load(t, marked, lines)
    end,
}
