-- Host + peer: the avatar's active weapon follows the peer's slot switches
-- (PLAYER_STATE's slot through reconcile_drawn_weapon). The peer draws each weapon
-- slot it has filled in turn; the host checks the avatar holds the same item id.
-- A holster ends it: the sender then reports the slung weapon, so it is only logged.
local DRAWN = "xrr_t_drawn"   -- peer -> host: "<round>:<slot>:<item id>" just activated
local SEEN  = "xrr_t_seen"    -- host -> peer: the key it saw on the avatar
local DONE  = "xrr_t_done"    -- peer -> host: "1" once every slot was tried

local function peer_slot()
    local p = XrrPlayers()
    for i = 1, p:GetPeerCount() do
        if not p:IsPeerHostAt(i) then return p:GetPeerNicknameAt(i), p:GetPeerLocalIdAt(i) end
    end
end

local function weapon_slots()
    local out = {}
    for _, s in ipairs({ 1, 2, 3 }) do
        local it = db.actor:item_in_slot(s)
        if it and it:is_weapon() then out[#out + 1] = { slot = s, id = it:id() } end
    end
    return out
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local p = XrrPlayers()
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 90, "the peer's avatar")
        local av = level.object_by_id(avatar)
        local seen = {}
        local deadline = time_global() + 240000
        while p:GetPeerVarOf(nick, DONE) ~= "1" and time_global() < deadline do
            local d = p:GetPeerVarOf(nick, DRAWN)
            if d ~= "" and not seen[d] then
                local _, slot, id = d:match("^(%d+):(%d+):(%d+)$")
                slot, id = tonumber(slot), tonumber(id)
                local ok = false
                local limit = time_global() + 10000
                while time_global() < limit do
                    local a = av:active_item()
                    if av:active_slot() == slot and a and a:id() == id then ok = true break end
                    t.wait(0.25)
                end
                local a = av:active_item()
                t.check(ok, "avatar draws slot " .. slot,
                        string.format("want %d:%d, avatar %d:%s", slot, id, av:active_slot(),
                                      a and tostring(a:id()) or "none"))
                seen[d] = true
                p:SetPeerVarOf(nick, SEEN, d)
            end
            t.wait(0.25)
        end
        t.check(p:GetPeerVarOf(nick, DONE) == "1", "peer finished its slot walk")
        local a = av:active_item()
        t.log(string.format("after holster: avatar slot %d item %s", av:active_slot(),
                            a and a:section() or "none"))
        for _, k in ipairs({ DRAWN, SEEN, DONE }) do p:SetPeerVarOf(nick, k, "") end
    end,

    peer = function(t)
        local p = XrrPlayers()
        local slots = weapon_slots()
        t.check(#slots >= 2, "peer has two weapon slots to switch", tostring(#slots))
        if #slots == 0 then t.fail("no weapon in slots 1-3") end
        -- Twice round, so a switch back to an earlier slot is covered too.
        for round = 1, 2 do
            for _, w in ipairs(slots) do
                db.actor:activate_slot(w.slot)
                t.wait_until(function()
                    local a = db.actor:active_item()
                    return db.actor:active_slot() == w.slot and a and a:id() == w.id
                end, 10, "slot " .. w.slot .. " drawn here")
                local key = round .. ":" .. w.slot .. ":" .. w.id
                p:SetPeerVar(DRAWN, key)
                t.wait_until(function() return p:GetPeerVar(SEEN) == key end, 20,
                             "the host to see slot " .. w.slot)
                t.wait(1)
            end
        end
        db.actor:activate_slot(0)
        t.wait(3)
        p:SetPeerVar(DONE, "1")
        t.wait(3)
    end,
}
