# Atlas

Fly over your folders in 3D. Folders are platforms, files are blocks standing on
them (wider = bigger, colour = kind of file), and the folder tree runs away from
you across a neon grid. Blocks stay low so their names stay readable, and size is
shown on a curve, not to scale: every 1000× more data adds about one block width,
so a huge file doesn't swallow its neighbours.

Opening a folder puts its subfolders behind it, along a road running straight
back from it, so every folder's family stays together. The road reads like
addresses: going down it, the names come in order, and where a street branches
off, the street is walked to its end before the road goes on (on each street the
nearest one first; where two leave together, the left one first; the last may
sit at the end of the road, a cul-de-sac). How long the streets run is planned
for the smallest, squarest footprint for the least road; nothing is resized.
Where folders stand is remembered (in ~/.local/state/atlas/places), so the
map is the same each time it opens; a folder's subfolders are only planned
again when they no longer read in order or no longer fit, such as when a new
folder appears among them or one grows. Inspired by the 3D file browsers of the 1990s (SGI's FSN,
fsv); new code, original look.

## Install

On Linux Mint, Ubuntu or Debian, paste this into a terminal (it asks for your
password once, for the packages; Atlas itself goes in your own account only):

```bash
sudo apt install -y git build-essential pkg-config libsdl2-dev libepoxy-dev libfreetype-dev libfontconfig-dev libgdk-pixbuf-2.0-dev libglib2.0-dev libcairo2-dev libx11-dev libxfixes-dev libxrender-dev libudev-dev libjson-glib-dev librsvg2-dev && git clone https://github.com/Akeilan/atlas-directory.git ~/atlas && cd ~/atlas && make && make install
```

Then start **Atlas** from the menu, or type `atlas`. It comes with the Solar,
Expedition and Burrows looks and the City, Radial and Village layouts
(right-click the ground: **Look…**, **Layout…**). Burrows, a cosy village of
cottages, burrows and windmills, goes best with Village. To update it later:

```bash
cd ~/atlas && git pull && make && make install
```

