-- MAME: replay a steering timeline from our autopilot and log the player's car
-- (dayto2pe; bug 22, the Hornet's handling: TECHNICAL 15).
--   PRESS="..."        as shots.lua (coin, start, the car select's wheel)
--   WHEEL=FILE         "frame wheel" lines (cab603_headless M3_DRIVE_LOG=FILE)
--   WHEEL_START=F      our frame where the player's car block first held the
--                      chosen car (+4 = CAR_ID); replayed from MAME's own such frame
--   CAR_ID=N           the chosen car's word +4 (0x00030000 the Hornet)
--   GAS_FROM=F         the gas held from frame F
--   LOG=FILE           each frame from the start: "rel speed x z steer front rear"
--   SHOT_EVERY=N       a snapshot every N frames
local presses = {}
for item in string.gmatch(os.getenv("PRESS") or "", "[^,]+") do
    local a, b, port, field = string.match(item, "^(%d+)-(%d+):([^:]+):(.+)$")
    local val = 1
    if field and string.find(field, "=") then
        local f2, v2 = string.match(field, "^(.+)=(%d+)$")
        field, val = f2, tonumber(v2)
    end
    if a then table.insert(presses, {tonumber(a), tonumber(b), port, field, val}) end
end
local wheel = {}
local wheel_start = tonumber(os.getenv("WHEEL_START") or "0")
if os.getenv("WHEEL") then
    for line in io.lines(os.getenv("WHEEL")) do
        local f, w = string.match(line, "^(%d+) (%d+)")
        if f then wheel[tonumber(f) - wheel_start] = tonumber(w) end
    end
end
local gas_from = tonumber(os.getenv("GAS_FROM") or "999999")
local every = tonumber(os.getenv("SHOT_EVERY") or "0")
local log = os.getenv("LOG") and io.open(os.getenv("LOG"), "w")
local car = 0x501080
local car_id = tonumber(os.getenv("CAR_ID") or "0x00030000")
local frame, start = 0, nil
local function field(pn, fn)
    local port = manager.machine.ioport.ports[":" .. pn]
    return port and port.fields[fn]
end
local function f32(v) return string.unpack(">f", string.pack(">I4", v)) end
local function s16(v) if v >= 0x8000 then return v - 0x10000 end return v end
emu.register_frame_done(function()
    frame = frame + 1
    local mem = manager.machine.devices[":maincpu"].spaces["program"]
    local v = {}
    for _, p in ipairs(presses) do
        local k = p[3] .. ":" .. p[4]
        if frame >= p[1] and frame <= p[2] then v[k] = p[5] elseif v[k] == nil then v[k] = 0 end
    end
    if v["AN0:Paddle"] == 0 then v["AN0:Paddle"] = 128 end   -- the wheel's rest is the centre
    local speed = f32(mem:read_u32(car + 0x34))
    if not start and frame > 2500 and mem:read_u32(car + 4) == car_id then start = frame end
    if frame >= gas_from then v["AN1:P1 Pedal 1"] = 255 end
    if start then
        local w = wheel[frame - start]
        if w then v["AN0:Paddle"] = w end
        if log then
            log:write(string.format("%d %.4f %.2f %.2f %d %d %d\n", frame - start, speed,
                f32(mem:read_u32(car + 0x1C)), f32(mem:read_u32(car + 0x24)),
                s16(mem:read_u16(car + 0x8A)), s16(mem:read_u16(car + 0x18C)), s16(mem:read_u16(car + 0x18E))))
            log:flush()
        end
    end
    for k, val in pairs(v) do
        local pn, fn = string.match(k, "^([^:]+):(.+)$")
        local f = field(pn, fn)
        if f then f:set_value(val) end
    end
    if every > 0 and frame % every == 0 then manager.machine.video:snapshot() end
end)
