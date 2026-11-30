-- Host + peer (-Peer), alone or first in a launch: state set in solo, before the join, is on
-- the joiner. A far Groza's launcher (non-default grenade) is offline on the host, so its row
-- has no client_data (blob-independent). Beside the host: a Groza with that grenade at fire
-- index 0, one in grenade mode, a multi-use item, a knife. first: live reads, modes included
-- (not blob-independent: the row's client_data sets them too). far: the record byte, the uses
-- table and the condition record offline. back: launcher, uses, condition again, blob-free.
local PHASE  = "xrr_ifj_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_ifj_result"   -- peer -> host: "<name>|ok" or "<name>|<what failed>"
local BOX    = "inventory_box"
local WEAPON = "wpn_groza"
local KNIFE  = "swiss_knife"
local MULTIS = { "vodka", "bandage", "medkit", "bread" }
local GRENADE_TYPE = 1            -- ammo_vog-25_bad, the second of grenade_class
local FIRE_INDEX, FIRE_QUEUE = 0, 1   -- fire_modes = 1, -1
local CONDITION, USES = 0.37, 1
local GL_PRIMARY = 5              -- the grenade-mode Groza's primary rounds
local SWITCH_DISTANCE = 40
local TOL = 0.01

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

local function near(first, second) return first ~= nil and second ~= nil and math.abs(first - second) <= TOL end

local function offline_here(id)
    local se = alife_object(id)
    return se ~= nil and not se.online and level.object_by_id(id) == nil
end

local function multi_section()
    for _, section in ipairs(MULTIS) do
        if ini_sys:section_exist(section) and (ini_sys:r_float_ex(section, "max_uses") or 1) >= 2 then return section end
    end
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

local function far_point(from_obj, dist)
    local gg = game_graph()
    local here = gg:vertex(from_obj:game_vertex_id()):level_id()
    local best, best_d
    for id in pairs(SIMBOARD.smarts) do
        local se = alife_object(id)
        if se and gg:vertex(se.m_game_vertex_id):level_id() == here then
            local pos = level.vertex_position(se.m_level_vertex_id)
            local distance = pos:distance_to(from_obj:position())
            if distance >= dist and (not best_d or distance < best_d) then best, best_d = pos, distance end
        end
    end
    return best
end

local function at(pos) return string.format("%f,%f,%f", pos.x, pos.y, pos.z) end

local function point(text)
    local px, py, pz = (text or ""):match("([^,]+),([^,]+),([^,|]+)")
    return px and vector():set(tonumber(px), tonumber(py), tonumber(pz))
end

-- Empties first: SetAmmoElapsed2 only adds cartridges of the current type.
local function load_launcher(object, count, ammo_type)
    local launcher = object:cast_WeaponMagazinedWGrenade()
    launcher:SetAmmoElapsed2(0)
    launcher:SetAmmoType2(ammo_type)
    launcher:SetAmmoElapsed2(count)
end

-- a_elapsed_grenades, packed (type << 6) | count.
local function record_grenades(id)
    local se = alife_object(id)
    local data = se and utils_stpk.get_weapon_data(se)
    return data and data.xz1
end

local function record_condition(id)
    local se = alife_object(id)
    local data = se and utils_stpk.get_item_data(se)
    return data and data.condition
end

-- A launcher weapon's update packet starts with the grenade mode and ends with the fire-mode
-- index. Logged only, so a read error must not end the phase.
local function record_modes(id)
    local se = alife_object(id)
    if not se then return "no record" end
    local ok, fire, gl = pcall(function()
        local packet = net_packet()
        packet:w_begin(0)
        se:UPDATE_Write(packet)
        local size = packet:w_tell()
        packet:r_seek(2)
        local gl_mode = packet:r_u8()
        packet:r_seek(size - 1)
        return packet:r_u8(), gl_mode
    end)
    return ok and string.format("fire=%s gl=%s", tostring(fire), tostring(gl)) or tostring(fire)
end

-- Polls `cond` for up to `sec`: true once it holds.
local function holds_within(t, cond, sec, what)
    local from = time_global()
    local held = false
    t.wait_until(function()
        held = cond()
        return held or time_global() - from >= sec * 1000
    end, sec + 5, what)
    return held
end

local function wait_all(t, ids, pred, sec, what)
    t.wait_until(function()
        for _, id in ipairs(ids) do if not pred(id) then return false end end
        return true
    end, sec, what)
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 180, "the peer's verdict on " .. name)
    local verdict = players:GetPeerVarOf(nick, RESULT)
    t.check(verdict == name .. "|ok", "peer: " .. name, verdict)
