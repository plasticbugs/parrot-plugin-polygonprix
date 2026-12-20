# lib/poly

Flat polygons filled into a canvas of colours, a byte a pixel, 256 by
192, for a frame plugin that draws its own 3D picture. `lib/g2buf` shows
the canvas on the console and `lib/fix3d` puts 3D points on it.

| File | What |
|---|---|
| `poly.h` | the API, with an example |
| `poly.c` | the fill |
| `test.c` | the smoke test: pixels against a test of each centre, shared edges filled once, far corners |
| `bench.c` | the armcount bench for the fill and lib/g2buf's encode |

```cmake
target_sources(mygame PRIVATE ${PARROTCART_DIR}/lib/poly/poly.c)
```

Corners are in 1/16 pixel, so a slow edge moves smoothly. A polygon must
be convex, up to 16 corners, and either winding. A pixel is in when its
centre is (to 1/256 pixel), left and top edges in, right and bottom out,
so polygons that share an edge never fill a pixel twice or leave a gap.
`poly_area2()` is above zero for a polygon that goes clockwise on the
screen, which is how a closed model drops its back faces. Corners far off
the screen are fine: past 8,192 pixels the polygon is cut first. No
floats, so the cart and the computer fill the same pixels.

Draw far to near (the painter's order). `c.y0 = 16` keeps the top two
rows for a score line the fill won't touch.

## Speed

armcount at 150 MHz, everything in SRAM, `-O2`
(`docs/testing.md`, "Polygons on the cart"):

| Bench | Each list | Time a list |
|---|---|---|
| 1 | 200 quads of 12 x 12 pixels | 1.57 ms, about 1,180 cycles a quad |
| 2 | 60 quads of 48 x 40 | 2.14 ms |
| 3 | 8 quads of 200 x 150 (240,000 pixels) | 1.61 ms, about 1 cycle a pixel |
| 4 | a racing scene: sky, hills, ground, 40 road pieces with kerbs, 30 boxes (167 polygons) | 1.70 ms |
| 5 | 4, then lib/g2buf's encode and lists | 4.42 ms average, 5.76 ms worst |

A row costs about 60 cycles to start and the pixels about a cycle each,
since long rows go through `memset`. A whole scene fills in 2 ms, so the
fill is rarely what limits a 3D plugin. The bytes the console has to
take are (`lib/g2buf`).
