-- Main CPU trace from MAME (needs -debug -debugger none). Env TRACE_FILE.
-- Each line: registers r3 r4 r5 lr, then MAME's disassembly of the pc.
local f = os.getenv("TRACE_FILE") or "mame-trace.tr"
local started = false
emu.register_periodic(function()
    if started then return end
    started = true
    local dbg = manager.machine.debugger
    dbg:command('trace ' .. f .. ',maincpu,noloop,{tracelog "%08X %08X %08X %08X ",r3,r4,r5,lr}')
    dbg:command('go')
end)
