-- GAMMA host + peer (-Gamma -Peer): a declared m_data rider reaches the other machine's
-- mod table both ways. Meat Spoiling keeps expiration_table[item_id]. The host marks a
-- piece of meat in its own inventory and the peer reads the mark under the host's avatar;
-- the peer marks one of its own and the host reads it under the peer's avatar.
local MEAT = "meat_dog"

local function peer_slot()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i) end
    end
end

-- Read through the mod's module global, not m_data: the prime must have adopted it.
local function mark(id)
    local e = id and meat_spoiling.expiration_table[id]
    return e and e.xrr_t
end

local function need_mod(t)
    if not meat_spoiling then t.fail("Meat Spoiling is not loaded") end
    t.wait_until(xrr_item_mdata_ready, 30, "this machine's ItemMData prime")
end

-- Meat Spoiling makes its own entry when the meat is taken; the mark goes into it.
local function mark_own_meat(t, id, who)
    t.wait_until(function() return meat_spoiling.expiration_table[id] ~= nil end, 15,
                 "Meat Spoiling's own entry for " .. who .. "'s meat")
    meat_spoiling.expiration_table[id].xrr_t = who
end

-- Polled by hand so a miss still reports instead of aborting the role.
local function wait_mark(t, id, want, sec)
    local limit = time_global() + sec * 1000
    t.wait_until(function() return mark(id) == want or time_global() > limit end, sec + 10, want .. "'s mark")
    return mark(id) == want
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        need_mod(t)
        local p = XrrPlayers()
        local nick
        t.wait_until(function() nick = peer_slot(); return nick and nick ~= "" end, 90, "the peer")
        local function say(k, v) p:SetPeerVarOf(nick, k, v) end
        local function hear(k) return p:GetPeerVarOf(nick, k) end
        -- The host counts the peer joined before its world is live.
        t.wait_until(function() return hear("live") == "1" end, 120, "the peer live")

        local se = alife_create_item(MEAT, db.actor)
        if not se then t.fail(MEAT .. " not created") end
        mark_own_meat(t, se.id, "host")
        say("host_meat", tostring(se.id))
        t.wait_until(function() return hear("host_ok") ~= "" end, 60, "the peer's verdict")
        t.check(hear("host_ok") == "ok", "the host's mark reached the peer's mod table", hear("host_ok"))

        t.wait_until(function() return hear("peer_meat") ~= "" end, 60, "the peer's meat")
        local id = tonumber(hear("peer_meat"))
        t.check(wait_mark(t, id, "peer", 20), "the peer's mark reached the host's mod table", tostring(mark(id)))
        say("done", "1")
        for _, k in ipairs({ "live", "host_meat", "host_ok", "peer_meat" }) do say(k, "") end
    end,

    peer = function(t)
        need_mod(t)
        local p = XrrPlayers()
        p:SetPeerVar("live", "1")

        t.wait_until(function() return p:GetPeerVar("host_meat") ~= "" end, 90, "the host's meat")
        local id = tonumber(p:GetPeerVar("host_meat"))
        local ok = wait_mark(t, id, "host", 20)
        t.check(ok, "the host's mark reached our mod table", tostring(mark(id)))
        p:SetPeerVar("host_ok", ok and "ok" or ("mark " .. tostring(mark(id))))

        -- A peer's Lua create is blocked outside the chain window; inside it mints from the lease.
        XrrNet():SetPeerChainWindow(true)
        local made, se = pcall(alife_create_item, MEAT, db.actor)
        XrrNet():SetPeerChainWindow(false)
        if not (made and se) then t.fail("could not mint our " .. MEAT) end
        mark_own_meat(t, se.id, "peer")
        p:SetPeerVar("peer_meat", tostring(se.id))
        t.wait_until(function() return p:GetPeerVar("done") == "1" end, 60, "the host's read")
        p:SetPeerVar("done", "")
    end,
}
