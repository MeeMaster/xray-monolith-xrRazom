-- Host + peer: a weapon that is not the local player's leaves the local view alone.
-- scope_radius and scope_2dtexactive are the globals a sight writes. The host marks them, then:
--   launcher a toggle on the aiming avatar's weapon: the globals and the zoom-type callback
--   zoom-out OnZoomOut on the avatar's weapon while it is flagged aiming
--   holster  the peer puts the weapon away while aiming (passes on an unfixed build too)
local PHASE  = "xrr_t_view_phase"   -- host -> peer: "aim:<id>" | "holster" | "end"
local STATE  = "xrr_t_view_state"   -- peer -> host: the phase it has reached
local WEAPON = "wpn_groza"          -- launcher built in
local MARK_RADIUS = 0.7

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function radius() return get_console():get_float("scope_radius") end
local function tex_active() return get_console():get_integer("scope_2dtexactive") end
local function radius_kept() return math.abs(radius() - MARK_RADIUS) < 0.01 end

local function mark(t)
    t.cmd("scope_radius " .. MARK_RADIUS)
    t.cmd("scope_2dtexactive 1")
end

local function weapon_of(avatar, id)
    local item = avatar:active_item()
    return item and item:id() == id and item or nil
end

return {
    save    = "test_place",
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar_id
        t.wait_until(function()
            nick, netid, avatar_id = peer_slot()
            return nick and nick ~= "" and avatar_id and level.object_by_id(avatar_id)
        end, 90, "the peer's avatar")
        local avatar = level.object_by_id(avatar_id)
        local old_radius, old_tex = radius(), tex_active()
        local created, callbacks = {}, {}
        local function on_zoom_type(obj) callbacks[#callbacks + 1] = obj:id() end
        t.defer(function()
            UnregisterScriptCallback("actor_on_weapon_zoom_type_changed", on_zoom_type)
            t.cmd("scope_radius " .. old_radius)
            t.cmd("scope_2dtexactive " .. old_tex)
            for _, id in ipairs(created) do
                local se = alife_object(id)
                if se then alife_release(se) end
            end
            players:SetPeerVarOf(nick, PHASE, "")
            players:SetPeerVarOf(nick, STATE, "")
        end)
        RegisterScriptCallback("actor_on_weapon_zoom_type_changed", on_zoom_type)
        db.actor:activate_slot(0)
        t.wait(3)

        local rifle = alife_create_item(WEAPON, db.actor)
        if not rifle then t.fail("no " .. WEAPON .. " created") end
        created[#created + 1] = rifle.id
        t.wait_until(function()
            local se = alife_object(rifle.id)
            return se and se.parent_id == db.actor:id() and level.object_by_id(rifle.id)
        end, 20, "the rifle in the host's inventory")
        t.wait(1)
        -- Built in on base Anomaly, an attachable addon in GAMMA.
        local rifle_obj = level.object_by_id(rifle.id)
        if rifle_obj:weapon_grenadelauncher_status() == 2 and not rifle_obj:weapon_is_grenadelauncher() then
            local section = ini_sys:r_string_ex(WEAPON, "grenade_launcher_name")
            local addon = section and alife_create_item(section, db.actor)
            if not addon then t.fail("no launcher addon " .. tostring(section)) end
            created[#created + 1] = addon.id
            t.wait_until(function() return level.object_by_id(addon.id) ~= nil end, 20, "the launcher addon")
            t.wait(0.5)
            rifle_obj:weapon_addon_attach(level.object_by_id(addon.id))
            t.wait_until(function() return rifle_obj:weapon_is_grenadelauncher() end, 10, "the launcher attached")
        end
        players:SendGiveItem(netid, rifle.id)
        players:SetPeerVarOf(nick, PHASE, "aim:" .. rifle.id)
        local wpn
        t.wait_until(function()
            wpn = weapon_of(avatar, rifle.id)
            return wpn and wpn:cast_Weapon():IsZoomed()
        end, 60, "the avatar aiming the rifle")

        local glw = wpn:cast_WeaponMagazinedWGrenade()
        if not glw or not glw:IsGrenadeLauncherAttached() then t.fail("the rifle has no launcher") end
        for _, on in ipairs({ true, false }) do
            local what = on and "launcher on" or "launcher off"
            t.wait_until(function() return wpn:cast_Weapon():IsZoomed() end, 10, "still aiming before " .. what)
            mark(t)
            callbacks = {}
            local before = glw:GetGrenadeLauncherMode()
            glw:SetGrenadeLauncherMode(on)
            -- Read at once: the peer's own state stream may flip the mode back later.
            t.check(before ~= on and glw:GetGrenadeLauncherMode() == on, what .. ": the mode switched")
            t.check(radius_kept(), what .. ": scope_radius alone", tostring(radius()))
            t.check(tex_active() == 1, what .. ": scope_2dtexactive alone", tostring(tex_active()))
            t.check(#callbacks == 0, what .. ": no zoom-type callback", "fired " .. #callbacks .. " time(s)")
        end

        -- The peer's holster clears the aim flag before the hide, so OnZoomOut is called by hand.
        t.wait_until(function() return wpn:cast_Weapon():IsZoomed() end, 10, "still aiming before the zoom-out")
        mark(t)
        wpn:cast_Weapon():StopZoom()
        t.check(radius_kept(), "zoom-out: scope_radius alone", tostring(radius()))
        t.check(tex_active() == 1, "zoom-out: scope_2dtexactive alone", tostring(tex_active()))

        mark(t)
        players:SetPeerVarOf(nick, PHASE, "holster")
        t.wait_until(function() return players:GetPeerVarOf(nick, STATE) == "holster" end, 30, "the peer holstering")
        t.wait_until(function() return not weapon_of(avatar, rifle.id) or not wpn:cast_Weapon():IsZoomed() end, 15,
                     "the avatar lowering the rifle")
        t.wait(2)
        t.check(radius_kept(), "holster mid-aim: scope_radius alone", tostring(radius()))
        t.check(tex_active() == 1, "holster mid-aim: scope_2dtexactive alone", tostring(tex_active()))
        players:SetPeerVarOf(nick, PHASE, "end")
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local id
        t.wait_until(function()
            id = tonumber(players:GetPeerVar(PHASE):match("^aim:(%d+)$"))
            return id ~= nil
        end, 180, "the host's rifle")
        local item
        t.wait_until(function()
            item = level.object_by_id(id)
            local parent = item and item:parent()
            return parent and parent:id() == db.actor:id()
        end, 30, "the rifle in our inventory")
        db.actor:move_to_slot(item, 2)
        t.wait(1)
        db.actor:activate_slot(2)
        t.wait_until(function()
            local active = db.actor:active_item()
            return active and active:id() == id and not active:cast_Weapon():IsPending()
        end, 15, "the rifle drawn")
        t.wait(1)
        local zoom = bind_to_dik(key_bindings.kWPN_ZOOM)
        local function zoomed() return item:cast_Weapon():IsZoomed() end
        t.defer(function() level.release_action(zoom) end)
        level.press_action(zoom)
        t.wait(1)
        if not zoomed() then
            level.release_action(zoom)
            level.press_action(zoom)
        end
        t.wait_until(zoomed, 10, "aiming here")
        t.wait_until(function() return players:GetPeerVar(PHASE) == "holster" end, 90, "the host's holster phase")
        db.actor:activate_slot(0)
        players:SetPeerVar(STATE, "holster")
        t.wait_until(function() return players:GetPeerVar(PHASE) == "end" end, 60, "the host's end")
    end,
}
