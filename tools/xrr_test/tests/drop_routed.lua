-- Host + peer: a peer's drop is a request the host answers. busy: held, in flight and unusable
-- past 5 s, one DROP; equip: the engine slot move still works in flight; refuse: a host release
-- racing the DROP never leaves a ground copy here. Unrouted or self-resolving: a picked-up
-- wallet, an emptied box, an eaten last use, a script release, a throw. A bolt the host first
-- hears of at the drop (promote arm), and a map explosive if one is online near the host.
local LAG_MS      = 1500
local LONG_LAG_MS = 3000   -- a 6 s round trip, past the in-flight mark's 5 s
local IDS  = "xrr_t_drr_ids"    -- host -> peer: "<case>=<id>,..."
local STEP = "xrr_t_drr_step"   -- host -> peer: "<step>|<payload>"
local DONE = "xrr_t_drr_done"   -- peer -> host: "<step>|<result>"

local GIFTS = {
    { name = "busy",    section = "bandage" },
    { name = "equip",   section = "wpn_pm" },
    { name = "refuse",  section = "bandage" },
    { name = "ammo",    section = "ammo_9x18_fmj" },
    { name = "eat",     section = "bandage" },
    { name = "destroy", section = "bandage" },
    { name = "grenade", section = "grenade_smoke" },
}
local WALLET = "money_100"
local DETECTOR_SLOT, HUD_IDLE, HUD_HIDDEN = 9, 0, 3

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function local_parent(id)
    local object = level.object_by_id(id)
    local parent = object and object:parent()
    return parent and parent:id()
end

local function held_by_actor(id)
    return id ~= nil and local_parent(id) == db.actor:id()
end

local function copy_state(id)
    local object = level.object_by_id(id)
    if not object then return "gone" end
    local parent = object:parent()
    if not parent then return "ground" end
    if parent:id() == db.actor:id() then return "held" end
    return "parent " .. parent:id()
end

local function on_ground(id, section)
    local object = level.object_by_id(id)
    return object ~= nil and object:parent() == nil and object:section() == section
end

-- Parentless client objects of `section` within `radius` m: two at one spot is a duplicate.
local function copies_near(section, pos, radius)
    local count = 0
    for id = 1, 65534 do
        local object = level.object_by_id(id)
        if object and object:section() == section and object:parent() == nil
           and object:position():distance_to(pos) <= radius then
            count = count + 1
        end
    end
    return count
end

local function free_items(section)
    local found = {}
    for id = 1, 65534 do
        local object = level.object_by_id(id)
        if object and object:section() == section and object:parent() == nil then found[id] = true end
    end
    return found
end

-- A wait that never fails the test, so one failing case leaves the rest to run.
local function poll(t, pred, sec)
    local limit = time_global() + sec * 1000
    t.wait_until(function() return pred() or time_global() > limit end, sec + 5)
    return pred()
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

