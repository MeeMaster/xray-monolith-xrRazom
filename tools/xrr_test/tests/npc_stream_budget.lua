-- NPC stream measurement at the Great Swamp pump station, host + peer. The host stays
-- where the save leaves it; the peer stands SPOT_DIST from the pump station facing it,
-- first unzoomed, then zoomed through its binoculars (or weapon). Checks nothing about
-- smoothness: the run exists for the host's [xrr-stats] lines, one per 10 s per phase.
local PUMP_SMART = "mar_smart_terrain_5_8"
local SPOT_DIST  = 120
local PHASE_SEC  = 65
local PHASE = "xrr_t_stream_phase"   -- host -> peer: "x,y,z,fx,fz|noz" / "...|zoom" / "done"
local ACK   = "xrr_t_stream_ack"     -- peer -> host: the phase it entered, or "nozoom:<why>"

local function peer_nick()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            local n = p:GetPeerNicknameAt(i)
            if n ~= "" then return n end
        end
    end
end

local function graph_point(from, dir, dist)
    for d = dist, dist - 40, -5 do
        local probe = vector():set(from.x + dir.x * d, from.y, from.z + dir.z * d)
        local vid = level.vertex_id(probe)
        if vid and vid < 4294967295 then return level.vertex_position(vid), d end
    end
end

local function zoom_key() return bind_to_dik(key_bindings.kWPN_ZOOM) end

-- The base save has no peer record, so the peer's first join stops at character
-- creation. That run saves FIXTURE right after the join; its .xrr_peers sidecar
-- carries the record, and every later run loads it instead.
local BASE_SAVE = "pumpstation debug accepted"
local FIXTURE   = "xrr_test_pump"
local function have_fixture()
    local f = io.open(getFS():update_path("$game_saves$", "") .. FIXTURE .. ".xrr_peers", "rb")
    if f then f:close() end
    return f ~= nil
end
local LOADED = have_fixture() and FIXTURE or BASE_SAVE

return {
    save    = LOADED,
    timeout = 480,

    host = function(t)
        local p = XrrPlayers()
        local nick
        t.cmd("xrr_perf_probe 1")   -- [xrr-frame] lines: the host frame-time gate
        t.wait_until(function() nick = peer_nick() return nick end, 120, "the peer's avatar")
        if LOADED ~= FIXTURE then
            t.cmd("save " .. FIXTURE)
            t.wait(2)
            t.check(have_fixture(), "fixture save written with its peer sidecar", FIXTURE)
        end

        local sm = SIMBOARD.smarts_by_names[PUMP_SMART]
        if not sm then return t.fail("no smart " .. PUMP_SMART .. " on " .. level.name()) end
        local pump = sm.position
        local hp = db.actor:position()
        t.log(string.format("host at %.1f %.1f %.1f, %.0f m from the pump station on %s",
                            hp.x, hp.y, hp.z, hp:distance_to(pump), level.name()))

        local dir = vector():set(hp.x - pump.x, 0, hp.z - pump.z)
        if dir:magnitude() < 1 then dir = vector():set(1, 0, 0) end
        dir:normalize()
        local spot, d = graph_point(pump, dir, SPOT_DIST)
        if not spot then return t.fail("no level vertex near the peer spot") end
        t.log(string.format("peer spot %.1f %.1f %.1f, %d m from the pump station", spot.x, spot.y, spot.z, d))
        local head = string.format("%.2f,%.2f,%.2f,%.3f,%.3f", spot.x, spot.y, spot.z, -dir.x, -dir.z)

        for _, ph in ipairs({ "noz", "zoom" }) do
            p:SetPeerVarOf(nick, PHASE, head .. "|" .. ph)
            t.wait_until(function()
                local a = p:GetPeerVarOf(nick, ACK)
                return a == ph or a:find("^nozoom")
            end, 30, "the peer to enter " .. ph)
            t.log("PHASE " .. ph .. " begin (ack " .. p:GetPeerVarOf(nick, ACK) .. ")")
            t.wait(PHASE_SEC)
            t.log("PHASE " .. ph .. " end")
        end
        p:SetPeerVarOf(nick, PHASE, "done")
        t.wait(2)
        p:SetPeerVarOf(nick, PHASE, "")
        p:SetPeerVarOf(nick, ACK, "")
    end,

    peer = function(t)
        local p = XrrPlayers()
        local seen = ""
        while true do
            local v
            t.wait_until(function() v = p:GetPeerVar(PHASE) return v ~= "" and v ~= seen end,
                         180, "the host's next phase")
            seen = v
            if v == "done" then break end

            local x, y, z, fx, fz, ph = v:match("^([^,]+),([^,]+),([^,]+),([^,]+),([^|]+)|(%a+)$")
            local spot = vector():set(tonumber(x), tonumber(y), tonumber(z))
            local face = vector():set(tonumber(fx), 0, tonumber(fz))
            db.actor:set_actor_position(spot)
            db.actor:set_actor_direction(-face:getH())
            t.wait(2)

            local ack = ph
            if ph == "zoom" then
                local item
                for _, slot in ipairs({ 5, 3, 2 }) do
                    if db.actor:item_in_slot(slot) then
                        db.actor:activate_slot(slot)
                        t.wait(2.5)
                        item = db.actor:active_item()
                        if item then break end
                    end
                end
                if item then
                    level.press_action(zoom_key())
                    t.log("zoom on " .. item:section())
                else
                    ack = "nozoom:no weapon or binoculars"
                end
            end
            p:SetPeerVar(ACK, ack)
            t.log("PHASE " .. ph .. " at " .. string.format("%.1f %.1f %.1f", db.actor:position().x,
                  db.actor:position().y, db.actor:position().z))
        end
        level.release_action(zoom_key())
    end,
}
