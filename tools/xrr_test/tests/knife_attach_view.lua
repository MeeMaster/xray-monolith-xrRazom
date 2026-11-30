-- Host only: a knife attached to a holder leaves scope_radius, the local player's sight
-- global, alone (CWeapon::OnZoomOut). Only the radius is marked: a spawn clears
-- scope_2dtexactive by itself, and GAMMA's fakelens.script zeroes the radius on that edge.
local MARK_RADIUS = 0.7
local CONTROL = "bandage"   -- the same steps with no weapon: the mark survives them

local function radius() return get_console():get_float("scope_radius") end

return {
    save    = "test_place",
    timeout = 120,

    host = function(t)
        local old_radius = radius()
        local created = {}
        t.defer(function()
            t.cmd("scope_radius " .. old_radius)
            for _, id in ipairs(created) do
                local se = alife_object(id)
                if se then alife_release(se) end
            end
        end)
        db.actor:activate_slot(0)
        t.wait(3)
        t.check(get_console():get_integer("scope_2dtexactive") == 0, "no 2D scope up")

        for _, section in ipairs({ CONTROL, "wpn_knife" }) do
            t.cmd("scope_radius " .. MARK_RADIUS)
            t.wait(1)
            t.check(math.abs(radius() - MARK_RADIUS) < 0.01, section .. ": the mark holds while idle", tostring(radius()))
            local se = alife_create_item(section, db.actor)
            if not se then t.fail("no " .. section .. " created") end
            created[#created + 1] = se.id
            t.wait_until(function()
                local obj = level.object_by_id(se.id)
                local parent = obj and obj:parent()
                return parent and parent:id() == db.actor:id()
            end, 20, section .. " in the inventory")
            t.wait(0.5)
            t.check(math.abs(radius() - MARK_RADIUS) < 0.01, section .. " attach leaves scope_radius alone", tostring(radius()))
        end
    end,
}
