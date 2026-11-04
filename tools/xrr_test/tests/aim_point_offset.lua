-- Measurement, host (+ peer): how far an NPC's aim point on a first-person player (the
-- eye camera, CSightManager::aim_target's HUDview branch) is from the one it takes on an
-- avatar (the bip01_head bone). Each pose logs offsets in the player's own frame:
-- fwd along facing, lat to the right, up. Logs numbers only; nothing is judged.
local POSE = "xrr_t_pose"   -- host -> peer: pose to take next
local AT   = "xrr_t_at"     -- peer -> host: "<pose>|<eye rel>|<head rel>" once settled
local DONE = "xrr_t_done"

local POSES = { "stand", "stand_wpn", "aim", "crouch_wpn", "crouch_aim" }
local SAMPLES = 20

local function frame(v, dir)
    local h = vector():set(dir.x, 0, dir.z)
    local len = math.sqrt(h.x * h.x + h.z * h.z)
    if len < 1e-4 then return v.y, 0, 0 end
    h.x, h.z = h.x / len, h.z / len
    return v.x * h.x + v.z * h.z, v.x * h.z - v.z * h.x, v.y   -- fwd, lat, up
end

local function fmt3(f, l, u) return string.format("%.3f,%.3f,%.3f", f, l, u) end
local function parse3(s)
    local a, b, c = s:match("^([%-%d%.]+),([%-%d%.]+),([%-%d%.]+)$")
    return tonumber(a), tonumber(b), tonumber(c)
end

local function crouched() return IsMoveState("mcCrouch") end
local function zoomed() return axr_main.weapon_is_zoomed and true or false end

-- Crouch is either a toggle (press flips it) or a hold (wishful set only while the key
-- is held), so the hold is re-asserted every tick while a pose is sampled.
local hold_crouch = false
local function tick(t)
    if hold_crouch then level.hold_action(bind_to_dik(key_bindings.kCROUCH)) end
    t.wait(0.02)
end

local function wait_ticks(t, sec)
    local stop = time_global() + sec * 1000
    while time_global() < stop do tick(t) end
end

local function set_crouch(t, on)
    if crouched() == on then return end
    local dik = bind_to_dik(key_bindings.kCROUCH)
    hold_crouch = false
    level.press_action(dik); level.release_action(dik)
    wait_ticks(t, 0.6)
    if crouched() ~= on and on then hold_crouch = true end
    wait_ticks(t, 0.8)
end

local function set_zoom(t, on)
    if zoomed() == on then return end
    local dik = bind_to_dik(key_bindings.kWPN_ZOOM)
    if on then level.press_action(dik) else level.release_action(dik) end
    wait_ticks(t, 0.8)
    if zoomed() ~= on then
        level.press_action(dik); level.release_action(dik)
        wait_ticks(t, 0.8)
    end
end

local function first_weapon_slot()
    for _, s in ipairs({ 2, 3, 1 }) do
        local it = db.actor:item_in_slot(s)
        if it and IsWeapon(it) and not IsMelee(it) then return s end
    end
end

local function take_pose(t, pose)
    local wpn = pose ~= "stand"
    local slot = wpn and first_weapon_slot() or 0
    if db.actor:active_slot() ~= slot then
        if slot == 0 then set_zoom(t, false) end
        db.actor:activate_slot(slot)
        wait_ticks(t, 2.5)
    end
    set_crouch(t, pose:find("crouch") ~= nil)
    set_zoom(t, pose:find("aim") ~= nil)
    wait_ticks(t, 1.5)
end

local function add(acc, v, dir)
    local f, l, u = frame(v, dir)
    acc[1], acc[2], acc[3] = acc[1] + f, acc[2] + l, acc[3] + u
end

-- Averages over SAMPLES ticks: eye camera, head bone and eye_right bone relative to
-- the body origin in the body's frame, plus eye camera minus head bone in the camera's frame.
local function sample_self(t)
    local e, h, r, d = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }
    for _ = 1, SAMPLES do
        local pos = db.actor:position()
        local eye = device().cam_pos
        local head = db.actor:bone_position("bip01_head")
        local body = db.actor:direction()
        add(e, vector():sub(eye, pos), body)
        add(h, vector():sub(head, pos), body)
        add(r, vector():sub(db.actor:bone_position("eye_right"), pos), body)
        add(d, vector():sub(eye, head), device().cam_dir)
        tick(t)
    end
    for _, v in ipairs({ e, h, r, d }) do for i = 1, 3 do v[i] = v[i] / SAMPLES end end
    return e, h, r, d
