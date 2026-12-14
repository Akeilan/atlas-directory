# Making a layout for Atlas

A layout decides where everything stands: each folder's platform, each file's
block, the roads between them, the drives' islands, the network up in the sky.
It doesn't decide how anything looks; that's a [look](making-a-look.md).

Atlas comes with:

- **City** (`src/layout.c`, about 1,300 lines): folders as platforms along
  roads, the drives on islands round the computer, roads that never cross. It's
  built into Atlas, and every layout falls back to it.
- **Terraces** (`examples/layouts/terraces.c`, about 300 lines): each folder's
  subfolders in a terrace behind it. It's the worked example in this guide,
  small on purpose: everything a layout must do, nothing more.
- **Radial** (`examples/layouts/radial.c`, about 530 lines): a test layout.
  The computer stands in the middle, the drives and network places on a ring
  round it. Each one's folders stand on the rings beyond, each folder in a
  wedge of the circle as wide as what's open under it needs, so roads never
  cross. Folders are arcs of their rings and files face the middle. The
  network's places stand on raised plateaus. Copies follow its roads. It's
  built the way Terraces is: `make layouts/radial.so`.
- **Village** (`examples/layouts/village.c`, about 720 lines): made for the
  Burrows look. Each folder is a village green with its files standing on it,
  room round each, turned to face the lane in from its parent. Its subfolders' greens stand round it, each in a wedge of
  its own as far out as what's open under it needs, and lanes wind out to them,
  so no two lanes cross and every folder's family stays together. Round a
  folder with many subfolders they stand in rings, the small ones nearest, a
  lane round each ring. The places stand round the computer, a round town
  square (one box bent all the way round), the same way, each drive's on a
  common edged with wildflowers, the network's on hills. Copies
  follow the lanes. `make layouts/village.so`.

Radial and Village are installed by `make install`, with the looks.

A layout is a program. It runs inside Atlas, with Atlas's access to your files,
so install only layouts you trust: your own, or ones whose source you've read.

## 1. Build and try Terraces

```
cd ~/src/atlas
make layouts/terraces.so
mkdir -p ~/.local/lib/atlas/layouts
cp layouts/terraces.so ~/.local/lib/atlas/layouts/
```

Right-click the ground in Atlas, choose **Layout…**, and pick Terraces.
Everything is laid out again at once, and the choice stays for next time. Pick
City to go back. (Layouts are for Atlas's windows. The desktop keeps its grid of
icons whatever the layout.)

To try a layout without choosing it: `ATLAS_LAYOUT=terraces atlas`, or give a
path, `ATLAS_LAYOUT=$PWD/layouts/terraces.so atlas`.

Atlas looks for layouts in `~/.local/lib/atlas/layouts/`, then
`/usr/local/lib/atlas/layouts/`, then `/usr/lib/atlas/layouts/`. The file's name
is the layout's id.

## 2. The shape of a layout

A layout is a shared library that exports one function:

```c
#include "atlas_layout.h"

static const AtlasHost *H;

static const AtlasLayout TERRACES = {
    ATLAS_LAYOUT_VERSION, "terraces", "Terraces",
    "Each folder's subfolders in a terrace behind it (an example layout)",
    terraces_build, terraces_search, terraces_files, NULL,   /* NULL: no way of its own (section 6) */
};

const AtlasLayout *atlas_layout_v1(const AtlasHost *host)
{
    if (host->version != ATLAS_LAYOUT_VERSION || host->node_size != sizeof(Node) /* ... */)
        return NULL;          /* built for another Atlas */
    H = host;
    return &TERRACES;
}
```

- **What Atlas gives the layout** is `AtlasHost`:
  - Each node's name and type: `H->name`, `H->type`, `H->same_type`.
  - The look's colours: `H->colour(LK_ROAD)`, and `H->kind_colour(node, rgb)` for a file's or folder's own colour.
  - Where a folder was dragged to last time: `H->spot_get`, and `H->spots_moved` to say one moved.
- **What the layout gives back** is `AtlasLayout`:
  - Its id, name and a line about it. The name is what the Layout… menu shows.
  - Three functions, described below.

The checks in `atlas_layout_v1` matter. If Atlas's structures change, the
version goes up, and a layout built for the old one returns `NULL`. Atlas then
says why and uses City, instead of crashing.

Build it as a library, with only the C library and maths:

```
cc -O2 -Wall -fPIC -shared -fvisibility=hidden -Isrc -o mine.so mine.c -lm
```

`-fvisibility=hidden` keeps everything but `atlas_layout_v1` private. That's why
Terraces marks it `__attribute__((visibility("default")))`.

