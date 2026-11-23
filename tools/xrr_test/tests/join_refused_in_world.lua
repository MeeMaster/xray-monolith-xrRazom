-- Host only: a join attempted from a loaded solo world is refused before any link
-- opens, the player is told to join from the main menu, and the world stays solo: same
-- level, saves written locally (the test's save is deleted after). Ends the host's
-- session, so it is never in a suite.
-- Drives the direct-IP path; the Steam overlay join shares the refusal but is by eye.
local MARKER  = "[xrr_test][host] join_refused_in_world: join attempt"
local REFUSED = "[xrRazom] join_host_lan refused: a world is loaded ("
local SAVE    = "xrr_t_join_refused"
local SAVED   = "Game " .. SAVE .. ".scop is successfully saved"

local tips = {}
if level.present() then
    local orig_tip = news_manager.send_tip
    news_manager.send_tip = function(actor, text, ...)
        tips[#tips + 1] = text
        return orig_tip(actor, text, ...)
    end
end

-- flush() only asks the logger thread; the wait lets it write before the read.
local function count_after_marker(t, needle)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return -1 end
    local seen, count = false, 0
    for line in file:lines() do
        if line:find(MARKER, 1, true) then seen, count = true, 0 end
        if seen and line:find(needle, 1, true) then count = count + 1 end
    end
    file:close()
    return count
end

return {
    save    = "29",
    timeout = 180,

    host = function(t)
        t.defer(function() ui_load_dialog.delete_save_game(SAVE) end)
        t.wait_until(function() return XrrNet():IsListening() end, 30, "the host session")
        XrrNet():EndSession()
        t.check(not XrrHosting and not XrrSessionActive, "the world is solo")

        local level_before = level.name()
        t.log("join_refused_in_world: join attempt")
        XrrNet():Connect("127.0.0.1:27015")
        t.check(not XrrNet():IsConnected(), "no link opened by the join")

        t.wait(3)
        t.check(not XrrPeering and not XrrSessionActive and not XrrNet():IsConnected(), "still not a peer",
                string.format("XrrPeering=%s XrrSessionActive=%s connected=%s",
                              tostring(XrrPeering), tostring(XrrSessionActive), tostring(XrrNet():IsConnected())))
        t.check(level.name() == level_before, "the level is unchanged", level.name())
        local told = game.translate_string("st_xrr_join_needs_main_menu")
        local tip_count = 0
        for _, text in ipairs(tips) do
            if text == told then tip_count = tip_count + 1 end
        end
        t.check(tip_count == 1, "the player is told to join from the main menu", tip_count .. " tips")
        local refused = count_after_marker(t, REFUSED)
        t.check(refused == 1, "one refusal logged", refused .. " lines")

        t.cmd("save " .. SAVE)
        t.wait(2)
        local saved = count_after_marker(t, SAVED)
        t.check(saved == 1, "the world saves locally", saved .. " lines")
    end,
}
