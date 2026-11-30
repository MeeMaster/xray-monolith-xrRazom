-- Host only: Groza launchers (loaded, emptied, non-default grenade, the same in grenade mode)
-- across a save load (modes kept, the primary's count and type kept) and an offline switch,
-- where the record (utils_stpk) is the only home: grenade mode comes back as normal mode with
-- the grenade kept and the primary empty. Then an AEK's detachable launcher: a detach empties
-- the record and a re-attach stays empty. GetAmmoElapsed2 is read only right after net_Spawn:
-- a mode switch leaves it stale.
local SAVE   = "xrr_t_launcher_solo"
local PHASE  = "xrr_t_lrs_phase"   -- actor pstor, "saved" inside the test save
local IDS    = "xrr_t_lrs_ids"     -- actor pstor: box, loaded, emptied, typed, gl_mode
local BOX    = "inventory_box"
local WEAPON = "wpn_groza"
local GRENADE_TYPE = 1             -- ammo_vog-25_bad, the second of grenade_class
local PRIMARY = 5
local SWITCH_DISTANCE = 40
local ATTACHABLE, GL_ADDON = "wpn_aek", "wpn_addon_grenade_launcher"   -- grenade_launcher_status = 2
local GRENADE_BOX = "ammo_vog-25"

local function obj(id) return id and level.object_by_id(id) end

local function holds_section(id, section)
    local se = id and alife_object(id)
    return se ~= nil and se:section_name() == section
end

local function offline_here(id)
    local se = alife_object(id)
    return se ~= nil and not se.online and level.object_by_id(id) == nil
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

local function launcher(id) return obj(id):cast_WeaponMagazinedWGrenade() end

-- Empties first: SetAmmoElapsed2 only adds cartridges of the current type.
local function load_launcher(id, count, ammo_type)
    local wpn = launcher(id)
    wpn:SetAmmoElapsed2(0)
    wpn:SetAmmoType2(ammo_type)
    wpn:SetAmmoElapsed2(count)
end

-- a_elapsed_grenades, packed (type << 6) | count.
local function record_grenades(id)
    local se = alife_object(id)
    local data = se and utils_stpk.get_weapon_data(se)
    return data and data.xz1
end

local function record_main(id)
    local se = alife_object(id)
    return se and utils_stpk.get_weapon_data(se) or { ammo_elapsed = -1, ammo_type = -1 }
end

local function packed(count, ammo_type) return ammo_type * 64 + count end

local function check_launcher(t, what, id, count, ammo_type)
    local wpn = launcher(id)
    t.check(wpn:GetAmmoElapsed2() == count and wpn:GetAmmoType2() == ammo_type, what,
        wpn:GetAmmoElapsed2() .. " x type " .. wpn:GetAmmoType2())
end

-- The actor leaves until the box is offline, then comes back until its weapons are online.
local function offline_round_trip(t, box, weapons, while_offline)
    local home = vector():set(db.actor:position())
    local away = far_point(db.actor, SWITCH_DISTANCE * 3)
    if not away then t.fail("no point " .. SWITCH_DISTANCE * 3 .. " m away") end
    alife():set_switch_distance(SWITCH_DISTANCE)
    db.actor:set_actor_position(away)
    t.wait_until(function() return offline_here(box) end, 60, "the box offline")
    while_offline()
    db.actor:set_actor_position(home)
    t.wait_until(function()
        for _, id in ipairs(weapons) do if not obj(id) then return false end end
        return true
    end, 60, "the weapons online again")
end

local function attachable_weapon(t)
    local se = alife_create_item(ATTACHABLE, db.actor)
    if not se then t.fail(ATTACHABLE .. " not created") end
    t.wait_until(function() return obj(se.id) ~= nil end, 10, "the attachable weapon in the inventory")
    if not obj(se.id):cast_Weapon():GrenadeLauncherAttachable() then
        alife_release_id(se.id)
        t.fail(ATTACHABLE .. "'s launcher is not attachable")
    end
    return se.id
end

local function detach_case(t)
    local id = attachable_weapon(t)
    -- The detach unloads the grenade into the inventory as a box of the first grenade_class.
    local had_grenades = db.actor:object(GRENADE_BOX) ~= nil
    t.defer(function()
        if holds_section(id, ATTACHABLE) then alife_release_id(id) end
        local spare = db.actor:object(GL_ADDON)
        if spare then alife_release_id(spare:id()) end
        local unloaded = not had_grenades and db.actor:object(GRENADE_BOX)
        if unloaded then alife_release_id(unloaded:id()) end
    end)
    local addon = alife_create_item(GL_ADDON, db.actor)
    if not addon then t.fail(GL_ADDON .. " not created") end
    t.wait_until(function() return obj(addon.id) ~= nil end, 10, "the launcher addon in the inventory")
    obj(id):weapon_addon_attach(obj(addon.id))
    t.check(obj(id):cast_Weapon():IsGrenadeLauncherAttached(), "detach: the launcher is attached")
    load_launcher(id, 1, 0)
    t.wait(1)
    t.check(record_grenades(id) == packed(1, 0), "detach: the attached launcher's record holds the grenade",
        tostring(record_grenades(id)))
    obj(id):weapon_addon_detach(GL_ADDON, true)
    t.wait(1)
    -- A record still saying 1 would refill the next launcher at the weapon's next net_Spawn.
    t.check(record_grenades(id) == 0, "detach: the record is empty", tostring(record_grenades(id)))
    t.wait_until(function() return db.actor:object(GL_ADDON) ~= nil end, 10, "the detached launcher in the inventory")
    obj(id):weapon_addon_attach(db.actor:object(GL_ADDON))
    t.wait(1)
    t.check(obj(id):cast_Weapon():IsGrenadeLauncherAttached(), "detach: re-attached")
    t.check(record_grenades(id) == 0, "detach: the re-attached launcher is empty", tostring(record_grenades(id)))
end

return {
    save    = "test_place",
    timeout = 400,
    reloads = true,

    host = function(t)
        if load_var(db.actor, PHASE) ~= "saved" then
            local actor = db.actor
            local pos = actor:position()
            local box_se = alife_create(BOX, vector():set(pos.x + 1.5, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
            if not box_se then t.fail("box not created") end
            local ids = { box_se.id }
            for i = 1, 4 do
                local se = alife():create(WEAPON, pos, actor:level_vertex_id(), actor:game_vertex_id(), box_se.id)
                if not se then t.fail(WEAPON .. " not created") end
                ids[i + 1] = se.id
            end
            t.wait_until(function()
                for i = 2, 5 do if not obj(ids[i]) then return false end end
                return true
            end, 30, "the weapons online")
            local loaded, emptied, typed, gl_mode = ids[2], ids[3], ids[4], ids[5]
            load_launcher(loaded, 1, 0)
            load_launcher(emptied, 1, 0)
            load_launcher(emptied, 0, 0)
            load_launcher(typed, 1, GRENADE_TYPE)
            load_launcher(gl_mode, 1, GRENADE_TYPE)
            obj(gl_mode):cast_Weapon():SetAmmoElapsed(PRIMARY)
            launcher(gl_mode):SetGrenadeLauncherMode(true)
            t.check(obj(gl_mode):weapon_in_grenade_mode(), "setup: grenade mode")
            t.wait(1)   -- net_Export writes the records before the save
            save_var(db.actor, IDS, table.concat(ids, ","))
            save_var(db.actor, PHASE, "saved")
            t.cmd("save " .. SAVE)
            t.log("loading " .. SAVE)
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        local ids = {}
        for digits in (load_var(db.actor, IDS) or ""):gmatch("%d+") do ids[#ids + 1] = tonumber(digits) end
        local box, loaded, emptied, typed, gl_mode = ids[1], ids[2], ids[3], ids[4], ids[5]
        local switch_was = alife():switch_distance()
        local home = vector():set(db.actor:position())
        t.defer(function()
            save_var(db.actor, PHASE, nil)
            save_var(db.actor, IDS, nil)
            alife():set_switch_distance(switch_was)
            db.actor:set_actor_position(home)
            if holds_section(box, BOX) then alife_release_id(box) end
        end)
        local weapons = { loaded, emptied, typed, gl_mode }
        t.wait_until(function()
            for _, id in ipairs(weapons) do if not obj(id) then return false end end
            return true
        end, 30, "the weapons online after the load")

        check_launcher(t, "load: loaded keeps its grenade", loaded, 1, 0)
        check_launcher(t, "load: emptied stays empty", emptied, 0, 0)
        check_launcher(t, "load: typed keeps the non-default grenade", typed, 1, GRENADE_TYPE)
        local gl_wpn = obj(gl_mode):cast_Weapon()
        t.check(obj(gl_mode):weapon_in_grenade_mode(), "load: gl_mode keeps grenade mode")
        t.check(gl_wpn:GetAmmoElapsed() == 1, "load: gl_mode has one grenade active", tostring(gl_wpn:GetAmmoElapsed()))
        t.check(launcher(gl_mode):GetAmmoElapsed2() == PRIMARY, "load: gl_mode's primary count, no grenade added",
            tostring(launcher(gl_mode):GetAmmoElapsed2()))
        t.check(gl_wpn:GetAmmoType() == GRENADE_TYPE and launcher(gl_mode):GetAmmoType2() == 0,
            "load: gl_mode's grenade type stays the launcher's, not the primary's",
            "launcher " .. gl_wpn:GetAmmoType() .. ", primary " .. launcher(gl_mode):GetAmmoType2())
        t.wait(1)
        -- In grenade mode the export leaves the grenade byte 0: the launcher is the main count then.
        local want = { [loaded] = packed(1, 0), [emptied] = 0, [typed] = packed(1, GRENADE_TYPE), [gl_mode] = 0 }
        local function check_records(what)
            for _, id in ipairs(weapons) do
                t.check(record_grenades(id) == want[id], what .. ": record of " .. id, tostring(record_grenades(id)))
            end
            local main = record_main(gl_mode)
            t.check(main.ammo_elapsed == 1 and main.ammo_type == GRENADE_TYPE, what .. ": gl_mode's record holds the launcher as its main count",
                main.ammo_elapsed .. " x type " .. main.ammo_type)
        end
        check_records("load")

        offline_round_trip(t, box, weapons, function() check_records("offline") end)
        check_launcher(t, "online: loaded restored", loaded, 1, 0)
        check_launcher(t, "online: emptied still empty", emptied, 0, 0)
        check_launcher(t, "online: typed restored with its type", typed, 1, GRENADE_TYPE)
        t.check(not obj(gl_mode):weapon_in_grenade_mode(), "online: gl_mode is back in normal mode")
        check_launcher(t, "online: gl_mode's grenade restored", gl_mode, 1, GRENADE_TYPE)
        t.check(obj(gl_mode):cast_Weapon():GetAmmoElapsed() == 0, "online: gl_mode's primary is empty (no record holds it)",
            tostring(obj(gl_mode):cast_Weapon():GetAmmoElapsed()))
        alife():set_switch_distance(switch_was)

        detach_case(t)
    end,
}
