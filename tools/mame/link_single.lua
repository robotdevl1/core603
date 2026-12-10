-- MAME dayto2pe / daytona2: set GAME ASSIGNMENTS > LINK ID to SINGLE in the
-- TEST menu, leave the menu, let the game restart, take a snapshot, exit.
-- A new EEPROM has LINK ID MASTER: the game then waits for linked cabinets
-- forever (THIS IS MASTER CONTROLLER). Run once into an NVRAM folder and
-- copy that folder for later reference runs (CLAUDE.md, Commands).
-- Steps wait for what is on the screen (the arrow's pixels), not for fixed
-- frames: MAME's Model 3 clock reads the host's time, so runs vary.
-- IN0 "Service Mode" = TEST (enter, choose); IN0 "Service 1" = SERVICE (move).
local frame, step, t0, pressed_at = 0, 1, 0, -1000
local function field(name) return manager.machine.ioport.ports[":IN0"].fields[name] end
local function white(x, y)
    return (manager.machine.screens[":screen"]:pixel(x, y) & 0xffffff) == 0xffffff
end
local hold = {}                      -- field name -> frame to release at
local function press(name) field(name):set_value(1); hold[name] = frame + 8; pressed_at = frame end
local function since() return frame - t0 end
local function next_step(msg) print(string.format("frame %d: %s", frame, msg)); step = step + 1; t0 = frame end
local count = 0
-- arrow on EXIT: test menu (148,235), GAME ASSIGNMENTS (140,235)
local steps = {
    function() -- 1: TEST every 300 frames until the test menu shows (arrow on EXIT)
        if frame >= 1500 and (frame - 1500) % 300 == 0 then press("Service Mode") end
        if frame > 1500 and white(148, 235) then next_step("test menu") end
    end,
    function() -- 2: the menu reads no input for ~300 frames; then 8 x SERVICE, TEST
        if since() >= 300 and count < 8 and frame - pressed_at >= 30 then press("Service 1"); count = count + 1 end
        if count == 8 and frame - pressed_at >= 40 then press("Service Mode"); count = 0; next_step("GAME ASSIGNMENTS") end
    end,
    function() -- 3: SERVICE once (LINK ID), TEST x3: MASTER > SLAVE > LIVE > SINGLE
        if since() >= 140 and count == 0 then press("Service 1"); count = 1 end
        if count >= 1 and count < 4 and frame - pressed_at >= 40 then press("Service Mode"); count = count + 1 end
        if count == 4 and frame - pressed_at >= 40 then count = 0; next_step("LINK ID SINGLE") end
    end,
    function() -- 4: SERVICE until the arrow is on EXIT, then TEST
        if frame - pressed_at >= 30 then
            if white(140, 235) then press("Service Mode"); next_step("left GAME ASSIGNMENTS")
            else press("Service 1") end
        end
    end,
    function() -- 5: back in the test menu: SERVICE until EXIT, then TEST
        if since() >= 140 and frame - pressed_at >= 30 then
            if white(148, 235) then press("Service Mode"); next_step("left the TEST menu")
            else press("Service 1") end
        end
    end,
    function() -- 6: let the game restart, snapshot, exit
        if since() == 1800 then manager.machine.video:snapshot() end
        if since() >= 1830 then manager.machine:exit() end
    end,
}
emu.register_frame_done(function()
    frame = frame + 1
    for name, at in pairs(hold) do
        if frame >= at then field(name):set_value(0); hold[name] = nil end
    end
    if steps[step] then steps[step]() end
end)
