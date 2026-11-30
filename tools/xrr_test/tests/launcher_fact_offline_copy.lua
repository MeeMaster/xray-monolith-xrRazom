-- Host + peer (-Peer), alone or first in a launch: xrr_test_state facts on Grozas in a box the
-- peer holds offline, four in normal and four in grenade mode, one fact kind each (ammo, gl,
-- ammo_type, addons). r1: copies from the join cut, never online here, so they keep its blob.
-- Solo puts the box 800 m+ from the save's spot, where the peer lands (its PeerDb position or
-- beside the host, who goes back there with switch distance 1500). r2: after an online and
-- offline here, no blob. Asserted: the offline record (the budgeted applied line is only
-- logged), the blob-drop line, and the live weapon: grenade mode in r1 from the row's pending
-- XRR_ROW_MODES, normal mode in r2 once that entry is spent.
local IDS    = "xrr_lfo_ids"      -- host -> peer: the weapon ids in CASES order
local PHASE  = "xrr_lfo_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_lfo_result"   -- peer -> host: "<name>|ok" or "<name>|<what failed>"
local BOX    = "inventory_box"
local WEAPON = "wpn_groza"
local GRENADE_TYPE = 1            -- ammo_vog-25_bad
local PRIMARY, LOWERED, OTHER_PRIMARY_TYPE = 20, 5, 3
local HOST_SWITCH, FAR_FROM_PEER, SWITCH_DISTANCE = 1500, 800, 40
local MASK = { ammo = "0x004", gl = "0x400", ammo_type = "0x100", addons = "0x008" }

-- rec: the offline record after the fact (gl mode byte, main count, main type, grenade count);
-- want: canonical state after online; drop: the blob-drop line in r1 ("plain", "grenade" or nil).
local CASES = {
    { name = "n_ammo",   gl = false, field = "ammo",      set = "set_ammo=" .. LOWERED, drop = "plain",
      rec = { gl_mode = 0, main = LOWERED, grenades = 1 },
      want = { mode = false, primary = LOWERED, launcher = 1 } },
    { name = "n_gl",     gl = false, field = "gl",        set = "set_gl=0", drop = "plain",
      rec = { gl_mode = 0, main = PRIMARY, grenades = 0 },
      want = { mode = false, primary = PRIMARY, launcher = 0 } },
    { name = "n_type",   gl = false, field = "ammo_type", drop = "plain", other_type = true,
      rec = { gl_mode = 0, main = PRIMARY, main_type = OTHER_PRIMARY_TYPE, grenades = 1 },
      want = { mode = false, primary = PRIMARY, primary_type = OTHER_PRIMARY_TYPE, launcher = 1 } },
    { name = "n_addons", gl = false, field = "addons",    toggle_scope = true,
      rec = { gl_mode = 0, main = PRIMARY, grenades = 1 },
      want = { mode = false, primary = PRIMARY, launcher = 1 } },
    -- r1: the row's pending XRR_ROW_MODES puts the copy back in grenade mode after online.
    -- r2: that entry was consumed and erased at the first online, so the engine's rule
    -- stands: no blob comes back in normal mode.
    -- A grenade-mode record keeps the launcher in its main count and a grenade byte of 0.
    { name = "g_ammo",   gl = true,  field = "ammo",      set = "set_ammo=" .. LOWERED, drop = "grenade",
      rec = { gl_mode = 0, main = LOWERED, grenades = 1 },
      want = { mode = true, primary = LOWERED, launcher = 1 },
      want_r2 = { mode = false, primary = LOWERED, launcher = 1 } },
    { name = "g_gl",     gl = true,  field = "gl",        set = "set_gl=0", drop = "grenade", gap = true,
      rec = { gl_mode = 0, main = 0, grenades = 0 },
      want = { mode = true, primary = 0, launcher = 0 },
      want_r2 = { mode = false, primary = 0, launcher = 0 } },
    -- The host weapon stays in grenade mode: ammo_type alone cannot state an unknown primary.
    { name = "g_type",   gl = true,  field = "ammo_type", other_type = true,
      rec = { gl_mode = 1, main = 1, main_type = GRENADE_TYPE, grenades = 0 },
      want = { mode = true, primary = PRIMARY, launcher = 1 },
      want_r2 = { mode = false, primary = 0, launcher = 1 } },
    { name = "g_addons", gl = true,  field = "addons",    toggle_scope = true,
      rec = { gl_mode = 1, main = 1, main_type = GRENADE_TYPE, grenades = 0 },
      want = { mode = true, primary = PRIMARY, launcher = 1 },
      want_r2 = { mode = false, primary = 0, launcher = 1 } },
}

