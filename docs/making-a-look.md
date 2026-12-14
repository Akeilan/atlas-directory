# Making a look for Atlas

A look decides how Atlas looks: its colours, its fonts, the symbols on the
roofs of the file blocks, and the shaders that draw the blocks, the ground and
the roads. It doesn't decide where anything stands; that's a
[layout](making-a-layout.md).

Atlas comes with three looks:

- **Solar** (`looks/solar`): neon edges on a dark indigo night. It's built into
  Atlas, and every look starts from it.
- **Expedition** (`looks/expedition`): a 1930s field notebook. It's the worked
  example in this guide, because it changes everything a look can change.
- **Burrows** (`looks/burrows`): a cosy village in the meadows. Files are
  cottages, burrows in grassy hills, barns, windmills and glasshouses, painted
  in the shaders; copies are carried by villagers. It's the example of
  detailed, smoothly shaded buildings (section 6).

A look is only files. Its shaders run on the graphics card and can't reach your
files or run programs, so a look from someone else is safe to try.

## 1. Start one

A look is a folder in `~/.local/share/atlas/looks/<id>/`, or in
`/usr/share/atlas/looks/<id>/` for everyone on the computer. The folder's name is
the look's id. Make `~/.local/share/atlas/looks/moonlight/look.ini`:

```ini
[look]
name = Moonlight
about = Pale blue on black

[scene]
background = 0.02, 0.03, 0.06
road = 0.6, 0.75, 1.0
```

Then right-click the ground in Atlas, choose **Look…**, and pick Moonlight. It
changes at once in every Atlas that's open, the desktop too, and stays for next
time. To try a look without choosing it, start Atlas with
`ATLAS_LOOK=moonlight atlas`.

