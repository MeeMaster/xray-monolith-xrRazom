-- Host + peer: a peer's put and sell move its copy first and send no REMOVE behind the intent.
--   put        a granted put lands in the host's box and stays there on both machines
--   sell       a granted sell lands on the host's stalker and stays there on both machines
--   race put   a put into a box the host released a moment earlier leaves the avatar's copy alive
--   race sell  a sell to a stalker the host released a moment earlier does the same
-- The races are forced by the peer's fake lag (each way): the peer acts LAG_MS * 1.5 after it
-- says "lagged", after the host's release left the host and before it reaches the peer.
-- Where the peer's copy ends after a race is only logged: the peer's own release of the box or
-- stalker takes the item down with it before the host's restate lands.
local LAG_MS = 1500
local IDS  = "xrr_t_psb_ids"    -- host -> peer: "box,npc,put,sell,race_put,race_sell"
local STEP = "xrr_t_psb_step"   -- host -> peer: the step to run
local DONE = "xrr_t_psb_done"   -- peer -> host: the step it finished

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

local function log_lines_with(t, needle)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return -1 end
    local count = 0
    for line in file:lines() do
        if line:find(needle, 1, true) then count = count + 1 end
    end
    file:close()
    return count
end

return {
    save    = "test_place",
    timeout = 360,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar, box, npc
        local items = {}
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function hear() return players:GetPeerVarOf(nick, DONE) end
        local function step(name, wait_sec)
            say(STEP, name)
            t.wait_until(function() return hear() == name end, wait_sec or 30, "the peer's " .. name)
        end
        t.defer(function()
            if box and alife_object(box) then alife_release_id(box) end
            if npc and alife_object(npc) then xrr_release_entity(npc) end
            -- A refused race item the peer lost stays in the avatar.
            for _, id in ipairs(items) do
                if parent_of(id) == avatar then alife_release_id(id) end
            end
            if nick then for _, key in ipairs({ IDS, STEP, DONE }) do say(key, "") end end
        end)

        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            local avatar_obj = avatar and level.object_by_id(avatar)
            return avatar_obj and t.flat_distance(avatar_obj:position(), db.actor:position()) < 15
        end, 120, "the peer's avatar next to the host")

        local actor = db.actor
        local pos = actor:position()
        local box_se = alife_create("inventory_box", vector():set(pos.x + 1.5, pos.y, pos.z),
                                    actor:level_vertex_id(), actor:game_vertex_id())
        if not box_se then t.fail("box not created") end
        box = box_se.id
        local lvid = level.vertex_in_direction(actor:level_vertex_id(), actor:direction(), 4)
        local npc_se = alife():create("sim_default_stalker_0", level.vertex_position(lvid), lvid, actor:game_vertex_id())
        if not npc_se then t.fail("stalker not created") end
        npc = npc_se.id
        t.wait_until(function() return level.object_by_id(box) and level.object_by_id(npc) end, 30,
                     "the box and the stalker online")
        level.object_by_id(npc):force_set_goodwill(5000, actor)
        level.object_by_id(npc):force_set_goodwill(5000, level.object_by_id(avatar))

        for i = 1, 4 do
            local se = alife_create_item("bandage", actor)
            if not se then t.fail("bandage not created") end
            items[i] = se.id
            t.wait_until(function() return local_parent(se.id) == actor:id() end, 10, "a bandage in the host's inventory")
            players:SendGiveItem(netid, se.id)
            t.wait_until(function() return parent_of(se.id) == avatar end, 10, "a gift in the avatar")
        end
        local put, sell, race_put, race_sell = items[1], items[2], items[3], items[4]
        say(IDS, table.concat({ box, npc, put, sell, race_put, race_sell }, ","))
        step("ready", 60)

        -- One log spans the launch and ids recycle, so each count is against its own baseline.
        local put_noop  = "InvRemove no-op: '" .. nick .. "' id=" .. put .. " "
        local sell_noop = "InvRemove no-op: '" .. nick .. "' id=" .. sell .. " "
        local put_noop_before, sell_noop_before = log_lines_with(t, put_noop), log_lines_with(t, sell_noop)

        -- put
        step("put")
        t.wait_until(function() return parent_of(put) == box end, 15, "the put in the host's box")
        t.wait(3)
        t.check(parent_of(put) == box, "a granted put stays in the host's box", tostring(parent_of(put)))

        -- sell
        step("sell")
        t.wait_until(function() return parent_of(sell) == npc end, 15, "the sale on the host's stalker")
        t.wait(3)
        t.check(parent_of(sell) == npc, "a granted sell stays on the host's stalker", tostring(parent_of(sell)))

        -- The no-op line is capped per process, so inside a suite this proves little.
        t.check(log_lines_with(t, put_noop) == put_noop_before, "no REMOVE followed the granted put")
        t.check(log_lines_with(t, sell_noop) == sell_noop_before, "no REMOVE followed the granted sell")

        -- race put, then race sell
        for _, race in ipairs({ { name = "race_put", item = race_put, target = box, seam = "container-put" },
                                { name = "race_sell", item = race_sell, target = npc, seam = "trade-sell" } }) do
            local restated = race.seam .. ": id " .. race.item .. " "
            local restated_before = log_lines_with(t, restated)
            say(STEP, race.name)
            t.wait_until(function() return hear() == race.name .. ":lagged" end, 30, "the peer's lag")
            if race.target == box then alife_release_id(box) else xrr_release_entity(npc) end
            t.wait_until(function() return alife_object(race.target) == nil end, 10, "the host's release")
            t.wait((LAG_MS * 4) / 1000)
            t.check(parent_of(race.item) == avatar, race.name .. ": the refused item is still in the avatar",
                    tostring(parent_of(race.item)))
            t.check(log_lines_with(t, restated) > restated_before,
                    race.name .. ": the host restated the item to the peer")
            t.wait_until(function() return hear() == race.name end, 30, "the peer's " .. race.name)
        end
        box, npc = nil, nil
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear() return players:GetPeerVar(STEP) end
        local function done(name) players:SetPeerVar(DONE, name) end
        t.defer(function() t.cmd("xrr_net_sim off") end)

        local host_avatar_id = host_avatar()
        if host_avatar_id then t.cmd("xrr_goto " .. host_avatar_id) end

        local ids = {}
        t.wait_until(function()
            ids = {}
            for id in players:GetPeerVar(IDS):gmatch("%d+") do ids[#ids + 1] = tonumber(id) end
            return #ids == 6
        end, 180, "the host's ids")
        local box, npc, put, sell, race_put, race_sell = unpack(ids)
        local me = db.actor:id()
        t.wait_until(function()
            return level.object_by_id(box) and level.object_by_id(npc)
                and local_parent(put) == me and local_parent(sell) == me
                and local_parent(race_put) == me and local_parent(race_sell) == me
        end, 30, "the box, the stalker and the four gifts here")
        t.wait_until(function() return hear() == "ready" end, 30, "the host's go")
        done("ready")

        -- put
        t.wait_until(function() return hear() == "put" end, 30, "the host's put")
        db.actor:transfer_item(level.object_by_id(put), level.object_by_id(box))
        t.wait_until(function() return local_parent(put) == box end, 10, "the put in our box")
        done("put")
        t.wait(4)
        t.check(local_parent(put) == box, "a granted put is not put back", tostring(local_parent(put)))

        -- sell
        t.wait_until(function() return hear() == "sell" end, 30, "the host's sell")
        db.actor:transfer_item(level.object_by_id(sell), level.object_by_id(npc))
        t.wait_until(function() return local_parent(sell) == npc end, 10, "the sale on our stalker")
        done("sell")
        t.wait(4)
        t.check(local_parent(sell) == npc, "a granted sell is not put back", tostring(local_parent(sell)))

        for _, race in ipairs({ { name = "race_put", item = race_put, target = box },
                                { name = "race_sell", item = race_sell, target = npc } }) do
            t.wait_until(function() return hear() == race.name end, 60, "the host's " .. race.name)
            t.cmd("xrr_net_sim " .. LAG_MS)
            done(race.name .. ":lagged")
            t.wait((LAG_MS * 1.5) / 1000)
            local target = level.object_by_id(race.target)
            t.check(target ~= nil, race.name .. ": the target is still here when the intent goes out")
            if target then db.actor:transfer_item(level.object_by_id(race.item), target) end
            t.wait((LAG_MS * 4) / 1000)
            t.cmd("xrr_net_sim off")
            t.wait(2)
            t.log(string.format("%s: item %d ends at local parent %s (alive here: %s)", race.name, race.item,
                  tostring(local_parent(race.item)), tostring(alife_object(race.item) ~= nil)))
            done(race.name)
        end
        t.wait(3)
    end,
}
