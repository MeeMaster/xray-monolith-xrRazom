-- Host + peer: every message whose trailing fields are now read unconditionally
-- parses cleanly. The join carries WORLD_CREATE (gear block), SHOW_START,
-- CLIENT_READY and EMISSION_SYNC_WITH; the run adds GAME_NEWS, an ITEM_INTENT
-- REMOVE and SESSION_RESET. The logs are judged for "Malformed message" afterwards.
local DROPPED = "xrr_test_dropped"   -- peer -> host: the dropped item's id

local function peer_nick_and_avatar()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then
            return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i)
        end
    end
end

local SKIP = { bolt = true, device_pda = true, wpn_binoc = true, device_torch = true }

return {
    save    = "29",
    timeout = 420,

    host = function(t)
        local p = XrrPlayers()
        local nick
        t.wait_until(function()
            nick = peer_nick_and_avatar()
            return nick and nick ~= ""
        end, 90, "the peer joined")

        db.actor:give_game_news("xrr_test", "reader guards news", "ui_inGame2_Radiopomehi", 0, 3000)
        t.log("news sent")

        t.wait_until(function() return p:GetPeerVarOf(nick, DROPPED) ~= "" end, 90, "the peer's drop")
        t.log("peer dropped item " .. p:GetPeerVarOf(nick, DROPPED))
        t.wait(5)

        XrrNet():EndSession()
        t.check(not XrrIsHosted(), "host no longer hosting")
        t.wait(5)
        t.check(db.actor:alive() and level.present(), "host plays on solo")
    end,

    peer = function(t)
        XrrNet():ClearPendingError()
        local count, victim = 0, nil
        db.actor:iterate_inventory(function(_, item)
            count = count + 1
            local sec = item:section()
            if not victim and not SKIP[sec] and not IsWeapon(item) and not IsOutfit(item)
               and not IsHeadgear(item) then
                victim = item
            end
        end, db.actor)
        t.check(count > 0, "peer joined with gear", tostring(count) .. " items")
        t.check(db.actor:money() > 0, "peer joined with money", tostring(db.actor:money()))
        t.log("peer gear: " .. count .. " items, money " .. db.actor:money())

        t.wait(5)
        if not victim then t.fail("no droppable item") end
        local id, sec = victim:id(), victim:section()
        db.actor:drop_item(victim)
        t.wait_until(function()
            local o = level.object_by_id(id)
            return not o or o:parent() == nil
        end, 20, "the item out of the inventory")
        t.log("dropped " .. sec .. " id=" .. id)
        XrrPlayers():SetPeerVar(DROPPED, tostring(id))

        t.wait_until(function() return XrrNet():PendingError() ~= "" end, 90, "the host to end the session")
        t.check(true, "session reset seen: " .. XrrNet():PendingError())
    end,
}
