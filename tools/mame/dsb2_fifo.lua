-- Our tool: log the DSB2's MPEG FIFO bytes (0xE00003) and its system
-- control (0xD00001) in MAME, with the machine time, to compare with
-- the headless tool's M3_LOG_DSB; and the bytes its program reads from the
-- i8251 (0xC00000-3).   DSB_UNTIL=seconds (default 20)
local untilt = tonumber(os.getenv("DSB_UNTIL") or "20")
local space = manager.machine.devices[":dsb2:mpegcpu"].spaces["program"]
dsb_tap = space:install_write_tap(0xd00000, 0xe00003, "dsbfifo", function(offset, data, mask)
    local t = manager.machine.time:as_double()
    if t < untilt and (offset == 0xe00002 or offset == 0xd00000) then
        print(string.format("mame dsb2 %.3f s %06x %04x mask %04x", t, offset, data, mask))
    end
    return data
end)
dsb_rtap = space:install_read_tap(0xc00000, 0xc00003, "dsbuart", function(offset, data, mask)
    local t = manager.machine.time:as_double()
    if t < untilt and t > 1.0 then
        print(string.format("mame dsb2 %.4f s uart r %06x %04x mask %04x", t, offset, data, mask))
    end
    return data
end)