## 3. build: everything, for the tree as it is

```c
void build(Tree *t, Scene *s, int show_hidden, Island *isl, int nisl);
```

Atlas calls it whenever anything changes: a folder opened or closed, a file
added, a drive plugged in, the window first drawn. It must lay out the whole
picture from scratch.

### What it reads

`t->n[]` holds every file and folder Atlas knows of. Node 0 is the folder Atlas
was opened on. Walk a folder's contents like this:

```c
for (uint32_t c = t->n[dir].first; c != NONE; c = t->n[c].next) ...
```

The tree keeps them sorted by name. The fields a layout reads:

- `kind`: `K_DIR` for a folder, anything else is a file.
- `size`: a file's size, or everything in a folder.
- `mtime`, `cat` (which kind of file, for its colour).
- `hidden`: show it only if `show_hidden`.
- `collapsed`: a closed folder. Don't lay out what's under it.
- `ghost`: a file being saved, not on disk yet.
- `net`: on the network. It goes up in the sky, and `node_y(n)` gives the height.
- `order`: how the user asked a platform's files to be arranged. Terraces
  ignores this; City honours it.

### What it fills in

For every node that's drawn:

- `x`, `z`: the middle of its foot on the ground.
- `w`, `d`: its size across and front to back.
- `h`: its height. For a folder, its platform's height, `PLATFORM_H`.
- `arm`: which of the scene's arms it stands in. Use 0 if you use one arm (see below).

For folders, also:

- `span`: how wide it is with everything open under it. Atlas reads this to fly
  the camera to a folder.
- `area`, `ox`, `oz` (can be 0).

Coordinates: x across, z towards you (the front of the picture is +z), y up.
Units are about a metre: a small file is half a unit, a platform's floor 0.35
high.

And in the **Scene**:

| Field | What it is |
| --- | --- |
| `boxes` | everything drawn: a `Box` each, `x, y, z` its bottom middle, `w, h, d`, a colour, `a`, and `id` (the node, or one of the special ids below) |
| `lines` | the roads: pairs of points |
| `road_of` | optional: by road piece, the link in the tree it's part of: `{a, b}`, a folder and its child (a ring lane round a folder, out to its children: that folder twice; `NONE`: the computer). With it Atlas can follow each road along its pieces, and a look with a bridge puts one wherever two roads cross, each running on past the other. Atlas sets `nroad_of` to 0 before each build; give every piece one, or none |
| `beams`, `dbeams` | lines up to places on the network: pairs of points (`dbeams` for ones that are offline) |
| `dirs` | the folders on screen: Atlas writes their names |
| `groups` | files arranged by type: one label per group (can stay empty) |
| `minx, maxx, minz, maxz` | the extent of it all: Atlas fits the view to it |
| `arm[4]` | the frames things stand in |
| `hubx, hubz` | where the computer is: copy and move arcs start there |
| `net_y` | how high the network's places stand. Atlas sets it to `SKY_Y` (up in the sky) before each build; a layout can bring them lower. A look that puts the network underground only does so from the sky |

A box's `a` says what it is. The look's shaders draw each kind differently:

- 255: a file.
- 128: a folder's platform.
- 252: a drive that isn't mounted.
- 251: a drive's island.
- 250: a gauge's empty part.

A box can also be turned and bent:

- `yaw`: turned this far, in radians, from facing +z towards +x.
- `bend`: bent round a circle, 1 / its radius. The circle's middle is on the
  box's +z side: its `w` runs along the circle and its `d` across it. Radial's
  folders are boxes bent round their rings.

Both are 0 for a box square to the world, as all of City's and Terraces' are.
The look's shaders turn and bend them, and so does picking.

The scene's arrays belong to Atlas and are kept between calls. Set the counts to
0 at the start, and grow the arrays with `realloc` as Terraces does in `grow()`.

**Everything must agree.** Atlas reads the nodes' positions to put labels on
them, to pick what's under the mouse, to aim the camera and to draw the copy
arc. If a box is drawn in one place and its node says another, clicks will miss.
`make test` checks this for Terraces: every box of a node must stand where that
node says.

### Arms

City puts the drives in a plus round the computer. Each arm of the plus is laid
out as if it grew straight ahead, then turned. `Arm` holds each one's frame:

```
world x = ox + x * rx - z * fx
world z = oz + x * rz - z * fz
```

plus `yaw`, the way the camera turns to face it. A layout with one direction
only, like Terraces, uses arm 0 as it is, and leaves the others unused:

```c
s->arm[0] = (Arm){.fx = 0, .fz = -1, .rx = 1, .rz = 0, .yaw = 0, .used = 1};
```

### Islands: the drives and the network

`isl[0..nisl]` are the places Atlas shows. `isl[0]` is the start folder's.
The others are each a drive or a network place:

- `nparts` bases, one per partition.
- `root[p]`: its folder, or `NONE` if it isn't mounted.
- `full[p]`: how full, 0 to 1, or less than 0 for no gauge.
- `eject`: which base has the eject button.
- `sky`: on the network.
- `offline`: a network place that didn't answer.

The layout fills in the "out" part:

- `base_x`, `base_w`, `base_d`: where each base stands.
- `base_z`: how far forward or back each base stands. Atlas sets it to 0
  before each build, so a layout whose bases stand on z = 0, as City's and
  Terraces' do, can leave it.
- `x0`, `x1`, `z0`, `z1`: the island's ground.
- `arm`.
- `road_z`.
- `sky_bx`, `sky_dz`.
- `part_x[p]`: where each base stood, kept between builds.

Atlas puts the drive's name at the island's front edge and draws the copy arc
along `road_z`.

Boxes with special ids are what you click on a drive. Make them with
`DRV_ID(island, part, what)`:

| `what` | It's |
| --- | --- |
| `DW_BASE` | a partition that isn't mounted: clicking it mounts it |
| `DW_GAUGE` | how full it is |
| `DW_EJECT` | the eject button |
| `DW_LOCK`, `DW_RO` | locked, read only |
| `DW_SLAB` (with part `SLAB_PART`) | the island's ground |

Terraces' `dress_island()` draws all of these and fills in the island. Copy it.

Two more special ids: `HUB_ID` for the computer's boxes, and `SEARCH_BASE` for
the search results' base.

## 4. search: the results, on a base of their own

```c
void search(Tree *t, Scene *s, const uint32_t *ids, uint32_t n, Spot *spots, Spot *base);
```

When the user searches, Atlas calls `build`, then `search` with the matches.
Add a base and a box for each match to the scene. Fill in `spots[k]`, where each
match stands, and `base`. Terraces puts the results in a square to the left of
everything.

## 5. files: a folder's files in the order they stand

```c
uint32_t *files(const Tree *t, uint32_t dir, int show_hidden, uint32_t *n);
```

Atlas lists a folder's files in this order in the panel on the right. Return the visible files of `dir` in the order the layout puts
them. The array can be the layout's own; it only has to stay valid until the
next call.

## 6. way: the roads copies take (optional)

```c
int way(const Tree *t, const Scene *s, const Island *isl, int nisl,
        uint32_t from, uint32_t to, float *xyz, int max);
```

While a copy or a move is under way, Atlas draws it travelling by road. Without
`way` (it's the last field of `AtlasLayout`, and can be `NULL`), Atlas works the
route out City's way, which won't match another layout's roads.

With it, Atlas asks the layout for two kinds of stretch:

- From folder `from` out to folder `to` somewhere inside it.
- From the computer (`from` is `NONE`) to a place's top folder.

Write the points along your roads into `xyz` (x, y, z each, `from` first, `to`
last, at most `max`) and return how many, or 0 to leave it to Atlas. `y` is the
height of the ground there: Atlas stands what travels on it. See `radial_way`
in Radial.

## 7. Test it

Add your layout to `make test` the way Terraces is in `tests/test_layout.c`:
load it with `layout_use()`, build the test tree, and check what you care about.
The check that every box agrees with its node is a good one to keep.

Then try it on a real folder, with drives plugged in, a network place
connected, a search, and folders opened and closed. Run Atlas from a terminal:
if the layout can't be loaded, Atlas says why there, and uses City.

## 8. What Terraces leaves out

These are the places to go further, and City shows how:

- **`order`**: arranging a platform by name, newest first, or by type, with a
  label over each type's group (`groups`). See `city_files` and `pack_files`.
- **Dragging folders**: when the user drags a folder, Atlas remembers its spot
  (relative to its parent's `ox, oz`) for that layout. Ask `H->spot_get(id,
  &ox, &oz)` and honour it. Set `has_spot` when you do.
- **Roads that don't cross** and folders that never push their neighbours
  aside when one opens: `place_children` in City.
- **Four arms** round the computer, and the network's islands floating clear of
  everything: `turn_arm` and `place_sky`.

Each layout keeps its own record of where folders were dragged
(City's in `~/.local/state/atlas/places`, another's in `places-<id>` beside it),
so trying yours never disturbs City's.