Write only the lines you want to change. Everything you leave out comes from
Solar. A typo in a colour is reported (see 9. When something's wrong), and Solar's
colour is used for that line.

To see everything a look can set, read Solar's own file.
`make install` puts a copy in `~/.local/share/doc/atlas/solar/look.ini`. It
lists every key, with a comment on what each one colours.

## 2. Colours

A colour can be written three ways, all the same colour:

```ini
accent = 79, 227, 255      # 0-255
accent = 0.31, 0.89, 1.0   # 0-1
accent = #4fe3ff
```

The groups:

| Group | What it colours |
| --- | --- |
| `[files]` | each kind of file (`folder image video audio document code archive program other`), and folders' edges |
| `[scene]` | the 3D world: `background`, `grid`, `platform` (a folder's floor), `island` (a drive's ground), `chosen`, `focus`, `saving`, `road`, `beam` (up to network places), the drives, the copy `arc`, pins (`pin_flag` and `pin_pole`, or `pin_light` for a spotlight) |
| `[panels]` | the flat parts: `text`, `text_dim`, `file_text`, `accent`, `accent2`, `panel`, `surface`, `card`, the buttons, `track` and `mark` (scroll bars), `preview_paper` and `preview_ink` (text previews), `chosen_text` |
| `[desktop]` | the desktop's own icons: `computer home trash network drive` |

How a pinned folder is marked is `pin` in `[look]`: `spotlight` (Solar's: a
round spotlight shining down on it from high above) or `flag` (a pennant on a
pole, standing in it). A look that leaves it out gets Solar's.

Expedition's `[files]` are inks rather than neon: a dark brown for folders, a
red-brown for images, a bottle green for audio:

```ini
[files]
folder = 62, 46, 30
image = 150, 40, 35
audio = 45, 95, 55
```

Light looks work too. Expedition's background is paper (`0.90, 0.84, 0.70`) and
its text is dark. Check every panel colour against the background, because
Solar's are all made for dark.

## 3. Fonts

```ini
[fonts]
text = C059,Century Schoolbook,serif:bold
symbols = Nimbus Mono PS,Courier Prime,monospace:bold
```

- `text` is used for everything Atlas writes: labels, panels, menus. It's a
  fontconfig pattern, so a list of families works (the first one installed is
  used), and so does `:bold`. It can also be a font file in the look's folder:
  `text = Fraunces.ttf`.
- `symbols` is used for the file extension written on each block (JSON, PDF) and
  the "Aa" on font files. It's a list of families, and the first one installed
  is used. Add `:bold` for bold.

A very wide face can run out of room. Expedition first tried a typewriter face
for everything, but the hint bar along the bottom ran off the edge of the window.
So typewriter stayed for the symbols only.

## 4. Symbols

Each file block has a symbol on its roof. A look can replace any of them with
`symbols/<shape>.svg`:

```
file text code shell data table slides book font picture video music
archive disc program link eject lock readonly bin binfull computer home
network drive
```

Draw each one **white on black, in a 100 × 100 box** (`viewBox="0 0 100 100"`).
Atlas draws the white parts in the file's own colour. Where a shape has no file,
Atlas draws its own.

```svg
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <g stroke="#fff" stroke-width="7" fill="none" stroke-linecap="round">
    <circle cx="50" cy="50" r="40"/>
  </g>
</svg>
```

Keep strokes thick (6 or more). A block is often only a few dozen pixels across
on screen.

Expedition's 24 symbols are made by a script,
`looks/expedition/tools/make_symbols.py`. Each drawing is a short function, and
the pen adds a slow, slight wander to each stroke so the lines look drawn by
hand. To change one, edit its function and run the script again. It's also a
good way to make a whole set that matches.

## 5. Shaders

Shaders decide how things are drawn, not just their colour. A look can replace
any of these with a file of the same name in `shaders/`:

| File | Draws |
| --- | --- |
| `box.vert`, `box.frag` | every block: files, folder platforms, drives' islands, the computer |
| `grid.vert`, `grid.frag` | the ground |
| `line.frag` | the roads, and the beams up to network places |
| `road.frag` | the roads as strips on the ground instead of lines (optional; see 7) |
| `glow.frag` | the copy and move arc, pins |
| `ray.vert`, `ray.frag` | the rays round a file that's about to be saved |

Start from Solar's (in `~/.local/share/doc/atlas/solar/shaders/`). Each file
begins with `#version 330 core`. Before compiling it, Atlas puts the look's colours in front of
it as constants, so a shader can use any colour by name:

```glsl
const vec3 L_BACKGROUND = vec3(0.90, 0.84, 0.70);
const vec3 L_ROAD = vec3(0.66, 0.15, 0.11);
// ... every colour from look.ini, its key in capitals: L_FOLDER, L_TEXT, L_ACCENT ...
const float L_SINK = ...;     // [look] sink, or 0 (see "Folders in the ground")
const int L_PREVIEWS = ...;   // in box.frag: tile layers below this are pictures, from it up symbols
```

Line numbers in error messages are still your file's own.

What each fragment shader gets:

- **box.frag**:
  - `wpos`: the point in the world.
  - `lpos`: where it is on the box, 0 to 1 each way.
  - `vn`: the face's direction.
  - `sz`: the box's size.
  - `col`: the box's colour. `col.a` says what the box is: 255 a file, 128 a folder's platform, 254/127 those chosen, 253 a file about to be saved, 252 a drive not mounted, 251 a drive's island, 250 a gauge's empty part.
  - `id`, `hover`, `focus`: which box this is, which one the mouse is over, and which one is in focus.
  - `layer`: its tile in `tiles` (a picture, or the symbol), −1 for none.
  - `t`: time in seconds.
  - `fog(wpos)`: how far into the distance, 0 to 1.
- **grid.frag**: `wpos`, `fog()`.
- **line.frag**: `wpos`, `col` (the road's colour, or a beam's), `fog()`.
- **glow.frag**: `a` (−1 to 1 across the line), `col`, `alpha`.
- **ray.frag**: `uv`: `uv.x` runs 0 to 4 round the square, one unit per side;
  `uv.y` runs from 0 at the ground to 1 at the top. `t`.

How Expedition does its main effects:

- **Paper** (`grid.frag`): two layers of value noise, one stretched along x for
  fibres and one large for blotches of age. On top, a faint rule every 4 units,
  a firmer one every 20, and now and then a ring where a mug was put down.
- **Ink sketching** (`box.frag`): the distance to the nearest edge of the face,
  pushed in and out a little along the edge so the line wavers. Faces are paper
  tinted slightly by the file's ink. Faces turned away from the light get
  diagonal hatching.
- **Red-pencil roads** (`line.frag`): the line is cut into dashes with
  `fract()` on the position and `discard`.

### Glow or ink

On a dark look, lines of light add to what's under them. On paper they'd
disappear, so a look can say:

```ini
[look]
lines = ink
```

Then `glow.frag` and `ray.frag` give a colour that the picture under them is
*multiplied* by. White leaves the picture as it is; the ink's colour darkens it.
Solar has `lines = glow`.

## 6. Buildings

A look can stand each kind of file as a building of its own instead of a block.
Name a model for a kind in `[shapes]`:

```ini
[shapes]
image = pyramid
document = temple
```

Each name is a model in the look's folder, `meshes/<name>.obj`. The kinds are the
ones in `[files]`, except `folder`: folders stay platforms. A kind left out
stays a block.

The model is a plain `.obj` file, with `v` for corners, `vt` for texture
coordinates and `f` for faces of any number of sides. It stands where a block
would:

- x and z from −0.5 to 0.5, y from 0 up.
- y = 1 is the file's height. A model may rise above it: Expedition's pyramid
  reaches 1.55.
- Faces go anticlockwise, seen from outside.

Atlas stretches the model to each file's size. A click picks the building
exactly as drawn.

**The symbol** goes on whichever face has texture coordinates. On that face, 0
to 1 is the symbol's square, with v = 0 at its top. Parts of the face outside 0
to 1 get no symbol.

What the shaders get for a building:

- `box.vert`: two more inputs, `location=7` (vec2, the symbol coordinates; −1
  on faces without them) and `location=8` (float, how far a point is in from
  its face's outline: 0 on the outline, 1 in the middle).
- `box.frag`: `uniform int mesh` (0 for a block, more for a building). With
  `fwidth()`, the outline distance gives ink lines of an even width.
- Expedition's `box.vert` passes both inputs on, and its `box.frag` has a
  `building()` path that inks the outlines and hatches the shaded sides.

Expedition's seven buildings are made by `looks/expedition/tools/make_buildings.py`,
from boxes, sloping blocks, pyramids, roofs and columns:

| Kind of file | Building |
| --- | --- |
| image | a pyramid |
| video | a stepped pyramid, with a shrine on top |
| audio | an obelisk on its plinth |
| document | a temple: columns, a pitched roof, its symbol on the front steps |
| code | a ziggurat |
| archive | a mastaba (a tomb) |
| program | a pylon gateway |

### Smooth and detailed: Burrows

Burrows' buildings are made by `looks/burrows/tools/make_buildings.py`. Three
things it uses that Expedition doesn't:

- **Smooth surfaces.** A model may give `vn` normals, with faces written
  `v/t/n` or `v//n`. Where every corner of a face has one, the face is shaded
  smoothly between them: the burrows' grassy domes, the cottage's thatch and the
  windmill's tower are round, not faceted. Faces without them stay flat.
- **Standing up.** `[look] building_height = 0.85` keeps each building at least
  that many times its width tall, whatever height the layout gives the file
  (City keeps blocks low, so its names stay readable). Without it the layout's
  height is used.
- **Materials.** A building has more than one material: thatch, plaster, stone,
  turf, glass, a sail. Burrows says which in the texture coordinates of faces
  that carry no symbol: u = −(100.05 + material + 0.9·a), v = b, where a and b
  (0 to 1) say where on the part the point is, and v gets 10 added on smooth
  faces, which are drawn without an outline. Its `box.frag` reads them back and
  paints each material; its `box.vert` turns the windmill's sails, flutters the
  pennant and swings the villagers' legs (`uniform float t`). Atlas draws only
  while something changes, so they move while you're moving about.

| Kind of file | Building |
| --- | --- |
| document | a burrow in a grassy hill, its round door the file's colour |
| image | a whitewashed cottage under a deep thatch |
| archive | a barn |
| program | a windmill |
| code | a glasshouse |
| audio | a village hall with a bell turret |
| video | a striped show tent |
| other | a garden shed |

Copies come in baskets, moves in a chest between two villagers, downloads by
a running post-boy (`[carriers]`).

### The sky

A look may have a `shaders/sky.frag` of its own (Solar has none). Atlas draws
it first, over the whole window, behind everything: it gets `in vec3 ray`
(the way out from the eye through that point; normalise it), `uniform vec3
eye` and `uniform vec2 fogd` (where the fog starts, and over how far, as the
other shaders have it), and writes `out vec4 o`. What it paints is out at
the far plane: it turns as the view turns but never comes nearer. Burrows'
paints a summer sky with soft clouds, three ranges of mountains round the
horizon (a pale far range, a snow-capped high range, green-blue foothills,
mist at their feet), and below the horizon the meadow on out into the haze,
since the ground itself ends at the far plane.

### Scenery

A look can scatter models over the open ground: trees, hills, rocks, ponds,
sheep. Name each in `[scenery]`, with how many to put per 1000 square units of
ground, the smallest and largest width, and where:

```ini
[scenery]
hill = 1.6, 7, 16, anywhere
oak = 13, 2.4, 3.8, groves
sheep = 5, 0.7, 0.85, open
```

Each is `meshes/scenery/<name>.obj`, made like a building (x and z from −0.5
to 0.5, y from 0 up; with `vn` normals for smooth ones), and stretched evenly
to its width. `groves` puts them together in woods with clearings between;
`open` puts them in those clearings; `anywhere` scatters them evenly. Atlas
places them round what's laid out, on a grid fixed to the world, so they stay
put as folders open and close, and never on a folder, a file, a road or each
other; the biggest go down first. They can't be clicked, and the desktop
doesn't have them.

**Bridges.** `[look] bridge = bridge` names a model in `meshes/scenery/`
that Atlas stands wherever one road crosses another, each running on past the
other (not where one ends on the other): its length (z) along one road, the
other passing under it along x. A road is the pieces of one link in the
folder tree, as the layout says (`road_of`), followed end to end; Atlas works
the crossings out afresh from the roads each time the scene is built. In
Village, a bridge carries each ring lane over the lane coming in through it. Burrows' is a humpbacked bridge of dressed stone, its lane over an
arch, parapets either side.

In the shaders they (and bridges) are boxes with `col.a` = 246; their `col.rgb` is random, a
seed for making each one a little different. Burrows' `box.frag` paints its
hills with the same meadow as `grid.frag`, so they rise out of the ground with
no seam, and its `box.vert` stirs the trees' leaves.

## 7. Roads on the ground

Solar's roads are lines. A look with `shaders/road.frag` draws each road as a
strip on the ground instead, so the shader can paint anything along it. Set the
strip's width in `look.ini`:

```ini
[look]
road_width = 0.9
```

`road.frag` gets two inputs:

- `along`: how far along the road, in the world's units. It carries on round
  corners and bends, so a pattern does too.
- `across`: how far from the road's middle, from −width/2 to width/2.

It also gets `col` (the road colour), `t` (the time in seconds), `wpos` and
`fog()`. Discard whatever isn't road. The beams up to network places stay
lines.

Expedition's roads are footprints. A walker's line wanders a little from side
to side (two sine waves), and each step is placed off that line to the left
or right, turned the way the walker is going. Each print is two ellipses, a
sole and a heel.

### Copies and moves on foot

While a copy or a move is under way, Solar sends glowing blocks along the
roads from one folder to the other. A look can have them carried instead,
by models that walk:

```ini
[carriers]
copy = porter
move = bearers
download = runner
```

Each name is a model in `meshes/carriers/<name>.obj`, made like the
buildings (see "Buildings"), but with no symbol. It faces +z, the way it
walks, and stands from y = 0 up to 1. Atlas sizes it a little bigger than the
blocks were.

It comes to `box.frag` (and `box.vert`) as a block with `col.a` at 247 (out
of 255), so `col` isn't a colour:
- `col.r` is the way it faces: a turn from +z towards +x, 0 to 1 for a whole turn.
- `col.g` is where it is in its stride, 0 to 1.
- `col.b` is how hard it goes: 0 walking, 1 running (downloads).

Turn it in `box.vert`, and swing what's below its hips there.

With carriers, the route is drawn by `road.frag` too, as a strip like a
road's. Two more uniforms say how much of it to draw:
- `span.x` to `span.y`: the walked part. Discard the rest.
- `span.z`: how far the copy has actually got.
- `col2`: the look's `arc_target` colour, if you want it. `col` is its `arc`.

For ordinary roads, the span covers everything. A look with no carriers
keeps the glowing route.

A download's carriers don't follow the roads. They cross the ground from the
map's edge, the way Solar's blocks fly in, straight to the folder the file is
being saved in.

Expedition's porters carry copies, a crate on the head. Moves go two bearers
to a crate, slung from a pole on their shoulders. Their legs swing from the
hip, the bearers out of step, and they leave fresh red prints. The prints
are solid as far as the copy has got and faint beyond. Downloads come by
runner, a satchel on the back and a parcel under the arm, leaning into a
longer stride.

## 8. Folders in the ground

A look can sink every folder into the ground, in a pit of its own:

```ini
[look]
sink = 0.6
```

The folder's floor and everything standing on it go down by that much (up to
5). Atlas cuts an opening in the ground over each folder and draws the pit's
four walls. Labels, picking, the copy arcs and the save rays all follow the
folders down. The desktop isn't sunk.

The walls come to `box.frag` like any block, from the inside, with `col.a` at
249 (out of 255). `lpos.y` runs from the pit's bottom (0) to its rim (1), and
`vn` points out of the pit, so turn it round for the light. `L_SINK` tells the
shader the depth, or 0 when the look doesn't sink.

Expedition's folders are excavation sites. The walls are bands of soil,
darker going down, with a few stones and pencil strokes on the shaded side.
The floors are earth, pegged out in squares with red string.

### The network underground

Network places float up in the sky in Solar. A look can put them underground
instead:

```ini
[look]
network = underground
```

Each network place then stands on a rock in a dig of its own: three terraces
of earth step down to the rock, and the rock is as wide as everything on it.
A shaft behind the computer's desk goes down, and the connection comes out
through a tunnel's mouth in the dig's inmost wall, on the side facing the
shaft. The beams become ropes, from the computer down the shaft and out of
the tunnel to the place's road, dashed and faded when the place is offline
as before. Labels, picking, flying there and the copy arcs follow.

The terraces and the shaft come to `box.frag` as blocks seen from inside,
with `col.a` at 248 (out of 255). `col.r` says what each is: 0 a terrace,
1/255 the shaft, and 2/255 to 5/255 the inmost terrace with the tunnel's mouth in
its wall at −x, +x, −z or +z. `col.g` says where along that wall the mouth
is (0 to 1). A wall's floor faces down in `vn`. The rock is the place's
island (251), reaching down to the dig's floor.

Expedition draws the terraces as soil, the shaft boarded with timber, a dark
arched tunnel mouth, and the rock's sides as stone.

## 9. Pictures

In box.frag, a tile below `L_PREVIEWS` is a picture's thumbnail. Solar shows it
as it is. Expedition turns it into a sepia print:

```glsl
float g = dot(pic, vec3(0.3, 0.59, 0.11));
c = mix(vec3(0.20, 0.14, 0.08), vec3(0.95, 0.88, 0.72), g);
```

## 10. When something's wrong

Run Atlas from a terminal to see what it says (a single process, not the desktop):

```
ATLAS_LOOK=moonlight atlas
```

- A shader that doesn't compile is reported with its file and line, and Solar's
  shader is used for that file alone. The rest of your look still applies.
- A colour that can't be read is reported with its group and key, and Solar's
  colour is used for that line.
- A look that can't be found is reported, and Solar is used.
- A model that can't be read is reported with its line, and that kind stays a
  block.
- A `road.frag` that doesn't compile is reported, and the roads are lines.

## 11. Share it

Zip the folder. Whoever unzips it into `~/.local/share/atlas/looks/` will find
it under **Look…**. Put the licence of anything you didn't make (fonts,
especially) in the folder.

If you change Expedition itself, copy it under another name first. `make install`
replaces `~/.local/share/atlas/looks/expedition` with Atlas's own every time.