local function count_after(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then count = count + 1 end
    end
    return count
end

-- Host: one line per DROP received, and the refusal arm's RETIRE of an id it has no entity for.
local function drop_received_needle(section, id) return "[xrRazom][possess] drop: DROP of " .. section .. "(" .. id .. ") from " end
local function retired_needle(section, id)
    return "[xrRazom][possess] drop: id " .. id .. " (" .. section .. ") is absent on the host — the sender's copy retired"
end
local function answered_needle(id) return "[xrRazom][possess] drop: id " .. id .. " grounded — answered to the sender" end
-- Peer
local function queued_needle(section, id) return "[xrRazom][route] DROP queued: " .. section .. "(" .. id .. ")" end
local function sent_needle(section, id) return "[xrRazom][route] DROP sent: " .. section .. "(" .. id .. ")" end
local function unsent_needle(id) return "[xrRazom][route] DROP of " .. id .. " dropped before sending" end
local function use_refused_needle(id) return "[xrRazom][route] use of " .. id .. " refused: its drop awaits the host" end

-- The C++ behind the peer's alife_create_item: that wrapper returns alife_object(id), which
-- is nil for a bolt (no registry row), so the bolt's id is only known from here.
local function peer_mint_bolt()
    local id = xrr_spawn_actor_item("bolt")
    return id ~= -1 and id or nil
end

-- Host: the drop handler's promote arm made the entity.
local function promoted(lines, from, id)
    return count_after(lines, from, "promoted leased id " .. id .. " (bolt)") > 0
        or count_after(lines, from, "promote: id " .. id .. " (bolt) in no lease record but free — adopted") > 0
end

return {
    save    = "test_place",
    timeout = 720,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        local ids, wallet = {}, nil
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function step(name, payload, sec)
            say(STEP, name .. "|" .. (payload or ""))
            local result
            t.wait_until(function()
                local done_name, rest = players:GetPeerVarOf(nick, DONE):match("^([^|]+)|(.*)$")
                if done_name == name then result = rest end
                return result ~= nil
            end, sec or 60, "the peer's " .. name)
            return result
        end
        t.defer(function()
            for _, id in pairs(ids) do
                local parent = parent_of(id)
                if parent == avatar or parent == 65535 then alife_release_id(id) end
            end
            if wallet and alife_object(wallet) then alife_release_id(wallet) end
            if nick then for _, key in ipairs({ IDS, STEP, DONE }) do say(key, "") end end
        end)

        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            local avatar_obj = avatar and level.object_by_id(avatar)
            return avatar_obj and t.flat_distance(avatar_obj:position(), db.actor:position()) < 15
        end, 120, "the peer's avatar next to the host")
        netid = tostring(netid)
        t.clear_hostiles()

        local parts = {}
        for _, gift in ipairs(GIFTS) do
            local se = alife_create_item(gift.section, db.actor)
            if not se then t.fail(gift.section .. " not created") end
            ids[gift.name] = se.id
            t.wait_until(function() return local_parent(se.id) == db.actor:id() end, 10, gift.section .. " in the host's inventory")
            players:SendGiveItem(netid, se.id)
            t.wait_until(function() return parent_of(se.id) == avatar end, 10, gift.section .. " in the avatar")
            parts[#parts + 1] = gift.name .. "=" .. se.id
        end
        say(IDS, table.concat(parts, ","))
        step("ready", "", 90)

        -- busy
        local mark = #log_lines(t)
        local copy = step("busy", "", 90)
        local id = ids.busy
        poll(t, function() return parent_of(id) == 65535 end, 10)
        t.check(parent_of(id) == 65535 and on_ground(id, "bandage"), "busy: on the host's ground at its id",
                "parent " .. tostring(parent_of(id)))
        t.check(copy:match("^[^;]+") == "ground", "busy: on the peer's ground at its id", copy)
        local lines = log_lines(t)
        local received = count_after(lines, mark, drop_received_needle("bandage", id))
        t.check(received == 1, "busy: three drop_item calls reached the host as one DROP", tostring(received))
        t.check(count_after(lines, mark, answered_needle(id)) == 1, "busy: the host answered the dropper once")
        t.check(copy:match(";queued=(%d+)") == "1" and copy:match(";sent=(%d+)") == "1",
                "busy: the peer queued and sent one DROP", copy)

        -- equip
        copy = step("equip", "", 60)
        id = ids.equip
        poll(t, function() return parent_of(id) == 65535 end, 10)
        t.check(parent_of(id) == 65535, "equip: the slotted item still lands on the host's ground", tostring(parent_of(id)))
        t.check(copy == "ground", "equip: on the peer's ground at its id", copy)

        -- refuse: the peer drops LAG_MS after the go, when the host's release has just left.
        id = ids.refuse
        mark = #log_lines(t)
        step("refuse", "", 30)
        say(STEP, "refuse_go|")
        t.wait(LAG_MS / 1000)
        t.check(parent_of(id) == avatar, "refuse: still in the avatar when the host releases it", tostring(parent_of(id)))
        alife_release_id(id)
        t.wait_until(function() return alife_object(id) == nil end, 10, "the host's release")
        local result
        t.wait_until(function()
            local done_name, rest = players:GetPeerVarOf(nick, DONE):match("^([^|]+)|(.*)$")
            if done_name == "refuse_go" then result = rest end
            return result ~= nil
        end, 60, "the peer's refuse verdict")
        local saw_ground, final = result:match("^saw_ground=(%a+),final=(.+)$")
        -- The DROP lands after the release: the "neither leased nor reported" arm, answered by RETIRE.
        local lines = log_lines(t)
        t.log("drop_routed: refuse: host DROP lines " .. count_after(lines, mark, drop_received_needle("bandage", id))
              .. ", peer " .. result)
        t.check(count_after(lines, mark, retired_needle("bandage", id)) == 1,
                "refuse: the host answered the late DROP with a RETIRE")
        t.check(alife_object(id) == nil, "refuse: the host keeps no copy")
        t.check(saw_ground == "false", "refuse: the refused item never sat on the peer's ground", result)
        t.check(final == "gone", "refuse: gone on the peer as on the host", result)

        -- wallet
        local av = level.object_by_id(avatar)
        local se = alife_create(WALLET, av:position(), av:level_vertex_id(), av:game_vertex_id())
        if not se then t.fail(WALLET .. " not created") end
        wallet = se.id
        t.wait_until(function() return level.object_by_id(wallet) ~= nil end, 15, "the wallet online here")
        mark = #log_lines(t)
        result = step("wallet", tostring(wallet), 60)
        t.wait(3)
        t.log("drop_routed: wallet: peer " .. result)
        t.check(alife_object(wallet) == nil and level.object_by_id(wallet) == nil,
                "wallet: a picked-up wallet leaves no item on the host", tostring(parent_of(wallet)))
        local _, wallet_copy, unsent =result:match("^(-?%d+),([^;]+);unsent=(%d+)$")
        t.check(wallet_copy == "gone", "wallet: gone on the peer", result)
        -- item_money releases in the same call as its drop_item, so the queued drop never leaves.
        t.check(unsent == "1", "wallet: the peer dropped the queued DROP before sending it", result)
        t.check(count_after(log_lines(t), mark, drop_received_needle(WALLET, wallet)) == 0,
                "wallet: no DROP of the wallet reached the host")

        for _, name in ipairs({ "ammo", "eat", "destroy" }) do
            copy = step(name, "", 60)
            id = ids[name]
            poll(t, function() return alife_object(id) == nil end, 10)
            t.check(alife_object(id) == nil, name .. ": no copy left on the host", tostring(parent_of(id)))
            t.check(copy == "gone", name .. ": gone on the peer", copy)
        end

        -- grenade
        id = ids.grenade
        local before = free_items("grenade_smoke")
        copy = step("grenade", "", 90)
        local thrown
        poll(t, function()
            for found in pairs(free_items("grenade_smoke")) do
                if not before[found] and found ~= id then thrown = found return true end
            end
            return false
        end, 10)
        poll(t, function() return parent_of(id) ~= avatar end, 10)
        t.check(copy ~= "held" and copy ~= "not in hand", "grenade: thrown from the peer's hand", copy)
        t.check(thrown ~= nil, "grenade: the thrown missile flies on the host")
        t.check(parent_of(id) ~= avatar and parent_of(id) ~= 65535,
                "grenade: the thrown grenade left the avatar and is not on the host's ground", tostring(parent_of(id)))

        -- bolt
        mark = #log_lines(t)
        result = step("bolt", "", 60)
        local bolt_digits, bolt_copy, bolt_near = result:match("^(%d+)|([^|]+)|(%d+)$")
        local bolt = tonumber(bolt_digits)
        if not bolt then
            t.check(false, "bolt: minted and dropped on the peer", result)
        else
            ids.bolt = bolt
            poll(t, function() return promoted(log_lines(t), mark, bolt) end, 10)
            t.check(promoted(log_lines(t), mark, bolt), "bolt: the host made the entity at the drop (promote arm)")
            poll(t, function() return on_ground(bolt, "bolt") end, 15)
            t.check(on_ground(bolt, "bolt"), "bolt: on the host's ground at the peer's id", copy_state(bolt))
            t.check(bolt_copy == "ground" and bolt_near == "1", "bolt: one copy on the peer's ground", result)
            local object = level.object_by_id(bolt)
            if object then
                local near = copies_near("bolt", object:position(), 1.5)
                t.check(near == 1, "bolt: one copy on the host's ground", tostring(near))
            end
        end

        -- explosive
        local explosive, best
        for found = 1, 65534 do
            local object = level.object_by_id(found)
            if object and IsExplosive(object) and object:is_inventory_item() and object:parent() == nil then
                local distance = object:position():distance_to(db.actor:position())
                if distance < 60 and (not best or distance < best) then explosive, best = found, distance end
            end
        end
        if not explosive then
            t.log("drop_routed: explosive: no ground explosive online within 60 m of the host - case skipped")
        else
            local section = level.object_by_id(explosive):section()
            t.log(string.format("drop_routed: explosive: %s(%d) at %.0f m", section, explosive, best))
            result = step("explosive", tostring(explosive), 120)
            if result:find("^skip:") then
                t.log("drop_routed: explosive: " .. result .. " - case skipped")
            else
                local explosive_copy, explosive_near = result:match("^([^|]+)|(%d+)$")
                poll(t, function() return on_ground(explosive, section) end, 15)
                t.check(on_ground(explosive, section), "explosive: on the host's ground at its id", copy_state(explosive))
                t.check(explosive_copy == "ground" and explosive_near == "1", "explosive: one copy on the peer's ground", result)
                local object = level.object_by_id(explosive)
                if object then
                    local near = copies_near(section, object:position(), 3)
                    t.check(near == 1, "explosive: one copy on the host's ground", tostring(near))
                end
            end
        end
        step("finish", "", 60)
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function done(name, result) players:SetPeerVar(DONE, name .. "|" .. result) end
        local function wait_step(name, sec)
            local payload
            t.wait_until(function()
                local step_name, rest = players:GetPeerVar(STEP):match("^([^|]+)|(.*)$")
                if step_name == name then payload = rest end
                return payload ~= nil
            end, sec or 120, "the host's " .. name)
            return payload
        end
        local function pending(id) return XrrWorld():IsItemIntentPending(id) end
        t.defer(function() t.cmd("xrr_net_sim off") end)

        local host_avatar_id = host_avatar()
        if host_avatar_id then t.cmd("xrr_goto " .. host_avatar_id) end

        local ids = {}
        t.wait_until(function()
            ids = {}
            for name, digits in players:GetPeerVar(IDS):gmatch("(%a+)=(%d+)") do ids[name] = tonumber(digits) end
            return ids.grenade ~= nil
        end, 180, "the host's ids")
        t.wait_until(function()
            for _, gift in ipairs(GIFTS) do
                if not held_by_actor(ids[gift.name]) then return false end
            end
            return true
        end, 30, "every gift here")
        wait_step("ready")
        done("ready", "")

        -- busy
        wait_step("busy")
        local id = ids.busy
        local mark = #log_lines(t)
        t.cmd("xrr_net_sim " .. LONG_LAG_MS)
        db.actor:drop_item(level.object_by_id(id))
        local dropped_at = time_global()
        t.wait(0.3)
        local held = held_by_actor(id)
        t.check(held and pending(id), "busy: held and in flight right after drop_item", copy_state(id))
        if held then db.actor:drop_item(level.object_by_id(id)) end
        -- Both use paths: the UI's (the Lua gate, then eat) and a bare script eat. CInventory::Eat
        -- refuses in C++; the Lua gate still gives the vanilla verdict.
        local function try_use(when)
            if not held_by_actor(id) then
                t.check(false, "busy: use refused " .. when, copy_state(id))
                return
            end
            local uses = level.object_by_id(id):get_remaining_uses()
            if CInventory__eat(level.object_by_id(id)) ~= false then db.actor:eat(level.object_by_id(id)) end
            db.actor:eat(level.object_by_id(id))
            t.wait(0.3)
            local object = level.object_by_id(id)
            t.check(held_by_actor(id) and object:get_remaining_uses() == uses, "busy: use refused " .. when,
                    copy_state(id) .. (object and (" uses " .. uses .. " -> " .. object:get_remaining_uses()) or ""))
        end
        try_use("while the drop is in flight")
        t.wait_until(function() return time_global() >= dropped_at + 5500 end, 10)
        held = held_by_actor(id)
        t.check(held and pending(id), "busy: still held and in flight 5.5 s into a 6 s round trip",
                copy_state(id) .. " pending=" .. tostring(pending(id)))
        if held then db.actor:drop_item(level.object_by_id(id)) end
        try_use("past 5 s")
        poll(t, function() return not held_by_actor(id) end, 20)
        t.cmd("xrr_net_sim off")
        local copy = copy_state(id)
        t.check(copy == "ground", "busy: the host's answer puts it on our ground", copy)
        local lines = log_lines(t)
        t.check(count_after(lines, mark, use_refused_needle(id)) >= 1, "busy: the peer logged the refused use")
        done("busy", copy .. ";queued=" .. count_after(lines, mark, queued_needle("bandage", id))
             .. ";sent=" .. count_after(lines, mark, sent_needle("bandage", id)))

        -- equip
        wait_step("equip")
        id = ids.equip
        local slot = SYS_GetParam(2, level.object_by_id(id):section(), "slot", -1) + 1
        local function slotted(item_id)
            local in_slot = db.actor:item_in_slot(slot)
            return in_slot ~= nil and in_slot:id() == item_id
        end
        -- The gift may have gone straight into an empty slot; the equip must be this test's.
        if slotted(id) then db.actor:move_to_ruck(level.object_by_id(id)) end
        t.check(poll(t, function() return not slotted(id) end, 5), "equip: the pistol starts in the ruck")
        local occupant = db.actor:item_in_slot(slot)
        local occupant_id = occupant and occupant:id()
        t.cmd("xrr_net_sim " .. LAG_MS)
        db.actor:drop_item(level.object_by_id(id))
        t.wait(0.3)
        held = held_by_actor(id)
        if held then db.actor:move_to_slot(level.object_by_id(id), slot, true) end
        t.wait(0.5)
        -- Only the engine move: the inventory window's on_item_before_move still refuses it.
        t.check(held and slotted(id), "equip: the engine slot move works on an item in flight",
                held and ("slot " .. slot .. " does not hold it") or copy_state(id))
        poll(t, function() return not held_by_actor(id) end, 15)
        t.cmd("xrr_net_sim off")
        copy = copy_state(id)
        t.check(copy == "ground", "equip: the host's answer puts it on our ground", copy)
        if occupant_id and held_by_actor(occupant_id) and not slotted(occupant_id) then
            db.actor:move_to_slot(level.object_by_id(occupant_id), slot, true)
        end
        done("equip", copy)

        -- refuse
        wait_step("refuse")
        id = ids.refuse
        t.cmd("xrr_net_sim " .. LAG_MS)
        done("refuse", "lagged")
        wait_step("refuse_go", 30)
        t.check(held_by_actor(id), "refuse: the bandage is still ours when the drop goes out", copy_state(id))
        if held_by_actor(id) then db.actor:drop_item(level.object_by_id(id)) end
        local saw_ground = false
        poll(t, function()
            local state = copy_state(id)
            if state == "ground" then saw_ground = true end
            return state == "gone"
        end, (LAG_MS * 4) / 1000 + 5)
        t.cmd("xrr_net_sim off")
        t.wait(2)
        local final = copy_state(id)
        done("refuse_go", "saw_ground=" .. tostring(saw_ground) .. ",final=" .. final)

        -- wallet
        local wallet = tonumber(wait_step("wallet"))
        if not poll(t, function() return level.object_by_id(wallet) ~= nil end, 15) then
            done("wallet", "0,never seen;unsent=0")
        else
            local wallet_mark = #log_lines(t)
            local money = db.actor:money()
            db.actor:take_item(level.object_by_id(wallet))
            poll(t, function() return level.object_by_id(wallet) == nil end, 15)
            local unsent = count_after(log_lines(t), wallet_mark, unsent_needle(wallet))
            done("wallet", (db.actor:money() - money) .. "," .. copy_state(wallet) .. ";unsent=" .. unsent)
        end

        -- ammo
        wait_step("ammo")
        id = ids.ammo
        level.object_by_id(id):ammo_set_count(0)
        db.actor:drop_item(level.object_by_id(id))
        poll(t, function() return level.object_by_id(id) == nil end, 10)
        done("ammo", copy_state(id))

        -- eat
        wait_step("eat")
        id = ids.eat
        local eaten = level.object_by_id(id)
        if eaten:get_remaining_uses() > 1 then eaten:set_remaining_uses(1) end
        db.actor:eat(eaten)
        poll(t, function() return level.object_by_id(id) == nil end, 10)
        done("eat", copy_state(id))

        -- destroy
        wait_step("destroy")
        id = ids.destroy
        alife_release_id(id)
        poll(t, function() return level.object_by_id(id) == nil end, 10)
        done("destroy", copy_state(id))

        -- grenade
        wait_step("grenade")
        id = ids.grenade
        local actor = db.actor
        local active_before = actor:active_slot()
        local detector = actor:item_in_slot(DETECTOR_SLOT)
        if detector and detector:get_state() ~= HUD_HIDDEN then actor:hide_detector(true) end
        actor:make_item_active(level.object_by_id(id))
        local in_hand = poll(t, function()
            local active = actor:active_item()
            return active ~= nil and active:id() == id and active:get_state() == HUD_IDLE
        end, 15)
        if not in_hand then
            done("grenade", "not in hand")
        else
            local fire = bind_to_dik(key_bindings.kWPN_FIRE)
            level.press_action(fire)
            t.wait(0.3)
            level.release_action(fire)
            poll(t, function() return not held_by_actor(id) end, 10)
            done("grenade", copy_state(id))
        end
        if actor:active_slot() ~= active_before then actor:activate_slot(active_before) end

        -- bolt
        wait_step("bolt")
        local bolt = peer_mint_bolt()
        if not bolt then
            done("bolt", "xrr_spawn_actor_item refused the bolt")
        elseif not poll(t, function() return held_by_actor(bolt) end, 10) then
            done("bolt", "bolt " .. bolt .. " never held: " .. copy_state(bolt))
        else
            db.actor:drop_item(level.object_by_id(bolt))
            poll(t, function() return on_ground(bolt, "bolt") end, 15)
            local object = level.object_by_id(bolt)
            local near = object and copies_near("bolt", object:position(), 1.5) or 0
            done("bolt", bolt .. "|" .. copy_state(bolt) .. "|" .. near)
        end

        -- explosive, or straight to the finish when the host found none
        local step_name, payload
        t.wait_until(function()
            step_name, payload = players:GetPeerVar(STEP):match("^([^|]+)|(.*)$")
            return step_name == "explosive" or step_name == "finish"
        end, 180, "the host's explosive or finish")
        if step_name == "explosive" then
            local explosive = tonumber(payload)
            t.cmd("xrr_goto " .. explosive)
            local reached = poll(t, function()
                local object = level.object_by_id(explosive)
                return object ~= nil and object:parent() == nil
                    and t.flat_distance(object:position(), db.actor:position()) < 10
            end, 20)
            if not reached then
                done("explosive", "skip:not reached, " .. copy_state(explosive))
            else
                local section = level.object_by_id(explosive):section()
                db.actor:take_item(level.object_by_id(explosive))
                if not poll(t, function() return held_by_actor(explosive) end, 15) then
                    done("explosive", "skip:not taken, " .. copy_state(explosive))
                else
                    db.actor:drop_item(level.object_by_id(explosive))
                    poll(t, function() return on_ground(explosive, section) end, 15)
                    local object = level.object_by_id(explosive)
                    local near = object and copies_near(section, object:position(), 3) or 0
                    done("explosive", copy_state(explosive) .. "|" .. near)
                end
            end
            if host_avatar_id then t.cmd("xrr_goto " .. host_avatar_id) end
            wait_step("finish")
        end
        done("finish", "")
        t.wait(3)
    end,
}
