-- Host + peer (-Peer): the host sets condition and uses on box items live beside it while the
-- peer's copies are offline (seen online once, then the peer leaves at a 40 m switch distance).
--   offline  bind_item.item_condition / item_device.dev_condition / bind_item.item_uses
--   online   condition() / get_remaining_uses() after the peer returns
-- Both reads are blob-independent: the offline switch cleared client_data. No launcher or mode
-- case: no host script voices INV_F_GL_GRENADES for a box item, and modes have no delta field.
local PHASE  = "xrr_ifo_phase"    -- host -> peer: "<name>|<payload>"
local RESULT = "xrr_ifo_result"   -- peer -> host: "<name>|ok" or "<name>|<what failed>"
local BOX    = "inventory_box"
local KNIFE  = "swiss_knife"
local DEVICE = "detector_simple"
local MULTIS = { "vodka", "bandage", "medkit", "bread" }
local KNIFE_CONDITION, DEVICE_CONDITION, USES = 0.37, 0.42, 1
local SWITCH_DISTANCE = 40
local TOL = 0.01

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

-- The nearest smart terrain on this level at least `dist` metres away: a straight-line
-- probe stops at the first wall.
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

local function at(pos) return string.format("%f,%f,%f", pos.x, pos.y, pos.z) end

local function point(text)
    local px, py, pz = (text or ""):match("([^,]+),([^,]+),([^,|]+)")
    return px and vector():set(tonumber(px), tonumber(py), tonumber(pz))
end

-- The record's condition, which the fact also writes; logged, since the binder outranks it.
local function record_condition(id)
    local se = alife_object(id)
    local data = se and utils_stpk.get_item_data(se)
    return data and data.condition
end

-- Host

local function host_phase(t, nick, name, payload, timeout)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, RESULT, "")
    players:SetPeerVarOf(nick, PHASE, name .. "|" .. (payload or ""))
    t.wait_until(function()
        return players:GetPeerVarOf(nick, RESULT):find("^" .. name .. "|") ~= nil
    end, timeout or 120, "the peer's verdict on " .. name)
    local verdict = players:GetPeerVarOf(nick, RESULT)
    return t.check(verdict == name .. "|ok", "peer: " .. name, verdict)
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