end

local function sample_avatar(t, av)
    local h, r = { 0, 0, 0 }, { 0, 0, 0 }
    for _ = 1, SAMPLES do
        local pos, dir = av:position(), av:direction()
        add(h, vector():sub(av:bone_position("bip01_head"), pos), dir)
        add(r, vector():sub(av:bone_position("eye_right"), pos), dir)
        t.wait(0.02)
    end
    for i = 1, 3 do h[i], r[i] = h[i] / SAMPLES, r[i] / SAMPLES end
    return h, r
end

local function dist(a, b)
    return math.sqrt((a[1] - b[1]) ^ 2 + (a[2] - b[2]) ^ 2 + (a[3] - b[3]) ^ 2)
end

local function log_self(t, who, pose, e, h, r, d)
    t.log(string.format(
        "%s %-10s mstate=%d zoom=%s eye_rel=(%s) head_rel=(%s) eye_bone_rel=(%s) "
        .. "eye-head cam-frame=(%s) |eye-head|=%.3f |eye-eye_bone|=%.3f",
        who, pose, level.actor_moving_state(), tostring(zoomed()), fmt3(e[1], e[2], e[3]),
        fmt3(h[1], h[2], h[3]), fmt3(r[1], r[2], r[3]), fmt3(d[1], d[2], d[3]),
        dist(e, h), dist(e, r)))
end

local function peer_entry()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i) end
    end
end

return {
    save         = "29",
    timeout      = 420,
    join_timeout = 240,

    host = function(t)
        t.log("format: rel = (fwd,lat,up) m from the body origin in the body frame")
        wait_ticks(t, 3)
        for _, pose in ipairs(POSES) do
            take_pose(t, pose)
            log_self(t, "host", pose, sample_self(t))
        end
        set_zoom(t, false); set_crouch(t, false); hold_crouch = false

        local p = XrrPlayers()
        if p:GetPeerCount() == 0 then
            t.check(true, "host-only measurement done")
            return
        end
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_entry()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 90, "the peer's avatar")
        local av = level.object_by_id(avatar)
        for _, pose in ipairs(POSES) do
            p:SetPeerVarOf(nick, POSE, pose)
            t.wait_until(function() return p:GetPeerVarOf(nick, AT):find("^" .. pose .. "|") end,
                         60, "peer in pose " .. pose)
            -- The avatar trails the peer by the stream's delay; let it settle.
            t.wait(1.0)
            local h, r = sample_avatar(t, av)
            local _, eye_s, head_s = p:GetPeerVarOf(nick, AT):match("^([^|]+)|([^|]+)|([^|]+)$")
            local pe = { parse3(eye_s) }
            local ph = { parse3(head_s) }
            t.log(string.format(
                "avatar %-10s head_rel=(%s) eye_bone_rel=(%s) peer eye_rel=(%s) peer head_rel=(%s) "
                .. "|avatar head - peer eye|=%.3f |avatar eye_bone - peer eye|=%.3f "
                .. "|avatar head - peer head|=%.3f",
                pose, fmt3(h[1], h[2], h[3]), fmt3(r[1], r[2], r[3]), eye_s, head_s,
                dist(h, pe), dist(r, pe), dist(h, ph)))
        end
        p:SetPeerVarOf(nick, POSE, "end")
        t.wait_until(function() return p:GetPeerVarOf(nick, DONE) == "1" end, 30, "peer done")
        for _, k in ipairs({ POSE, AT, DONE }) do p:SetPeerVarOf(nick, k, "") end
        t.check(true, "host + avatar measurement done")
    end,

    peer = function(t)
        local p = XrrPlayers()
        local last = ""
        while true do
            local pose = ""
            t.wait_until(function()
                pose = p:GetPeerVar(POSE)
                return pose ~= "" and pose ~= last
            end, 120, "the host's next pose")
            last = pose
            if pose == "end" then break end
            take_pose(t, pose)
            local e, h, r, d = sample_self(t)
            log_self(t, "peer", pose, e, h, r, d)
            p:SetPeerVar(AT, pose .. "|" .. fmt3(e[1], e[2], e[3]) .. "|" .. fmt3(h[1], h[2], h[3]))
            -- Hold the pose while the host samples the avatar.
            wait_ticks(t, 3.0)
        end
        set_zoom(t, false); set_crouch(t, false); hold_crouch = false
        p:SetPeerVar(DONE, "1")
        t.wait(3)
    end,
}