end

-- Peer

local function peer_wait_phase(t, name, timeout)
    local payload
    t.wait_until(function()
        local phase_name, rest = XrrPlayers():GetPeerVar(PHASE):match("^([^|]+)|(.*)$")
        if phase_name == name then payload = rest return true end
        return false
    end, timeout or 180, "the host's " .. name .. " phase")
    return payload
end

local function peer_report(name, bad)
    XrrPlayers():SetPeerVar(RESULT, name .. "|" .. (#bad == 0 and "ok" or table.concat(bad, "; ")))
end

local function expect(t, bad, cond, name, detail)
    if not t.check(cond, name, detail) then bad[#bad + 1] = name .. " " .. tostring(detail) end
end

return {
    save    = "test_place",
    timeout = 500,

    solo = function(t)
        t.cmd("g_god on")   -- solo runs ahead of the runner's BEGIN, which turns it on
        t.clear_hostiles()
        local multi = multi_section()
        if not multi then t.fail("no multi-use section among " .. table.concat(MULTIS, ",")) end
        local actor = db.actor
        spawned.origin = vector():set(actor:position())
        spawned.switch_was = alife():switch_distance()

        local function make_box(dx)
            local pos = actor:position()
            local se = alife_create(BOX, vector():set(pos.x + dx, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
            if not se then t.fail("box not created") end
            return se.id
        end
        local function make_item(section, box)
            local se = alife():create(section, actor:position(), actor:level_vertex_id(), actor:game_vertex_id(), box)
            if not se then t.fail(section .. " not created") end
            return se.id
        end

        spawned.far_box = make_box(1.5)
        spawned.far = make_item(WEAPON, spawned.far_box)
        t.wait_until(function() return obj(spawned.far) ~= nil end, 30, "the far weapon online here")
        load_launcher(obj(spawned.far), 1, GRENADE_TYPE)
        t.wait(1)   -- net_Export writes the record
        t.check(record_grenades(spawned.far) == GRENADE_TYPE * 64 + 1, "host: the far weapon's record holds the grenade",
            tostring(record_grenades(spawned.far)))
        alife():set_switch_distance(SWITCH_DISTANCE)
        local away = far_point(actor, SWITCH_DISTANCE * 3)
        if not away then t.fail("no point " .. SWITCH_DISTANCE * 3 .. " m away") end
        actor:set_actor_position(away)
        t.wait_until(function() return offline_here(spawned.far_box) and offline_here(spawned.far) end, 60,
            "the far box offline here")
        t.clear_hostiles()

        spawned.box = make_box(1.5)
        spawned.launcher = make_item(WEAPON, spawned.box)
        spawned.gl = make_item(WEAPON, spawned.box)
        spawned.multi = make_item(multi, spawned.box)
        spawned.knife = make_item(KNIFE, spawned.box)
        t.wait_until(function()
            return obj(spawned.launcher) and obj(spawned.gl) and obj(spawned.multi) and obj(spawned.knife)
        end, 30, "the near box's items online here")
        local launcher, gl = obj(spawned.launcher), obj(spawned.gl)
        load_launcher(launcher, 1, GRENADE_TYPE)
        launcher:cast_WeaponMagazined():SetFireMode(FIRE_INDEX)
        load_launcher(gl, 1, 0)
        gl:cast_Weapon():SetAmmoElapsed(GL_PRIMARY)
        gl:cast_WeaponMagazinedWGrenade():SetGrenadeLauncherMode(true)
        obj(spawned.multi):set_remaining_uses(USES)
        obj(spawned.knife):set_condition(CONDITION)
        t.check(launcher:cast_Weapon():GetFireMode() == FIRE_QUEUE, "host: the fire mode",
            tostring(launcher:cast_Weapon():GetFireMode()))
        t.check(gl:weapon_in_grenade_mode(), "host: grenade mode")
        t.check(obj(spawned.multi):get_remaining_uses() == USES, "host: the uses")
        t.check(near(obj(spawned.knife):condition(), CONDITION), "host: the condition")
    end,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar
        t.defer(function()
            for _, id in ipairs({ spawned.box, spawned.far_box }) do
                if holds_section(id, BOX) then alife_release_id(id) end
            end
            if spawned.switch_was then alife():set_switch_distance(spawned.switch_was) end
            if spawned.origin then db.actor:set_actor_position(spawned.origin) end
            if nick then
                players:SetPeerVarOf(nick, PHASE, "")
                players:SetPeerVarOf(nick, RESULT, "")
            end
        end)
        if not spawned.box then t.fail("solo did not run: this test must be the launch's first") end
        -- Not next to the host: the peer's first reads want its copies of the near box offline.
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar) ~= nil
        end, 120, "the peer's avatar")

        -- The state the join carried must still be the host's, or the peer's verdict proves nothing.
        t.check(offline_here(spawned.far), "host: the far weapon is still offline")
        t.check(obj(spawned.gl) ~= nil and obj(spawned.gl):weapon_in_grenade_mode(), "host: still in grenade mode")
        local listed = table.concat({ spawned.far, spawned.box, spawned.launcher, spawned.gl, spawned.multi, spawned.knife }, ",")
        local pos = db.actor:position()
        local beside = at(vector():set(pos.x - 1.5, pos.y, pos.z))
        host_phase(t, nick, "first", beside .. "|" .. listed)
        host_phase(t, nick, "far", at(spawned.origin) .. "|" .. listed)
        host_phase(t, nick, "back", beside .. "|" .. listed)
    end,

    peer = function(t)
        local switch_was = alife():switch_distance()
        t.defer(function()
            alife():set_switch_distance(switch_was)
            local host_avatar_id = host_avatar()
            if host_avatar_id then t.cmd("xrr_goto " .. host_avatar_id) end
        end)
        t.wait_until(xrr_item_mdata_ready, 60, "this machine's ItemMData prime")

        do
            local payload = peer_wait_phase(t, "first")
            local ids = split_ids(payload:match("|(.*)$"))
            local launcher, gl, multi, knife = ids[3], ids[4], ids[5], ids[6]
            local bad = {}
            -- Only a copy whose binder never ran here proves the rider: a binder writes the entry itself.
            if offline_here(multi) then
                local uses
                holds_within(t, function() uses = bind_item.item_uses[multi] return uses == USES end, 10, "the uses rider")
                expect(t, bad, uses == USES, "uses: the rider's table entry before any binder", uses)
            else
                t.log("uses: the copy was online at the join, the rider read is skipped")
            end
            db.actor:set_actor_position(point(payload))
            wait_all(t, { launcher, gl, multi, knife }, obj, 60, "the near box's items online here")
            t.wait(3)   -- the binders' first update and the row's client flags
            local launcher_wpn = obj(launcher):cast_WeaponMagazinedWGrenade()
            expect(t, bad, launcher_wpn:GetAmmoElapsed2() == 1, "launcher: count", launcher_wpn:GetAmmoElapsed2())
            expect(t, bad, launcher_wpn:GetAmmoType2() == GRENADE_TYPE, "launcher: grenade type", launcher_wpn:GetAmmoType2())
            expect(t, bad, obj(launcher):cast_Weapon():GetFireMode() == FIRE_QUEUE, "fire: the fire mode",
                obj(launcher):cast_Weapon():GetFireMode())
            -- In grenade mode the launcher is the active magazine and the "2" slots the primary;
            -- with the blob, apply_row_modes switches nothing, so GetAmmoElapsed2 is still net_Spawn's.
            local gl_wpn = obj(gl):cast_WeaponMagazinedWGrenade()
            expect(t, bad, obj(gl):weapon_in_grenade_mode(), "gl: grenade mode kept", obj(gl):weapon_in_grenade_mode())
            expect(t, bad, gl_wpn:GetAmmoElapsed() == 1 and gl_wpn:GetAmmoType() == 0, "gl: launcher 1 x type 0",
                gl_wpn:GetAmmoElapsed() .. " x type " .. gl_wpn:GetAmmoType())
            expect(t, bad, gl_wpn:GetAmmoElapsed2() == GL_PRIMARY, "gl: primary " .. GL_PRIMARY, gl_wpn:GetAmmoElapsed2())
            expect(t, bad, obj(multi):get_remaining_uses() == USES, "uses: online", obj(multi):get_remaining_uses())
            expect(t, bad, near(obj(knife):condition(), CONDITION), "cond: online", obj(knife):condition())
            peer_report("first", bad)
        end

        do
            local payload = peer_wait_phase(t, "far")
            local ids = split_ids(payload:match("|(.*)$"))
            local far, box, launcher, gl, multi, knife = ids[1], ids[2], ids[3], ids[4], ids[5], ids[6]
            alife():set_switch_distance(SWITCH_DISTANCE)
            db.actor:set_actor_position(point(payload))
            wait_all(t, { box, launcher, gl, multi, knife }, offline_here, 60, "the near box offline here")
            t.wait_until(function() return obj(far) ~= nil end, 60, "the far weapon online here")
            local bad = {}
            local far_wpn = obj(far):cast_WeaponMagazinedWGrenade()
            expect(t, bad, far_wpn:GetAmmoElapsed2() == 1, "far: launcher count", far_wpn:GetAmmoElapsed2())
            expect(t, bad, far_wpn:GetAmmoType2() == GRENADE_TYPE, "far: grenade type", far_wpn:GetAmmoType2())
            expect(t, bad, not obj(far):weapon_in_grenade_mode(), "far: normal mode", obj(far):weapon_in_grenade_mode())
            expect(t, bad, record_grenades(launcher) == GRENADE_TYPE * 64 + 1, "launcher: offline record",
                record_grenades(launcher))
            -- A copy exported in grenade mode records the launcher as its main count, the grenade byte 0.
            local gl_record = utils_stpk.get_weapon_data(alife_object(gl))
            expect(t, bad, record_grenades(gl) == 0 and gl_record.ammo_elapsed == 1 and gl_record.ammo_type == 0,
                "gl: offline record in the grenade-mode layout",
                record_grenades(gl) .. "; main " .. gl_record.ammo_elapsed .. " x type " .. gl_record.ammo_type)
            expect(t, bad, bind_item.item_uses[multi] == USES, "uses: offline table", bind_item.item_uses[multi])
            expect(t, bad, near(record_condition(knife), CONDITION), "cond: offline record", record_condition(knife))
            t.log("offline mode records: launcher " .. record_modes(launcher) .. "; gl weapon " .. record_modes(gl))
            peer_report("far", bad)
        end

        -- Back from an offline switch here: no blob, and the modes are not restored (the engine's rule).
        do
            local payload = peer_wait_phase(t, "back")
            local ids = split_ids(payload:match("|(.*)$"))
            local launcher, gl, multi, knife = ids[3], ids[4], ids[5], ids[6]
            db.actor:set_actor_position(point(payload))
            wait_all(t, { launcher, gl, multi, knife }, obj, 60, "the near box's items online again")
            alife():set_switch_distance(switch_was)
            t.wait(3)   -- the binders' first update
            local bad = {}
            local launcher_wpn = obj(launcher):cast_WeaponMagazinedWGrenade()
            expect(t, bad, launcher_wpn:GetAmmoElapsed2() == 1, "back: launcher count", launcher_wpn:GetAmmoElapsed2())
            expect(t, bad, launcher_wpn:GetAmmoType2() == GRENADE_TYPE, "back: grenade type", launcher_wpn:GetAmmoType2())
            -- No blob and a grenade-mode record: the launcher gets the record's rounds, the primary none.
            local gl_wpn = obj(gl):cast_WeaponMagazinedWGrenade()
            -- The row's pending mode was spent at the first online, so nothing restores grenade mode.
            expect(t, bad, not obj(gl):weapon_in_grenade_mode(), "back: gl weapon in normal mode", obj(gl):weapon_in_grenade_mode())
            expect(t, bad, gl_wpn:GetAmmoElapsed2() == 1 and gl_wpn:GetAmmoType2() == 0, "back: gl weapon's launcher 1 x type 0",
                gl_wpn:GetAmmoElapsed2() .. " x type " .. gl_wpn:GetAmmoType2())
            expect(t, bad, gl_wpn:GetAmmoElapsed() == 0, "back: gl weapon's primary 0",gl_wpn:GetAmmoElapsed())
            expect(t, bad, obj(multi):get_remaining_uses() == USES, "back: uses", obj(multi):get_remaining_uses())
            expect(t, bad, near(obj(knife):condition(), CONDITION), "back: condition", obj(knife):condition())
            peer_report("back", bad)
        end
        t.wait(3)
    end,
}
