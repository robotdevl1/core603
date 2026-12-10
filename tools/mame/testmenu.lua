-- MAME: open the Model 3 TEST menu and run inputs timed from the moment it
-- shows. MAME's Model 3 clock reads the host's time, so runs do not repeat
-- frame for frame; this script waits for the menu's arrow instead.
--   TEST every 300 frames from frame 1500 until the arrow points at EXIT
--   (white pixel at 148,235 of the 496x384 screen).
--   MENU_PRESS="40-46:IN0:Service 1,..."  frames counted from that moment
--   MENU_SHOTS=30,400                      snapshots, frames from that moment
--   After the last press and shot + 60 frames, MAME exits.
-- dayto2pe: IN0 "Service Mode" = TEST (enter, choose), IN0 "Service 1" =
-- SERVICE (move the arrow).
local presses, shots, last = {}, {}, 0
for item in string.gmatch(os.getenv("MENU_PRESS") or "", "[^,]+") do
    local a, b, port, field = string.match(item, "^(%d+)-(%d+):([^:]+):(.+)$")
    if a then
        table.insert(presses, {tonumber(a), tonumber(b), port, field})
        last = math.max(last, tonumber(b))
    end
end
for f in string.gmatch(os.getenv("MENU_SHOTS") or "", "%d+") do
    shots[tonumber(f)] = true; last = math.max(last, tonumber(f))
end
local frame, opened = 0, nil
local function set(port, field, v)
    local p = manager.machine.ioport.ports[":" .. port]
    local f = p and p.fields[field]
    if f then f:set_value(v) end
end
emu.register_frame_done(function()
    frame = frame + 1
    local scr = manager.machine.screens[":screen"]
    if not opened then
        local t = frame - 1500
        set("IN0", "Service Mode", (t >= 0 and t % 300 < 8) and 1 or 0)
        if frame > 1500 and (scr:pixel(148, 235) & 0xffffff) == 0xffffff then
            opened = frame
            set("IN0", "Service Mode", 0)   -- set_value holds until changed
            print("test menu open at frame " .. frame)
        end
        return
    end
    local rel = frame - opened
    -- several presses may share an input: OR them, then set each once
    local v = {}
    for _, p in ipairs(presses) do
        local k = p[3] .. ":" .. p[4]
        v[k] = v[k] or (rel >= p[1] and rel <= p[2])
    end
    for k, on in pairs(v) do
        local port, field = string.match(k, "^([^:]+):(.+)$")
        set(port, field, on and 1 or 0)
    end
    if shots[rel] then manager.machine.video:snapshot() end
    if rel > last + 60 then manager.machine:exit() end
end)
