-- MAME: write sampled bytes of every memory region, "tag offset byte" per
-- line, to $SAMPLES_OUT: the first and last byte and pseudo-random offsets
-- (read by core603's tools/dev/check_regions.py).
local out=os.getenv("SAMPLES_OUT"); local N=50000
local done=false
emu.register_frame_done(function()
  if done then return end; done=true
  local f=io.open(out,"w")
  for tag,r in pairs(manager.machine.memory.regions) do
    local size=r.size; local x=12345
    for i=1,N do
      x=(x*1103515245+12345)%2147483648
      local off
      if i==1 then off=0 elseif i==2 then off=size-1 else off=x%size end
      f:write(tag," ",off," ",r:read_u8(off),"\n")
    end
  end
  f:close()
  manager.machine:exit()
end)
