-- Host + peer: the host's save gates judge the peer that asked to save.
-- The peer's console save runs no chain of its own, so the host's on_before_save_input is
-- its only gate. A gate the host installs records db.actor and AC_ID and refuses, so no
-- save is written and no cooldown is spent.
local GO  = "xrr_t_sgi_go"    -- host -> peer: "save"
local ACK = "xrr_t_sgi_ack"   -- peer -> host: "save" once the request is sent

local function peer_entry()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i) end
    end
end

return {
    save    = "29",
    timeout = 240,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar_id
        t.wait_until(function()
            nick, netid = peer_entry()
            avatar_id = netid and netid ~= "" and players:PeerAvatarId(netid) or -1
            return nick and nick ~= "" and avatar_id ~= -1
        end, 120, "the peer and its avatar")

        local saved_allow = get_console_cmd(1, "xrr_allow_peer_save_load")
        local seen
        local function gate(flags)
            seen = { actor = db.actor and db.actor:id(), ac_id = AC_ID }
            flags.ret = true
        end
        t.defer(function()
            UnregisterScriptCallback("on_before_save_input", gate)
            t.cmd("xrr_allow_peer_save_load " .. (saved_allow and "on" or "off"))
            SendScriptCallback("on_option_change")
            players:SetPeerVarOf(nick, GO, "")
            players:SetPeerVarOf(nick, ACK, "")
        end)

        t.cmd("xrr_allow_peer_save_load on")
        SendScriptCallback("on_option_change")
        t.wait(1)
        RegisterScriptCallback("on_before_save_input", gate)
        players:SetPeerVarOf(nick, GO, "save")
        t.wait_until(function() return seen ~= nil end, 60, "the peer's save request at the host's gate")

        t.check(seen.actor == avatar_id, "the gate saw the requester's avatar as db.actor",
                tostring(seen.actor) .. " vs avatar " .. avatar_id)
        t.check(seen.ac_id == avatar_id, "the gate saw the requester's avatar as AC_ID",
                tostring(seen.ac_id) .. " vs avatar " .. avatar_id)
        t.check(db.actor:id() == 0 and AC_ID == 0, "db.actor and AC_ID are the host's again after the gate",
                db.actor:id() .. " / " .. tostring(AC_ID))
        t.wait_until(function() return players:GetPeerVarOf(nick, ACK) == "save" end, 30, "the peer's ack")
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.wait_until(function() return players:GetPeerVar(GO) == "save" end, 120, "the host's go")
        t.wait_until(function() return xrr_travel_settings_authority.session_rule("allow_peer_save_load") end,
                     30, "the host's rule on on the overlay")
        t.cmd("save xrr_t_sgi")
        players:SetPeerVar(ACK, "save")
        t.wait(3)
    end,
}