If you like, make it what opens folders and the Trash (undo: see "As your file
manager" below):

```bash
xdg-mime default atlas.desktop inode/directory && xdg-mime default atlas-trash.desktop x-scheme-handler/trash
```

and, on Cinnamon, let it draw the desktop's icons in place of Nemo
(`make uninstall-desktop` undoes it):

```bash
cd ~/atlas && make install-desktop
```

## Building it yourself

```bash
make && make install        # menu entry "Atlas", program in ~/.local/bin
atlas [FOLDER]          # default: your home folder
```

For the whole system there's a package: `make deb` builds
`build/atlas-directory_*.deb` (Atlas in `/usr`, its looks and layouts, Show in
folder started on a program's first ask, the Save dialog portal, and in the
Orrery session the desktop's icons). `man atlas` lists its options.

Linux only (made on Linux Mint with Cinnamon, X11). To build it needs a C
compiler, `make`, `pkg-config` and the development files for SDL2, OpenGL 3.3
(libepoxy), FreeType, Fontconfig, GdkPixbuf, GLib/GIO, Cairo, librsvg, Xlib (with
Xfixes and Xrender), libudev and JSON-GLib. On Debian, Ubuntu or Mint:

```bash
sudo apt install build-essential pkg-config libsdl2-dev libepoxy-dev libfreetype-dev \
  libfontconfig-dev libgdk-pixbuf-2.0-dev libglib2.0-dev libcairo2-dev libx11-dev \
  libxfixes-dev libxrender-dev libudev-dev libjson-glib-dev librsvg2-dev
```

Drives are found with `lsblk` and mounted through UDisks; network places go
through GVfs (`gio`), as in Cinnamon's own file manager.

| Mouse / key | Does |
| --- | --- |
| Click | show its details in the pane on the right (size, dates, owner, access, where a link points); empty ground clears them |
| Double-click a folder | open it (its row appears at the back) or close it again |
| Double-click a file | open it in its usual app |
| Ctrl+click | select / unselect, as many as you like (they glow pink); a block you just clicked plainly comes along. A click on empty ground clears |
| Ctrl+Shift+click a file | select every file of the same type in that folder (not in its subfolders) |
| Ctrl+drag, Ctrl+right-click | add this one too, then move them all / open the menu for them all |
| Hold and drag a file or folder | move it (or everything selected) into the folder you drop it on |
| Ctrl+C / Ctrl+X, then Ctrl+V | copy / cut, then paste into the folder under the pointer (or the one you're at); shared with Nemo and other programs. A closed folder opens so you see it arrive |
| Delete | move to the Trash (the same Trash Nemo uses); in the Trash or on the network: delete for good, after asking |
| F2 | rename |
| Ctrl+Shift+N | new folder |
| Ctrl+L | type a path to go to (Tab finishes names) |
| Ctrl+A | select everything in the folder you're at |
| Ctrl+Z | undo: moves, Trash, renames, new folders, copies (the copies go to the Trash) |
| Ctrl+Y or Ctrl+Shift+Z | redo: does again what Ctrl+Z took back (until something new is done) |
| Right-click | menu with all of the above, plus Copy to, Move to, Send to, Copy its path, Open in Terminal, Open in a new window and Scripts |
| Drag empty ground | slide around |
| Right-drag | turn around |
| Wheel, + / − | zoom (over the list: scroll it) |
| / or Ctrl+F | search names; every match gathers on one pink base to the left of your home drive's arm. Searches everywhere, or only inside the folder you clicked (or the folders Ctrl-selected), subfolders included |
| Tab | back to the search results |
| Shift+Tab | arrange the folder you clicked (or selected, or are at): by name, newest first, or grouped by type. Remembered (in `~/.local/state/atlas/arrangements`) |
| Esc | cancel, clear the selection, then clear the search |
| F9 | show / hide the list |
| F5 | re-read the folders on screen |
| Arrows / WASD | move |
| Backspace | up one folder |
| C | close / open a folder |
| E | open every folder inside this one |
| H | show or hide hidden files in the list on the right (also on its right-click menu). They never show on the map |
| F | see everything |
| Home | back to the top folder |
| Q | quit |

**The list** on the right shows what's in the folder you clicked, or the folder holding the file you clicked, with the file highlighted (with nothing clicked: the folder you're at; while searching: the results):
names, sizes, item counts. Click a row for its details (the list stays where it
is), double-click to go into a folder or open a file, drag a row onto a folder to
move it. Ctrl+click picks more than one, Shift+click every row from the last one
clicked to that one.

The list goes where the map doesn't. Right-click it for **Show hidden files**:
hidden files and folders (dimmed) appear in the list, and only there; going into
a hidden folder moves the list, never the map. And **..  up to the folder
above** is there at your home folder (and a drive's top) too: up from there the
list goes on into the rest of the system (`/home`, `/`, `/usr`…), read from the
disk and marked "not on the map", with the map left as it is. Coming back down
into your home folder or a drive, the list is on the map's folders again.

**Roofs:** pictures, video and music with album art wear a preview, made by the
system's own thumbnailers (sharing Nemo's cache in `~/.cache/thumbnails`) in the
background at low priority, up to 320 at once, nearest first. Every other file
wears a symbol for its type, with its extension. Clicking a file shows its preview
in the pane, including PDFs and the first lines of text files.

**Drives:** every drive is an island of its own, and they stand in a plus round
the computer at the middle, each joined to it by a road. The one holding your
home folder is straight ahead (Atlas opens at the computer, looking at it);
the next drive is on the right, the next on the left, the next behind, and any
more go beside those. Each arm grows outwards, away from the computer, and
stands just clear of the sides of the arms either side of it, so opening folders
on one arm only nudges its neighbours. Going to a folder on another arm turns
the view to look along it. Each partition is a base
on its drive's island, with its folders growing back from it, a gauge in front
showing how full it is (pink above 90%), and its marks on the front-right corner:
**eject** on removable drives (unmounts all of it, then it's safe to pull out),
a **lock** on encrypted ones (click it and type the password in the system's own
box; Atlas never sees it), a **crossed-out pencil** on read-only ones. A
partition that isn't mounted is a dashed outline: double-click it to mount it.
Islands appear and disappear by themselves as drives come and go; drives
sharing an arm only ever move outwards from each other, so opening folders never
sends them back and forth.

**Network places:** computers on the network float in the sky, well above the
roads and pushed out past the corners of the map, each with a beam straight down
to the computer at the hub, so they never get between you and the ground. Every
30 seconds Atlas knocks on each one's sharing port (445 for Windows sharing,
22 for SSH, 21 for FTP, or the port in its address; a second to answer,
nothing sent, nothing mounted): one that doesn't answer is drawn faded, its
beam dim and "offline" by its name. It can still be double-clicked, to try
anyway. They
turn up by themselves when the network announces them (Windows/Samba shares,
SSH, and the like); right-click the ground and choose **Connect to a server…**
for one that doesn't: type an address (`192.168.1.20`, `\\server\share`,
`sftp://me@host/path`, `ftp://host`) and press Enter. A phone or camera on USB
shows up there too. Double-click a dashed base to connect; when a password is
needed the box asks for it, and whether to remember it until you log out,
forever (in the system keyring) or not at all. Atlas never keeps it. A place
you typed in is kept for next time once connecting worked. Network folders are
read only when you open them, one folder at a time, so a slow server never holds
up the map. The eject mark disconnects. There's no Trash on the network, so
Delete there offers Delete for good, and says so before it does. Copies to or
from the network travel down the beam and along the roads. F shows the sky too.

**Nemo actions:** the actions Nemo offers on its right-click menu (the
`.nemo_action` files in `~/.local/share/nemo/actions` and
`/usr/share/nemo/actions`) are under **Actions…** in Atlas's menu, on the same
things Nemo would offer them on: by how many are selected, their extensions or
kinds, and the action's own conditions and needed programs. Right-click empty
ground for the ones meant for the folder itself. Ones switched off in Nemo's
settings stay off, and ones only for Nemo's desktop aren't shown.

**Scripts:** the runnable files in `~/.local/share/nemo/scripts` (the same
folder Nemo uses; folders in it are submenus) are under **Scripts…** in the
menu, on files or on empty ground. A script runs in the folder you're at, with
the chosen files' names as its arguments, and `NEMO_SCRIPT_SELECTED_FILE_PATHS`,
`NEMO_SCRIPT_SELECTED_URIS` and `NEMO_SCRIPT_CURRENT_URI` set as Nemo sets them,
so scripts written for Nemo work unchanged. **Open the scripts folder** at the
bottom opens it (making it if it isn't there).

**Copy to, Move to, Send to:** right-click files for **Copy to…** or **Move
to…**, then pick where: Home, Desktop, your pins, a drive, or **Type a
folder…** (the Ctrl+L box: Tab finishes a name). They go the way a paste goes,
in the background, and Ctrl+Z takes them back. **Send to…** offers **Email**
(a new message in your email program with the files attached, through
`xdg-email`; folders are left out, so compress them first) and each removable
drive that's plugged in and mounted (a copy onto it).

**Another window:** **Open in a new window** (a folder), **Show in a new
window** (a file: its folder, with it picked out) and **Open this folder in a
new window** (on empty ground) open another Atlas window there.

**Recent:** the **Recent** button beside Trash gathers the files opened
lately, newest first, in front of the map like search results (each with its
folder in the list; Esc or the button again puts them away). It's the
desktop's own list (`~/.local/share/recently-used.xbel`), the one Nemo and
other apps use, and files opened from Atlas (Open, Open with) go on it too.
Files that aren't on the map (somewhere outside it) are counted, not shown.

**Network:** the **Network** button beside Recent takes the network's places
off the map, and the map is laid out again without them; press it again to
bring them back. What's connected stays connected meanwhile. Atlas remembers
it for the next window (in `~/.config/atlas/network-shown`), and connecting
somewhere (or `atlas --network`) puts them back.

**Renaming several at once:** select them and press F2 (or right-click →
Rename them…). Type a name with **#** for a number and **\*** for each one's
own name: `Trip ##` gives Trip 01.jpg, Trip 02.jpg…, `* small` gives
IMG_4 small.jpg; the extension stays. Or type **old/new** to replace text in
every name (`IMG_/Beach-`). The box shows what they'll be called before you
press Enter. It's all or none (names can trade places), and Ctrl+Z puts every
name back.

**Links:** right-click → **Make link** puts a link beside it, "Link to X"
(several at once: Make links). Hold **Ctrl+Shift** while you drop something
on a folder to make a link there instead of moving it (named as it is, while
that's free). Links point to the full path. Opening a link to a folder flies
to that folder; the list says link, link to a folder, or broken link.
Ctrl+Z takes new links back.

**Properties:** the card on the right is the properties. Besides size, dates
(Modified, Created, Opened), owner and where it is, it shows **Opens with**
(the program its kind opens in) and **Free space** on its drive. Two rows can
be clicked: **Access** opens tick boxes for who may read, change and run it
(its owner, its group, everyone else; for a folder: see in, change and go
into), applied as you tick. A folder's has **Give everything inside the
same**: folders inside get the same, files get its read and change ones and
keep whether they could be run. **Opens with** opens the program list, with
its "Always use it for this kind" box. Right-click: **Who may use it…** too.

**Terminal:** right-click a folder for **Open in Terminal**, or the ground
for **Open a terminal here**: the terminal the desktop is set to use (the same
setting Nemo reads; gnome-terminal here) opens in that folder.

**Typing a path:** click the address at the top (or Ctrl+L, or right-click the
ground: Go to a path…) and it becomes a box you type in, holding where you are,
marked: type over it, or press End to add to it.
~ is your home folder, a path without a leading / starts where you are, and
Tab finishes a name as far as it's certain. Enter flies there: a folder opens,
a file is picked out with its details. A folder that isn't on the map (the
system's: `/usr`, `/etc`…) or a hidden one shows in the list on the right, the
map left as it is. An address such as
`sftp://me@host` or `\\server\share` connects, as Connect to a server does.

**New files:** right-click the ground (or a folder) for **New file here…**
(or **New file inside…**) and pick **Empty file** or one of the files in your
Templates folder (~/Templates): the new file is a copy of it, named after it.
Its name is marked while you name it, so typing replaces it and keeps the
extension; a template that can be run stays runnable. A new folder's name
works the same way. Ctrl+Z takes a new file back, unless it's been changed
since.

**Archives:** a zip, tar, 7z, rar, deb, rpm or iso file opens in place:
double-click it and it becomes a lilac crate, strapped over the top, standing
in the street like a folder, with what's in it laid out behind it (gvfs reads
it; nothing is unpacked). It's read-only: copy or drag things out of it to
extract just those, but nothing in it can be renamed, deleted or added to.
Double-click the crate to close it again. Right-click an archive for
**Extract here** (into a new folder named after it, beside it, so nothing
spills out loose; drawn as a copy on the roads) or **Extract to…** (copies
what's in it: point at a folder and press Ctrl+V). Right-click anything else
for **Compress…** and choose .zip (opens anywhere), .tar.xz (smallest) or .7z:
the archive appears beside it, named after it (or after their folder, for
several). It's made under a hidden name and only takes its real name once
it's whole. Files copied out of an archive get ordinary permissions, not the
read-only ones gvfs shows them with.

**Copying and moving:** copies, and moves to another drive, run in the
background. One that takes a while is drawn on the roads from the folder it
comes from to the folder it goes to (out to the computer and in again, between
drives): the first wire-frame block lights the way as it goes, more follow it,
and the last one wipes the light away behind it when it's done ("Transfer complete"). When what's copied is a folder with folders in
it, the blocks don't stop where they land: they carry on along the streets,
lighting them, to whichever of its folders is being filled right now, as deep as
the picture shows it. How far along it is sits halfway along the way;
right-click that for Pause / Continue and Cancel (Cancel leaves nothing
half-copied behind). A move to another drive copies each thing, then removes the
original once its copy is whole. When a name is already taken, a box at the top
asks: Replace (the old one goes to the Trash, so Ctrl+Z brings it back), Merge
for two folders, Skip, or Keep both, with "Same for the rest" for the remaining
clashes.

**The Trash:** a button in the top bar, with how many things are in it. Click
it and the list on the right shows everything in the Trash (yours, and each
drive's own): pointing at something says where it came from and when. Right-click
it to Put back (Ctrl+Z puts it back in the Trash) or Delete for good; Empty
clears the lot. Deleting for good always asks first. Drag things onto the button
to put them in the Trash. Esc, or the button again, brings the list back.

**The Landfill:** on the map, the Trash is a square lot of its own off to the
right, with no road to it, labelled Landfill: everything in it stands there in
rows, as on a folder (folders as crates), whatever the layout. The Trash button (and
`atlas --trash`, the dock's trash can) flies you over to it. Right-click the lot
to Empty the Trash.

**Pins:** right-click a folder and choose Pin location to mark it, so you can
find it again from anywhere on the map: in Solar a round spotlight shines down
on it from high above; Expedition and Burrows plant a red pennant in it. As many as
you like; Remove the pin takes one away, and they all go when the window closes.
A pinned folder can't be closed, and neither can a folder with a pinned one
showing inside it.

**Show in folder:** `make install-show-in-folder` makes Atlas answer when a
program asks the desktop to show a file in its folder (Firefox's "Show in
folder", among others): Atlas opens on that folder with the file picked out
and its details showing. A small service started as you log in holds the name
programs ask for (org.freedesktop.FileManager1) before Nemo's desktop does;
Nemo's waits behind it and answers again if it's removed
(`make uninstall-show-in-folder`). `atlas FILE...` does the same by hand.

**Downloads:** while Firefox downloads something (Firefox Glass or any Firefox
profile), blocks fall out of the sky onto the folder it's saving into, the way a
satellite comes down: level and high at first, then ever steeper. The first one
draws the trail, the last one wipes it; how far along it is sits beside the
folder, and "Download complete" says when it's in. (Firefox keeps the full size
of each download in its profile's downloads.json; Atlas only reads it.)

**Open with:** right-click a file (or several) and choose Open with… for the
programs that can open it, the usual one first. Type to find any other program
by name. Tick "Always use it for this kind" before choosing to make that program
the usual one for files of that kind (the same setting Nemo and the rest of the
desktop use).

**Other programs:** Ctrl+C / Ctrl+X here can be pasted in Nemo, on the desktop
or into a chat, and the other way round. Drag files out of the window onto
another program (a browser's upload box, a chat, Nemo), or drag them in from one:
they're copied into the folder under the pointer, or moved if Shift is held.

**Live updates:** the folders on screen are watched, so files that appear, change
or disappear (a download finishing, another program saving) show up by themselves.

Moving won't overwrite anything with the same name, won't put a folder inside
itself, won't move between drives, and waits until the scan has finished.
Pasting a copy next to its original names it "name (copy)".

**As your file manager:** `make install` also registers Atlas for folders.
To make it what opens folders: `xdg-mime default atlas.desktop inode/directory`;
for the Trash too (the dock's trash can, and anything else that opens
`trash:///`): `xdg-mime default atlas-trash.desktop x-scheme-handler/trash`;
to go back to Nemo: `xdg-mime default nemo.desktop inode/directory` (and
`x-scheme-handler/trash`). Nemo still
draws the desktop icons, and while it does, Firefox's "Show in folder" goes to Nemo
(unless `make install-show-in-folder` is in).

**The desktop:** `atlas --desktop` draws the desktop's icons in place of Nemo's:
the files in your Desktop folder as blocks and platforms, seen from above at the
map's own angle, on a see-through window under everything else, across every
monitor. `make install-desktop` starts it as you log in and switches Nemo's
desktop off (org.nemo.desktop show-desktop-icons, which is what Cinnamon uses to
decide whether to start it); `make uninstall-desktop` puts Nemo's back. It reads
Nemo's own desktop settings, and Cinnamon's Desktop settings change it live:
the Computer, Home, Trash, Network and drive icons, which monitors get icons,
the grid, how many lines a name may take. Where you put each icon is kept
(spots Nemo had are taken over the first time).

- Click, Ctrl/Shift+click, drag a box round them; arrows and typing a name pick too.
- Double-click or Enter opens: folders in an Atlas window, files in their program,
  archives opened in Atlas. Launchers start (one that isn't marked safe asks
  first, as Nemo does); programs and scripts ask whether to run them or show them.
- Drag icons to new spots (they snap to the grid unless that's off), onto a folder
  to move them in (Ctrl copies, Ctrl+Shift links), onto the Trash, Home or a drive,
  onto a launcher to open them with it, or out onto another program. Things
  dragged in from other programs stand where they're dropped.
- Right-click an icon for Atlas's own menu (Open with, Cut/Copy, Rename, Trash,
  Compress, Make link, Who may use it, Actions, Properties); right-click the
  desktop for New folder, New file, Paste, Open a terminal, Arrange the icons
  (by name, size, type or date, or where you put them), Change the background,
  Desktop settings and Actions.
- Ctrl+C/X/V, Ctrl+Z, Ctrl+Y, F2, Delete, Shift+Delete, Ctrl+A, Ctrl+Shift+N, Ctrl+H,
  F5, and Ctrl+wheel or Ctrl+= / Ctrl+- / Ctrl+0 for the icon size.
- `atlas --computer`, `--trash`, `--network`, `--connect` and `--open FILE` are
  what the desktop's own icons open; they work from anywhere.
  `atlas --select PATH…` shows things picked out in their folder (folders too):
  what other programs' "Show in folder" asks for. `atlas --desktop-quit` stops
  the desktop. `atlas --open-all [FOLDER]` opens a window with every folder in
  home (or FOLDER) and on the drives open, once, to see the whole map; the
  network's places and archives stay shut.

## Looks

How Atlas looks (colours, fonts, the symbols on the roofs, and the shaders that
draw the blocks, the ground and the roads) comes from a look. Right-click the
ground and choose **Look…** to switch; it changes at once, in every Atlas that is
open (the desktop too), and stays for next time (`~/.config/atlas/look`).
Until a user chooses one, the computer's theme can (`/etc/xdg/atlas/look`, one
name; any folder in `$XDG_CONFIG_DIRS`).

Solar, the neon look, is built in. A look of your own is a folder in
`~/.local/share/atlas/looks/<name>/` (or `/usr/share/atlas/looks/<name>/` for
everyone) with a `look.ini` that says only what it changes; the rest comes from
Solar. `make install` puts a copy of Solar in `~/.local/share/doc/atlas/solar`
to start from (Solar itself stays built in); its `look.ini` lists everything a
look can set. A look is only files; its shaders
run on the graphics card, so one from someone else can change how Atlas looks
but can't run programs.
`ATLAS_LOOK=<name> atlas` tries one without choosing it.

**Expedition** comes with Atlas too (`looks/expedition`, installed by `make
install`): a 1930s field notebook. Aged, squared paper; folders sketched in ink
with pencil hatching on their shaded sides; routes dashed in red pencil; symbols
drawn by hand (a gramophone for music, a box camera for pictures, a steamer
trunk for a drive, a compass rose for home); type in a schoolbook serif. Files
stand as ancient buildings (pictures as pyramids, documents as temples, code as
ziggurats, archives as tombs...), the roads are trails of footprints, folders are excavation sites sunk into the ground, and network places stand on rocks deep in digs of their own, reached by a shaft and a tunnel. Copies are carried along the trails by porters, and moves by pairs of bearers, leaving fresh red footprints as they go; downloads arrive by runner from the map's edge. It sets
`lines = ink`, so the copy arc and the saving rays darken the page like ink
instead of glowing. Its symbols are made by `looks/expedition/tools/make_symbols.py`,
which is also an example of drawing a whole set. `make install` replaces it, so
change a copy under another name.

**Burrows** comes with Atlas as well (`looks/burrows`): a cosy village in the
meadows. Documents are burrows dug into grassy hills with round doors; pictures
are whitewashed cottages under deep thatch; archives are barns, programs
windmills (their sails turn while you look about), code glasshouses full of
tomatoes, music a village hall, videos a striped show tent, everything else a
garden shed. Each door is painted the file's colour, with its symbol on it.
Folders are gardens behind dry-stone walls with flower borders; the roads are
dirt lanes, with a humpbacked stone bridge wherever one crosses another; a
drive's gauge is a cabbage patch, filling with tomatoes when the drive is
nearly full. Round the village the meadow rolls into hills, with groves of oaks
and apple trees, bushes, boulders, ponds, and sheep grazing in the clearings;
far off, all the way round, snow-capped mountains stand in the summer haze. Copies are carried by villagers with baskets, moves by
two with a chest, downloads by a running post-boy. It goes best with the Village
layout.

To make one, see [docs/making-a-look.md](docs/making-a-look.md).

## Layouts

Where everything stands (the platforms, roads and islands) comes from a layout.
City, the one described above, is built in. Another layout is a shared library
in `~/.local/lib/atlas/layouts/<name>.so` (or `/usr/local/lib/atlas/layouts`,
`/usr/lib/atlas/layouts`); right-click the ground and choose **Layout…** to
switch. Each layout remembers where folders stood in its own file, and the choice
stays for next time (`~/.config/atlas/layout`; until a user chooses, the
computer's theme can, in `/etc/xdg/atlas/layout`). `ATLAS_LAYOUT=<name or path>
atlas` tries one without choosing it.

`src/atlas_layout.h` is the interface (version 3): what Atlas gives a layout and
what the layout fills in. City is written against it like any other
(`src/layout.c`), and `make layouts/city.so` builds it as a library on its own,
the way to build one of yours; `make test` checks City both ways.
[docs/making-a-layout.md](docs/making-a-layout.md) walks through a small one,
Terraces (`examples/layouts/terraces.c`, `make layouts/terraces.so`). Unlike a look,
a layout is a program: install only ones you trust.

`make install` also installs **Radial** (the drives in a ring round the
computer, each folder's subfolders in the ring beyond it) and **Village**
(each folder a village green, turned to face its parent, its subfolders'
greens round it, winding lanes between, a round town square in the middle;
made for Burrows).

## A network drive that stops answering

A share on another computer (opened through gvfs, or mounted as cifs, nfs, sshfs
and the like) can stop answering: the computer went to sleep, the Wi-Fi dropped.
Atlas asks such drives on a helper thread and waits a second at most; then it
says "… isn't answering", leaves that drive be (it shows what it already knew)
and carries on, and says "… answers again" when it's back. This computer's own
drives are asked directly, as before.

## What went wrong, and what's missing

Atlas keeps a record of what it couldn't do, in `~/.local/state/atlas/report`,
so that whatever replacing Nemo missed shows up instead of going unnoticed:

- **Atlas stopped unexpectedly**: a crash, with where in the program it happened
  (a `crash-….txt` beside the record holds the full list).
- **Things that went wrong**: a copy, a launch, a mount that failed; a network
  drive that stopped answering; a paste the
  other program never answered; a Nemo action whose check hung.
- **Things asked for that Atlas doesn't do (yet)**: keys that do nothing, command
  options it doesn't know, text or web links dropped on it, a Nemo started
  anyway (and by what), Nemo actions or desktop settings it doesn't follow,
  Open dialogs that other programs asked for (the usual GTK one does those).

Each thing is written once per run. When something new is in it, Atlas says so
once when it starts. To read it:

    atlas --report        # what's new since you last looked
    atlas --report all    # everything

or right-click the desktop: "What Atlas couldn't do…". The record keeps to about
half a megabyte by dropping the oldest half.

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

| | fsv (tree view) | Atlas |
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

## As the Save dialog of other programs

`make install-save-dialog` makes Atlas the desktop's Save dialog (through
xdg-desktop-portal); `make uninstall-save-dialog` puts the usual one back.

A program asking where to save gets Atlas at its suggested folder, with a
glowing square, light rays at its edges, where the new file will stand (in that
folder's own arrangement). Type the name; click a folder to save there, or a file
to replace it (Atlas asks before replacing); Enter saves, Esc cancels.
Atlas only picks the place: the program writes the file itself.

Opening files, and saving several at once, keep the usual dialog, and so does any
save Atlas can't show. Programs that ask the portal: Flatpak apps, Firefox
with `widget.use-xdg-desktop-portal.file-picker = 1`, and (from the next login,
through `GDK_DEBUG=portals` / `GTK_USE_PORTAL=1`) GTK apps built on
GtkFileChooserNative or GtkFileDialog: Simple Scan, Celluloid, Calendar, Baobab,
Seahorse, Zenity. Apps that draw their own GTK dialog
(Xed, Pix, Xreader, LibreOffice) keep it.

Run by hand: `atlas --save [--folder DIR] [--name NAME] [--title TITLE]`
prints the chosen path and exits 0, or exits 1 when cancelled.

## License

MIT: see [LICENSE](LICENSE).
