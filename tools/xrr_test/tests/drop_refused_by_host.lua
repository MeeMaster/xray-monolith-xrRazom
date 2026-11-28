-- Host + peer: a drop the host refuses leaves the dropper with no copy. The host releases a
-- bandage the peer holds, with its ITEM_REMOVE to that peer failed by xrr_test_fail_send, and
-- the peer then drops it: the DROP lands on the "neither leased to nor reported" arm of
-- xrr_handle_player_item_drop, which answers with a RETIRE. The peer holds the item until that
-- answer and is then left with neither a held nor a ground copy, as the host.
local GIFT  = "xrr_t_drh_gift"    -- host -> peer: the bandage's id
local STEP  = "xrr_t_drh_step"    -- host -> peer: "drop" once the host has released it
local STATE = "xrr_t_drh_state"   -- peer -> host: "ready" while it holds the gift, then "after:<copy>"
local SETTLE_SEC = 8
local REFUSED = "is neither leased to nor reported by the dropper"

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function held_by_actor(id)
    local object = level.object_by_id(id)
    local parent = object and object:parent()
    return parent ~= nil and parent:id() == db.actor:id()
end

local function copy_state(id)
    local object = level.object_by_id(id)
    if not object then return "gone" end
    local parent = object:parent()
    if not parent then return "ground" end
    if parent:id() == db.actor:id() then return "held" end
    return "parent " .. parent:id()
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function count_lines(t, needle)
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
    save    = "29",
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            return nick and nick ~= "" and avatar and avatar ~= 0
        end, 90, "the peer's avatar")
        netid = tostring(netid)
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function hear(key) return players:GetPeerVarOf(nick, key) end
        t.defer(function()
            t.cmd("xrr_test_fail_send off")
            for _, key in ipairs({ GIFT, STEP, STATE }) do say(key, "") end
        end)

        local se = alife_create_item("bandage", db.actor)
        if not se then t.fail("bandage not created") end
        local gift = se.id
        t.wait_until(function() return held_by_actor(gift) end, 10, "the bandage in the host's inventory")
        players:SendGiveItem(netid, gift)
        t.wait_until(function() return parent_of(gift) == avatar end, 10, "the gift in the avatar")
        say(GIFT, tostring(gift))
        t.wait_until(function() return hear(STATE) == "ready" end, 30, "the peer holding the gift")
        -- Past the gift's 2 s suppress entry, which would keep the peer out of the REMOVE's fan-out.
        t.wait(3)

        local failed_needle = " left) to peer " .. netid
        local failed_before = count_lines(t, failed_needle)
        local refused_needle = "drop: bandage(" .. gift .. ") " .. REFUSED
        local refused_before = count_lines(t, refused_needle)
        local retired_needle = "[xrRazom][possess] drop: id " .. gift
                               .. " (bandage) is absent on the host — the sender's copy retired"
        local retired_before = count_lines(t, retired_needle)
        -- Two: the client object's destroy may state the removal again after the release did.
        t.cmd("xrr_test_fail_send ITEM_REMOVE 2 0 " .. netid)
        alife_release_id(gift)
        t.wait_until(function() return alife_object(gift) == nil and level.object_by_id(gift) == nil end, 10,
                     "the host's release")
        t.wait(1)
        t.cmd("xrr_test_fail_send off")
        local setup = count_lines(t, failed_needle) > failed_before
        t.check(setup, "the release's ITEM_REMOVE to the peer was failed by the test hook")
        if not setup then t.fail("the peer heard of the release; the case is void") end
        say(STEP, "drop")

        t.wait_until(function() return hear(STATE):find("^after:") ~= nil or hear(STATE):find("^void:") ~= nil end,
                     SETTLE_SEC + 30, "the peer's copy after its drop")
        if hear(STATE):find("^void:") then t.fail("the peer no longer held the gift at the go: " .. hear(STATE)) end
        local peer_copy = hear(STATE):sub(#"after:" + 1)
        t.check(alife_object(gift) == nil and level.object_by_id(gift) == nil, "the host holds no copy of the refused item")
        t.check(peer_copy ~= "ground", "a refused drop leaves the dropper no ground copy the host lacks", peer_copy)
        t.check(peer_copy == "gone", "the dropper and the host agree the item is gone", peer_copy)
        t.check(count_lines(t, refused_needle) > refused_before, "the DROP hit the neither-leased-nor-reported arm")
        t.check(count_lines(t, retired_needle) > retired_before, "the host answered the refused DROP with a RETIRE")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return players:GetPeerVar(key) end
        local gift
        t.defer(function()
            if gift and level.object_by_id(gift) then alife_release_id(gift) end
        end)

        t.wait_until(function() return hear(GIFT) ~= "" end, 90, "the host's gift")
        gift = tonumber(hear(GIFT))
        t.wait_until(function() return held_by_actor(gift) end, 20, "the gift in our inventory")
        players:SetPeerVar(STATE, "ready")

        t.wait_until(function() return hear(STEP) == "drop" end, 60, "the host's go to drop")
        t.check(held_by_actor(gift), "the gift is still ours after the host's unheard release", copy_state(gift))
        if not held_by_actor(gift) then
            players:SetPeerVar(STATE, "void:" .. copy_state(gift))
            return
        end
        db.actor:drop_item(level.object_by_id(gift))
        t.wait(SETTLE_SEC)
        local copy = copy_state(gift)
        t.log("drop_refused_by_host: our copy " .. SETTLE_SEC .. " s after the drop: " .. copy)
        players:SetPeerVar(STATE, "after:" .. copy)
        t.wait(3)
    end,
}
