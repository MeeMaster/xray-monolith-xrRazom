-- Host only: a join attempted from a loaded solo world starts a join trial, and a trial
-- that never gets an answer leaves the world as it was. No role flag rises while it runs,
-- the trial and its failure are each logged once (the tips that go with those lines are
-- raised in C++ and checked by eye), the level is unchanged and saves are written locally
-- (the test's save is deleted after). Nothing listens on the address once the host's own
-- session has ended, so the transport's connect timeout ends the trial. Ends the host's
-- session, so it is never in a suite.
-- Drives Connect directly, past the ESC menu's confirmation; the Steam overlay join shares
-- the trial but is by eye.
local MARKER  = "[xrr_test][host] join_trial_keeps_world: join attempt"
local STARTED = "[xrRazom] join trial (join_host_lan): handshaking from inside the world ("
local FAILED  = "[xrRazom] join trial failed ("
local SAVE    = "xrr_t_join_trial"
local SAVED   = "Game " .. SAVE .. ".scop is successfully saved"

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

local function no_role(t, name)
    t.check(not XrrPeering and not XrrSessionActive and not XrrNet():IsConnected(), name,
            string.format("XrrPeering=%s XrrSessionActive=%s connected=%s",
                          tostring(XrrPeering), tostring(XrrSessionActive), tostring(XrrNet():IsConnected())))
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
        t.log("join_trial_keeps_world: join attempt")
        t.check(XrrNet():Connect("127.0.0.1:27015") == true, "Connect reports the trial as started")
        no_role(t, "the trial is no session")
        local started = count_after_marker(t, STARTED)
        t.check(started == 1, "one trial logged", started .. " lines")

        t.wait(3)
        no_role(t, "still no session while the trial runs")

        t.wait_until(function() return count_after_marker(t, FAILED) > 0 end, 90, "the trial's failure line")
        local failed = count_after_marker(t, FAILED)
        t.check(failed == 1, "one trial failure logged", failed .. " lines")
        no_role(t, "no session after the failure")
        t.check(level.present() and level.name() == level_before, "the level is unchanged", level.name())

        t.cmd("save " .. SAVE)
        t.wait(2)
        local saved = count_after_marker(t, SAVED)
        t.check(saved == 1, "the world saves locally", saved .. " lines")
    end,
}
