-- Host + peer: the identity swap answers stance, and an avatar's shots raise
-- avatar_on_weapon_fired on the host. The peer stands, crouches, then fires one burst.
local PHASE = "xrr_t_phase"   -- peer -> host: "stand" | "crouch" | "fired"
local ACK   = "xrr_t_ack"     -- host -> peer: the phase it has checked

local function peer_entry()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            local obj = level.object_by_id(p:GetPeerLocalIdAt(i))
            if obj then return p:GetPeerNicknameAt(i), obj end
        end
    end
end

local function crouching_as(av)
    return XrrPlayerIdentityCall(av, IsMoveState, "mcCrouch") and true or false
end

-- Crouch is a toggle or a hold depending on the player's settings; a hold is re-asserted.
local hold = false
local function tick(t)
    if hold then level.hold_action(bind_to_dik(key_bindings.kCROUCH)) end
    t.wait(0.02)
end

local function wait_ticks(t, sec)
    local stop = time_global() + sec * 1000
    while time_global() < stop do tick(t) end
end

local function crouch(t, on)
    if IsMoveState("mcCrouch") == on then return end
    local dik = bind_to_dik(key_bindings.kCROUCH)
    hold = false
    level.press_action(dik); level.release_action(dik)
    wait_ticks(t, 0.6)
    if on and not IsMoveState("mcCrouch") then hold = true end
    wait_ticks(t, 0.8)
end

return {
    save    = "29",
    timeout = 240,

    host = function(t)
        local p = XrrPlayers()
        local nick, av
        local own_moving_state = level.actor_moving_state
        t.wait_until(function() nick, av = peer_entry() return av ~= nil end, 90, "the peer's avatar")
        local fired = 0
        local function on_fired(avatar) if avatar:id() == av:id() then fired = fired + 1 end end
        RegisterScriptCallback("avatar_on_weapon_fired", on_fired)

        local function at(phase)
            t.wait_until(function() return p:GetPeerVarOf(nick, PHASE) == phase end, 60, "peer " .. phase)
            t.wait(1)   -- the stream's delay
        end

        at("stand")
        t.check(not crouching_as(av), "standing peer: not crouched under its identity",
                tostring(p:AvatarMoveState(av:id())))
        p:SetPeerVarOf(nick, ACK, "stand")

        at("crouch")
        local word = p:AvatarMoveState(av:id())
        t.check(crouching_as(av), "crouching peer: crouched under its identity", tostring(word))
        t.check(not IsMoveState("mcCrouch"), "the host's own stance is unchanged outside the swap")
        t.check(level.actor_moving_state == own_moving_state, "actor_moving_state restored")
        p:SetPeerVarOf(nick, ACK, "crouch")

        at("fired")
        t.wait_until(function() return fired > 0 end, 10, "avatar_on_weapon_fired")
        t.log("avatar_on_weapon_fired raised " .. fired .. " time(s)")
        p:SetPeerVarOf(nick, ACK, "fired")
        UnregisterScriptCallback("avatar_on_weapon_fired", on_fired)
        t.wait(3)
        p:SetPeerVarOf(nick, PHASE, "")
        p:SetPeerVarOf(nick, ACK, "")
    end,

    peer = function(t)
        local p = XrrPlayers()
        local function phase(name)
            p:SetPeerVar(PHASE, name)
            local stop = time_global() + 60000
            while p:GetPeerVar(ACK) ~= name and time_global() < stop do tick(t) end
            t.check(p:GetPeerVar(ACK) == name, "host checked " .. name)
        end

        crouch(t, false)
        wait_ticks(t, 1)
        phase("stand")

        crouch(t, true)
        phase("crouch")
        crouch(t, false)
        hold = false

        local slot
        for _, s in ipairs({ 2, 3, 1 }) do
            local it = db.actor:item_in_slot(s)
            if it and IsWeapon(it) and not IsMelee(it) then slot = s break end
        end
        if not slot then t.fail("no firearm in slots 1-3") end
        db.actor:activate_slot(slot)
        wait_ticks(t, 2.5)
        local fire = bind_to_dik(key_bindings.kWPN_FIRE)
        level.press_action(fire)
        wait_ticks(t, 0.3)
        level.release_action(fire)
        phase("fired")
        t.wait(2)
    end,
}
