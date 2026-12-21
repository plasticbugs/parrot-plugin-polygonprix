# Polygon Prix

A 3D racing game for the ColecoVision: open-wheel cars, a field of
rivals, four views and a clock that checkpoints add time to.

Three courses: Meadow Ring for beginners, Harbour City, longer and
hillier with tighter corners, and Summit Pass, a mountain road with
hairpins. This is a test build. Records and the attract mode come
later.

## Controls

- Hand controller: the stick steers, the right fire button is the gas
  and the left one the brake. With manual gears, push the stick up or
  down to change gear. Keys 1 to 4 pick the view, and # pauses.
- Super Action Controller: the speed roller steers, the orange button is
  the gas and the yellow one the brake, and the purple and blue buttons
  change gear.
- Driving Module: the wheel steers and the pedal is the gas, once the
  wheel has turned a little. Change gear with the stick of the controller
  in port 2.
- Roller Controller: the ball steers.
- A USB game pad: the left stick steers, the right trigger is the gas
  and the left one the brake. A and B are the gas too, and X the brake.
  L and R change gear, Y changes the view and Start pauses.
- RESET, or both fire buttons and \* held for 2 seconds (Select and Start
  on a USB pad): back to the cart's menu.

## What it needs

- A ColecoVision. No Super Game Module needed.
- For a USB pad, a powered USB hub between it and the cart.

## Credits

- Parrot Cart plugin template and SDK, by the Parrot Cart contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- TinyUSB, by Ha Thach and contributors, MIT: <https://github.com/hathach/tinyusb>
- Raspberry Pi Pico SDK, BSD 3-Clause: <https://github.com/raspberrypi/pico-sdk>

## License

MIT. See LICENSE. THIRD-PARTY.md lists the parts that came from other projects.

## Building

```sh
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

That makes `build/RACER.CVP`. `test/run.sh racer racer-handling racer-sac
racer-usb` tries it on a model of the console, `test/handling.c` drives
it and races the rivals with no pictures, and `test/bench.c` says how to
time it with tools/armcount.
