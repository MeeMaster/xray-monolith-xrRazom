-- Host only, -Test: the session ends while the ESC menu is open. A listening host with no peer
-- opens the menu, which leaves the level in seqFrame (a session is active), ends the session and
-- closes the menu in one main-thread call. Closing must not add the level to seqFrame a second
-- time: CRegistrator::Add does not dedupe, and a second entry runs CLevel::OnFrame twice a frame.
-- A level.add_call condition runs once per CLevel::OnFrame (CPHCommander::update, no frame guard),
-- so two runs on one device frame are the double registration.
local SAMPLE_SEC = 3

local function frame_counter()
    local counter = { runs = 0, frames = 0, doubled = 0, stop = false }
    local last
    level.add_call(function()
        local frame = device().frame
        counter.runs = counter.runs + 1
        if frame == last then counter.doubled = counter.doubled + 1 else counter.frames = counter.frames + 1 end
        last = frame
        return counter.stop
    end, function() end)
    return counter
end

local function sample(t, label)
    -- The engine calls the condition on the Lua thread that registered it: the main one.
    local counter = t.main(frame_counter)
    t.wait(SAMPLE_SEC)
    counter.stop = true
    t.check(counter.frames > 10, label .. ": the counter ran", counter.frames .. " frames")
    t.check(counter.doubled == 0, label .. ": CLevel::OnFrame ran once a frame",
            string.format("%d runs over %d frames", counter.runs, counter.frames))
end

return {
    save    = "29",
    timeout = 120,

    host = function(t)
        t.defer(function() t.cmd("xrr_host_session on") end)
        t.wait_until(function() return XrrNet():IsListening() end, 60, "the fixture's auto-hosted session")
        t.check(XrrPeerCount == 0, "no peer", tostring(XrrPeerCount))
        sample(t, "before the menu")

        t.cmd("xrr_host_session off")
        -- With no peer the open menu pauses the host: that pause is the menu's.
        local opened, ended = t.main(function()
            exec_console_cmd("main_menu on")
            local paused = device():is_paused()
            XrrNet():EndSession()
            local gone = not XrrNet():IsListening()
            exec_console_cmd("main_menu off")
            return paused, gone
        end)
        t.check(opened, "the menu opened over the world")
        t.check(ended, "the session ended with the menu open")
        t.check(not device():is_paused(), "the menu closed and unpaused the host")
        sample(t, "after the menu closed")
    end,
}
