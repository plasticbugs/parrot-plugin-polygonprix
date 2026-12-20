# lib/g2buf

A whole picture drawn on the cart, shown on the console in Graphics II
without tearing. The plugin draws each picture into a 256 by 192 canvas
(`lib/poly`), and g2buf turns it into tiles, writes them where the TV
can't see them, over as many frames as they take, then shows the whole
picture at once in a vertical blank. For 3D games and anything else that
changes most of the screen.

| File | What |
|---|---|
| `g2buf.h` | the API, how it works, and the loop it goes in |
| `g2buf.c` | the encoder and the lists |
| `test.c` | the smoke test: every list played into a model of VRAM, the TV checked after each part |

```cmake
target_sources(mygame PRIVATE ${PARROTCART_DIR}/lib/g2buf/g2buf.c ${PARROTCART_DIR}/lib/poly/poly.c)
```

The console keeps two name tables, at $1800 and $1C00, which share the
256 tiles of each third. A new picture goes into the table that isn't
shown and only into tiles that table doesn't use, then one register write
in a vertical blank switches the TV over. Cells of one colour use 16
fixed tiles. A cell that hasn't changed keeps its tile. A cell that has
takes back the tile it had two pictures ago and writes only the bytes
that differ, so a moving edge costs about what it would in a plain
bitmap. Each 8 x 1 run gets the two colours it has, or with three or
more the two most common.

## Timing

A list carries about 2,300 bytes: about 600 in the vertical blank and
the rest while the picture is drawn. A picture of up to about 2,300
changed bytes is shown 2 frames after it was drawn, a bigger one later.
At 30 pictures a second the budget is two lists a picture. The plugin
draws the next picture as soon as `g2buf_idle()` says the last one is
on its way out.

A small picture can be written in one list and would come a frame early,
which leaves the next one looking late: an uneven 1, 3, 2 frames apart.
For a steady rate the plugin sets `g.hold` until the picture is due (two
lists after the one it was drawn in, for 30 a second), and g2buf keeps
it waiting, written, until then. A third of the time goes on the runs'
headers (4 bytes and 106 cycles each), so pictures whose changed bytes
are scattered take more lists than their bytes say.

When a third runs out of tiles, a cell takes the nearest look it can get
without one: its last picture's tile, a neighbour's, or its main colour.
`g2buf_order()` says which rows get their tiles first, say a score line
and then the near part of a 3D picture, so what runs short is the far
part at the horizon.

The flip is register 2, so the picture never tears and is never half
drawn. A list the console runs twice does no harm: it writes the same
bytes and sets the same register.

## Speed and memory

`g2buf_t` is 22 KB. The plugin also keeps two canvases (96 KB), this
picture and the last. armcount, 150 MHz, `lib/poly/bench.c` case 5: a
racing scene that moves every frame, 1,330 changed bytes a picture,
2.3 lists a picture, fill and encode 4.42 ms a list on average, 5.76 ms
at worst. `g2buf_picture()` is 2.0 ms of it and making the lists 0.6 ms.
