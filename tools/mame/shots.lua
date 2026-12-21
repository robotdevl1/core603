-- MAME snapshots for comparison with the headless tool's.
--   SHOT_EVERY=N SHOT_FROM=F     a snapshot every N frames from F
--   SHOTS=a,b,c                  snapshots at these frames
--   PRESS="2000-2005:IN0:Coin 1,2100-2105:IN0:1 Player Start"
--                                hold an input field over a frame range
--   "...:AN1:Accelerator Pedal=255"  an analog field held at a value
local every = tonumber(os.getenv("SHOT_EVERY") or "0")
local from = tonumber(os.getenv("SHOT_FROM") or "0")
local shots = {}
for f in string.gmatch(os.getenv("SHOTS") or "", "%d+") do shots[tonumber(f)] = true end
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
local frame = 0
emu.register_frame_done(function()
    frame = frame + 1
    -- several presses may share an input: OR them, then set each once
    -- (setting each press in turn let an idle one undo an active one)
    local v = {}
    for _, p in ipairs(presses) do
        local k = p[3] .. ":" .. p[4]
        if frame >= p[1] and frame <= p[2] then v[k] = p[5] elseif v[k] == nil then v[k] = 0 end
    end
    for k, on in pairs(v) do
        local pn, fn = string.match(k, "^([^:]+):(.+)$")
        local port = manager.machine.ioport.ports[":" .. pn]
        local field = port and port.fields[fn]
        if field then field:set_value(on) end
    end
    if shots[frame] or (every > 0 and frame >= from and (frame - from) % every == 0) then
        manager.machine.video:snapshot()
    end
end)
