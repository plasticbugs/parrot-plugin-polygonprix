-- spinner.lua: MAME's ColecoVision runs the frame kernel built with SPINNER,
-- and this script is the cart behind it. It plugs in MAME's spinners on
-- port 1 in turn (CTRLSEL: the Super Action Controller, the Driving Module,
-- then the Roller Controller), turns each one way and then the other
-- through Lua (SAC_SLIDE1, DRIV_WHEEL1, ROLLER_X), and decodes the kernel's
-- spinner reports ($FFB0+nibble) as cvf_spinner() does. Each turn must:
--
--   - count the way MAME's BIOS routine would: + for a positive value
--   - count every step the kernel's interrupt routine saw (its port reads,
--     seen here), the kernel's own count (SPIN, $7003) the same
--   - come out on the cart side as the kernel counted it, to the step
--   - come near MAME's pulses for the time it was held (none lost to the
--     frame start's keypad reads, but for a rare one)
--
-- and the controllers' reports must stay as they were: nothing pressed,
-- with the Driving Module's pedal the left fire button while it's down,
-- and the Super Action Controller's purple and blue buttons keypad codes
-- 8 and 4 (cvinput.h's cvin_sac_button()). Then bursts written straight
-- into SPIN (more steps than a frame can report) must come out slowly and
-- never backwards. It prints "spinner: ok" at the end.
--
-- tools/mame-spinner.sh runs it; MAME never opens a window.

if spinner_loaded then return end       -- (MAME runs it again at a reset)
spinner_loaded = true

local cpu = manager.machine.devices[":maincpu"]
local prog = cpu.spaces["program"]
local io = cpu.spaces["io"]
local ports = manager.machine.ioport.ports
local SPIN = 0x7003

local function frames_list_at()
  for a = 0x8000, 0x8400 do
    if prog:read_u8(a) == 0xF6 and prog:read_u8(a + 1) == 0xF0 and prog:read_u8(a + 2) == 0x6F
       and prog:read_u8(a + 3) == 0x7E and prog:read_u8(a + 4) == 0x21 then
      return prog:read_u8(a + 5) | prog:read_u8(a + 6) << 8
    end
  end
  return nil
end
-- the interrupt routine: where $801E's JP goes
local function isr_at()
  if prog:read_u8(0x801E) ~= 0xC3 then return nil end
  return prog:read_u8(0x801F) | prog:read_u8(0x8020) << 8
end

local function first_field(port)
  local p = assert(ports[port], port)
  for _, f in pairs(p.fields) do return f end
end
local function named(port, name)
  local p = assert(ports[port], port)
  return assert(p.fields[name], port .. ": " .. name)
end
local function select(port1, extra)
  named(":CTRLSEL", "Port 1 Controller").user_value = port1
  named(":CTRLSEL", "Extra Controller").user_value = extra
end

local kinds = {
  { name = "Super Action Controller", port1 = 0x02, extra = 0x00, wheel = first_field(":SAC_SLIDE1") },
  { name = "Driving Module", port1 = 0x03, extra = 0x00, wheel = first_field(":DRIV_WHEEL1"),
    pedal = named(":DRIV_PEDAL1", "P1 Button 1") },
  { name = "Roller Controller", port1 = 0x00, extra = 0x80, wheel = first_field(":ROLLER_X") },
}
local purple = named(":SAC_KEYPAD1", "Purple Action Button P1")
local blue = named(":SAC_KEYPAD1", "Blue Action Button P1")

-- the steps: each a few frames of something, then a check
local steps = {}
local function add(s) steps[#steps + 1] = s end
for _, k in ipairs(kinds) do
  add({ what = "plug", kind = k, frames = 20 })
  for _, v in ipairs({ 127, -127, 40, -9 }) do      -- (127: MAME's fastest, a step each 3 ms)
    add({ what = "turn", kind = k, value = v, frames = 60 })
    add({ what = "rest", kind = k, frames = 20 })
  end
  if k.pedal then add({ what = "pedal", kind = k, frames = 12 }) end
  if k.port1 == 0x02 then
    add({ what = "purple", kind = k, frames = 12 })
    add({ what = "blue", kind = k, frames = 12 })
  end
end
add({ what = "burst", value = 40, frames = 12 })
add({ what = "burst", value = -40, frames = 12 })
add({ what = "burst", value = 127, frames = 30 })
add({ what = "burst", value = -128, frames = 30 })

local fails = {}
local function fail(f, ...)
  if #fails < 12 then fails[#fails + 1] = string.format(f, ...) end
end

local frame = 0
local step, step_frame = 0, 0
local nib = 0                           -- the cart's: the last nibble reported, the count from them
local cart = 0
local spin_last, kernel = 0, 0          -- the kernel's SPIN, as a count
local isr_up, isr_down, isr_none = 0, 0, 0    -- the interrupt routine's port 1 reads
local rep = {}                          -- this frame's controller 1 nibbles: joystick, fires, keypad
local mark = {}                         -- counts at a step's start
local good = 0
local t_nmi, starts = nil, {}

local function counts() return { cart = cart, kernel = kernel, up = isr_up, down = isr_down } end

local function begin(s)
  mark = counts()
  mark.t = manager.machine.time:as_double()
  if s.what == "plug" then select(s.kind.port1, s.kind.extra)
  elseif s.what == "turn" then s.kind.wheel:set_value(s.value < 0 and 256 + s.value or s.value)
  elseif s.what == "pedal" then s.kind.pedal:set_value(1)
  elseif s.what == "purple" then purple:set_value(1)
  elseif s.what == "blue" then blue:set_value(1)
  elseif s.what == "burst" then
    prog:write_u8(SPIN, (prog:read_u8(SPIN) + s.value) & 0xFF)
  end
end

local function finish(s)
  local name = (s.kind and s.kind.name .. ", " or "") .. s.what .. (s.value and " " .. s.value or "")
  if s.what == "turn" then
    s.kind.wheel:clear_value()
    s.held = manager.machine.time:as_double() - mark.t
  elseif s.what == "rest" then
    -- the turn before it, now that the reports have caught up
    local t = steps[step - 1]
    local up, down = isr_up - t.m.up, isr_down - t.m.down
    local k, c = kernel - t.m.kernel, cart - t.m.cart
    -- MAME's pulses: one each 500 / value ms (whole ms), the value read
    -- each 20 ms, so they start and stop up to 20 ms after the turn does
    local period = math.max(1, 500 // math.abs(t.value)) / 1000
    local pulses = t.held / period
    local slack = pulses * 0.05 + 0.02 / period + 1
    local n = t.kind.name .. ", turned " .. t.value
    if (t.value > 0 and (down ~= 0 or up == 0)) or (t.value < 0 and (up ~= 0 or down == 0)) then
      fail("%s: the interrupt routine read %d up, %d down", n, up, down)
    elseif k ~= up - down then fail("%s: the kernel counted %d, its interrupt routine saw %d", n, k, up - down)
    elseif c ~= k then fail("%s: the cart counted %d, the kernel %d", n, c, k)
    elseif math.abs(math.abs(k) - pulses) > slack then
      fail("%s: %d steps in %.3f s, MAME pulses %.0f", n, k, t.held, pulses)
    else good = good + 1 end
  elseif s.what == "pedal" then s.kind.pedal:clear_value()
  elseif s.what == "purple" then purple:clear_value()
  elseif s.what == "blue" then blue:clear_value()
  elseif s.what == "burst" then
    -- written straight into SPIN: a frame reports 7 at most, and from 32
    -- behind 16 are dropped a frame; all of it comes out, less the drops,
    -- and never the other way
    local c = cart - mark.cart
    local want, behind = 0, s.value
    while behind ~= 0 do
      if behind >= 32 then behind = behind - 16 elseif behind <= -32 then behind = behind + 16 end
      local d = math.max(-7, math.min(7, behind))
      want, behind = want + d, behind - d
    end
    if c ~= want or s.backwards then fail("burst of %d: the cart counted %d (wanted %d)%s", s.value, c, want,
                                          s.backwards and ", a frame the other way" or "")
    else good = good + 1 end
  end
end

-- each frame, the controller's reports as cvf_input() has them
local function check_reports(s)
  if not rep[1] or not rep[2] or not rep[3] then return end
  if step_frame < 4 or step_frame >= s.frames - 1 then return end  -- (a frame or two for MAME's ports)
  local want_fire, want_key = 3, 15
  if s.what == "pedal" then want_fire = 2 end
  if s.what == "purple" then want_key = 8 end
  if s.what == "blue" then want_key = 4 end
  local name = (s.kind and s.kind.name .. ", " or "") .. s.what
  if rep[1] ~= 15 then fail("%s: joystick %X, wanted F", name, rep[1])
  elseif rep[2] ~= want_fire then fail("%s: fires %X, wanted %X", name, rep[2], want_fire)
  elseif rep[3] ~= want_key then fail("%s: keypad %X, wanted %X", name, rep[3], want_key)
  else good = good + 1 end
end

local function on_frame()
  frame = frame + 1
  -- the kernel's count, by its change since the last frame
  local s8 = prog:read_u8(SPIN)
  local d = (s8 - spin_last) & 0xFF
  if d >= 128 then d = d - 256 end
  kernel, spin_last = kernel + d, s8
  if frame < 30 then return end         -- (the BIOS's start, the kernel's)
  local s = steps[step]
  if s then
    step_frame = step_frame + 1
    check_reports(s)
    if step_frame >= s.frames then
      finish(s)
      s.m = mark
      step, step_frame = step + 1, 0
      if steps[step] then begin(steps[step]) end
    end
  else
    step, step_frame = 1, 0
    begin(steps[1])
  end
  if step > #steps then
    local sum = 0
    for _, t in ipairs(starts) do sum = math.max(sum, t) end
    print(string.format("spinner: %d checks right, %d wrong; %d steps up and %d down in the interrupt routine, %d reads with no step",
      good, #fails, isr_up, isr_down, isr_none))
    print(string.format("spinner: the frame's start, the NMI's FRAMES write to the list: %.0f T at most", sum))
    for _, f in ipairs(fails) do print("spinner:   " .. f) end
    print("spinner: " .. ((#fails == 0 and good > 0) and "ok" or "FAILED"))
    manager.machine:exit()
  end
end

local LIST_AT = frames_list_at()
local ISR = isr_at()
local START_ONLY = os.getenv("PC_START_ONLY") == "1"   -- any frame kernel: only the frame start's time
if START_ONLY then
  ISR = ISR or 0
  steps = {}
  for _ = 1, 4 do add({ what = "idle", frames = 10 }) end
end
if not LIST_AT or not ISR then
  print("spinner: the kernel isn't the SPINNER one (no list address, or no JP at $801E)")
  print("spinner: FAILED")
  manager.machine:exit()
  return
end
local EMPTY = "\0\0"
local first_list = false
local CLOCK = 3579545
local function cart_read(offset, data, mask)
  if offset >= 0xFF80 then
    local n = offset - 0xFF80
    local slot = n >> 4
    if slot == 7 then
      on_frame()
      rep = {}
      first_list = true
    elseif slot == 3 then
      local v = n & 15
      local dd = (v - nib) & 15
      if dd >= 8 then dd = dd - 16 end
      cart, nib = cart + dd, v
      local s = steps[step]
      if s and s.what == "burst" and dd ~= 0 and (dd > 0) ~= (s.value > 0) then s.backwards = true end
    elseif slot >= 4 then rep[slot - 3] = n & 15
    end
    return 0xFF
  end
  if first_list and offset == LIST_AT and t_nmi then
    first_list = false
    starts[#starts + 1] = (manager.machine.time:as_double() - t_nmi) * CLOCK
  end
  return EMPTY:byte(offset - LIST_AT + 1) or 0
end
spinner_taps = {
  prog:install_read_tap(0xFF80, 0xFFFF, "spin_sel", cart_read),
  prog:install_read_tap(LIST_AT, LIST_AT + 0x0FFF, "spin_list", cart_read),
  -- the NMI's write of FRAMES: when a frame's start begins
  prog:install_write_tap(0x7000, 0x7000, "spin_nmi", function(offset, data, mask) t_nmi = manager.machine.time:as_double() end),
  -- port 1 as the interrupt routine reads it: the steps it saw
  io:install_read_tap(0xFC, 0xFC, "spin_port1", function(offset, data, mask)
    local pc = cpu.state["PC"].value
    if pc >= ISR and pc < ISR + 0x20 then
      local b = data & 0x30
      if b == 0x00 then isr_down = isr_down + 1 elseif b == 0x20 then isr_up = isr_up + 1 else isr_none = isr_none + 1 end
    end
  end),
}
