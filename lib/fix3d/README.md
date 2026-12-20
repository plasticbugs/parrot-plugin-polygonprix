# lib/fix3d

A small 3D toolkit in fixed point for flat-shaded pictures: sines,
`atan2`, a square root, a camera with heading and pitch (no roll, so the
horizon stays level), points into the camera's space, polygons cut at
the near plane, and points onto the screen in `lib/poly`'s 1/16 pixels.

| File | What |
|---|---|
| `fix3d.h` | the API and its units |
| `fix3d.c` | the code |
| `test.c` | the smoke test |

```cmake
target_sources(mygame PRIVATE ${PARROTCART_DIR}/lib/fix3d/fix3d.c ${PARROTCART_DIR}/lib/poly/poly.c)
```

Angles are 16 bits a turn. Sines are Q15 from a table of 257, within
0.0002. `fx3_atan2()` is within 0.1 degree. The camera's rotation is Q14
and a point costs a 3 x 3 multiply through 64 bits and one divide to
project. No floats, so a game's picture is the same on the cart and on
the computer.
