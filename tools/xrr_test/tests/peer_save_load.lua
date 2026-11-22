-- Host + peer: the peer's save and load requests.
-- (load)   A load-gating mod's veto stops the peer's F9 request; without it the request
--          reaches the host (refused there by its own setting, so nothing reloads), and
--          the refusal comes back. The setting is changed by console, never pushed, so
--          the peer still holds "on".
-- (save)   Two saves the host's save gate refuses, 1 s apart: both reach the gate (a
--          refusal no longer spends the cooldown) and both refusals reach this peer.
-- (accept) An accepted save starts the cooldown: a second one right after is throttled,
--          and the throttle comes back to this peer.
-- (off)    With the rule off pushed to the peer, its F5 and F9 send nothing.
local GO  = "xrr_t_sl_go"    -- host -> peer: "load", "save", "accept", "off"
local ACK = "xrr_t_sl_ack"   -- peer -> host: the phase it finished

-- flush() only asks the logger thread; the wait lets it write before the read. The
-- file is named for the Windows user at startup; user_name() can change later.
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

local function hits(t, from, needle)
    local lines, count = log_lines(t), 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
end

local function peer_nick()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i) end
    end
end

local function onoff(enabled) return enabled and "on" or "off" end

-- Counts the HUD messages showing a string id's text while body runs, until want arrive.
local function count_msgs(t, string_id, want, body)
    local seen, text = 0, game.translate_string(string_id)
    local orig_msg = actor_menu.set_msg
    actor_menu.set_msg = function(kind, shown, ...)
        if shown == text then seen = seen + 1 end
        return orig_msg(kind, shown, ...)
    end
    local ok, err = pcall(function()
        body()
        t.wait_until(function() return seen >= want end, 20, want .. " x " .. string_id)
    end)
    actor_menu.set_msg = orig_msg
    if not ok then error(err, 0) end
    return seen
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local players = XrrPlayers()
        local nick
        t.wait_until(function() nick = peer_nick(); return nick and nick ~= "" end, 120, "the peer")
        local saved_allow = get_console_cmd(1, "xrr_allow_peer_save_load")
        local function veto_save(flags) flags.ret = true end

        local function run(phase)
            local mark = #log_lines(t)
            players:SetPeerVarOf(nick, GO, phase)
            t.wait_until(function() return players:GetPeerVarOf(nick, ACK) == phase end, 60, "the peer's " .. phase)
            t.wait(2)
            return mark
        end

        local ok, err = pcall(function()
            -- The install's own setting may be off; the peer must hold "on" before the console
            -- flips it. The push is debounced and reads the variable when it fires: wait it out.
            t.cmd("xrr_allow_peer_save_load on")
            SendScriptCallback("on_option_change")
            t.wait(1)
            t.cmd("xrr_allow_peer_save_load off")
            local mark = run("load")
            t.check(hits(t, mark, "PEER_LOAD_LAST_SAVE_REQUEST denied by the host's settings") == 1,
                    "load: the vetoed F9 sent nothing, the unvetoed one arrived",
                    hits(t, mark, "PEER_LOAD_LAST_SAVE_REQUEST") .. " request lines")

            t.cmd("xrr_allow_peer_save_load on")
            RegisterScriptCallback("on_before_save_input", veto_save)
            mark = run("save")
            UnregisterScriptCallback("on_before_save_input", veto_save)
            t.check(hits(t, mark, "PEER_QUICKSAVE_REQUEST refused by host save gate") == 2,
                    "save: both refused requests reached the host's gate",
                    hits(t, mark, "refused by host save gate") .. " refused")
            t.check(hits(t, mark, "PEER_QUICKSAVE_REQUEST throttled (cooldown)") == 0,
                    "save: a refusal spends no cooldown")

            mark = run("accept")
            t.check(hits(t, mark, "PEER_QUICKSAVE_REQUEST throttled (cooldown)") == 1,
                    "accept: an issued save starts the cooldown",
                    hits(t, mark, "throttled (cooldown)") .. " throttled")

            t.cmd("xrr_allow_peer_save_load off")
            SendScriptCallback("on_option_change")
            mark = run("off")
            local sent = hits(t, mark, "PEER_QUICKSAVE_REQUEST") + hits(t, mark, "PEER_LOAD_LAST_SAVE_REQUEST")
            t.check(sent == 0, "off: neither F5 nor F9 reached the host", sent .. " request lines")
        end)
        UnregisterScriptCallback("on_before_save_input", veto_save)
        t.cmd("xrr_allow_peer_save_load " .. onoff(saved_allow))
        SendScriptCallback("on_option_change")
        players:SetPeerVarOf(nick, GO, "")
        players:SetPeerVarOf(nick, ACK, "")
        if not ok then error(err, 0) end
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function phase(name)
            t.wait_until(function() return players:GetPeerVar(GO) == name end, 120, "the host's " .. name)
        end

        phase("load")
        local function veto_load(dik, bind, flags) flags.ret = true end
        RegisterScriptCallback("on_before_load_input", veto_load)
        local vetoed = { ret = false }
        SendScriptCallback("on_before_load_input", 0, 0, vetoed)
        UnregisterScriptCallback("on_before_load_input", veto_load)
        t.wait_until(function() return xrr_travel_settings_authority.session_rule("allow_peer_save_load") end,
                     30, "the host's rule on on the overlay")
        t.check(true, "load: the peer still holds the rule on, so its F9 asks the host")
        local open = { ret = false }
        local shown = count_msgs(t, "st_xrr_load_refused_by_host", 1, function()
            SendScriptCallback("on_before_load_input", 0, 0, open)
        end)
        t.check(open.ret == true, "load: the co-op handler claims an unvetoed F9")
        t.check(shown == 1, "load: the host's settings refusal came back to this peer", shown .. " shown")
        players:SetPeerVar(ACK, "load")

        phase("save")
        local refusals = count_msgs(t, "st_xrr_save_refused_by_host", 2, function()
            t.cmd("save xrr_t_sl_a")
            t.wait(1)
            t.cmd("save xrr_t_sl_b")
        end)
        t.check(refusals == 2, "save: both refusals came back to this peer", refusals .. " shown")
        players:SetPeerVar(ACK, "save")

        phase("accept")
        local throttled = count_msgs(t, "st_xrr_save_refused_by_host", 1, function()
            t.cmd("save xrr_t_sl_c")
            t.cmd("save xrr_t_sl_d")
        end)
        t.check(throttled == 1, "accept: the throttled save came back to this peer", throttled .. " shown")
        players:SetPeerVar(ACK, "accept")

        phase("off")
        t.wait_until(function() return not xrr_travel_settings_authority.session_rule("allow_peer_save_load") end,
                     30, "the host's rule off on the overlay")
        t.check(actor_menu.is_hud_free(), "off: the HUD is free, so F5 reaches its save gate")
        level_input.action_quick_save()
        level_input.action_quick_load()
        players:SetPeerVar(ACK, "off")
        t.wait(4)
    end,
}
