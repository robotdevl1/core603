-- Our tool: log the DSBZ80's MPEG port writes (0xE0-0xE9) and the bytes its
-- Z80 reads from the i8251 (0xF0) in MAME, with the machine time, to compare
-- with the headless tool's M3_LOG_DSB (a Step 1.x game). Inputs as shots.lua (PRESS=...).
local here = debug.getinfo(1, "S").source:match("^@(.*[/\\])") or "./"
dofile(os.getenv("SHOTS_LUA") or here .. "shots.lua")
local io = manager.machine.devices[":dsbz80:mpegcpu"].spaces["io"]
dsbz_wtap = io:install_write_tap(0xe0, 0xe9, "dsbzw", function(offset, data, mask)
    if offset ~= 0xe8 then
        print(string.format("mame dsbz80 %.3f s out %02x = %02x", manager.machine.time:as_double(), offset, data))
    end
    return data
end)
dsbz_rtap = io:install_read_tap(0xf0, 0xf0, "dsbzr", function(offset, data, mask)
    print(string.format("mame dsbz80 %.3f s rx %02x", manager.machine.time:as_double(), data))
    return data
end)
