-- Our tool: write the DSB2's 68000 RAM (0xF00000-0xF1FFFF) to a file at a
-- machine time.   DSB_RAM_AT=seconds  DSB_RAM_FILE=path
local at = tonumber(os.getenv("DSB_RAM_AT") or "4.5")
local path = os.getenv("DSB_RAM_FILE") or "dsb2_ram.bin"
local space = manager.machine.devices[":dsb2:mpegcpu"].spaces["program"]
local done = false
emu.register_frame_done(function()
    if done or manager.machine.time:as_double() < at then return end
    done = true
    local f = io.open(path, "wb")
    local t = {}
    for a = 0xf00000, 0xf1ffff do t[#t + 1] = string.char(space:read_u8(a)) end
    f:write(table.concat(t))
    f:close()
    print(string.format("dsb2 RAM written at %.3f s", manager.machine.time:as_double()))
end)
