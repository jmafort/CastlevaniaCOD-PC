# Testing

Automated gameplay and launcher tests mute their own output on Windows and Linux. They still open the sound
device and measure the mix. Set `CV_TEST_SOUND=1` to hear them. An explicit `XBE_MUTE` still takes precedence.
Normal play and manual `--record` sessions keep their usual sound.

- `python -I tools\cvtest\suite.py` is the regression suite: every feature of the port by its tests, listed in
  [SUITE.md](SUITE.md) with what each checks and what only a person can check, run one
  after another on this platform: the scenarios below on the dev build, then the release packages in `out\release`
  as a player installs them (`install.py` with each disc, `launcher_test.py`, `discs.py`). Scenarios that come after
  the same new game play in sessions, one game each (`cvtest.py --session`): the new game once, then each scenario
  from the courtyard where it starts Hector (warped back, healed, menus closed, the settings the one before changed
  put back), each still a test with its own report and its own log (the new game's and its own lines); tests of the
  same release, language, translation and pack share one where their order allows (SUITE.md, Sessions, with the
  tests played alone and why); `--alone` plays every scenario in a game of its own. `newgame.json` goes by the game's
  pages (the title, the name, the save's questions, the opening movie skipped as it plays), and `newgame-timed` keeps
  the old timetable as a test per release. On Linux the European release's other languages play where Linux can
  differ for a language (its own files); the rest are Windows-only, each with its reason (`LINUX_SAME`). `--linux`
  (on Windows) then runs it on Linux in WSL; `--tier` a tier of it (below; `--quick` is `--tier release`),
  `--only` and `--from` some of it. A
  test that needs what the PC lacks (a disc, the HD pack, a package) is skipped, and a run with one skipped is not a
  pass. This PC's discs and WSL setup are in `out\test\suite.json` (its format at the top of `suite.py`). A feature
  added gets a test there, with its areas and its tier. `--build <folder>` plays another build than this platform's
  own (a private one: every cvtest run, the graphics cards' listing and the record take it), `--packages <folder>`
  installs another folder's packages than `out\release`, `--linux-build` is the Linux half's build. On Linux a run first waits up to a minute for the sound
  server's socket (WSLg's comes some seconds after WSL starts its VM); without it, or with `SDL_AUDIODRIVER=dummy`,
  it says so once and in the summary, and fails the tests about sound (area audio) for that reason, unplayed.
- Tiers. **Smoke** (`runner`, `newgame`, `newgame-eu`): in every focused run. **Release** (`RELEASE_ROWS` in
  `suite.py`, about 30 tests): per release one shared game that boots, plays and touches each headline feature once
  (the sessions `usa` and `eu`), a save of the USA release loaded in the European one, the Brazilian Portuguese
  translation playing, the fixes of the last releases that bit twice (the lock-on marker, the pause menu's last
  column, the Spanish status names, the European release's Dullahan callback, Invincible Vase and skill selection), the localized cells where one
  language broke alone (Spanish), Back + Start's return to the title once (`title-combo`), and the packages as a player installs them (install, update, launcher, discs).
  **Weekly**: everything, one night a week. `suite.py --tier release` plays the release tier and what changed since
  the last release (as `--changed` would; `--since <commit>` another base, with no record); passed with nothing
  skipped on a commit without changes it records `out\test\suite-<platform>-release.json` (the commits, the
  packages' SHA-256, the build, the base and its tests), and `suite.py --check` wants both platforms' for the commit
  checked out, the packages in `out\release` and the release tier as it is now: a release needs both platforms.
  The weekly run (`--tier weekly`, or no option) records `out\test\suite-<platform>-weekly.json` whatever its
  result; `--check` says each one's age, commit and result, loudly when it is older than ten days or did not pass,
  and does not wait for it.
- Languages. USA, the European release in English and the Brazilian Portuguese translation play in every run. The
  European release's German, French, Spanish and Italian rows play one language a week in the weekly run, by the
  ISO week's number (`ROTATION`: weeks 47, 48, 49, 50 of 2026 Italian, German, French, Spanish): no state file, the
  run says which language this week plays and when each other one comes. The rows that exist because one language
  broke alone play every week whatever the rotation (`ALWAYS_LANGUAGE`, each with its reason: the Spanish status
  names, a steal's words and the gold words in Spanish, the Spanish lock-on marker, the pause menu's last column in
  Spanish, the Spanish subtitles). `--all-languages` plays all four (a month's languages in one run); the weekly
  record says which it covered and `out\test\suite-<platform>-languages.json` when each last had a full pass,
  which `--check` prints (loudly over 35 days or never).
- The weekly night, unattended: one command per platform, `python -I tools\cvtest\suite.py --tier weekly --linux`
  (Windows, then Linux in WSL), or each alone. With `--slot <folder>` it shares the PC's game slot with other runs:
  it takes the folder (an atomic mkdir, an owner.txt) for a chunk of `--chunk-minutes` (30) of tests, gives it back
  between two tests and leaves the others 30 s before asking again. Its failures are played again alone once
  (`--no-rerun` not): a test that passes then is a flake, one that fails again failed twice. In the morning
  `out\test\suite-<time>-<platform>\summary.md` starts with one line: the minutes it played (and with the
  waits for the slot), the language it played, what failed twice and what flaked; the table below has each test with
  its played-alone-again result. To schedule it for a night (Windows Task Scheduler, the user logged on so the game
  has a desktop): `schtasks /Create /TN CoD-weekly /SC WEEKLY /D SAT /ST 01:00 /TR "cmd /c cd /d <repository> &&
  python -I tools\cvtest\suite.py --tier weekly --linux > out\test\weekly-night.log 2>&1"` (with
  `--build` and `--linux-build` for builds other than this platform's own); Linux alone from cron:
  `0 1 * * 6 cd <repository> && python3 -I tools/cvtest/suite.py --tier weekly > out/test/weekly-night.log 2>&1`.
  A weekly run takes some 4 h 15 min on each platform here (projected from the measured tests, 2026-11-22: Windows
  244 to 254 minutes by the week's language, Linux 251 to 254), about 8 h 30 min for both one after the other; with
  the 1.15 package in `out\release` (its package tests no longer failing slowly against 1.14.1's) about 7 h 55 min.
- Focused runs, while working on a change: every test has one or more areas (`AREAS` in `suite.py`, the Areas
  column of [SUITE.md](SUITE.md): boot, saves, camera, lockon, widescreen, hud, texpack, translation, input-pad, ...).
  `suite.py --area camera,lockon` plays the smoke set (`runner`, `newgame`, `newgame-eu`) and those areas' tests;
  `suite.py --changed [<base>]` plays the smoke set and the areas of every file changed since base (by default the
  last release: its tag, else the commit that set the version in `CMakeLists.txt`), with the working tree's changes
  and new files: `PATH_AREAS` maps each file of the repository to its areas (a scenario or a route to the tests that
  play it, the SDK beside it to every rendering area and the boot, a file the whole game hangs on or that nobody
  mapped to the release tier, said so). Both print each file and what it chose before they start, and play an
  area's tests of the USA release, the European one in English, the Brazilian Portuguese translation and the rows
  that play every week: German, French, Spanish and Italian only for a change to what is language-specific
  (`LANGUAGE_PATHS`: translation.cpp, pc_text.cpp, widescreen.cpp's language sheets, game_info.cpp, the launcher's
  words.h; a changed scenario's rows are all played) or with `--all-languages`; the others are named as left to the
  weekly run. `--list` with them lists what they would play, without playing it; `--list` alone every test
  with its tier and areas. `runner_check.py` (areas) checks that every test has an area, every area a test and every
  file of the repository a place in `PATH_AREAS`.
- `python -I tools\cvtest\cvtest.py tools\cvtest\scenarios\newgame.json` plays a scenario in a test folder of its own
  (`out\test\<scenario>-<time>`, its own settings and saves) through `CV_PAD_LIVE`, checks the game state after
  every step (`src\common\telemetry.cpp`: map and room, Hector's position, HP, the camera, menus), the log and
  the screen, and writes `report.md` with a screenshot per step. Scenario format: the top of `cvtest.py`.
  `bot.json` has the test bot (`src\common\bot.cpp`) walk Hector to points and fight the knights of room 5.12.
  `--release eu` plays it on the European release (`CastlevaniaEU.exe`, its disc image in `assets`): every scenario
  here passes on both, and `--set game_language=5` (3 German, 4 French, 6 Italian) plays it in another language.
- A step fails when its screenshot could not be taken (a step that expects none says `"capture": false`; on
  Wayland there are none) or it ends with no game state, so an expect such as `not screen.flat` never holds of
  nothing; a sweep that finds no rooms fails the run; a step's own shot is in `shots` for its own expects. A click
  on the settings menu played again passes with a warning and is counted (the report's Click retries, the suite
  summary's column). A game that does not close within 8 s is killed: a failure in a test about closing
  (`"clean_exit": true`), a warning in the report's end row elsewhere. `python -I tools\cvtest\runner_check.py`
  checks all of this without the game (the suite's `runner`); `--cvtest <file>` checks another copy of the runner.
- `python -I tools\cvtest\cvtest.py --record <route> [--save <name>]` starts the game for play (the play folder's
  settings, keyboard and controllers) and records it; once the game is closed the recording becomes
  `tools\cvtest\routes\<route>.json`, a leg per room with the points walked, the jumps and B presses (doors,
  save points), the menus and message boxes as they were answered, and the fights that were won. A scenario step
  `{"route": "<route>"}` plays it back with the bot: `route.json`, and `first-save.json` (a new game to the first
  save room, a save there, the pause menu and the map). `keep-save.json` keeps that save, and `load-save.json`
  continues from it: one release's save loads in the other (both releases' saves are in `hdd\E\UDATA\4b4e002d`, the
  same title), which they do both ways.
- `--judge` has every screenshot judged by GPT-6 Luna through the Codex CLI (`codex exec`, on its sign-in;
  `tools\cvtest\judge.py`): what the screen shows, whether it rendered right, whether Hector is in it, about 4 s a
  picture. A likely defect, or a scene the game state disagrees with, is a warning in the report.
  `--judge=jev-latest` is quicker for long runs such as sweeps: Jev (TypeSafe, the key in `TYPESAFE_API_KEY` or a
  `.env` file named by `TYPESAFE_ENV_FILE`) screens every shot in about 0.35 s and Luna looks again at those it
  flags (`--review=none` for Jev alone). `tools\cvtest\bakeoff.py` builds the labelled set (shots from test runs,
  rendering defects planted in some) that Jev, GPT-6 Luna and Haiku 5.5 were compared on.
- `perf.json` stands 5 s in the heaviest rooms with the SDK's timings (`XBE_PERF`) and ends its report with them:
  the frame rate, the renderer's milliseconds a frame, the game thread's in D3D calls and waiting on the renderer,
  the draws. A scenario's `"perf": true` times any run; `"shader_cache": "<name>"` keeps its compiled shaders for
  the next run with that name (a test starts cold otherwise). `saveroom.json` stands ten seconds in the Abandoned
  Castle's save room, the costliest room the ray tracing has met (its hundreds of glow sprites), and `saveflick.json`
  shoots it six times two frames apart for its flicker; `flesh.json` takes the Garibaldi Temple's flesh room and
  two beside it, which the bounce rays find no light in; `f10room.json` opens the settings menu while playing
  and goes on to the next rooms. The save room
  in motion: `savemove.json` (Hector walks each way), `savepan.json` (the camera panned left and right on the right
  stick, eight shots two frames apart each way), `saveslow.json` (panned at a sixth of the stick) and `saveslow1.json`
  (the same, the shots one frame apart); `cmp\noise\savecells.py`, `savesame.py` (two runs of the same path at the
  same frames: their difference is the lighting's randomness) and `saveboil.py` (the motion taken out block by block)
  read them.
- A step's `"ask"` puts a question about its screenshot to GPT-6 Luna, with named answers an `expect` can check.
  `buttons.json` asks which controller's icons show at the courtyard door and on the controller settings page;
  `--set button_layout=1` runs it with the PS2 layout (`--set` changes any setting for a run).
- `CV_TEXPACK_MISSES=1` logs each texture the HD pack has no picture for, once, as a pack would name it; set to a
  folder instead, it also saves each there as a PNG under that name, with the PS2's alpha as PCSX2 dumps it, so an
  upscaled copy in `textures` replaces it. `CV_TEXPACK_CENSUS=1` logs every texture the game uploads, once, with
  its format, size and what the pack made of it (a picture, none, or not looked for: the pack has P8 pictures only).
  `CV_TEXTURES=<folder>;<folder>` reads pictures from those folders instead of `textures`, a picture in an earlier
  one in place of one with the same name in a later one: pictures tried out beside a pack without changing it. A
  picture in a `CastlevaniaCOD-PC-HD-extras` folder gives way to any other of the same name, wherever it is (the
  extras fill what a pack lacks, never its own art), and of two others the first by path is drawn, the same on
  Windows and Linux (`texpack-extras`). The extras' folder is one named exactly that, anywhere on the picture's
  path, the `CV_TEXTURES` folder's own path included (`texpack-extras-nested`); a folder only containing the
  name is a pack's. Folder names outside the Windows code page are read as they are (`texpack-names`,
  `texpack-names-live`; a scenario's `fixture` makes such a folder for its run, `{fixture}` in its env).
  `CV_TEXPACK_BINDS=1` has the telemetry's `texpack` say which textures the room's 3D draws drew since it
  loaded, how many of them the pack matched and how many the renderer drew with its picture (`room`), and the largest
  picture bound and at what size; `CV_TEXPACK_WATCH=<name>=<texture>-<palette>,...` follows those textures by name
  (`watch.<name>`: draws, those with the picture bound since the pack was last switched, the picture and its sizes);
  `CV_TEXPACK_BINDS=2` also logs each picture's first bind in a room (any other value, 0 among them, is off).
  Bound there is the picture handed to the renderer and the draws of that texture after: should the renderer
  fail to make its GPU texture (or a material map) it draws the game's own and the count does not see it.
  What was drawn is read from the frame (`texpack-drawn`, `tools/cvtest/probe-courtyard`).
- `CV_MODS=<folder>` looks for the translations in that folder instead of `mods` beside the game (the suite's
  `translation`, `translation-nodub` and `translation-eu` play the Brazilian Portuguese pack from the folder
  `out\test\suite.json` names as `translation`). The game logs the pack's files as each is first read in place of
  the disc's, and where its texts went.
- `tools\texpack\upscale.py make` makes a picture for each texture `CV_TEXPACK_MISSES` saved: upscaled 4x, the
  pack's scale, by an AI model (RealESRGAN_x4plus; Python with PyTorch, its docstring has the setup). Where the pack
  has the PS2's picture of a texture the Xbox changed in part, as for the save screens' HARD DISK and the HUD's
  icons, it keeps that picture and takes from the upscale only what the Xbox changed: the parts that differ
  throughout from the pack's picture shrunk (not only along edges, as wherever the pack's art was redrawn), in most of
  the texture's colourings; and where in the result a strong colour lies over a texel not of it, the texture's own
  colour, as the pack's upscale of a sheet of icons runs each into its neighbours: the line the HUD draws under
  "Player" took the pure green of the letters above it in the colouring it is drawn with (found by pictures of one
  colour each, in `CV_TEXTURES`, telling which colouring each part of the HUD is drawn with: the frame and that line
  223ff5, "Player" 2c928c, the HP bar 66d55d). Cut-out shapes and text are upscaled with their colour weighted by
  alpha, so the key colour under their transparent texels (often a green) does not run into their edges; soft
  effects take half of the model's colour and half of a smooth resize, the model giving smoke a texture it does not
  have. `CV_UPSCALE_CPU=1` keeps the model off the GPU, as while a game has it. `upscale.py calibrate` measures
  models against the pack's own pictures of the same textures (`kAliases`' and those): of
  RealESRGAN_x4plus, UltraSharpV2, GTAV textures (RGT, and its dither model) and GameAI 2.0, RealESRGAN_x4plus came
  closest by far (31.2 dB on average, 45 dB on one, the others 26.7 to 28.7), the pack likely made with it, so its
  pictures look like the pack's. They are the game's art, as a pack is: they stay out of this repository. The
  menus' text is pictures too (the words, digits and panels of the pause menu's pages, the title screen's menu, the
  loading and save screens: 71 sheets the pack never covered, seen with `CV_TEXPACK_MISSES` on cvtest's
  `pausemenu`), so the same run makes them sharp, with the pack's own redrawn pieces placed in where it has them;
  `tools\texpack\clean_menu_bars.py` then redraws the pause menu's button bars' ends, painted ragged in the game's
  sheets, as a smooth fade (its docstring says which two sheets draw a bar, and how).
- `widescreen.json` keeps the screens widescreen reaches the sides of: the pause menu, the map, and with a route
  step's `"box_shots": true` each box on the first-save recording (the save point's, and the Memorial Ticket's
  dimmed panel when the first enemy drops it).
- `filters.json` checks that render scale and anisotropic filtering change the picture, with the HD pack and without
  (`--set texture_pack=false`). Hector stands on the drawbridge while each is changed live, as the in-game menu
  changes it (the live entry `set=<setting>=<value>`; one read only at the start is an error there), and a step's
  `"measure"` takes the edge strength of parts of the view (`screen.edges.<name>`; `shots["<shot>"]` has an earlier
  step's screen). With the pack 50% halves it, 200% adds two fifths and filtering a half or more; without it 50%
  takes nearly half, while 200% and filtering take a tenth to a third away, the shimmer of textures without mip
  levels smoothed. Two shots with the same settings are the same.
- `moai.json` walks a recording (`routes/moai.json`) to the far end of 5.0 and asks whether the Moai floats there and
  what the pickup's notice says: the Moai with `--set lament_save=true`, nothing without it.
- `trevor.json` and `crazy.json` type `@TREVOR` and `@CRAZY` on the name screen of a game never beaten and play into
  the first courtyard: the game's mode (`mode`, 2 and 1, with the save's `name`) and Trevor's hearts and sub-weapons
  in the shots. `newgame.json` checks that a plain name gives mode 0.
- `lockon.json` locks on (Black, the game's Lock-On ON/OFF) to the Executioner of room 5.2 with him off the middle of
  a widescreen: its marker, drawn from the HUD's sheet at him, stays where the game puts it while the HUD goes to the
  screen's corners. The telemetry's `wide` says how far widescreen moved the marker and the HUD as last drawn. With
  `--release eu --set game_language=5` it plays in Spanish, whose HUD sheet ("PS" for HP) is a picture of its own.
- `lock-twin.json` plays one controller seen twice in the PS2 layout (the SDK's virtual controller and its twin,
  `XBE_VIRTUAL_PAD=2`) against the two knights of room 5.12: locked on, R1 and L1 keep the enemy locked on (the
  telemetry's `lock`, the actor), L2 changes it and R2 lets it go.
- `python -I tools\cvtest\launcher_test.py <release .zip or .tar.xz, or a build folder> <USA disc> <European disc>`
  installs a release as `install.py` does, with one disc and then both, and drives the launcher by window messages (on
  Linux, on a virtual display) where it says its controls are (`CV_LAUNCHER_STATE`): with one disc no list beside
  **Play**; with both the list, the European release chosen and saved, **Play** starting `CastlevaniaEU`, which
  finds its disc; the home page in Russian; and each executable started by itself following `release`, or playing
  its own release without one. A game started is ended once its log says which disc it plays.
- `python -I tools\cvtest\install.py out\release\CastlevaniaCOD-PC-1.0.0.zip <your .iso, or an extracted disc>`
  installs a release as a player would and plays it: the zip extracted into a new folder in TEMP (outside the
  repository, where the game could find this PC's `assets` or `textures`), the game linked into its `assets`, every
  program and DLL in it checked to load from the package or Windows alone (the Visual C++ runtime does not count, a
  fresh Windows has none), then `Castlevania.exe` started in an environment of Windows' own variables only, its
  first start building the game code, and `newgame.json` (or the scenario given) played there. The report is
  `out\test\install-<scenario>-<time>`, the checks and the first start before the steps.
- `tools\run_test.ps1 -Name x -At 10,20 -Env "CV_PAD_SCRIPT=@tools\scripts\newgame.txt"` runs the game, screenshots
  it at the given seconds into `tools\shots`, and closes it. It copies the screen, so keep the game window in front;
  give `CV_PAD_SCRIPT` a full path, the game runs from `out\build\release`.
- `CV_PAD_SCRIPT` presses buttons on a timeline (see `src\common\keyboard.cpp`).
- `XBE_VERBOSE=1` logs info lines to `logs\castlevania.log`; with `XBE_CAPTURE_DIR` set, F3 saves a frame with its
  draw list (each draw's state, its textures and shaders), as does the live entry `0:capture` at a step's start.
