# Filescape

Fly over your folders in 3D. Folders are platforms, files are blocks standing on
them (wider = bigger, colour = kind of file), and the folder tree runs away from
you across a neon grid. Blocks stay low so their names stay readable, and size is
shown on a curve, not to scale: every 1000× more data adds about one block width,
so a huge file doesn't swallow its neighbours.

Opening a folder never pushes the others aside: its subfolders appear in a row
behind everything already laid out, at the end of a road running straight back
from it. The last folder you opened is always the furthest back. Inspired by the 3D file browsers of the 1990s (SGI's FSN,
fsv); new code, original look.

```bash
make && make install        # menu entry "Filescape", program in ~/.local/bin
filescape [FOLDER]          # default: your home folder
```

| Mouse / key | Does |
| --- | --- |
| Double-click a folder | open it (its row appears at the back) or close it again |
| Double-click a file | open it in its usual app |
| Hold and drag a file or folder | move it into the folder you drop it on (dropping on a file means that file's folder) |
| Ctrl+Z | undo the last move |
| Drag empty ground | slide around |
| Right-drag | turn around |
| Wheel, + / − | zoom |
| Right-click | menu: Go to its location, Open, Show in file manager, Copy path |
| / or Ctrl+F | search names; every match gathers on one pink base in front of the tree |
| Tab | back to the search results |
| Esc | cancel a move, close the search box or menu, then clear the search |
| Enter | open what's under the pointer in its usual app |
| Arrows / WASD | move |
| Backspace | up one folder |
| C | close / open a folder |
| E | open every folder inside this one |
| H | show hidden files (dimmed) |
| F | see everything |
| Home | back to the top folder |
| Q | quit |

Moving is a real move on disk. It won't overwrite anything with the same name,
won't put a folder inside itself, won't move between drives (that would be a
copy and a delete), and waits until the scan has finished.

Colours: pink pictures, amber video, green audio, cyan documents, mint code,
lilac archives, orange programs, white everything else.

## Why it is light

- **Scans in the background.** The top folder shows at once; the landscape grows
  as folders are read. It stays on one drive (no /proc, no network mounts).
- **One draw call.** Every block is an instance of the same cube, uploaded to the
  graphics card once per layout change and drawn in a single call; edges glow in
  the shader, not as extra geometry.
- **Draws only when something changes.** Sitting still costs nothing.
- **Compact tree.** One flat array of small records, names in one block of memory,
  nothing copied as it grows.
- **Picking on the graphics card**: what's under the mouse is read back from one pixel.

## Measured against fsv (2026-12-12, /usr: 560,853 entries, warm disk cache)

| | fsv (tree view) | Filescape |
| --- | --- | --- |
| Scan until usable | 20.8 s (nothing shown until done) | 2.8 s (top folder shown at once) |
| CPU time for the scan | 16.0 s | 2.0 s |
| Memory, empty folder (driver, fonts, toolkit) | 97 MB | 98 MB |
| Memory after scanning /usr | 218 MB (peak 286 MB) | 159 MB (peak 159 MB) |
| …of which for the files themselves | 121 MB (peak 189 MB) | 61 MB |
| CPU sitting still | 0.0 % | 0.0 % |
| CPU while dragging to turn | 6.3 % (1920×1052 window) | 3.7 % (1280×800 window) |

fsv built from github.com/mcuelenaere/fsv with GtkGLArea 2.1.0 built locally (Mint
no longer ships it). The windows were different sizes, so the dragging numbers are
not like for like. GPU use was not measured.

Needs: SDL2, libepoxy, FreeType, Fontconfig, OpenGL 3.3.