-- solo and host run in one load of this file.
local spawned = {}

local function obj(id) return id and level.object_by_id(id) end

local function holds_section(id, section)
    local se = id and alife_object(id)
    return se ~= nil and se:section_name() == section
end

local function split_ids(text)
    local ids = {}
    for digits in (text or ""):gmatch("%d+") do ids[#ids + 1] = tonumber(digits) end
    return ids
end

local function offline_here(id)
    local se = alife_object(id)
    return se ~= nil and not se.online and level.object_by_id(id) == nil
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
    end
end

local function far_from(pos, dist)
    local gg = game_graph()
    local here = gg:vertex(db.actor:game_vertex_id()):level_id()
    local best, best_d
    for id in pairs(SIMBOARD.smarts) do
        local se = alife_object(id)
        if se and gg:vertex(se.m_game_vertex_id):level_id() == here then
            local spot = level.vertex_position(se.m_level_vertex_id)
            local distance = spot:distance_to(pos)
            if distance >= dist and (not best_d or distance < best_d) then best, best_d = spot, distance end
        end
    end
    return best
end

local function at(pos) return string.format("%f,%f,%f", pos.x, pos.y, pos.z) end

local function point(text)
    local px, py, pz = (text or ""):match("([^,]+),([^,]+),([^,|]+)")
    return px and vector():set(tonumber(px), tonumber(py), tonumber(pz))
end

local function record(id)
    local se = alife_object(id)
    return se and utils_stpk.get_weapon_data(se)
end

-- A launcher weapon's update packet starts with its grenade-mode byte.
local function record_gl_mode(id)
    local se = alife_object(id)
    if not se then return nil end
    local ok, mode = pcall(function()
        local packet = net_packet()
        packet:w_begin(0)
        se:UPDATE_Write(packet)
        packet:r_seek(2)
        return packet:r_u8()
    end)
    return ok and mode or nil
end

local function describe_record(id)
    local data = record(id)
    if not data then return "no record" end
    return string.format("main %d x type %d, grenades byte %d, gl mode %s", data.ammo_elapsed, data.ammo_type,
        data.xz1, tostring(record_gl_mode(id)))
end

-- Canonical magazines. GetAmmoElapsed2 goes stale at a mode switch, and apply_row_modes
-- switches. Normal mode: the launcher from the record this copy's export writes each frame.
-- Grenade mode: the launcher is the active magazine, then a switch out makes the primary
-- active and leaves the copy in normal mode (switching back in could mint a fake rocket).
local function live_state(id)
    local object = obj(id)
    local wpn = object:cast_WeaponMagazinedWGrenade()
    if object:weapon_in_grenade_mode() then
        local state = { mode = true, launcher = wpn:GetAmmoElapsed(), launcher_type = wpn:GetAmmoType() }
        wpn:SetGrenadeLauncherMode(false)
        state.primary, state.primary_type = wpn:GetAmmoElapsed(), wpn:GetAmmoType()
        return state
    end
    local data = record(id)
    local state = { mode = false, primary = wpn:GetAmmoElapsed(), primary_type = wpn:GetAmmoType(),
                    launcher = data.xz1 % 64, launcher_type = math.floor(data.xz1 / 64) }
    -- A record exported before a switch out of grenade mode holds the launcher in its main count.
    if record_gl_mode(id) == 1 then state.launcher, state.launcher_type = data.ammo_elapsed, data.ammo_type end
    return state
end

-- The offline record against a case's rec; addons cases also need their flags toggled.
local function record_matches(id, rec, flags_before)
    local data = record(id)
    if not data or record_gl_mode(id) ~= rec.gl_mode or data.ammo_elapsed ~= rec.main or data.xz1 % 64 ~= rec.grenades then
        return false
    end
    if rec.main_type and data.ammo_type ~= rec.main_type then return false end
    return flags_before == nil or data.addon_flags ~= flags_before
end

local function describe_rec(rec)
    return string.format("gl mode %d, main %d%s, grenades %d", rec.gl_mode, rec.main,
        rec.main_type and (" x type " .. rec.main_type) or "", rec.grenades)
end

local function describe_state(state)
    return string.format("mode %s, primary %d x type %d, launcher %d x type %d", tostring(state.mode),
        state.primary, state.primary_type, state.launcher, state.launcher_type)
end

-- Empties first: SetAmmoElapsed2 only adds cartridges of the current type.
local function load_launcher(object, count, ammo_type)
    local wpn = object:cast_WeaponMagazinedWGrenade()
    wpn:SetAmmoElapsed2(0)
    wpn:SetAmmoType2(ammo_type)
    wpn:SetAmmoElapsed2(count)
end

local function load_primary(object, count, ammo_type)
    local wpn = object:cast_Weapon()
    wpn:SetAmmoElapsed(0)
    wpn:SetAmmoType(ammo_type)
    wpn:SetAmmoElapsed(count)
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

local function logged_since(lines, from, ...)
    local needles = { ... }
    for i = from + 1, #lines do
        local hit = true
        for _, needle in ipairs(needles) do
            if not lines[i]:find(needle, 1, true) then hit = false break end
        end
        if hit then return lines[i] end
    end
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 180, "the peer's verdict on " .. name)
    local tail = players:GetPeerVarOf(nick, RESULT):match("^[^|]+|(.*)$")
    t.check(tail == "ok" or (name == "probe" and tail == "blob"), "peer: " .. name, tail)
    return tail
