# Castlevania: Curse of Darkness - XBE Recomp

[![release](https://img.shields.io/github/v/release/jmafort/CastlevaniaCOD-PC?label=release&color=orange)](https://github.com/jmafort/CastlevaniaCOD-PC/releases/latest)
[![downloads](https://img.shields.io/github/downloads/jmafort/CastlevaniaCOD-PC/total?label=downloads&color=brightgreen)](https://github.com/jmafort/CastlevaniaCOD-PC/releases)
[![license](https://img.shields.io/github/license/jmafort/CastlevaniaCOD-PC?label=license&color=green)](LICENSE)
[![Stars](https://img.shields.io/github/stars/jmafort/CastlevaniaCOD-PC?style=social)](https://github.com/jmafort/CastlevaniaCOD-PC/stargazers)

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/2064-castlevania-curse-of-darkness/)

![Castlevania: Curse of Darkness, an unofficial native PC port for Windows and Linux](docs/images/cover.png)

An unofficial native PC port of the original Xbox version of Castlevania: Curse of Darkness, statically recompiled
into 64 bit executables for Windows and Linux. Rendering runs on Direct3D 12 (on Linux, through vkd3d on Vulkan) and
sound on XAudio2 (on Linux, through SDL).

**Thanks to Calm-Consideration41** (PlatinumMimic, who also made the
[Castlevania PS2 4K texture packs](https://buymeacoffee.com/platinummin/castlevania-ps2-4k-texture-packs)) for the
field of view, draw distance and fog settings, the HUD in the screen's corners in widescreen, the PS2's stick
response, the inverted camera and the rumble on both motors, and for 1.8.0's HD movies, material maps and surface
depth, HDR, anti-aliasing, upscaling and frame generation by AMD FSR and NVIDIA DLSS, ambient occlusion, 16:10
widescreen, the settings menu by controller and the launcher's new pages.

This is a personal, non-commercial fan project. It has nothing to do with Konami, Microsoft or any other company: it
is not affiliated with, endorsed or sponsored by them, and it is not an official release. See [Legal](#legal).

> [!IMPORTANT]
> **You need your own copy of the game.** This project does not include, and will not provide, the game: no `.iso`
> of the disc, none of its files and none of its code. The port plays from an `.iso` (or the extracted files) of
> your own USA or European Xbox disc; see [Required Game Version](#required-game-version).

## Where This Comes From

This repository is a fork of [CastlevaniaCOD-PC](https://github.com/Pazzi7054/CastlevaniaCOD-PC) by Pazzi7054, the
port that took the Xbox game from boot to gameplay on PC, with its launcher, settings menu, widescreen, any
resolution and PCSX2 texture packs. It is built on, and was inspired by:

- [Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482: the static recompiler and runtime that turn
  the Xbox executable into native x86-64 code, with the game's Direct3D 8 drawn on Direct3D 12 and its DirectSound
  played on XAudio2.
- [Castlevania-COD-Recomp](https://github.com/Neguchads/Castlevania-COD-Recomp) by Neguchads, another port of the same
  game. Its findings are used here, credited where used: why Hector's shadow went missing, and where the game keeps
  the camera, the maps, the rooms and the enemies.
- [PCSX2](https://pcsx2.net), the PS2 emulator, whose names for replacement textures the HD packs use, so packs made
  for the PS2 game work here as they are.

Every project used is listed under [Credits](#credits).

## What This Fork Adds

On top of Pazzi7054's port:

- **Linux** - a native Linux build of the game and the launcher, with everything below, as a download of its own
  beside the Windows one. The same Direct3D 12 renderer draws through [vkd3d](https://gitlab.winehq.org/wine/vkd3d)
  on Vulkan, in an SDL window (X11 or Wayland), and the first start builds the game code from your copy as on Windows.
  See [Linux](#linux).
- **Plays from any copy of the USA disc** - an `.iso` (an xiso, or a whole disc dump of either disc layout) or the
  extracted files. Copies whose xbe header was patched for a hard disk loader or another region play too, and the
  launcher tells which of your copies will.
- **The European release too** - with everything below, at 60 FPS, in its five languages (English, French, German,
  Spanish, Italian, set on the launcher's Game page). It has an executable of its own, `CastlevaniaEU.exe`, which
  `Castlevania.exe` starts by itself for a European copy: a player just puts their disc image in `assets`.
- **Fan translations** - a translation pack in a `mods` folder, chosen in the launcher: Brazilian Portuguese, with
  its dub, from the PS2's fan translation. See [Translations](#translations).
- **Hector's shadow** - drawn by the Xbox with 4X multisampling, it is back under his feet.
- **Widescreen menus** - the pause menu, the map, the save screens and the panels behind messages fill a 16:9
  screen, and an area's name card keeps its left end.
- **HD texture packs** - `.dds` packs as well as `.png`; eight Xbox textures the PS2 packs know under other names are
  found (with Panda_Venom and Stan21's pack, 96.8% of what the game draws gets an HD picture); cut-out pictures keep
  clean edges at every distance; a tool makes HD pictures for the textures a pack lacks; and the launcher shows
  whether you have a pack, with a switch for it, which the settings menu has too, while playing.
- **Shader cache** - the game keeps compiled shaders on disk and reuses them in later sessions.
- **Anisotropic filtering without a pack** - it sharpens the game's own textures too.
- **PS2 button layout** - the PS2's button icons and shoulder buttons, as an option.
- **Lament of Innocence bonus** - the Moai the PS2 game gave for a Lament of Innocence save, as an option.
- **Evo Crystal Multiplier** - each crystal an Innocent Devil takes counts 2, 4 or 8 times toward its evolution, as an
  option.
- **Field of view, draw distance and fog** - a wider view, the world drawn farther and its fog pushed out or gone,
  with the painted skies kept as the game shows them. By Calm-Consideration41.
- **HUD at the screen's corners** - in widescreen the health bar and the rest of the HUD sit in the corners of the
  screen, not of the 4:3 middle. By Calm-Consideration41.
- **PS2 stick response, inverted camera and rumble** - Hector walks any way the stick points, as on the PS2, instead
  of snapping to up, down, left and right; the camera's axes can be inverted apart; and both of the controller's
  motors rumble as the game drives them. By Calm-Consideration41.
- **HD movies** - the story movies played from an HD movie pack in place of the disc's (Calm-Consideration41 upscaled
  every one), fitted to the screen or filling it, switched on and off in the launcher or while playing. See
  [HD Movies](#hd-movies). By Calm-Consideration41.
- **Material maps and surface depth** - with a texture pack that has them (Calm-Consideration41's v4), stone, wood and
  metal take the light by their normal maps and show depth by their height maps (parallax). By Calm-Consideration41.
- **Anti-aliasing and upscaling** - AMD FSR on any graphics card, or NVIDIA DLSS on a GeForce RTX, smooth the 3D's
  edges over the frames, and can draw it below the screen's resolution and rebuild it, for a higher frame rate on a
  laptop or a handheld; the launcher downloads their files from AMD and NVIDIA. On Linux both do too, on Vulkan: AMD
  FSR 3 built into the game (since 1.8.6; before, this port's own TAA, which stays for a card FSR can't run on) and
  NVIDIA DLSS with NVIDIA's own driver (since 1.8.7). By Calm-Consideration41 (on Linux, this fork's).
- **Frame generation** (Windows) - a frame made between each two the game draws, by AMD FSR 3 or NVIDIA DLSS, for twice
  the frame rate on a fast screen. By Calm-Consideration41.
- **Ambient occlusion** - soft shadow where surfaces meet, with anti-aliasing or without. By Calm-Consideration41.
- **HDR** - fire, magic and light brighter than the rest on an HDR display, on Windows and on a Linux desktop in HDR.
  By Calm-Consideration41 (on Linux, this fork's).
- **16:10 widescreen** - for the Steam Deck and 16:10 monitors, beside 16:9. By Calm-Consideration41.
- **Ultrawide** - See more of the world on either side with 21:9, 32:9 or Auto. The HUD moves to the corners
  and the pause menu columns spread out. Contributed by [Kaina-Ribeiro](https://github.com/Kaina-Ribeiro) in
  [#47](https://github.com/jmafort/CastlevaniaCOD-PC/pull/47).
- **The settings menu by controller** - LB and RB turn its pages, B and Start close it. By Calm-Consideration41.
- **Sprint** - a click of L3 (the left stick pressed in) or of Left Shift while Hector walks, and he sprints until the
  stick is let go: 1.25, 1.5 or 2 times his walk, off by default. Only his walk speeds up. With Sprint stays on, a click
  turns it on and the next one off, so he sprints every time he walks.
- **Speed-up** - a click of R3 (the right stick pressed in) or of Tab runs the whole game at 2x or 4x until it is
  clicked again, with a fast-forward sign at the screen's top right while it is on.
- **Back to the title** - Back and Start (Select and Start in the PS2 layout) held for a second start the game again
  at its title screen, as a console's reset does. Off by default.
- **Play time by the clock** - the pause menu's Time counts the real time played at any speed and frame rate (the
  game counted frames), up to 999:59:59 rather than 99:59:59, with its hours shown whole.
- **[New Game+](#new-game)** starts another run from a completed Hector, Crazy or Trevor save in a different slot.
- **Minimap** shows the current floor and the direction you face in the upper right. Turn it on under Display.
- **Crazy mode and Trevor from the start** - the name codes `@CRAZY` and `@TREVOR` work without beating the game first.
- **Keyboard keys of your choice** - every key the keyboard plays with can be changed on the launcher's Controls page,
  two keys for each action. See [Keyboard](#keyboard).
- **Mouse camera** - with it on, the mouse turns the camera and its buttons attack, guard and lock on (or what you
  give them). Off by default. See [Mouse](#mouse).
- **Volume** - Adjust master volume, music, movie audio and sound effects separately on the Game page in the
  launcher or F10 menu. You can mute background music and still hear the movies.
- **Movies at their full brightness** - the Xbox release drew its movies (and so the HD ones) at half their
  brightness; here they play as bright as their own pictures. See [General](#general).
- **The Spanish status screen's names** - Hielo and Oscuro, where the European release said Hieloo and Oscur.
- **A steal's words in the middle** - in widescreen, a stolen item's long name stays in the middle of the burst
  instead of going to the left edge with the Innocent Devil's panel.
- **Launcher** - in the game's own look, with the title logo from your HD pack. It chooses the graphics card and says
  whether it has Direct3D 12, and has the button layout, the bonus and the pack switch.
- **Launcher in seven languages** - English, Deutsch, Español, Français, Italiano, Português (Brasil) and Русский,
  from a dropdown.
- **Updates from the launcher** - each time it opens, the launcher looks up the newest release on GitHub and, when it
  is not the one in your folder, offers it on the Home page: one click downloads the release, checks it, puts the
  program files in place (the exes, the launcher, the compiler folder, the notes) and restarts the launcher. Your
  saves (`hdd`), `castlevania.toml`, textures, movies and game files are never touched; the files replaced are kept
  in `update\previous` until the next update. The game builds its code again on its first start after an update.
  The launcher asks GitHub's API once each time it opens (GitHub answers an address 60 requests an hour) and checks
  the download against the size and SHA-256 GitHub gives; when GitHub turns the request away it says GitHub is busy
  and to try again in a few minutes. The check is a switch on the Game page (`update_check`, on by default). The
  release a folder holds is `version.txt` beside the launcher, which `release.bat` and `tools/linux/release.sh` write
  into the packages; a build folder without one is never offered an update. On Linux the launcher downloads with
  `curl` (or `wget`) and unpacks with `tar`, as desktop Linux has them. On Windows it unpacks with Windows' own
  `tar.exe`, and when that is missing or fails, with a zip reader of its own; what tar said is then kept in
  `update\download-trace.txt` (without your user name or folder), a file to attach to a report.
  Its downloads (an update, AMD's and NVIDIA's
  files) go straight to the game's folder through the system's proxy settings, and stay on https on every hop of the
  way (an http address on it is never asked); one cut short, stalled or trickling is tried again a few times and
  continued where it stopped (through GitHub's redirect to its file host too) when the server still has the same
  file, else downloaded again from the start. Each file but AMD's licence text is checked against its SHA-256 before
  it takes its name, so a file the game loads is always one that passed, and one already there stays when a new
  download does not. Where the system can lock a file in the game folder (`update\lock`), one launcher window at a
  time downloads or updates it: a second one says another window is busy with it, and no window starts the game while
  an update puts its files in place; where it cannot (a folder you may not write, a drive without locks), the launcher
  goes on as 1.15.0 did, so a lock never keeps you from playing. A window left open while another updated the folder
  finds it up to date rather than installing it again. An update never touches the `mods` folder. An update that
  cannot put all its files in place puts back every file it moved aside and removes only what it added and is still
  as it added it: a file you or the game added or changed meanwhile stays, with its folder. Then it says nothing
  changed; if not everything could be put back, it says the update was not installed and to see `update\previous`,
  which holds the files from before that the update moved aside (your saves and settings are never among them). One
  that fails says which step and why, until your next click: no
  connection, the server's answer, the connection cut, a full disk or a folder it cannot write, the unpacking or copy
  after it, or (an update) its package or putting its files in place. If an update were ever stopped in the instant
  between the old launcher leaving its place and the new one taking it, the launcher from before is in
  `update\previous`: copy it back beside the game.
- **Program icon** - the game's crest, made from your copy when you build.
- **Newer recompiler** - Xbox XBE Recomp moved up to its commit `91146ff`, this fork's changes kept as a patch.
- **Requirements written out** - what a PC needs to play, down to which graphics can run it.
- **Automated tests** - a runner that plays scenarios and checks the game state, warps to any room and sweeps every
  room; a bot that replays routes recorded from real play and wins the fights on them; per-room timings; an AI judge
  of screenshots; and a test that installs a release as a player would. See
  [tools/cvtest/TESTING.md](tools/cvtest/TESTING.md).

## Required Game Version

The USA and the European releases are supported, each by an executable of its own, as each config is tied to the
exact code addresses in that release's `default.xbe`. `Castlevania.exe` plays the USA release and starts
`CastlevaniaEU.exe` by itself when the game it finds is the European one (the launcher's **Play** too), so either copy
is just put in `assets`. Many copies have the xbe's certificate patched (its title, allowed media and region, for a
hard disk loader or any region's console); the code is the same, and the game puts those fields back as the release
has them and plays that.

| | USA | Europe |
|---|---|---|
| Game | Castlevania: Curse of Darkness, original Xbox, **USA (NTSC-U)** | the same, **Europe (PAL)**: En, Fr, De, Es, It |
| Title ID | `4B4E002D` (KN-045), version 1, XDK 5849 | `4B4E002D` (KN-045), version 3, XDK 5849 |
| `default.xbe` size | 7,352,320 bytes | 7,385,088 bytes |
| `default.xbe` SHA-1 | `423BC19B7CED263570DCE5E7CD5D81954DFBE13C` | `B1910AAA4897CC9CA9627190289BF18D6A0943BD` |
| `default.xbe` MD5 | `92176FDDF071667F596680DF64DED7FE` | `3AD73BED2302CB60EFEED4E8721959AB` |

The European release plays at 60 FPS (the console it sees is set to 60 Hz) in the language set on the launcher's
Game page: English, French, German, Spanish or Italian, at first the launcher's own language when it is one of them.
Its text, menus, subtitles and opening movie follow; the voices are the same in both releases. Other releases
(Japan, and the PS2 versions, a different machine) will not work. The launcher's Game files page tells which of your
copies will play, and reads the xbe inside a disc image too.

## Installation

1. Download the latest release from [Releases](https://github.com/jmafort/CastlevaniaCOD-PC/releases) and extract it
   anywhere.
2. Run `Castlevania.exe`. The `assets` folder opens.
3. Put your game in it: an `.iso` of your own disc (a whole disc dump or an xiso), or the extracted disc
   (`default.xbe` with its `data`, `movie` and `sound` folders). This project does not provide it.
4. Run `Castlevania.exe` again. The first start builds the game code from your copy, which takes a few minutes and
   shows its progress; press **Start** when it is done. After that the game starts straight away.
5. Optional: an HD texture pack, see [HD Textures](#hd-textures), and HD movies, see [HD Movies](#hd-movies). The game
   plays as it is without them.

A release contains no game code. `Castlevania.exe` holds the runtime, and the first start makes `Castlevania.dll`
from your own `default.xbe` with the recompiler, [Clang and LLD](https://llvm.org) in the `compiler` folder. The
Visual C++ runtime comes with it, so a fresh Windows needs nothing else.

On a freshly installed Windows there is nothing to download besides the release and a graphics driver; see
[Requirements](#requirements).

- `CastlevaniaLauncher.exe` has every setting and checks your game files; `Castlevania.exe` skips it.
- The game can run from the extracted files in `assets`, or from an ISO of the disc placed in `assets`.
- Recomp settings can be adjusted in `castlevania.toml` beside the exe. Saves go to `hdd\E\UDATA\4b4e002d`.

### Linux
1. Download the `-linux.tar.xz` of the latest release from
   [Releases](https://github.com/jmafort/CastlevaniaCOD-PC/releases) and extract it anywhere you can write to, your
   home folder for one (`tar xf CastlevaniaCOD-PC-<version>-linux.tar.xz`).
2. Run `./Castlevania` in the `CastlevaniaCOD-PC` folder (or double-click it). The `assets` folder opens.
3. Put your game in it, as on Windows: an `.iso` of your own disc, or the extracted disc.
4. Run `./Castlevania` again. The first start builds the game code into `Castlevania.so` with the recompiler, Clang
   and LLD in the `compiler` folder (LLVM's own Linux build), which takes a few minutes or less and shows its
   progress; press **Start** when it is done.

`./CastlevaniaLauncher` has every setting, in the same pages and seven languages as on Windows. `lib` holds vkd3d,
which draws the game's Direct3D 12 with Vulkan, and FFmpeg, which plays the HD movies; `fonts` the launcher's fonts
(URW's P052 for its Palatino, and Material Icons). Saves go to `hdd/E/UDATA/4b4e002d`, logs to `logs`. Nothing needs
installing besides a Vulkan driver (see [To Play on Linux](#to-play-on-linux)), and no root: an HD movie pack plays
with the FFmpeg in `lib`, and anti-aliasing and upscaling are AMD FSR 3, built into the game, which needs nothing either. HDR needs a
desktop with HDR on, on Wayland: KDE Plasma 6, GNOME 48 or later, or a Steam Deck's game mode (gamescope). Frame
generation is Windows only for now: AMD's and NVIDIA's libraries are Windows ones.

### RecompLauncher

Both downloads include [recomplauncher.json](recomplauncher.json) beside the game. In
[RecompLauncher](https://recomplauncher.com/), use **Easy Setup** and select your USA or European Xbox ISO
or the extracted folder containing `default.xbe`, `data`, `movie` and `sound`. Setup checks the game version
and builds the game code locally. Keep your copy where it is. Play reads it directly each time.

RecompLauncher edits the same `castlevania.toml` as the included launcher and F10. It can back up the saves in
`hdd/E/UDATA/4b4e002d`. Logs, mods, textures and HD movies stay in their usual folders beside the game.
If you skip Easy Setup or start the game on its own, put your copy in `assets` as described above.

### Windows or Antivirus Warnings

The port's programs are not code-signed (a certificate costs money every year, and this is a free hobby project), and
a new download has not been run by many people yet. So browsers and Windows may warn about it:

- **The browser** may block the download as "not commonly downloaded" or "suspicious". Open its downloads list
  (Ctrl+J) and keep the file: in Chrome **Keep** or **Download suspicious file**; in Edge **...**, **Keep**,
  **Show more**, then **Keep anyway**.
- **Windows** may say "Windows protected your PC" on the first start: **More info**, then **Run anyway**.

Some antivirus programs are also wary of a program that builds code and then loads it, which is what the first start
does. That is not a virus:

- Every line of the code is in this repository, and a release is made by `release.bat` from it. You can
  [build it yourself](#building) instead of downloading.
- The release page lists each zip's SHA-256 and links its [VirusTotal](https://www.virustotal.com) scan, where dozens
  of antivirus programs checked it. In PowerShell, `Get-FileHash CastlevaniaCOD-PC-<version>.zip` shows the SHA-256
  of your download; the same value means the same file.
- The programs' Properties (Details tab) name the project, its version and this page.

If an antivirus moves a file to quarantine, restore it and allow the folder, and please report it to that antivirus
as a false positive (Microsoft Defender's is the [file submission](https://www.microsoft.com/en-us/wdsi/filesubmission)
page). Download the port only from this repository's Releases page.

## HD Textures

Optional. Without a pack the game draws its own textures, as on the Xbox. The Xbox release kept the PS2 game's
textures, so HD texture packs fans made for the PS2 game in PCSX2 work here as they are. These packs are their
makers' work: they are not part of this project, and are linked here with thanks.

| Pack | Made by | Notes |
|---|---|---|
| [Castlevania - Curse of Darkness (USA) HD Remaster](https://gbatemp.net/threads/castlevania-curse-of-darkness-usa-hd-remaster.619688/) | Panda_Venom and Stan21 | On GBAtemp. The pack this port was tested with: 96.8% of what the game draws gets an HD picture. |
| [VK Curse of Darkness](https://drive.usercontent.google.com/download?id=1rEeBsGLc93pQerT_7j-MwzT-otxhGZl-&authuser=0) | VictorKratos | On Google Drive, a 15 GB `.rar`. |
| [Castlevania PS2 4K Texture Packs](https://buymeacoffee.com/platinummin/castlevania-ps2-4k-texture-packs) | PlatinumMimic (Calm-Consideration41) | Free, on Buy Me a Coffee; Curse of Darkness and Lament of Innocence. |
| [CastlevaniaCOD Textures v4](https://drive.google.com/file/d/1tCugvgp1PajfEywF7TVNS7811LgusHlR/view?usp=sharing) | PlatinumMimic (Calm-Consideration41) | On Google Drive, a 12 GB zip. Made for this port: with material maps (normal, ORM and height) for the light and surface depth. |

To add one:

1. Download a pack and extract it.
2. Copy its pictures into a `textures` folder beside `Castlevania.exe`, with the pack's own folders
   (`textures\SLUS-21168\replacements\...` is fine). The launcher's **Open textures folder** makes that folder.
   Keep one pack in it at a time.
3. Open `CastlevaniaLauncher.exe`. Its home page says how many pictures it found, and its switch turns the pack on or
   off; so does the settings menu's (F10) **HD texture pack**, while playing.

`.png` and `.dds` pictures are both read. Pictures of a whole texture are used; the pieces of a texture some packs
also have (`-rWxH` in their names) are not, nor pictures of the PS2's own screen buffers. More on how pictures are
matched, and on the textures the PS2 packs lack, under [HD Texture Packs](#hd-texture-packs).

A pack with material maps (Calm-Consideration41's v4 has them, in its `materials` folder) gives its pictures light and
depth: the launcher's Textures page has **Material maps** (on by default) and **Surface depth** (Off, Low, High: how
deep the height maps look, on the settings menu's Graphics page too; off by default).

### HD Extras

The PS2 packs are made from the PS2's USA release, so they lack the pictures with words the Xbox and the European
release have of their own. This project's HD extras pack has them, made from the game's own textures four times larger
with Real-ESRGAN (the AI model the Panda_Venom and Stan21 pack looks made with):

| Pack | Notes |
|---|---|
| [CastlevaniaCOD-PC HD extras v3](https://drive.google.com/file/d/141k-hLc8H5ouDxppca8My1_L2a1Zb5y7/view?usp=sharing) | On Google Drive, a 3.9 GB zip of 3,564 pictures. |

- The Tips of the pause menu, all 22, in English, French, German, Italian and Spanish, and the Glide lesson (in
  English in every release). Those with an Xbox Y in them have a version with the PS2's triangle, shown with
  **Button layout** set to PS2 (from 1.14.0).
- The European release's pictures in its other languages: the menus' words, the area names, the HUD's words, the
  title and save screens, the shop, the map, the credits.
- The Innocent Devil chart's pages and portraits and the bestiary's monsters no pack has, and the Xbox's own textures
  no PS2 pack has: its button icons, the save screens' frame, the shop's sheets with the BACK button, the ending's
  pictures.
- The Brazilian Portuguese [translation](#translations)'s pictures (the tips, the menus, the HUD, the area names, the
  save screens and the shop it translates), in `translations\ptbr`: they replace the English ones, so no PS2 pack
  has them, and are used only with the translation on. The translation is HNNEWGAMES', STR Brasil's, MATTH dubs' and
  Os Aristocratas do Giz Vermelho's, as Neguchads made it into the Xbox game's files.
- What one PS2 pack lacks and another has, in a folder per pack (`gaps-panda`, and from v3 `gaps-other-packs`,
  `gaps-calm` and `gaps-vk`). Most are the menus' sheets, which Calm-Consideration41's v4 pack has only in pieces
  (the port uses a whole texture's picture only): the title's words, the cursors and arrows, the menus' frames, the
  pause and status pages, the font, the HUD, the map, the load, save and shop screens. The rest are textures of the
  castle, its enemies and the Innocent Devils.

To add it, extract the zip and put its `CastlevaniaCOD-PC-HD-extras` folder inside `textures`, next to a pack's own
folders (or alone). Pictures are matched by name, so only those of the release and language you play are used, and
where your pack has a picture of its own, the pack's is the one drawn: the whole folder can stay, whichever pack you
use (from 1.15.0; with an older release, keep only your pack's `gaps` folders, as the zip's own README lists them).
The pack's switch turns these off and on with it.

If only half of **Summons** looks sharp, keep the extras' `gaps` folder. The English pause menu draws the end of
the word from the Xbox status sheet. With Panda_Venom and Stan21's pack, keep `gaps-panda` too for the Innocent
Devil command wheel. With **Button layout** set to PS2, the game can use the pack's HD L1 and R1 symbols while
keeping the text of the current language.

## HD Movies

Optional. Without them the game plays its own movies, as on the Xbox. Calm-Consideration41 upscaled every story movie
of the game, and his pack plays them in their place. It is his work, made from the game's movies: it is not part of
this project, and is linked here with thanks.

| Pack | Made by | Notes |
|---|---|---|
| [CastlevaniaCOD-PC HD movies v1](https://drive.google.com/file/d/1V7aZ4XW-ofoc3hzCt0urbAx1yhB9NZkQ/view?usp=sharing) | Calm-Consideration41 | On Google Drive, a 3.9 GB zip. |

To add it:

1. Download the zip and extract it.
2. Put its `movies` folder beside `Castlevania.exe` (on Linux beside `Castlevania`), so there is a
   `movies\movies.toml` with the movies beside it.
3. That is all: the next movie plays in HD. The launcher's View page (**HD movies**, **Movie size**) and the settings
   menu (F10) turn them off and on and set their size: **Fit** the whole picture as large as the screen shows it,
   **Fill** the whole screen (the picture's edges cut), **Original** the game's 4:3. A change applies at once, a movie
   playing too.

On Windows they are decoded by Windows' own Media Foundation, on the graphics card where it can; the N editions of
Windows lack it until Microsoft's Media Feature Pack is installed. On Linux FFmpeg decodes them, from the release's
`lib`.

With **Pause on focus loss** enabled, you can minimize the game during a movie and return to the same point.
The picture, dialogue and subtitles resume together. Turn this setting off to keep the movie playing while you
use another window. This works with both the original movies and the HD pack.

## Translations

Optional. The game has English and Japanese (the European release French, German, Spanish and Italian too); fans have
translated it into other languages. A translation pack goes in a `mods` folder beside the game, one folder each, and
is chosen on the launcher's Game page (**Translation**) or in the settings menu (F10, Game). It applies from the
game's next start. These are their makers' work, made from the game: they are not part of this project, and are
linked here with thanks.

| Translation | Made by | Notes |
|---|---|---|
| Português (Brasil): `Castlevania-COD-Recomp-PTBR-PS2.zip` in [Neguchads' packs folder](https://drive.google.com/drive/folders/14RMjeEP5_lL7bLUTY70CBQKBv3nOjcJk) | HNNEWGAMES, STR Brasil, MATTH dubs and Os Aristocratas do Giz Vermelho, the PS2 game's translation and dub; Neguchads, who made them into the Xbox game's files for [his port](https://github.com/Neguchads/Castlevania-COD-Recomp) | On Google Drive. The texts, menus and pictures, and the dub of the movies and story scenes. The USA release only. |

To add it:

1. Download its zip, `Castlevania-COD-Recomp-PTBR-PS2.zip`, from that folder and extract it into the game's folder,
   the one with `Castlevania.exe` (on Linux `Castlevania`): it makes `mods\PTBR-PS2`, with `ptbr_strings.bin` and a
   `files` folder in it. If your unzip tool puts it in a folder named after the zip, move the `mods` folder out of
   that one, next to `Castlevania.exe`.
2. On the launcher's Game page, set **Translation** to **Português (Brasil)**, then play.
3. **Dubbed voices**, under it, is on: the movies and the story scenes speak Portuguese. Off keeps the game's own
   English voices, with the texts in Portuguese.

The game's own Options, Language, still picks its English or Japanese: Japanese shows the Japanese texts and voices,
not the translation.

The pack is the one Neguchads made for his port, read as it is: its `files` are read in place of the disc's files of
the same name (its menus, its pictures, its voices), and `ptbr_strings.bin` gives each of the game's texts in place of
the English one, by its number. Its `textures` folder, his port's HD pictures of the title screen, is left out: HD
textures come from the texture packs above, and the [HD extras](#hd-extras) pack has the translation's pictures in HD
(the PS2 packs have the English ones it replaces). Three words of its status page that the pack cuts short (Destrez,
Maldiçã, Gel) are drawn whole: the pack's table of where each word lies in its pictures is put right as it is read,
for that pack's file alone. Its save and load messages, which the pack has in the PS2's words (a Memory Card, its
slots), say PC in Portuguese as the English game's do ("Não há dados do jogo no seu PC."), and the save and load pages'
header shows CARREGAR or SALVAR alone, without the PS2's slot labels the pack's picture has in the English HARD DISK's
place: again for that pack's catalog and files alone. The map screen's area names, which the pack drew in the
European Spanish release's layout, are cut as that layout wants ("Castelo abandonado", not "Verlassen...ndonado"). Nothing on your disc or in your saves changes, and with
**Translation** off the game is as it was. The pack's files are the USA release's, so the European release plays
without it.

## Features

### Launcher

Use **LB/RB** or **L1/R1** to cycle through pages. Press **D-pad right** on a sidebar entry to enter
that page, **A / Cross** to select a setting, and **B / Circle** to go back. On a slider, left and
right adjust the value. The keyboard's arrow keys and **Escape** work too.
`CastlevaniaLauncher.exe` checks your graphics (whether they have the Direct3D 12 the game draws with, as the game picks
them: the high performance GPU first; `CV_NO_D3D12=1` shows the warning anywhere) and your game files (the USA or
European `default.xbe` by its hash, or a disc image, each copy named by its release), adds a disc image to `assets` for
you (a hard link on the same drive, otherwise a copy), and has every setting: the graphics card (Automatic, the
fastest, or any with Direct3D 12: on a laptop the one in the processor saves battery), display mode, resolution,
v-sync, widescreen, render scale, anisotropic filtering with quick presets, the HD texture pack, FPS counter, pause on
focus loss, the settings menu key, the button layout, the keyboard's keys and the European release's language. Changes are saved as you
make them; **Play** starts the game, with the executable of the release it found. With copies of both releases in
`assets`, a list beside **Play** chooses which one it starts (`release = "CastlevaniaEU"` or `"Castlevania"` in
`castlevania.toml`, which `Castlevania` and `CastlevaniaEU` started by themselves follow too, handing the game to the
other's executable; without it each plays its own release, the USA one by default). Saves and logs are a click away.
`--page controls` (or home, display, graphics, view, textures, game, files) opens it on that page. It looks like the game's menus: navy with fog
and a teal band, page names on orange banners, the chosen option on a green bar, boxes framed in light blue, Palatino
for the game's serif. Its home page has the title logo from your HD texture pack (else the name in gold), the game's
crest (made from your own copy, as the icon below is: on Linux and in a release, which have no icon, the launcher
makes it itself), and under **Play** the pack's row: how many pictures the `textures` folder has, with the switch for them,
or a button that opens the folder when it has none. The files are looked at again whenever the launcher comes back to
the front, so a pack copied in meanwhile shows.

**Desktop shortcut** (the Game page's **Create**, from 1.14.1) puts a shortcut to the launcher on your desktop with the
game's crest as its icon. A release's programs have no icon in them, as they pack nothing of the game, so the icon is
a file the launcher makes from your own copy, beside itself: `castlevania.ico` on Windows; on Linux `castlevania.png`,
with an entry in the applications menu (`~/.local/share/applications`) and a copy on the desktop where there is a
Desktop folder.

The launcher speaks English (the default), German, Spanish, French, Italian, Brazilian Portuguese and Russian: the
dropdown with the globe at the bottom of its sidebar switches it at once (`launcher_language` in `castlevania.toml`:
`en`, `de`, `es`, `fr`, `it`, `pt-BR` or `ru`; **Reset to defaults** keeps it). The in-game settings menu speaks the
same language (from 1.15): the game reads it as it starts, and follows a change at once when the launcher is kept open
beside it. The game itself stays in its own language (the European release's choice, or English). Every phrase is in
`src/common/words.h`, which the launcher and the settings menu share, a row per English phrase with its
translations; a phrase the launcher shows without a row there does not compile, nor does a row that lacks a language.
`--check-fonts` checks that every letter of every phrase, in each language, is in the fonts the launcher writes it
with (a missing one shows as ?) and says which are missing; `install.py` runs it on every release.

### Quitting from the game

Choose **Quit** at the bottom of the title menu or the pause menu on either disc release.
The entry and its confirmation follow the game language. They use **Sair** when the Brazilian Portuguese
translation is active. Changing the launcher language alone leaves them in the game's language.
Press **Up** from the first entry to reach it directly. An unlocked **Sound Select** stays available above Quit.
The confirmation starts on **No**. Move left to **Yes** and press **A** to exit, or press **B** to go back.
With the default keyboard controls, use **W** to move up, **A** to move left, **Space** to confirm and **L** to cancel.
Quitting during play discards progress since the last save.

### Settings Menu
Press **F10** in game for the settings menu, or click both sticks in (**L3 + R3**) on a controller. The key can be
changed in the launcher (Game tab), for keyboards where F10 needs Fn or is taken by another program. Every change
applies at once and is saved to `castlevania.toml`. Its pages are the launcher's (Display, Graphics, View, Game,
Controls, Tools), each in the launcher's sections: since 1.15 Display has the screen, widescreen and HDR; View the
camera and distance, the camera (its inversions and the New camera) and the mouse, then the movies; Controls the
controller, movement and the keyboard. The menu stands at the screen's right; drag its title bar with the mouse to
move it anywhere within the game's picture (it cannot be dropped partly outside it, and a smaller window or another
display mode keeps it inside). It stays where it was dropped until the game is closed, or until **Reset to defaults**
puts it back. While the menu is open the game gets no input but a controller's
right stick, which turns the camera, to look at what a setting changes; Escape, the menu key or L3 + R3 closes it. A
controller runs it all: the d-pad (or left stick) moves and A chooses, LB and RB turn its pages, B or Start closes it,
and the buttons held as it closes do not reach the game. By Calm-Consideration41.
**Quit game**, at its foot between Reset to defaults and Close (a power sign where its words do not fit), closes the game as closing its window does, after a question (No first): progress since the last save is lost. For a controller alone in full screen (issue 39).
**Return to title**, beside Quit game (a house where its words do not fit), goes back to the title screen as holding Back + Start does, whether that setting is on or not, after the same kind of question; at the title it is greyed out.

### Display
- **Any Resolution** - Renders at your display's resolution instead of 640x480.
- **Display Modes** - Fullscreen, borderless or windowed, with vsync.
- **Frame skip** - If demanding graphics settings slow the game down, open **Display** in the launcher or
  F10 menu and turn on **Frame skip**. The game still processes input and gameplay on every step. It draws fewer
  frames when needed to aim for 60 updates per second. The FPS counter shows rendered frames and game speed
  (100% at normal speed). For smooth camera turns, aim for **60 drawn FPS** as well as **100% game speed**.
  If the camera still stutters at 100% speed, try lowering **Render scale** one step. On Windows, frame
  generation can smooth motion between rendered frames.
  Frame skip leaves movies alone at normal speed. Turning it off restores your saved FPS cap.
  It starts off by default (`frame_skip = false` in `castlevania.toml`).
- **Widescreen** - Under Display, choose **16:9**, **16:10** (including Steam Deck at 1280×800),
  **21:9** (2560×1080), **32:9** (5120×1440) or **Auto**. Auto uses the selected resolution or, at desktop
  resolution, the current monitor. It fits displays such as 3440×1440 without bars. Widescreen works from 3:2
  and Auto goes up to 32:9. The game shows more of the world at the sides without stretching it. Choose **Off**
  for the original 4:3 picture. For movies, **Fit** keeps the full picture and **Fill** crops the top and bottom
  on ultrawide displays.
- **Minimap** is off by default. Enable it in **Display** in the launcher or the F10 menu (`minimap = true`).
  The yellow arrow points the way you face. Blue rooms are explored, red rooms are save points and green rooms
  are warp points. An area map shows additional rooms in gray. The map follows you on the current floor and
  hides during cutscenes, dialogue, loading and menus. It works in 4:3 and widescreen.
- **HUD at the Screen Edges** - In widescreen the health bar, its numbers, the icon at the bottom left and the
  message box at the bottom right sit in the screen's corners, as they do on a 4:3 screen, instead of at the corners
  of the 4:3 middle (on by default; `hud_edges = false` keeps them in the middle). Menus, the map and story scenes
  stay as they are. A draw goes with a piece of the HUD only when it touches one of the piece's own draws, not
  merely its outline: the Innocent Devil's panel is an L, its column of devils and the row of the devil's abilities
  along the bottom, and through 1.11.1 the second line of a steal's words ("¡Ha robado / Instr. ceremonial!") lay in
  the corner between them and went to the left edge with the panel, once the devil had two abilities (issue 19).
- **No Overscan Streaks** - The rows a TV's overscan used to hide at the top and bottom of the picture no longer
  smear; the frame fills the screen.
- **HDR** - Off by default. On a display with HDR on in Windows, or in a Linux desktop (Wayland: KDE Plasma 6, GNOME
  48 or later, a Steam Deck's gamescope), fire, magic, light and the other brightest parts of the picture shine
  brighter than the rest, up to the peak brightness set; the scene brightness sets the rest. On Linux the game sends HDR10 and tells the
  desktop its peak and scene brightness; the desktop does not tell the display's own peak, so 1000 nits stands for it
  until one is set. By Calm-Consideration41 (on Linux, this fork's).

### HD Texture Packs
Optional: without a pack the game draws its own textures, as on the Xbox. Texture packs made for PCSX2 work as they are:
put a pack's replacement pictures (`.png` or `.dds`) in a `textures` folder beside the game (folders inside it are
fine). The launcher's home page says whether that folder has a pack and how many pictures, with a switch to turn it on
or off before you press Play (also on its Graphics page, with the size pictures load at; in `castlevania.toml`,
`texture_pack = false` turns it off). The Xbox release kept the PS2's textures, so each one is matched by the same
hashes PCSX2 names the pictures by. Pictures load in the background with full mipmaps, scaled to the size set in the
launcher (1024, 2048 by default, or full size). Paletted textures are replaced; region (`-rWxH`) and true colour
pictures are not used yet. With Panda_Venom and Stan21's pack, 96% of the textures the game draws have a picture (1,926
of the 2,000 met in a sweep of every room, 96.8% of their area). Of the rest, some are not in the pack (two round stone
doors, a few effects) and some the Xbox changed (the save screens say HARD DISK where the PS2's say MEMORY CARD; the
HUD's icons have NEW! labels and the d-pad of its own), so the PS2's picture would be wrong for them.
`tools\texpack\upscale.py` makes pictures for those from the game's own textures (see
[tools/cvtest/TESTING.md](tools/cvtest/TESTING.md)): 48 pictures for the 24 textures, which put in `textures` cover the rest of that sweep; the [HD extras](#hd-extras) pack has them. The switch applies at once, the launcher's before
**Play** or the settings menu's while playing (a game started without the pack reads its pictures' names in the
background first); the size pictures load at applies from the next start.

### Graphics
The F10 menu greys out settings that have no effect and keeps their values for when they apply again.
Sharpening works with FSR or TAA. DLSS leaves it off. Lighting strength requires full ray tracing, so it stays
grey when only ambient occlusion is traced.

For full-speed play, check that the game can sustain **60 FPS** with frame generation off. Test in a busy room
while turning the camera. Save rooms turn off ambient occlusion and can run faster. Frame generation adds
in-between images and uses some GPU time. The game still needs to finish each update in about 16.7 ms.

- **Native Direct3D 12 Renderer** - The game's Direct3D 8 calls, fixed function stages and paletted textures are
  drawn natively.
- **Render Scale** - 50% to 200% of the output height. Above 100% the game supersamples. At 200% both dimensions
  double, so the image has four times as many pixels. DLSS or FSR can start from a smaller 3D scene, but still
  have to produce that large image. If the game slows down at 200%, try 150% or 100% before reducing texture
  quality. The texture size limit only affects pictures larger than that limit.
- **Anisotropic Filtering** - Up to 16x, on the game's own textures too: they have no mip levels, so a floor or
  wall seen at an angle shimmers in the distance without it; with the HD pack, whose pictures have mip levels,
  it keeps them sharp there instead.
- **Ambient Occlusion** - Soft shadow where surfaces meet: in corners, between stones, under ledges and where feet
  touch the floor (`ambient_occlusion`: 0 off, 1 low, 2 high). It is worked out from the 3D's depth before the
  anti-aliasing smooths it. It also works with anti-aliasing off.
- **Ray Tracing** - Off by default. Requires Windows, anti-aliasing and a DXR 1.1 graphics card such as an NVIDIA
  GeForce RTX, AMD Radeon RX 6000 or newer, or Intel Arc. In the launcher, choose **AO only** to trace ambient
  occlusion or **Full** to add path-traced lighting. In F10, these choices are **Ambient occlusion** and
  **Ray tracing**. They correspond to `ray_tracing` values 1 and 5. Off is 0. Traced ambient occlusion needs
  the separate **Ambient occlusion** setting on Low or High. Full lighting works with it off.
  The game reads the old setting of 7 (lighting and reflections) as 5. Each frame, the vertices the game's own draws put on
  the screen are gathered into an acceleration structure (the world as drawn, characters posed as they are), with
  each draw's picture and texture pack material. Cut-outs (railings, leaves, grates) are seen through where their
  pictures are.
  - *Ambient occlusion* is traced instead of guessed from the screen: each pixel sends rays over its surface, so what
    is off screen or behind something still shades, and an edge's shadow does not end where the screen's view of it
    does. It is off in the save rooms whatever the setting (the port tells one by its pool's glowing water): every
    pixel's rays there meet the statues' facets or the throne, and their grain changed with the camera's every turn on
    the walls and the statues, which no gathering of it over the frames settled.
  - *Lighting*: the light the room's surfaces throw onto each other. Each pixel, at half the 3D's size, sends two
    rays over its surface, takes on the colour of what they meet as the game drew and lit it, and throws it back in
    its own colour: the courtyard's water lights the carved wall and gargoyle above it in blue, a torchlit wall warms
    the floor before it, Hector picks up the light around him. A filter across its neighbours on the same surface
    smooths it, and the anti-aliasing gathers it over the frames. It comes with the ray traced ambient occlusion.
    It takes the place of the flat fill the game's artists lit each room with rather than adding to it: a surface
    gets the light it gets above the room's average (the room's over the frames since it came in, so a turn of the
    camera does not pump it), raised in the light's own hue against the room's (a surface that gets more of the room's own
    light is raised in white: the room's colour is in its fill already), and gives up a share of the game's own as it
    gets less (by the square of how far short it falls, so what the rays reach little, a corner or a cliff, keeps its
    picture's detail rather than going to black), so a room keeps the brightness the game gave it while its light
    comes from where the rays say: the glow by the water, the shade in a corner. **Lighting
    strength** (`ray_tracing_lighting`, 0% to 200%, 100% by default) sets how strongly it shows. Reflections take the
    place of the share of a surface's own colour they stand for (its Fresnel share: little head on, most at a glancing
    angle) rather than adding to it, too.
    - *Lights*: what the game adds onto the frame as light, a torch's flame, a glow, a spell in Hector's hand, lights
      the room too. Each pixel samples one of them a frame (picked among a few by how strongly each lights it) with a
      ray toward it for its shadow, so a character between a torch and the wall throws one. Each light is known from
      frame to frame by where it is (up to 128 of them), whatever picture it is drawn with and in whatever order: its
      light grows in over about half a second once it has been there a third of one, so a sword's swing, a hit's
      sparks and a spell's burst throw none while a torch, a lamp and a lava golem's glow throw all of theirs; the
      point a pixel settled on follows its light as others come and go; and a light that leaves the screen goes on
      lighting what is in view for twenty seconds, so a torch just out of view still lights the wall beside it (the
      twelve brightest of those remembered: every pixel weighs each of them, and a save room's hundreds of sparkles
      drifting out of view had filled all 128 and made the lights most of the lighting's cost there).
      Flames and glows the game draws as flat sprites are put back into the room at their own depth (the game depth
      tests them against the room, so that is where they are: a flame at its bracket, a brazier's fire on its stand),
      four fifths as bright as the room's own (an effect more than a lamp: a cloud of motes tints the wall behind it);
      a haze over the whole view is no light, and the glow a character is drawn with (the embroidery on Hector's coat)
      is its look, not a lamp. Their light is light above the room's own, so the room's average leaves it out: a torch
      brightens its wall without the rest of the room dimming to make up for it. Which light each of a pixel's
      candidates is on is picked for a tile of 8 x 8 pixels together, the point on it for the pixel (each pixel keeps
      its own choice from frame to frame): a wave of pixels then reads one light's vertices and picture rather than
      one each, which in the save room, 94 lights listed, was half of the lighting's cost. The bounce rays gather
      the light of the glows they pass through on their way (the save room's water glowing on the stone around its
      pools); of a picture drawn as hundreds of sprites the scene holds 48, the listed and then every so many-th of
      the rest, each standing for those between (the 800 sprites overlapped over the pools, and a ray through them
      visited most of their acceleration structure).
    - *Sky*: outdoors, a ray that leaves the room upward brings the sky's colour as the frame shows it (the more the
      higher it heads, as much as the frame shows sky: none indoors), so the open air lights what faces it and an
      arch or a ledge shades what lies under it. The sky as the frame last showed it is held through a room's
      change and fades out over a minute while none is in view (the bridge before the courtyard, entered from the
      courtyard, has its sky from the first frame: measured afresh in each room, its planks were dark looking along
      the bridge and bright once the camera had tilted up past the sky cards to the open sky). It is the open air's
      light over the whole room, so it counts in the room's average (left out, every surface open to the sky lay
      above the average and a drawbridge or a canyon was raised to twice its brightness).
    - *Light shafts*: the air catches the lights' light on its way to the eye: a torch's glow in the air, cut by the
      bars before it. Only lights drawn in 3D light the air (a fountain's spray, motes and a glow's sprite drawn flat
      filled whole rooms with a grainy, sparkling haze). Marched at a quarter of the frame's size, smoothed, gathered
      over the frames and laid over the frame as a glow, never a fog: a little light at most, and less where the frame
      is already bright (a fountain's falling water and a ghost's body are large lights, and their air washed the
      room out). The game's own fog stays as it was (the sky's light in the air is
      left out: outdoors it laid a haze over every open place, which washed the courtyards out and turned the door's
      blur white).
  - *Reflections* (in the renderer, no longer offered in the menus): a surface with a texture pack's material maps reflects what its mirror direction meets, that
    draw's picture lit as the game lit it, blurred as its roughness spreads the rays. The HD pack's maps are rough all
    over (about 0.8, no metal), too rough to reflect anything, so the port gives the pack's iron (railings, gates)
    a metal's gloss and its dressed stone a worn polish that shows at a low angle; a manifest's `reflect_roughness`
    and `reflect_metalness` set a material's own. Water is a smooth mirror with water's Fresnel, rippled by a few
    slow waves laid in the world (they stay put as the camera moves): the courtyard's pool reflects its gargoyles and
    the balustrade above it. Characters' metal shines too: Hector's armour, gauntlets and sword, an enemy's blade and
    gold trims, told by their pictures' colour (grey steel, gold), their cloth, leather and skin left matte.
  - *Character shadows*: Hector, the enemies and the Innocent Devils cast soft shadows on the floor and the walls
    around them (the game drew none), from a light above and a little to one side, the same way in every room, which
    only the characters block, so the ceiling does not shade the room. They come with the ray traced ambient
    occlusion. A character to the rays is a draw by a skinned program, and Hector's sash and the tails of his coat
    besides, cloth the game moves itself and draws as plain meshes: as meshes of the room's they threw red light on
    the floor under him and trailed it as he walked.
  - **DLSS Ray Reconstruction** is on by default when available. In the launcher or F10 menu, open **Graphics**
    and look under **Lighting and detail**. Turn it off to use the built-in filters while keeping ray tracing
    and DLSS anti-aliasing or upscaling. This can be considerably faster. Compare fine details in motion.
    The switch is available on Windows with NVIDIA DLSS and an active ray-traced effect. For traced ambient
    occlusion alone, set Ambient occlusion to Low or High. If you just selected DLSS in the game, it may need
    a restart first. The game keeps your choice (`dlss_ray_reconstruction` in `castlevania.toml`) even when
    the switch is greyed out. It works independently of frame generation.
  - *Denoising* with Ray Reconstruction reduces the rays' grain as DLSS anti-aliases.
    Each frame it is given what every pixel's surface is, traced through
    the room at the 3D's full size: its picture's colour, its normal (bent by a texture pack's normal map), roughness
    and specular colour, and how far its reflection's ray went. It takes the light as the frame's colour over the
    surface's own, so the bounce lighting's haze is smoothed while the stone's carving stays as sharp as its picture.
    It needs Streamline's DLSS-RR files (`sl.dlss_d.dll`, `nvngx_dlssd.dll`), which the launcher's DLSS download now
    brings with the rest (a download from before asks to be made again).
    With AMD FSR or with Ray Reconstruction off or unavailable, the port's own denoiser takes all three before the
    anti-aliasing. The bounce lighting and the ambient occlusion go through the port's own with Ray Reconstruction
    too: the lights' samples left to it alone flickered on the walls they lit, and the ambient occlusion's grain (8
    rays a pixel at half size) changed with the camera's every turn in the Abandoned Castle's save room, where every
    ray meets a statue or the throne (`XBE_RT_AO_GATHER=0` leaves it to Ray Reconstruction, as before). Each
    surface's light is gathered over the frames, followed to where the frame's motion says it was
    a frame before (taken only from the same surface: what a character or the camera uncovers starts afresh, so
    nothing trails behind them):
    - the bounce lighting over up to 24 frames, then smoothed across its neighbours on the same surface by how much
      it still varies, a little where the frames have settled it, more where they have not;
    - the ambient occlusion over up to 16, held within what the pixel's neighbours show this frame, so a character's
      contact shadow moves with them rather than trailing behind;
    - the reflections over a few frames on a mirror-like surface and up to 12 on the roughest that still reflects
      (a reflection slides over its surface as the eye moves, so a sharp one keeps little history and needs little),
      held within this frame's neighbours the same way, then smoothed as widely as the surface's roughness blurs it.

    Together they cost about 0.55 ms at 1080p on a GeForce RTX 5080.
  - *Sampling*: the rays' directions, the lights' candidates and the shadows' points are spread rather than drawn at
    random (a low-discrepancy sequence from a blue-noise start of each pixel's own, each frame's points after the
    frame before's), so a texel's few rays cover its hemisphere and its neighbours' errors cancel, which the
    denoisers settle faster. The eye's ray through each pixel is traced once, by the guides, and the ambient
    occlusion and bounce lighting take their surface from it. Above 1080p's pixels the ray traced ambient occlusion
    is worked out at half the 3D's size, with 8 rays a pixel (`XBE_RT_AO_SCALE` sets it): at 4K its rays from every
    pixel took most of the ray tracing's time, and the bounce lighting's rays were halved to make room. A
    character's shadow by a lamp falls from the lamp the bounce lighting has settled on for that surface, so it
    holds still rather than flickering between two lamps.

  All of it costs about 3 ms a frame at 1080p on a GeForce RTX 5080 (the screen space ambient occlusion 0.4 ms), and
  about 3.7 ms at 4K with DLSS Balanced.
  The settings' **Ray tracing** choice is the path traced lighting (`ray_tracing_quality` 3, the default). The key
  in `castlevania.toml` alone, not a control, also takes 0 low, 1 medium and 2 high, for slower graphics cards
  (AMD's, Intel's, a handheld's): low lights the room with one ray a pixel at a third of the frame's size, reaches
  less far, sends fewer ambient occlusion rays at half the frame's size, reflects only the smoothest surfaces and
  leaves the light shafts out (about 1.1 ms on the RTX 5080 at a handheld's 1920x1200); medium is between; high is
  the bounce lighting above, one bounce. 1.8.10 to 1.9.1 offered these as a choice and saved it (2, high, by
  default); 1.9.3 sets a settings file saved by any release before it to 3 once, at the first start of the launcher or
  the game (`settings_version` 1 written with it), and keeps a value set by hand after that. **Path traced** does all High does and lights the room as a path tracer
  would: one path a pixel at 0.71 of the frame's size, each followed two bounces through the room. At each place a
  path lands it takes the light of one of the room's lights (a torch, a brazier, a glow, picked by how strongly it
  lights that place, with a ray toward it for its shadow) and of the sky where a ray leaves the room, and where it
  ends it takes the light the game's artists painted there, standing for every bounce after (at the second surface
  it meets, or the first where the second ray leaves the room). The game's own flat light is then kept only an
  artists' share (0.45 at Lighting strength 100%, less as the strength rises), and the rest of each surface's
  brightness is what the paths brought set against the room's average, in the light's own hue: a brazier's purple
  spreads over the floor around it and fades with the distance, a corner that nothing reaches goes dark, and the
  light falls off from the lamps as light does. About 4 ms a frame at 4K with DLSS Balanced on the RTX 5080 in the
  castle's rooms (High's 3.5), 6.5 in the Abandoned Castle's save room, the costliest room (a 4K frame there 11 ms;
  it was 19.5 before the lights' sample picked per tile and the glows' sprites were thinned, above). A room the
  rays find no light in at all (one whose walls are skinned meshes, which the bounce rays pass) is left as the game
  drew it, at every quality.
  The frame's scene goes into the acceleration structure as a few merged geometries (the world's solid draws, its
  cut-outs, its glows, the characters', the water), built back to back: a thousand geometries a frame had cost the
  build more than its triangles. `perf-run.bat` beside the game starts it with the SDK's timings on and leaves
  `logs\perf-report.log` when it is quit: how long each part of a frame takes on that machine, the frames the
  ray tracing's scene was built for, and the room's average the bounce lighting holds. That average is eased from
  frame to frame, so one pixel of one frame that came out not a number would have held it there, and the lighting
  off, until the ray tracing was turned off and on: the passes keep such pixels out, and the average is read back
  each frame and the lighting started over should it ever go bad (said in the log).
  The shaders are compiled to DXIL by the Windows SDK's `dxc` when the port is built; a build without it, or a card
  without DXR 1.1, keeps the screen space ambient occlusion.
- **Field of View** - 100% (the game's, which each room's camera sets) to 200%, a wider view as the number goes up;
  the in-game menu shows the view's angle as you move it. It holds through a room change's fade-in; story scenes
  keep the game's framing (`fov = 130`).
- **Draw Distance and Fog** - How far the world is drawn (the game's, 1.5x, 2x or 4x) and how far out its fog and
  darkness start (the game's, 1.5x, 2x, 4x, or none). **Far View** sets both to 4x (`draw_distance = 400`,
  `fog_distance = 400`). Rooms the game fogs heavily open up most; a room's far scenery can end where its fog used to
  hide it. The skies are painted strips, clouds and moons the game placed far out (the Abandoned Castle's rampart
  has a moon 45,000 units out, its fog ending at 39,000); they look as the game shows them with the fog pushed out
  too, their pictures repeating across them as on the PS2 (before 1.8.0 they were read stretched, which showed as
  smears and the strips' edges). The doors' arrows, the three pyramids by a door, are drawn at any distance (1.8.4 to
  1.9.1 took them for glow cards of the sky and hid them while either was pushed out). On the Abandoned Castle's
  rampart, with the camera turned up to the moon, the arrows by its door show as a faint square over the moon, which
  the game's own view never has behind them.
- **Anti-Aliasing** - Off by default. Smooth, steady edges on the 3D, gathered over the frames: AMD FSR on any
  graphics card, NVIDIA DLSS on a GeForce RTX (from the game's next start once chosen), their files downloaded by the
  launcher's Graphics page from AMD and NVIDIA (the game loads them only signed by AMD or NVIDIA, the launcher checks
  their SHA-256). On Linux AMD FSR 3 on Vulkan, built into the game from AMD's FidelityFX SDK (an unofficial Linux
  build of its 1.1.4, patched by this port), on any graphics card; where it can't run, this port's own TAA in its
  place (`XBE_TAA=1` chooses that). And NVIDIA DLSS on Vulkan through NGX, which NVIDIA's own Linux driver brings, on
  a GeForce RTX: the launcher's Graphics page downloads NVIDIA's DLSS SDK files from NVIDIA (about 60 MB, each checked
  against its SHA-256), and the game links itself to them on your PC with its compiler folder's clang, as it builds
  its code, so this port's download carries nothing of NVIDIA's. On another driver (Mesa's NVK, or an AMD or Intel
  card) AMD FSR takes DLSS's place. The HUD and menus stay sharp. By Calm-Consideration41 (on Linux, this fork's).
- **Upscaling** - The 3D drawn below the screen's resolution and rebuilt to it by the anti-aliasing: Quality (two
  thirds across), Balanced or Performance (half), for a higher frame rate on a slower graphics card or a handheld.
  - **DLSS preset K** is on by default for DLSS **Performance** on GeForce RTX 20 and 30 series cards on Windows.
    It can save considerable GPU time and video memory at high render scales. Fine detail in motion may look
    different. Select DLSS and Performance in the launcher or F10 to see the switch. Turn it off for NVIDIA's
    automatic selection. Driver overrides can affect which model runs. Ray Reconstruction uses its own model.
    Other cards, DLAA, Quality and Balanced keep their previous behavior.
- **Sharpening** - FSR's and the TAA's, 0 to 100% (30% by default).
- **Ambient Occlusion** - Off by default. Soft shadow where surfaces meet, Low or High, from the 3D's depth: with
  anti-aliasing it is smoothed over the frames too. By Calm-Consideration41.
- **Frame Generation** (Windows) - A frame made between each two the game draws, AMD FSR 3 on any graphics card or
  NVIDIA DLSS on a GeForce RTX 40 or 50, from the next start. With enough GPU time this can turn 60 game frames
  into about 120 frames for display. At refresh rates such as 60, 144 and 165 Hz the game disables v-sync during
  generation to avoid slowing gameplay. G-SYNC or FreeSync can help prevent tearing. By Calm-Consideration41.
- **Material Maps and Surface Depth** - See [HD Textures](#hd-textures). By Calm-Consideration41.
- **Shader Cache** - The game stores compiled shaders in `cache/shaders` beside the game. It
  prepares common vertex shaders from your own game files during the opening screens, even on your first
  launch. On Windows, starting with full ray tracing also prepares lighting pipelines. You can play while
  this runs. New effects and rooms can still pause briefly while other shaders compile. Keep the cache so
  the game can reuse them. The Windows launcher can also prepare recorded graphics pipelines for a new
  card or driver.

### General
- **FPS Counter** - Optional, in the corner.
- **Pause on Focus Loss** - The game stops while another window is in front (on by default), and so does its sound,
  the looped ones too (the first courtyard's fountain).
- **Discord Status** – With the Discord desktop app running, your profile can show **Castlevania - Curse of Darkness**,
  the area, your level, Crazy or Trevor mode, whether the game is paused and the elapsed time. Both game regions
  use the same English status on Windows and Linux. No personal Discord application or sign-in inside the game
  is needed. To turn it off, uncheck **Game → Discord status** in the launcher or in-game settings, or set
  `discord_presence = false` in `castlevania.toml`.
  The game sends updates to the local Discord app without player names, saves or paths.
  To use your own [Discord application](https://discord.com/developers/applications), set
  `discord_application_id = "<ID>"` in the settings file or build with `-DCV_DISCORD_APP_ID=<ID>`.
  The image key defaults to `icon`. Use `discord_image` to choose another asset key or HTTPS URL.
- **Volume** - Master volume (`volume`) affects all audio. Music (`music_volume`) controls background music in
  menus and gameplay. Movie volume (`movie_volume`) controls the full soundtrack of pre-rendered movies, including
  dialogue and music. Sound effects (`effects_volume`) include voices in real-time scenes. Each slider ranges
  from 0 to 200% and defaults to 100%, including Movie volume in older settings files. Loud sounds can clip above 100%.
- **Movie Brightness** - The game draws its movie frames in the PS2's colour, where 0x80 grey stands for full, and on
  the Xbox that wants the texture stage's doubling, which its other 2D pictures have and the movies' do not: on the
  console they played at half their brightness, the HD movies too. Here they play as bright as the movies' own
  pictures; `movie_full_brightness = false` in `castlevania.toml` keeps the console's.
- **Fixed Text** - The European release's Spanish status screen says Hielo and Oscuro: its list's last letters for
  Hielo took Oscuro's "o" too (Hieloo) and Oscuro had none (Oscur), on the console as well.
- **Lament of Innocence Save** - As the PS2 game did when it found a Lament of Innocence save on the memory card:
  a Moai to pick up at the far end of the room behind the first courtyard, beside the potion, for completing the
  item list (the launcher's or the in-game menu's Game page; `lament_save = true`).
- **Devil chart progress** (`devil_chart_progress`, off by default) shows the summoned Devil's hidden progress on its chart. Stronger enemies give more points toward ordinary abilities. A target shown alone as `/200` belongs to a later ability.
- **Evo Crystal Multiplier** - Each Evo Crystal an Innocent Devil takes counts 2, 4 or 8 times toward its evolution
  (1x by default: once, as in the game; the launcher's or the in-game menu's Game page; `evo_crystals = 8`). A devil evolves
  once it has enough crystals of one kind (40 to 100, by its form; the kind is the weapon Hector fought with), so the
  late forms come much sooner: at 8x a devil 8 short of its evolution takes it with the next crystal. Only the count
  changes: the evolutions and what the devils learn are the game's.
- **Level 1 Skeletons give no EXP** - As in the first PS2 release, the level 1 Skeletons give Hector and the
  summoned Devil 0 EXP instead of 1 (off by default; the launcher's or the in-game menu's Game page;
  `skeleton_no_exp = true`), so Evo Crystals and the Devil's ability progress can be gathered from them without either
  levelling up. Their drops, crystals, ability points and the enemy list's count stay the game's (issue 40).
- **Crazy Mode and Trevor Mode** - Name a new game `@CRAZY` for Crazy mode (harder enemies) or `@TREVOR` to play as
  Trevor Belmont, with his whip and sub-weapons. The game takes these names only once it has been beaten; here they
  work from the start. The `@` is on the last row of the name screen's letters. A beaten game is still not recorded
  in your save.

### Player HP and Cheat mode

Hector, Crazy and Trevor can reach **9,999 HP**, including in New Game+. Normal level-ups and HP increases
can now take you past 999. Loading an older save keeps the HP it recorded. The pause menu fits four digits
and the HUD stops growing wider at 1,000 HP. Its fill still shows the fraction of HP remaining.

Press **F10** or click **both sticks together** during play, open **Game** and turn on **Cheat mode**.

- Keep player HP, subweapon hearts or the summoned Innocent Devil’s hearts full independently.
- Turn on **Luck 999** to set the player's Luck to 999. Your normal Luck returns when you turn it off.
- Choose **1×, 2×, 5× or 10×** EXP from defeated enemies for the player and summoned Devil.
  Level 1 Skeletons still give zero if you enabled that option.
- Set the **Gold multiplier** separately to **1×, 2×, 5× or 10×** for gold pickups.
  Buying, selling and the **Add gold** button keep their usual amounts.
- Press **Add gold** for 10,000 gold or **Increase max HP** for 50 HP per press during gameplay.
  Each stops at the limit of 9,999,999 gold or 9,999 HP.

Cheat mode starts off. Turning it off or quitting resets its switches and both multipliers.
**Saving keeps the gold, EXP and HP you gained.** Use a separate slot to keep your original progress.

### New Game+

Save after the ending. Once a slot shows **CLEAR**, **New Game+** appears at the top of the title screen.
The cursor starts on **Continue**, even on a new profile.

1. Choose **New Game+**. On the **Load** screen, select a completed Hector, Crazy or Trevor save.
2. Choose a different slot. The game highlights an empty slot first, if one is available. You can also
   replace another save. The original completed slot is protected.
3. Check the mode, difficulty and slot numbers. Confirm **Yes** to start. For an overwrite, **No** is
   selected by default. The new run keeps the completed save's name. Use **Continue** and the new slot
   to resume it.

Use **A** (Cross on the PlayStation layout, **K** on the default keyboard) to select and **B** (Circle or
**L**) to go back. To use a different name, choose **New Game**, enter the name, highlight the completed
save and press **Y** (Triangle or **I**). This shortcut requires an empty destination.

Hector keeps his level, EXP, equipment, inventory, gold, Devil Shards and all Innocent Devils, including those
with Julia. His party and the selected Devil carry over. When all seven pockets are full, a new story Devil
takes the last pocket and Julia keeps its previous occupant. If the entire roster is full, make room at
Julia's shop and revisit the room to collect the new Devil. Crazy mode stays Crazy. Trevor keeps his whips,
selected subweapon, HP, hearts and stat upgrades.

The story, key items, exploration, clock and movement abilities start fresh for that mode. A new cycle qualifies
for New Game+ again once you finish it and save after the ending.

On the **Load** screen, **NG+1** marks the first replay, **NG+2** the second, and so on. Original runs have no
cycle marker. A save marked **NG+6** is on its sixth replay, even though difficulty stops increasing at **5/5**.

**Difficulty** appears on the confirmation screen. It rises for five replays, with the biggest increases
on the second and third. You can keep starting new cycles after **5/5**.

Early enemies get a larger boost to HP and attack to account for the gear you bring back. Normal and
Trevor share the same progression, with a gentler attack boost for weak enemies in Trevor's campaign.
Crazy starts from its own enemy stats and scales more steeply. Your equipment and level never change
the scaling. The Bestiary reflects the current run's HP and keeps the original levels. Enemy defense,
EXP, drops and Innocent Devil ability points stay the same.

### Controller
Supports Xbox, PlayStation and Switch controllers, with hot plugging and rumble.
- **Button Layout** - Xbox, or PS2: the PS2's button icons (□ △ ○ ×, L1 L2 R1 R2) and its shoulders, L1 resetting the
  camera and R1 guarding, L2 and R2 locking on (the launcher's or the in-game menu's Controls page; `button_layout = 1`;
  it changes at once, in game too). Every controller takes the layout (1.10.2). The game takes the buttons of all four
  controllers together, and a controller seen twice, a PlayStation controller and the Xbox controller DS4Windows or
  DualSenseX makes of it, used to press both layouts at once: R1 guarded and turned the lock-on off, L1 reset the camera
  and changed the target.
- **Controller detection** - The desktop launcher and game both use SDL, including native PlayStation and
  Switch controllers. On Windows the launcher accepts input from any connected gamepad while focused.
  If SDL finds no controller, the game also checks XInput directly.
- **A controller seen twice** - `logs\castlevania.log` names each controller plugged in. Two for one (the controller
  and a program's copy of it) still give the game each press twice, sometimes a frame apart, which can turn a toggle
  such as Lock-On ON/OFF on and off again: hide the controller from games in that program (DS4Windows: Hide DS4
  Controller, with HidHide).
- **Stick Response** - PS2 (the default), or Xbox. The Xbox release cuts each stick axis to 0 by itself under a
  third of its throw, before the game makes the stick a direction, so near up, down, left or right Hector walks
  straight along them (within 20 degrees at full tilt, 42 at half), and a walk starts at a third of his speed. The
  PS2 setting lets the axes through as the PS2 did, and the game's own round dead zone counts: he walks any way the
  stick points, from a slow walk up (the in-game menu's Controls page; `ps2_stick = false` for the Xbox's).
- **Invert Camera** - Left / right and up / down apart: the right stick (and the camera's keys, and the mouse) move
  the camera the other way (the launcher's or the in-game menu's View page; `invert_camera_x`, `invert_camera_y`).
- **Lower Hector in frame** (`camera_framing = 0`) moves Hector down by up to 20% of the picture height.
  Try 10% with a wider field of view to see more of the room above him. This works with either camera.
  Zero keeps the original framing. Menus and story scenes keep their own views.
- **New camera (experimental)** (`new_camera = false`) moves closer near walls so you can keep turning.
  Hector and his weapon fade when they block the view. The camera also checks for walls during lock-on
  and keeps its heading during impact shake. Leave this off for the game's original camera.
- **Lock-on tilt** (`lock_tilt = false`) requires **New camera**. Move the right stick, camera keys or mouse
  vertically to look up to 25° higher or 20° lower while targeting an enemy. The camera stops descending
  near the floor so you can keep looking up. Switching targets or releasing lock-on resets the tilt.
  All three settings are on the **View** page in the launcher and the in-game menu.
- **Rumble** - As on the PS2: the game drives a PS2 controller's two motors, the large one at 256 speeds and the
  small one on or off. The Xbox release made both of the controller's motors one value from either, so the small
  motor's "on" (1 of 255) that the game sends right after the large one's speed left nearly nothing; on the console
  the large one's still got out first, as its requests were slower. Here the large motor drives the left (heavy)
  motor and the small one the right, and the controller gets the motors as each frame leaves them.
- **Sprint** - Click the left stick in (L3), or press its key (Left Shift at first), while Hector walks: he sprints until you let go of
  the stick, at 1.25, 1.5 or 2 times his walk (off by default; the launcher's or the in-game menu's Controls page;
  `sprint = 150`). Only his walk speeds up, its animation with it, so his steps keep up with the ground: his guarded
  walk, the dodge, jumps and attacks, every enemy and the game's clock keep their pace. The game has no use of its own
  for the stick's click, in either button layout; L3 with R3 is still the settings menu.
- **Sprint Stays On** - With it on, a click of L3 (let go), or of its key, turns the sprint on and the next one off:
  Hector keeps sprinting when he stops, so each walk is a sprint, through the settings menu and from room to room,
  until the next click (off by default; the Controls page; `sprint_stays = true`). Off, the sprint ends once you let go
  of the stick.
- **Speed-up** - Click the right stick in (R3), or press its key (Tab at first): the whole game runs at 2x (the default) or 4x until you
  click it again (the launcher's or the in-game menu's Controls page; `speed_up = 4`, or `0` for no speed-up). A
  fast-forward sign and the speed show at the screen's top right while it is on, and every start begins at the game's
  own speed. At 2x or 4x the game normally draws every second or fourth frame. Frame skip can reduce that rate
  further during gameplay to aim for 120 or 240 updates per second. The pause menu’s play time stays in real
  time at either speed. The game has no use of its
  own for R3, in either button layout; L3 with R3 is still the settings menu, and leaves the speed as it is.
- **Play time** - The pause menu's Time, kept in each save, counts the real time played by the PC's clock: the game
  counted its frames, so it ran fast with the speed-up and slow on a PC that draws fewer than 60 frames a second. A
  pause of over a quarter of a second where the game does not tick (a loading screen, the window behind others)
  counts as a frame, as the game counted it. It goes up to 999:59:59 (the game stopped at 99:59:59), and the pause
  menu and the save and load screens show its hours whole (the game kept them to a byte: 999 hours showed as 231).
- **Back to the title** - With the setting on (off by default; the launcher's or the in-game menu's Controls page;
  `title_combo = true`), hold Back and Start together for a second (Select and Start in the PS2 layout, Backspace and
  Enter on the keyboard) to return to the title screen. Unsaved progress is lost. While both are held,
  the game gets neither button, so its pause menu and map do not open first.

### Keyboard
The keyboard plays as player 1 while the window is in front, alongside a controller. Its keys at first:

| Keys | Pad | What the game has the button do at first |
|---|---|---|
| W A S D | left stick | move |
| arrow keys | right stick | camera |
| K or Space | A | jump |
| J or the left mouse button* | X | attack |
| I | Y | ability |
| L | B | final attack, confirm |
| E or the right mouse button* | right trigger | guard |
| Q | left trigger | camera reset |
| Z | white (LB) | change lock-on |
| C or the middle mouse button* | black (RB) | lock-on on / off |
| Enter / Backspace | Start / Back | |
| numpad 8 2 4 6 | d-pad | |
| Left Shift | L3 | sprint |
| Tab | R3 | speed-up |
| Enter + Backspace, held | Start + Back | back to the title, with the setting on |
| F10 (changeable on the Game page) | L3 + R3 | settings menu |

\* With Mouse Camera on (see [Mouse](#mouse)).

Every one of them can be changed on the launcher's Controls page, or while playing on the settings menu's Controls page
(from 1.15), two keys for each: click a key, then press the one to use instead, or click the mouse button to use
(Escape cancels, a right-click clears a key; with a controller in the settings menu, A on a key waits for the key, X
clears it and B stops the wait). A key given to one action leaves the action that had it, **Default keys** puts them
all back, and **Reset to defaults** does too. The settings menu's key is not taken: it stays the menu's. A key changed
in the settings menu plays at once, and the game does nothing with the key while it is being chosen. A key changed is
saved in
`castlevania.toml` as `key_<name> = [first, second]` (Windows virtual key codes, the same numbers on Linux; 0 for
none), the ones left at their defaults not written: `key_move_up`, `key_move_down`, `key_move_left`, `key_move_right`,
`key_camera_up` (and down, left, right), `key_a`, `key_x`, `key_y`, `key_b`, `key_rt`, `key_lt`, `key_white`,
`key_black`, `key_start`, `key_back`, `key_dpad_up` (and down, left, right), `key_sprint` and `key_speed_up`. With the
launcher kept open beside the game, a key changed there reaches the game at once.

The keys press the controller's buttons, and the game's own Controller Config (in its Options) decides what each
button does: change an action's button there, and its key goes with the button. That menu is also where a controller's
buttons are changed.

### Mouse
**Mouse Camera** (off by default; the launcher's or the in-game menu's View page; `mouse_camera = true`): while
the game window is in front and the settings menu closed, the mouse is held in the window and hidden, and moving it
turns the camera, the view the way the mouse moves (right turns it right, up looks up), as a mouse does on a PC.
**Mouse Sensitivity** sets how far, from 10% to 500% (`mouse_sensitivity = 100`: 0.12 degrees for each of the mouse's
counts, so an 800 DPI mouse moved an inch turns it about 96 degrees). The settings menu, or the window behind others,
gives the pointer back.
**Mouse Smoothing** (`mouse_smoothing = 0`) sets how the play camera follows the mouse: at 0% the picture follows
at once, and higher values ease it in. This setting applies when New camera is on and leaves the right stick as it was.

The mouse turns the camera itself, as far as it moves: a slow move turns it slowly and precisely, a fast one as fast,
with no top speed between them (since 1.14.0; before, it went through the right stick, which the game turns at most
1.9 degrees a frame, so a fast move felt slow and a fling of more than 60 degrees turned 60). A controller's right
stick, or the camera's keys, turn it at the same time. The invert settings turn it the other way too.

Its buttons press what the keyboard's list (the Controls page) gives them, as keys do: at first the left one attacks, the right one guards
and the middle one (the wheel, clicked) locks on (the second keys of attack, guard and lock-on on / off). On the
launcher's Controls page, click a key, then click the mouse button to use on that key (the left, right, middle, 4 or
5). The mouse's buttons press only with Mouse Camera on, so a click that brings the window to the front presses
nothing.

The wheel changes the enemy locked on (since 1.14.0): a notch up or down goes to the next one, as the game's Change
lock-on button does (the game has the one button for it, so both ways go to the next). The game tracks the enemy.
With **New camera** and **Lock-on tilt** enabled, move the mouse up or down to change the viewing angle while
keeping the selected target.

### Miscellaneous
- **Boot Splash** - Place a `splash.png` (or `.bmp`) beside the exe to display a splash screen at launch.
- **Crash Dumps** - Written to a `CrashDumps` folder beside the exe.

## Requirements

### To Play
A release needs nothing installed on a fresh Windows but the graphics driver:

- **Windows** 10 (version 1703 or later) or 11, 64-bit.
- **GPU** with Direct3D 12 (feature level 11_0), and its driver. Direct3D 12 is part of every Windows 10 and 11, but
  works only where the graphics chip has a driver for it: NVIDIA GeForce 600 series (2012) or newer (the 400 and 500
  series got it only in their last drivers), AMD GCN cards, Radeon HD 7700 to 7900 (2012) and later, or Intel's 4th
  generation Core graphics (Haswell, HD 4200 to 4600 and Iris, 2013) or newer. A PC with only older graphics, such as
  the Intel HD 3000 or 4000 of a 2011 or 2012 laptop, runs Windows 10 but not the game, which says "Direct3D 12 could
  not be started". To check: `dxdiag`, the Display tab's **Driver Model** must be WDDM 2.0 or higher (its System tab
  says DirectX 12 on every Windows 10, whatever the graphics).
- **CPU** with SSE4.2 and POPCNT, as the game code is compiled for x86-64-v2: Intel since the first Core i (2008),
  AMD since Bulldozer (2011). The graphics are the stricter limit on old PCs.
- **Disk**: about 0.2 GB for the release, and 0.2 GB more once the first start has built the game code (it wants
  1 GB free to start; its ready page can delete the compiler folder afterwards), besides your game: 3.1 GB as a disc
  image, 2.9 GB extracted (a whole dump of the European disc is 7.8 GB).
- **Your copy of the game**, the USA or the European release (see [Required Game Version](#required-game-version)).
- Optional: a controller (Xbox, PlayStation or Switch; the keyboard plays too), an HD texture pack and HD movies (on
  the N editions of Windows with Microsoft's Media Feature Pack).

The zip includes the Visual C++ runtime (`msvcp140.dll`, `msvcp140_atomic_wait.dll`, `vcruntime140.dll` and
`vcruntime140_1.dll`). It also includes the recompiler, Clang and LLD to build the game code on first launch.
Windows 10 and 11 provide Direct3D 12, the shader compiler (`d3dcompiler_47.dll`), XAudio2 and the C runtime
(UCRT). You can play offline from the first launch.

### To Play on Linux
- **Linux**, 64-bit, with glibc 2.35 or later (Ubuntu 22.04 or later, Debian 12, Fedora, Arch, SteamOS and the like),
  on X11 or Wayland.
- **GPU** with a Vulkan driver: your distribution's Mesa drivers for AMD and Intel, or NVIDIA's own. The same graphics
  as on Windows run it (NVIDIA GeForce 600 series, AMD Radeon HD 7700, Intel HD 4200 and newer).
- **CPU** with SSE4.2 and POPCNT (x86-64-v2), as on Windows.
- **Disk**: about 0.4 GB for the release (its compiler folder is most of it), and 0.2 GB more once the first start
  has built the game code (it wants 1 GB free to start; its ready page can delete the compiler folder afterwards),
  besides your game.
- The C++ runtime (`libstdc++.so.6` of GCC 12 or later) and `libz.so.1`, which every desktop Linux has.

### Linux Compared to Windows
Windows has much better graphics support than Linux. Linux has been tested far less: in WSL only (Mesa's dozen over
Windows' own graphics drivers), never yet on a Linux PC's own drivers. Linux gets the port's fixes and its other
features (the game, widescreen and the HUD at the corners, texture packs with their material maps, HD movies, ambient
occlusion, the controls, the launcher and its updates), but not the graphics extras that are hard to bring to it.

Not on Linux:
- **Ray tracing**: the traced ambient occlusion and bounce lighting, water reflections, characters' shadows, the sky's
  light and light shafts, and NVIDIA DLSS Ray Reconstruction. The Linux build draws through vkd3d, which has no
  DirectX ray tracing.
- **Frame generation**, by AMD FSR 3 or NVIDIA DLSS (and NVIDIA Reflex with it).
- **Preparing graphics pipelines ahead of time**. Both platforms prepare common vertex shaders at startup.
  Windows also prepares previously recorded graphics pipelines. On Linux the game builds each pipeline on
  first use, which can cause a pause when a room or effect first appears.

On Linux, but less tested:
- **AMD FSR 3** anti-aliasing and upscaling: tested in WSL only.
- **NVIDIA DLSS** anti-aliasing and upscaling: it needs NVIDIA's own driver, and has not been tried on it yet.
- **HDR**: not yet shown on a Linux desktop in HDR.

### To Build
On a fresh Windows, install:

1. [Git for Windows](https://git-scm.com/download/win). CMake fetches the libraries below with it too.
2. [Visual Studio](https://visualstudio.microsoft.com/) 2022 or newer (Community is free) with the workload
   **Desktop development with C++** (the MSVC tools and the Windows SDK), and from Individual components
   **C++ Clang tools for Windows** and **C++ CMake tools for Windows** (CMake and Ninja). `build.bat` offers to add
   these two if they are missing.
   Visual Studio's Clang is enough (19.1 builds and plays). [LLVM](https://github.com/llvm/llvm-project/releases) from
   llvm.org (`winget install LLVM.LLVM`) is used instead when it is installed in `Program Files\LLVM` (23.1 tested).

The first build also needs an internet connection: CMake downloads [SDL](https://github.com/libsdl-org/SDL) 3.4.16,
[toml++](https://github.com/marzer/tomlplusplus) 3.4.0, [Dear ImGui](https://github.com/ocornut/imgui) 1.91.0,
[Zydis](https://github.com/zyantific/zydis) 4.1.1 and [xxHash](https://github.com/Cyan4973/xxHash) 0.8.2. The build
takes about 1 GB of disk (`out` and `generated`), besides the game's 2.9 GB in `assets`. Python is not needed to
build or to make a release; an ISO is extracted with PowerShell, which Windows has.

### To Test
Only for the tests in `tools\cvtest` (see [tools/cvtest/TESTING.md](tools/cvtest/TESTING.md)):

- [Python](https://www.python.org/downloads/) 3.11 or newer (tested with 3.14), with **Add python.exe to PATH**
  ticked in its installer. The tests use its standard library alone. On Linux also Xvfb, xdotool, ImageMagick and
  Weston (the regression suite's Wayland test).
- For `--judge` and a step's `"ask"`: the [Codex CLI](https://github.com/openai/codex), signed in. For
  `--judge=jev-latest`: a TypeSafe API key.

## Building

On Linux, see [Building on Linux](#building-on-linux).

### 1. Install the Tools
See [To Build](#to-build).

### 2. Clone the Repositories
Clone this repository and the SDK beside it, then apply this port's SDK patch:

```
git clone https://github.com/jmafort/CastlevaniaCOD-PC
git clone https://github.com/TGP482/XboxXBERecomp XboxXBE-Recomp
git -C XboxXBE-Recomp checkout 91146ff
git -C XboxXBE-Recomp apply ..\CastlevaniaCOD-PC\sdk-patches\xboxxbe-recomp.patch
```

### 3. Add the Required Game Files
Put your disc image (`.iso`) in the `assets` folder, or the extracted disc: `default.xbe` with the `data`, `movie` and
`sound` folders beside it. With only a disc image there, `build.bat` first extracts its files into `assets`
(`tools\extract_iso.ps1`, a minute or less), as the build reads `default.xbe`. That is the USA release's.

The European release's executable is built too when its `default.xbe` is in `assets\eu` (out of its disc image, for
its SHA-1 and its code; `config\game_eu.toml` is its config). To play it from the build, put its disc image in
`assets` beside the USA files: `CastlevaniaEU.exe` finds it there. `release.bat` needs both xbes.

### 4. Build the Project
Run `build.bat`. The first build recompiles the game and takes a while. `Castlevania.exe` and
`CastlevaniaLauncher.exe` are written to `out\build\release`, with the game code built in. Their icon, made by
`tools\xbe_icon.cpp`, is the game's crest in white on a black disc. It comes from your HD texture pack's 512x512
picture of it (the PS2 menu's, with its ring of runes at the larger sizes), or else from the crest on the Xbox
dashboard, 128x128 in your `default.xbe`. A release has no icon, as it packs nothing of the game; its launcher makes
the same crest from your files when it starts (`src/common/crest.h`, which the icon is made with too), from the pack's
picture or your copy's `default.xbe` (in `assets`, or in a disc image there), as the Linux launcher does.

### 5. Make a Release
`release.bat 1.0.0` writes `out\release\CastlevaniaCOD-PC-1.0.0.zip`: `Castlevania.exe`, `CastlevaniaEU.exe` and the
launcher, built in `out\build\package` (the `package` preset: no icon, and no DLL, the game code), the `compiler`
folder the exe's first start builds the game code with on the player's PC (without its `work` folder; both releases'
configs and import libraries), and the Visual C++ runtime. It checks that nothing of the game went into the package. `tools\cvtest\install.py` then tests the zip as
a player would install it (see [tools/cvtest/TESTING.md](tools/cvtest/TESTING.md)).

Before every release the whole regression suite passes on both platforms, on the commit released and with its
packages: `python -I tools\cvtest\suite.py --linux` runs it on Windows and then on Linux in WSL, and
`python -I tools\cvtest\suite.py --check` says whether both passed on what is checked out now (see
[tools/cvtest/TESTING.md](tools/cvtest/TESTING.md)).

### Building on Linux
With Clang, LLD, CMake 3.25 or later, Ninja and the headers SDL needs for X11, Wayland and sound (on Ubuntu:
`clang lld cmake ninja-build pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev
libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libpipewire-0.3-dev
libpulse-dev libasound2-dev libudev-dev libdbus-1-dev libvulkan-dev spirv-headers libjson-perl bison flex`), and
FFmpeg for the HD movies: your distribution's (`libavformat-dev libavcodec-dev libswscale-dev libavutil-dev`), or a
build of its own given to CMake with `-DCV_FFMPEG_DIR=<its prefix>` (the release's: FFmpeg 7.1.2 under the LGPL alone,
with only its H.264 and HEVC decoders, MP4 demuxer and swscale; `tools/linux/release.sh` has its configure line):

1. Build [vkd3d](https://dl.winehq.org/vkd3d/source/) 2.1 into a folder of its own:
   `./configure --prefix=$HOME/vkd3d --disable-tests --disable-demos && make && make install`.
2. Clone this repository and the SDK beside it and apply the SDK patch, as above.
3. Put the game in `assets` (extracted; `default.xbe` must be there), as above.
4. `cmake -S CastlevaniaCOD-PC -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang
   -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_FLAGS=-march=x86-64-v2 -DCMAKE_CXX_FLAGS=-march=x86-64-v2
   -DXBE_VKD3D_DIR=$HOME/vkd3d` (and for AMD FSR, `-DXBE_FSR_VK_DIR=<cache>/fidelityfx` once
   `tools/linux/fidelityfx.sh <cache>` has built it; without it the own TAA takes its place), then
   `ninja -C build Castlevania Castlevania_code CastlevaniaLauncher`. The generated
   code goes to `build/generated`, so a Windows build of the same checkout keeps its own. `Castlevania.so` is linked
   beside `Castlevania` with the game code; the game finds `assets` in a folder above it, or link one into `build`.

`tools/linux/release.sh 1.0.0` makes `out/release/CastlevaniaCOD-PC-1.0.0-linux.tar.xz` in a
[Podman](https://podman.io) container of Ubuntu 22.04 (`tools/linux/Containerfile`), so the release runs on glibc 2.35
and later: both executables and the launcher without the game code, vkd3d's and FFmpeg's libraries in `lib`, the
`compiler` folder
with LLVM's own Linux Clang and LLD, and the fonts. It checks that nothing of the game went into the package, as
`release.bat` does. `tools/cvtest/install.py` tests the archive as a player would install it, from Linux or WSL.
WSL's own Mesa has Vulkan on the processor only (llvmpipe, a few frames per second); Mesa built with
`-Dvulkan-drivers=microsoft-experimental` (dozen) draws on the PC's graphics card, picked with `VK_DRIVER_FILES`.

The Linux build is the Windows one's code: `runtime/linux` in the SDK has the Win32, D3D12 and DXGI names the shared
sources use (over vkd3d's headers), a swap chain of Vulkan images the renderer draws into and a blit presents, the
window and main loop on SDL, SDL's sound, PNG and BC pictures (stb), and the first start's build. The game code is a
library linked without a C runtime, as on Windows: the recompiler writes `x86_host_stubs.cpp`, through which the
executable reaches the library's bodies, and the link's version script keeps global only the names the executable
overrides (`cmake/xbe_hooks.cmake`, the list in `compiler/<exe>.hooks`).

How the port works inside and what it changes in the SDK are in [docs/port-notes.md](docs/port-notes.md);
the tests, in [tools/cvtest/TESTING.md](tools/cvtest/TESTING.md).

## Known Issues
- Only the first areas have been tested so far, in both releases.
- Linux has been tested in WSL (Ubuntu 26.04) only, on an NVIDIA GeForce RTX 3060 and an Intel Iris Xe through
  Mesa's dozen (Vulkan on Windows' Direct3D 12), on X11 and Wayland: both releases install, build their game code and
  play the new game, widescreen and room tests at 60 frames per second on the RTX 3060, with the same pictures as on
  Windows. It has not been tried on a Linux PC's own graphics drivers yet.
- Windows has much better graphics support than Linux: ray tracing, frame generation and the shaders prepared ahead
  are Windows' alone, and Linux's AMD FSR 3 (1.8.6) was tested in WSL only (see
  [Linux Compared to Windows](#linux-compared-to-windows)).
- NVIDIA DLSS on Linux is new (1.8.7) and not yet tested on NVIDIA's own Linux driver: in WSL, where the card is
  Mesa's dozen, its download, the game's link to it and the switch to AMD FSR were tested, and DLSS itself ran there
  through NVIDIA's NGX, but not in the game. If it does not run, `logs/castlevania.log` says why (and NVIDIA's own
  logs are in `logs/ngx`); `XBE_DLSS_LOG=1` adds NVIDIA's lines to the game's log.
- HDR on Linux is new (1.8.5): its picture was tested in WSL, where the desktop has no HDR, but not yet shown on a
  Linux desktop in HDR.
- A player saw water and sky textures not looping as they should. It has not been seen here yet: the courtyard's
  fountain and the rampart's sky scroll on, with the HD texture pack and without it. Which room, and a picture or a
  clip, would help (in an [issue](https://github.com/jmafort/CastlevaniaCOD-PC/issues), or on the port's Reddit
  thread).
- Nothing in a release is code-signed (the port's programs, nor the Clang and LLD of the LLVM project). Windows 11's
  Smart App Control, where it is on, may block such programs; that is untested.

## Legal

This is a personal, non-commercial fan project, made for preservation and interoperability. It has nothing to do
with Konami Digital Entertainment, Microsoft or any other company: it is not affiliated with, endorsed by or
sponsored by them, and it is not an official product. Nothing here is sold.

- This repository and its releases contain only original source code, configuration and documentation, the port's
  own runtime, and the LLVM compiler. They contain **no** game assets, game code (original or recompiled), disc
  images, BIOS, keys or Xbox SDK libraries, and none may be added. `assets`, `generated` and all build output are
  excluded by `.gitignore`; `release.bat` refuses a package with game files or objects in it.
- `config\game.toml` and `config\game_eu.toml` list addresses and names of functions in each release's executable,
  as `src\common\release.h` does for the port's own code. They contain no code from it.
- You need your own copy of the game, the USA or the European Xbox disc, as an `.iso` or its extracted files. This
  project does not provide one, nor tell where to get one.
- The HD texture packs linked under [HD Textures](#hd-textures) are their makers' own work, made for the PS2 game.
  They are not part of this repository or its releases, which neither host nor include any of their pictures. The
  same goes for the HD movie pack linked under [HD Movies](#hd-movies), which is made from the game's movies.
- AMD's FidelityFX and NVIDIA's DLSS and Streamline libraries are not in the Windows release either: the launcher
  downloads them from AMD's and NVIDIA's own releases, under their licences, which it saves beside them. The Linux
  release has AMD's FSR 3 upscaler built into the game from the FidelityFX SDK's source (MIT), its licence in
  `THIRD_PARTY.txt`; NVIDIA's DLSS SDK files are downloaded by the launcher from NVIDIA's own GitHub, under NVIDIA's
  licence, which it saves in `licences`, and the game links its bridge to them on your PC
  (`compiler/ngx/cv_ngx.cpp`, this port's, is the one source file in the release).
- The recompiled code is generated on your own PC from your own copy of the game. `Castlevania.dll`, and an
  executable from `build.bat`, are for your personal use only. Do not distribute them, generated code or game files.
- The cover at the top is fan art made for this project with an AI image model, after a screenshot of the port's
  Abandoned Castle rampart. It is not Konami's artwork.
- Castlevania and Curse of Darkness are trademarks of Konami Digital Entertainment. Xbox is a trademark of
  Microsoft Corporation. All other trademarks belong to their respective owners and are used only to identify the
  game this port works with.

The source in this repository is released under the [GNU General Public License v2.0](LICENSE). The SDK patch in
`sdk-patches` modifies
[Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) and is under its MIT License, Copyright (c) 2026 TGP482.
Each release has the licences of everything else in it in `THIRD_PARTY.txt`, and LLVM's in `compiler`.

## Credits

- [CastlevaniaCOD-PC](https://github.com/Pazzi7054/CastlevaniaCOD-PC) by Pazzi7054, the port this repository is a
  fork of.
- [Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482, the recompiler and runtime this is built on.
- [Miasma of Gloom](https://github.com/illum1nerdi/Miasma-of-Gloom) by illum1nerdi for controller navigation in
  the launcher, muted automated tests and the original work on Quit in the title and pause menus.
- [Castlevania-COD-Recomp](https://github.com/Neguchads/Castlevania-COD-Recomp) by Neguchads, for its findings in the
  game: Hector's shadow on the 4X multisample grid, and the addresses of the camera, maps, rooms and enemies; and for
  the Brazilian Portuguese pack and its layout, which [Translations](#translations) reads, and the game's text lookup.
- HNNEWGAMES, STR Brasil, MATTH dubs and Os Aristocratas do Giz Vermelho for the PS2 game's Brazilian Portuguese
  translation and dub.
- Calm-Consideration41 (PlatinumMimic) for the field of view, draw distance and fog settings, the HUD at the screen's
  corners, the PS2 stick response, the inverted camera and the rumble; and for the HD movies and their pack, the
  material maps and surface depth and the textures v4, HDR, AMD FSR and NVIDIA DLSS anti-aliasing, upscaling and frame
  generation, ambient occlusion, 16:10 widescreen, the settings menu by controller and the launcher's new pages.
- [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) and
  [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) (their headers, MIT) for loading FSR and DLSS.
- [FFmpeg](https://ffmpeg.org) (LGPL 2.1), which plays the HD movies on Linux.
- The HD texture packs' makers: Panda_Venom and Stan21
  ([HD Remaster](https://gbatemp.net/threads/castlevania-curse-of-darkness-usa-hd-remaster.619688/)), VictorKratos
  ([VK Curse of Darkness](https://drive.usercontent.google.com/download?id=1rEeBsGLc93pQerT_7j-MwzT-otxhGZl-&authuser=0))
  and PlatinumMimic, Calm-Consideration41
  ([4K Texture Packs](https://buymeacoffee.com/platinummin/castlevania-ps2-4k-texture-packs)).
- [LLVM](https://llvm.org) for Clang and LLD, which releases bundle to build the game code on the player's PC.
- [vkd3d](https://gitlab.winehq.org/wine/vkd3d) (LGPL 2.1), which draws the game's Direct3D 12 with Vulkan on Linux;
  [stb](https://github.com/nothings/stb) for PNG files there; [Material Icons](https://github.com/google/material-design-icons)
  and URW's [P052](https://github.com/ArtifexSoftware/urw-base35-fonts) (AGPL 3.0 with a font exception) for the Linux
  launcher.
- [xxHash](https://github.com/Cyan4973/xxHash) (BSD 2-Clause) for hashing textures, and [PCSX2](https://pcsx2.net) for the texture
  pack naming its replacement pictures follow.
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN), the model `tools\texpack\upscale.py` makes HD pictures with
  for the textures the packs lack.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) for the overridable function layout and instruction hooks.
- [Zydis](https://github.com/zyantific/zydis) for decoding x86 instructions, [toml++](https://github.com/marzer/tomlplusplus) for the configs, [Dear ImGui](https://github.com/ocornut/imgui) for the settings overlay and [SDL](https://github.com/libsdl-org/SDL) for the window, input and controllers.
- [xemu](https://github.com/xemu-project/xemu) and [Cxbx-Reloaded](https://github.com/Cxbx-Reloaded/Cxbx-Reloaded) as references for the Xbox's hardware and API behaviour.
