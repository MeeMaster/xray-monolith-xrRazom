-- GAMMA host + peer (-Gamma -Peer): a host-as-giver gift sent the moment the item
-- exists. The peer's copy is then still spawning when ITEM_MOVE and GIVE arrive, so
-- the gift must link that copy rather than claim its id and spawn a second one.
local MEAT = "meat_dog"

local function peer_slot()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i), p:GetPeerNetidAt(i) end
    end
end

local function held_by_actor(id)
    local o = level.object_by_id(id)
    local p = o and o:parent()
    return p ~= nil and p:id() == db.actor:id()
end

return {
    save    = "test_place",
    timeout = 240,

    host = function(t)
        local p = XrrPlayers()
        local nick, netid
        t.wait_until(function() nick, netid = peer_slot(); return nick and nick ~= "" end, 90, "the peer")
        local function say(k, v) p:SetPeerVarOf(nick, k, v) end
        local function hear(k) return p:GetPeerVarOf(nick, k) end
        t.wait_until(function() return hear("live") == "1" end, 120, "the peer live")

        local se = alife_create_item(MEAT, db.actor)
        if not se then t.fail(MEAT .. " not created") end
        local id = se.id
        t.wait_until(function() return held_by_actor(id) end, 10, "the meat in the host's inventory")
        p:SendGiveItem(netid, id)
        say("gift", tostring(id))
        t.wait_until(function() return hear("gift_ok") ~= "" end, 60, "the peer's verdict")
        t.check(hear("gift_ok") == "ok", "the gift reached the peer's inventory", hear("gift_ok"))
        for _, k in ipairs({ "live", "gift", "gift_ok" }) do say(k, "") end
    end,

    peer = function(t)
        local p = XrrPlayers()
        p:SetPeerVar("live", "1")
        t.wait_until(function() return p:GetPeerVar("gift") ~= "" end, 90, "the host's gift")
        local id = tonumber(p:GetPeerVar("gift"))
        local limit = time_global() + 20000
        t.wait_until(function() return held_by_actor(id) or time_global() > limit end, 30, "the gift")
        local o = level.object_by_id(id)
        local se = alife_object(id)
        local ok = held_by_actor(id) and o:section() == MEAT and se and se.parent_id == db.actor:id()
        t.check(ok, "the gift is in our inventory, client and server agreeing",
                tostring(o and o:parent() and o:parent():id()) .. " / " .. tostring(se and se.parent_id))
        p:SetPeerVar("gift_ok", ok and "ok" or "fail")
        t.wait(3)
    end,
}
