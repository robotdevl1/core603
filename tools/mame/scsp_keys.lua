-- Our tool: log the sound board's SCSP key-ons in MAME, to compare with
-- the headless tool's M3_SCSP_LOG. A write tap on the sound 68000's bus keeps
-- each slot's registers as written; a write with KYONEX (register 0 bit 12)
-- prints, for every slot of that chip with KYONB set, its 16 registers.
--   SCSP_UNTIL=seconds   stop logging after this machine time (default 20)
local untilt = tonumber(os.getenv("SCSP_UNTIL") or "20")
local cpu = manager.machine.devices[":audiocpu"]
local space = cpu.spaces["program"]
local regs = {[0] = {}, [1] = {}}
for c = 0, 1 do for i = 0, 0x3ff, 2 do regs[c][i] = 0 end end
local function tap(chip, base)
    return space:install_write_tap(base, base + 0x3ff, "scsp" .. chip, function(offset, data, mask)
        local o = offset - base
        local old = regs[chip][o & ~1] or 0
        local v = data
        if mask == 0xff00 then v = (old & 0x00ff) | (data & 0xff00)
        elseif mask == 0x00ff then v = (old & 0xff00) | (data & 0x00ff) end
        regs[chip][o & ~1] = v
        local t = manager.machine.time:as_double()
        if (o & 0x1f) == 0 and (v & 0x1000) ~= 0 and t < untilt then
            for s = 0, 31 do
                local r0 = regs[chip][s * 0x20]
                if (r0 & 0x0800) ~= 0 then
                    local line = string.format("mame chip%d %.3f s slot %2d:", chip, t, s)
                    for i = 0, 15 do line = line .. string.format(" %04x", regs[chip][s * 0x20 + i * 2]) end
                    print(line)
                end
            end
            regs[chip][o & ~1] = v & ~0x1000
        end
        return data
    end)
end
-- kept in globals: a tap lives as long as its handler object
scsp_tap0 = tap(0, 0x100000)
scsp_tap1 = tap(1, 0x300000)