end

local function make_weapons(t)
    local actor = db.actor
    local pos = actor:position()
    local box = alife_create(BOX, vector():set(pos.x + 1.5, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
    if not box then t.fail("box not created") end
    spawned.box = box.id
    spawned.ids = {}
    for i = 1, #CASES do
        local se = alife():create(WEAPON, pos, actor:level_vertex_id(), actor:game_vertex_id(), box.id)
        if not se then t.fail(WEAPON .. " not created") end
        spawned.ids[i] = se.id
    end
    t.wait_until(function()
        for _, id in ipairs(spawned.ids) do if not obj(id) then return false end end
        return true
    end, 30, "the weapons online here")
    for i, case in ipairs(CASES) do
        local object = obj(spawned.ids[i])
        load_primary(object, PRIMARY, 0)
        load_launcher(object, 1, GRENADE_TYPE)
        if case.gl then object:cast_WeaponMagazinedWGrenade():SetGrenadeLauncherMode(true) end
    end
    t.wait(1)   -- the exports write the records
end

-- The live host weapon's primary type, read by the fact as the canonical one.
local function set_other_primary_type(object)
    if object:weapon_in_grenade_mode() then
        object:cast_WeaponMagazinedWGrenade():SetAmmoType2(OTHER_PRIMARY_TYPE)
    else
        load_primary(object, PRIMARY, OTHER_PRIMARY_TYPE)
    end
end

local function host_facts(t)
    local mark = #log_lines(t)
    for i, case in ipairs(CASES) do
        local id = spawned.ids[i]
        local options = case.set or ""
        if case.other_type then set_other_primary_type(obj(id)) end
        if case.toggle_scope then
            local flags = record(id).addon_flags
            options = "set_addons=" .. (flags % 2 == 0 and flags + 1 or flags - 1)
        end
        t.cmd(string.format("xrr_test_state %d %s %s", id, case.field, options))
    end
    local lines = log_lines(t)
    for i, case in ipairs(CASES) do
        t.check(logged_since(lines, mark, "[xrRazom][test] state id=" .. spawned.ids[i] .. " ", " live") ~= nil,
            "host: xrr_test_state stated " .. case.name)
    end
end

-- The host's live weapons and the peer's online copies back to the starting magazines, the
-- host's in their stored mode (no fact carries a mode).
local function host_reset(t)
    for i, case in ipairs(CASES) do
        local id = spawned.ids[i]
        local wpn = obj(id):cast_WeaponMagazinedWGrenade()
        wpn:SetGrenadeLauncherMode(false)
        load_primary(obj(id), PRIMARY, 0)
        load_launcher(obj(id), 1, GRENADE_TYPE)
        if case.gl then wpn:SetGrenadeLauncherMode(true) end
        t.cmd(string.format("xrr_test_state %d ammo ammo_type gl", id))
    end
end

-- Peer

local function peer_wait_phase(t, name, timeout)
    local payload
    t.wait_until(function()
        local phase_name, rest = XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|(.*)$")
        if phase_name == name then payload = rest return true end
        return false
    end, timeout or 300, "the host's " .. name .. " phase")
    return payload
end

local function peer_report(name, bad, extra)
    XrrPlayers():SetPeerVar(RESULT, name .. "|" .. (#bad == 0 and (extra or "ok") or table.concat(bad, "; ")))
end

local function expect(t, bad, cond, name, detail)
    if not t.check(cond, name, detail) then bad[#bad + 1] = name .. " " .. tostring(detail) end
end

local function wait_online(t, ids)
    t.wait_until(function()
        for _, id in ipairs(ids) do if not obj(id) then return false end end
        return true
    end, 60, "the copies online here")
end

local function wait_offline(t, ids)
    t.wait_until(function()
        for _, id in ipairs(ids) do if not offline_here(id) then return false end end
        return true
    end, 60, "the copies offline here")
end

local function addon_flags(ids)
    local flags = {}
    for i, case in ipairs(CASES) do
        if case.toggle_scope then flags[i] = record(ids[i]).addon_flags end
    end
    return flags
end

-- The offline records are the evidence; the applied line is budgeted (40 a process) and only
-- logged. The blob-drop line is not budgeted: present only where the table says.
local function peer_check_facts(t, round, ids, mark, flags_before)
    local bad = {}
    local deadline = time_global() + 15000
    repeat
        local all = true
        for i, case in ipairs(CASES) do
            if not record_matches(ids[i], case.rec, flags_before[i]) then all = false end
        end
        if not all then t.wait(0.5) end
    until all or time_global() > deadline
    local lines = log_lines(t)
    for i, case in ipairs(CASES) do
        local id = ids[i]
        expect(t, bad, record_matches(id, case.rec, flags_before[i]), round .. " " .. case.name
            .. ": the offline record is " .. describe_rec(case.rec) .. (flags_before[i] and ", addons changed" or ""),
            describe_record(id))
        local applied = logged_since(lines, mark, "ItemState id=" .. id .. " mask=" .. MASK[case.field], "-> applied")
        t.log(round .. " " .. case.name .. ": applied line " .. (applied and "logged" or "not logged (budget?)"))
        local dropped = logged_since(lines, mark, "weapon record id=" .. id .. " sec=" .. WEAPON,
            "client_data dropped for a newer ammo fact")
        local want_drop = round == "r1" and case.drop or nil
        expect(t, bad, (dropped ~= nil) == (want_drop ~= nil), round .. " " .. case.name .. ": blob-drop line "
            .. (want_drop and "present" or "absent"), tostring(dropped))
        if dropped and want_drop then
            expect(t, bad, (dropped:find("(grenade mode, primary unknown)", 1, true) ~= nil) == (want_drop == "grenade"),
                round .. " " .. case.name .. ": the drop line names the record's mode", dropped)
        end
    end
    return bad
end

local function peer_check_live(t, round, ids)
    local bad = {}
    t.wait(3)   -- the row's client flags and a few exports
    for i, case in ipairs(CASES) do
        local want = (round == "r2" and case.want_r2) or case.want
        local state = live_state(ids[i])
        local label = round .. " " .. case.name .. (case.gap and " (known gap: the grenade-mode primary is lost)" or "")
        local ok = state.mode == want.mode and state.primary == want.primary and state.launcher == want.launcher
            and (want.launcher == 0 or state.launcher_type == GRENADE_TYPE)
            and (want.primary_type == nil or state.primary_type == want.primary_type)
        local wanted = string.format("%s mode, primary %d%s, launcher %d%s", want.mode and "grenade" or "normal",
            want.primary, want.primary_type and (" x type " .. want.primary_type) or "", want.launcher,
            want.launcher > 0 and (" x type " .. GRENADE_TYPE) or "")
        expect(t, bad, ok, label .. ": the live weapon is " .. wanted, describe_state(state))
    end
    return bad
end

return {
    save    = "test_place",
    timeout = 900,

    solo = function(t)
        t.cmd("g_god on")   -- solo runs ahead of the runner's BEGIN, which turns it on
        t.clear_hostiles()
        spawned.origin = vector():set(db.actor:position())
        spawned.switch_was = alife():switch_distance()
        local far = far_from(spawned.origin, FAR_FROM_PEER)
        if not far then t.fail("no point " .. FAR_FROM_PEER .. " m from the save's spot: r1 cannot be set up") end
        -- The box is made there and the host goes back: a joiner lands at its record or beside the host.
        alife():set_switch_distance(HOST_SWITCH)
        db.actor:set_actor_position(far)
        t.wait(3)
        t.clear_hostiles()
        make_weapons(t)
        db.actor:set_actor_position(spawned.origin)
        t.wait(3)
        t.check(not offline_here(spawned.ids[1]), "host: the box's weapons stay online here")
    end,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.defer(function()
            if holds_section(spawned.box, BOX) then alife_release_id(spawned.box) end
            if spawned.switch_was then alife():set_switch_distance(spawned.switch_was) end
            if spawned.origin then db.actor:set_actor_position(spawned.origin) end
            if nick then
                for _, key in ipairs({ IDS, PHASE, RESULT }) do players:SetPeerVarOf(nick, key, "") end
            end
        end)
        if not spawned.box then t.fail("solo did not run: this test must be the launch's first") end
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar) ~= nil
        end, 120, "the peer's avatar")
        players:SetPeerVarOf(nick, IDS, table.concat(spawned.ids, ","))
        local box_pos = alife_object(spawned.box).position
        local beside_box = at(vector():set(box_pos.x - 1.5, box_pos.y, box_pos.z))

        local probe = host_phase(t, nick, "probe")
        if probe ~= "blob" then
            t.fail("r1 unreachable: the copies were online on the peer at the join (" .. tostring(probe) .. ")")
        end
        host_facts(t)
        host_phase(t, nick, "facts_r1")
        host_phase(t, nick, "read_r1", beside_box)

        host_reset(t)
        t.wait(2)   -- the reset facts reach the peer's online copies
        local away = far_from(box_pos, SWITCH_DISTANCE * 3)
        if not away then t.fail("no point " .. SWITCH_DISTANCE * 3 .. " m from the box") end
        host_phase(t, nick, "leave_r2", at(away))
        host_facts(t)
        host_phase(t, nick, "facts_r2")
        host_phase(t, nick, "read_r2", beside_box)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local switch_was = alife():switch_distance()
        t.defer(function() alife():set_switch_distance(switch_was) end)
        t.wait_until(function() return players:GetPeerVar(IDS) ~= "" end, 120, "the host's weapon ids")
        local ids = split_ids(players:GetPeerVar(IDS))

        peer_wait_phase(t, "probe")
        local blob = true
        for _, id in ipairs(ids) do if not offline_here(id) then blob = false end end
        local mark = #log_lines(t)
        if not blob then
            local box = alife_object(ids[1]) and alife_object(alife_object(ids[1]).parent_id)
            peer_report("probe", {}, string.format("online: box %.0f m from here, switch distance %.0f",
                box and box.position:distance_to(db.actor:position()) or -1, alife():switch_distance()))
            t.fail("r1 unreachable: the copies were online here at the join")
        end
        -- Reported with the facts, so a layout failure does not end r1.
        local layout_bad = {}
        for i, case in ipairs(CASES) do
            t.log("r1 " .. case.name .. " offline record from the cut: " .. describe_record(ids[i]))
            expect(t, layout_bad, (record_gl_mode(ids[i]) == 1) == case.gl, "r1 " .. case.name
                .. ": the cut's record is in the stored mode's layout", describe_record(ids[i]))
        end
        local flags_before = addon_flags(ids)
        peer_report("probe", {}, "blob")
        peer_wait_phase(t, "facts_r1")
        local bad_r1 = peer_check_facts(t, "r1", ids, mark, flags_before)
        for _, entry in ipairs(layout_bad) do bad_r1[#bad_r1 + 1] = entry end
        peer_report("facts_r1", bad_r1)
        db.actor:set_actor_position(point(peer_wait_phase(t, "read_r1")))
        wait_online(t, ids)
        peer_report("read_r1", peer_check_live(t, "r1", ids))

        do
            local away = point(peer_wait_phase(t, "leave_r2"))
            local bad = {}
            -- The host's reset reached the online copies; each is put in its stored mode here.
            for i = 1, #CASES do obj(ids[i]):cast_WeaponMagazinedWGrenade():SetGrenadeLauncherMode(false) end
            t.wait(1)   -- an export in normal mode, so the record's grenade byte holds the launcher
            for i, case in ipairs(CASES) do
                local state = live_state(ids[i])
                expect(t, bad, state.primary == PRIMARY and state.launcher == 1 and state.launcher_type == GRENADE_TYPE,
                    "r2 " .. case.name .. ": reset to primary " .. PRIMARY .. ", launcher 1 x type " .. GRENADE_TYPE,
                    describe_state(state))
                if case.gl then obj(ids[i]):cast_WeaponMagazinedWGrenade():SetGrenadeLauncherMode(true) end
            end
            t.wait(1)   -- an export in the stored mode before the offline switch
            alife():set_switch_distance(SWITCH_DISTANCE)
            db.actor:set_actor_position(away)
            wait_offline(t, ids)
            for i, case in ipairs(CASES) do
                expect(t, bad, (record_gl_mode(ids[i]) == 1) == case.gl, "r2 " .. case.name
                    .. ": the record is in the stored mode's layout", describe_record(ids[i]))
            end
            mark = #log_lines(t)
            flags_before = addon_flags(ids)
            peer_report("leave_r2", bad)
        end
        peer_wait_phase(t, "facts_r2")
        peer_report("facts_r2", peer_check_facts(t, "r2", ids, mark, flags_before))
        db.actor:set_actor_position(point(peer_wait_phase(t, "read_r2")))
        alife():set_switch_distance(switch_was)
        wait_online(t, ids)
        peer_report("read_r2", peer_check_live(t, "r2", ids))
        t.wait(3)
    end,
}
