-- Our tool: log the main CPU's writes to its i8251 (0xF0080000-7: data at
-- +0, control at +4) with the machine time.   UART_UNTIL=seconds (default 10)
local untilt = tonumber(os.getenv("UART_UNTIL") or "10")
local space = manager.machine.devices[":maincpu"].spaces["program"]
-- the game may use any mirror (0x0E000000 apart): tap them all
uart_taps = {}
for m = 0, 7 do
    local base = 0xf0080000 + m * 0x02000000
    uart_taps[m] = space:install_write_tap(base, base + 7, "mainuart" .. m, function(offset, data, mask)
        local t = manager.machine.time:as_double()
        -- values over 2^63 arrive as floats: printed as they come
        if t < untilt then print(string.format("mame uart w %.4f s %08x", t, offset) .. " " .. tostring(data) .. " mask " .. tostring(mask)) end
        -- returns nothing: the data passes unchanged (returning a 64-bit value
        -- with the top bit set throws in sol)
    end)
end