return {
    save    = "test_place",
    timeout = 500,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, box
        t.defer(function()
            if holds_section(box, BOX) then alife_release_id(box) end
            if nick then
                players:SetPeerVarOf(nick, PHASE, "")
                players:SetPeerVarOf(nick, RESULT, "")
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), db.actor:position()) < 15
        end, 120, "the peer's avatar next to the host")
        t.clear_hostiles()
        local multi = multi_section()
        if not multi then t.fail("no multi-use section among " .. table.concat(MULTIS, ",")) end

        local actor = db.actor
        local pos = actor:position()
        local box_se = alife_create(BOX, vector():set(pos.x + 1.5, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
        if not box_se then t.fail("box not created") end
        box = box_se.id
        local ids = {}
        for i, section in ipairs({ KNIFE, DEVICE, multi }) do
            local se = alife():create(section, pos, actor:level_vertex_id(), actor:game_vertex_id(), box)
            if not se then t.fail(section .. " not created") end
            ids[i] = se.id
        end
        local knife, device, multi_id = ids[1], ids[2], ids[3]
        t.wait_until(function() return obj(knife) and obj(device) and obj(multi_id) end, 30, "the box's items online here")
        local listed = box .. "," .. table.concat(ids, ",")
        if not host_phase(t, nick, "near", listed) then t.fail("the copies never came online on the peer") end

        local away = far_point(actor, SWITCH_DISTANCE * 3)
        if not away then t.fail("no point " .. SWITCH_DISTANCE * 3 .. " m away") end
        if not host_phase(t, nick, "leave", at(away) .. "|" .. listed) then t.fail("the copies never went offline on the peer") end

        t.check(XrrAlife():SetItemCondition(knife, KNIFE_CONDITION), "host: SetItemCondition took the knife")
        t.check(XrrAlife():SetItemCondition(device, DEVICE_CONDITION), "host: SetItemCondition took the device")
        obj(multi_id):set_remaining_uses(USES)
        t.check(near(obj(knife):condition(), KNIFE_CONDITION), "host: the knife's condition", tostring(obj(knife):condition()))
        t.check(near(obj(device):condition(), DEVICE_CONDITION), "host: the device's condition", tostring(obj(device):condition()))
        t.check(obj(multi_id):get_remaining_uses() == USES, "host: the multi-use item's uses",
            tostring(obj(multi_id):get_remaining_uses()))

        host_phase(t, nick, "offline", listed)
        local here = actor:position()
        host_phase(t, nick, "online", at(vector():set(here.x - 1.5, here.y, here.z)) .. "|" .. listed)
    end,

    peer = function(t)
        local switch_was = alife():switch_distance()
        local home
        t.defer(function()
            alife():set_switch_distance(switch_was)
            if home then db.actor:set_actor_position(home) end
        end)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)
        t.wait_until(xrr_item_mdata_ready, 60, "this machine's ItemMData prime")

        do
            local ids = split_ids(peer_wait_phase(t, "near"))
            local knife, device, multi = ids[2], ids[3], ids[4]
            t.wait_until(function() return obj(knife) and obj(device) and obj(multi) end, 60, "the copies online here")
            -- Without these entries the condition write has nothing to overwrite, by design.
            t.wait_until(function()
                return bind_item.item_condition[knife] ~= nil and item_device.dev_condition[device] ~= nil
                    and bind_item.item_uses[multi] ~= nil
            end, 20, "the binders' table entries")
            peer_report("near", {})
        end

        do
            local payload = peer_wait_phase(t, "leave")
            local away = point(payload)
            local ids = split_ids(payload:match("|(.*)$"))
            home = vector():set(db.actor:position())
            alife():set_switch_distance(SWITCH_DISTANCE)
            db.actor:set_actor_position(away)
            t.wait_until(function()
                for _, id in ipairs(ids) do if not offline_here(id) then return false end end
                return true
            end, 60, "the box and its items offline here")
            peer_report("leave", {})
        end

        do
            local ids = split_ids(peer_wait_phase(t, "offline"))
            local knife, device, multi = ids[2], ids[3], ids[4]
            local read = {}
            holds_within(t, function()
                read.knife  = bind_item.item_condition[knife]
                read.device = item_device.dev_condition[device]
                read.uses   = bind_item.item_uses[multi]
                return near(read.knife, KNIFE_CONDITION) and near(read.device, DEVICE_CONDITION) and read.uses == USES
            end, 15, "the host's values in the tables")
            t.log(string.format("offline: tables knife %s device %s uses %s (m_data %s); records knife %s device %s",
                tostring(read.knife), tostring(read.device), tostring(read.uses),
                tostring((alife_storage_manager.get_state().item_remaining_uses or {})[multi]),
                tostring(record_condition(knife)), tostring(record_condition(device))))
            local bad = {}
            for _, id in ipairs(ids) do
                if not offline_here(id) then bad[#bad + 1] = id .. " came online during the read" end
            end
            if not t.check(near(read.knife, KNIFE_CONDITION), "offline: the knife's bind_item entry", tostring(read.knife)) then
                bad[#bad + 1] = "knife table " .. tostring(read.knife)
            end
            if not t.check(near(read.device, DEVICE_CONDITION), "offline: the device's item_device entry", tostring(read.device)) then
                bad[#bad + 1] = "device table " .. tostring(read.device)
            end
            if not t.check(read.uses == USES, "offline: the multi-use item's bind_item entry", tostring(read.uses)) then
                bad[#bad + 1] = "uses table " .. tostring(read.uses)
            end
            peer_report("offline", bad)
        end

        do
            local payload = peer_wait_phase(t, "online")
            local ids = split_ids(payload:match("|(.*)$"))
            local knife, device, multi = ids[2], ids[3], ids[4]
            db.actor:set_actor_position(point(payload))
            t.wait_until(function() return obj(knife) and obj(device) and obj(multi) end, 60, "the copies online here again")
            alife():set_switch_distance(switch_was)
            t.wait(3)   -- the binders restore at their first update
            local bad = {}
            local knife_now, device_now, uses_now = obj(knife):condition(), obj(device):condition(), obj(multi):get_remaining_uses()
            if not t.check(near(knife_now, KNIFE_CONDITION), "online: the knife's condition", tostring(knife_now)) then
                bad[#bad + 1] = "knife " .. tostring(knife_now)
            end
            if not t.check(near(device_now, DEVICE_CONDITION), "online: the device's condition", tostring(device_now)) then
                bad[#bad + 1] = "device " .. tostring(device_now)
            end
            if not t.check(uses_now == USES, "online: the multi-use item's uses", tostring(uses_now)) then
                bad[#bad + 1] = "uses " .. tostring(uses_now)
            end
            peer_report("online", bad)
        end
        t.wait(3)
    end,
}
