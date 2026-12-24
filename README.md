# JVPPBPort (Jonnisvibes PPB Port)

A full-table static view port of *Pokémon Pinball: Ruby & Sapphire* (Game Boy
Advance) for **Windows**, **Android** and **iOS** (iPhone and iPad), built on the
[pret decompilation](https://github.com/pret/pokepinballrs).

Instead of the camera scrolling up and down the table, everything is shown
all at once, like Space Cadet Pinball.

**This program contains no assets from the original game.** It needs your own
copy of the US game (a ROM file), which you choose the first time you start it.
The program takes what it needs from the ROM and keeps it in its data folder.

Fan project, not affiliated with or endorsed by Nintendo, Creatures, GAME FREAK
or The Pokémon Company.

> **New in 0.6.0** — a sharp bilinear filter for smoother motion at FILL,
> automatic and manual sizing for dual-screen Android handhelds, and an
> audio option for phones that lose sound after startup.
> See [CHANGELOG.md](CHANGELOG.md) for everything.

## Features

* The whole table on one tall screen, with no camera movement.
* Or a camera view that follows the ball, for square and wide screens.
* [RetroAchievements](#retroachievements) in casual mode.
* Android handhelds with two screens can use both (experimental).
* Bonus stages shown in full (or as on the GBA, if you prefer).
* Plays 1:1 with the original: the game's code is functionally the same as the
  original's, and the ball physics and sound match the GBA frame for frame
  (checked against mGBA) at SLOW and NORMAL speed.
* Windows: keyboard, mouse and game controllers (including the 2026 Steam
  Controller), all keys configurable in Options.
* Android and iOS: the same on-screen flipper buttons or touch zones, swipe
  to tilt, and controller support.
* Rumble on controllers (and the phone's vibration or Taptic Engine on Android
  and iOS) through the game's own Game Boy Player rumble (Options → RUMBLE).
* Music and sound effects volume, each from off to 10 (Options → SOUND).
* Optional SHARP, LCD and GBA filters, whole-number scaling and, on Windows, Tate
  mode for a monitor turned on its side (Options → SCREEN).
* Saves are real GBA saves: your save works in an emulator and the other way round.
* A new **FAST** ball speed for a new challenge, next to SLOW and NORMAL in
  Field Select (experimental, see [Ball speed](#ball-speed)).
* The e-Reader exclusive Pokémon can be unlocked (see
  [Super-rare Pokémon](#super-rare-pokémon-and-the-e-reader-exclusives)).

## Getting started (Windows)

1. Download the Windows zip from [Releases](../../releases) and unzip it anywhere.
2. Start `JVPPBPort.exe`. Windows may warn that it's from an unknown
   publisher (the program isn't signed): choose **More info → Run anyway**.
3. Click **CHOOSE ROM FILE** and pick your ROM, or drop it on the window.
   It must be the US release of Pokémon Pinball: Ruby & Sapphire
   (SHA-1 `9fec81ce2c5df589e0371a0bf2f92a5fe8db730b`).
4. The program prepares the tables for a few seconds, then the game starts.
   You only do this once.

You can delete the ROM file afterwards if you like; the program keeps what it
needs in its data folder.

Updating: unzip the new version over the old one (or anywhere else). Your save
and settings are in the data folder, not next to the `.exe`, so they carry over
(in [portable mode](#your-files), unzip over the old version so they stay
next to it).

Linux: build it from source, see [docs/BUILDING.md](docs/BUILDING.md)
(untested outside of WSL).

## Getting started (Android)

> **The Android version is an experimental public playtest.** It has only been
> tested on a handful of Samsung devices running Android 16 and 17, and on a
> Retroid Pocket Duo Lite. If something doesn't work or looks wrong on your
> device, please
> [open an issue](../../issues) and say which device and Android version you
> have (see [Reporting bugs](#reporting-bugs)).

You need Android 8.0 or newer on a 64-bit ARM device (almost every phone and
tablet from the last several years).

1. On your phone or tablet, download the `.apk` from [Releases](../../releases).
2. Open the downloaded file. Android will ask you to allow your browser (or
   file manager) to **install unknown apps**: allow it, go back, and tap
   **Install**. Google Play Protect may warn that it doesn't recognize the
   app, because it isn't from the Play Store: choose **More details → Install
   anyway** (the wording differs between phones).
3. Open **JVPPBPort**, tap **CHOOSE ROM FILE** and pick your ROM in Android's
   file picker (the same US ROM as above).
4. The app prepares the tables for a few seconds, then the game starts.
   You only do this once.

**Updating:** install the new `.apk` over the old one. Your save is kept.
**Don't uninstall the app first:** Android deletes the app's data folder,
and your save with it, when an app is uninstalled. To be safe, copy your
save to a computer first (see [Your files](#your-files)).

If you leave the app (Home button, a phone call), the game is saved at once.
If Android closes the app while it's in the background, pick **CONTINUE** on
the title screen to carry on.

## Getting started (iOS)

The iOS version is a native app for iPhone and iPad (iOS 15 or newer). It
builds on GitHub without a Mac: the **iOS** workflow in
`.github/workflows/ios.yml` makes an unsigned `.ipa` for the phone. Download
it from the **Artifacts** section of a workflow run (start one in **Actions**
→ **iOS**, or just push to the repository).

1. Unzip the downloaded `JVPPBPort-ios-unsigned` artifact to get
   `JVPPBPort-unsigned.ipa`.
2. Sign and install it with a sideloading tool such as AltStore or Sideloadly
   (a program that installs apps on an iPhone with your own Apple ID). With a
   free Apple ID, sign it again every 7 days; your save stays on the phone.
3. Start **JVPPBPort**, tap **CHOOSE ROM FILE** and pick your ROM in the iOS
   file picker (the same US ROM as above).
4. The app prepares the tables for a few seconds, then the game starts. You
   only do this once.

On a Mac you can build it yourself instead: open
`JVPPBPort/ios/JVPPBPort.xcodeproj` in Xcode (or run `make ios` for the
Simulator). For a device, choose your Team under Signing & Capabilities. See
[docs/BUILDING.md](docs/BUILDING.md#ios) for all build steps.

On iOS the app is portrait only and keeps the table, menus and buttons clear
of the notch, Dynamic Island and home indicator. If you leave the app, the
game in progress is saved and paused; sound stops while the app is away.
RetroAchievements, the sharp filter and the Options pages work on iOS too.

## Default controls (Windows)

Every key below can be changed in Options → CONTROLS. There's a PINBALL box for
in game and a MENU box for the menus, each with a KEYS tab for the keyboard and
a PAD tab for controllers: press Left or Right on the tabs to switch.

|Pinball|Keyboard|Controller|
|-|-|-|
|Left flipper|Z|D-pad Left|
|Right flipper|/|right face button (B on Xbox, Circle on PlayStation)|
|Launch|/|right face button|
|Tilt left / right|X / .|LB / RB|
|Tilt up|Up|LB + RB together|
|Pause|Esc|Start|

|Menus|Keyboard|Controller|
|-|-|-|
|Move|Arrow keys|D-pad or left stick|
|OK|Enter|A|
|Back|Esc|B or Start|

The mouse works in the menus too: point at an item, left click to choose it,
right click to go back. The left and right mouse buttons can also be set as
pinball keys.

Other keys: **Alt+Enter** or **F11** switches fullscreen, **F12** saves a bug
snapshot (see [Reporting bugs](#reporting-bugs)).

## Touch controls (Android and iOS)

**While playing** (default layout, TOUCH → BUTTONS):

|Action|Touch|
|-|-|
|Left / right flipper|The round buttons under the table, left and right|
|Launch|The right flipper button, or hold a finger on Spoink (the launcher)|
|Tilt left / right / up|Swipe on the table: left, right or up|
| Pause | The button between the flipper buttons (or on Android, the phone's Back) |
|Yes / no prompts (bonus stage, travel)|Tap the answer, or tap the table for yes|
|Mart and Evolution Select|Tap the big arrows to page, tap the picture to buy / pick, tap BACK under the Mart to leave|

**In menus:** tap an item to choose it. Swipe to step through lists and
letters (the Pokédex list can also be dragged). Use the **BACK** button in the
top-left corner (or on Android, the phone's Back).

**Options → CONTROLS → PINBALL KEYS → TOUCH** picks the on-screen layout:

* **BUTTONS** (default): the flipper buttons and pause button under the table.
* **PLAIN**: the same buttons without the flipper pictures.
* **ZONES**: no buttons. Touch anywhere on the left or right half of the
  screen for that flipper (the right one also launches); swipe from there to
  tilt. Pause is the small button in the top-right corner.
* **OFF**: no on-screen controls, for playing with a controller or keyboard.
  Taps still work the menus and prompts.

On Android, **Options → SOUND → LOW LATENCY** is ON by default, as in 0.5.0.
If your phone goes silent soon after launch, try OFF to request a standard
audio stream. Sound may pause briefly while switching. If you hear gaps or
extra delay with Bluetooth earbuds, try ON again. This setting only changes
the game's audio request. Your earbuds have their own settings.

**Controllers and keyboards** work on Android and iOS too, with the same
defaults as on Windows; change them in Options (the PAD tab is shown first on
Android and iOS).

**Options → SCREEN → SCALE** sets how big the picture is: FILL (default, as
big as fits), SNAP FILL (the biggest whole-number size, sharper with the
filters) or a fixed size such as 3X. With a fixed size the table stays the
same size and the cabinet and menus get more room around it.

## Screen options

Options → SCREEN has:

* **VIEW**: WHOLE shows the whole table; CAMERA fills the width of the screen
  and follows the ball. CAMERA is the default on Android devices with a square
  or wide screen.
* **DUAL SCREEN** (Android devices with two screens, experimental): OFF
  (default), SPLIT (the table runs across both screens) or SCORE (the score
  and big flipper buttons on the other screen). **SWAP** changes the two
  screens over.
* **PRESET** (SPLIT only) matches the table width across both screens.
  **AUTO** is the default. Check **DETECTED** to see which preset it chose.
  ESTIMATED means the game used the screen sizes and pixel densities
  Android reported. FALLBACK keeps the previous layout when those numbers
  are missing or unreliable.
* If AUTO gets it wrong, select AYN THOR, DUO or DUO LITE (Retroid Pocket),
  RG DDS or RG DS (Anbernic), or POCKET DS (AYANEO). The Duo and Duo Lite
  have different lower screen sizes despite sharing the same resolution.
* **MANUAL** unlocks the following adjustments. **BASE** starts with the
  last preset you confirmed. You can change it here. Switching away from
  MANUAL and back restores your saved adjustments.
  * **TOP SIZE** and **BOTTOM SIZE** range from 70% to 100%. Lower the
    wider half until the side walls line up. The settings follow the table
    halves when you use SWAP.
  * **HINGE GAP** hides a strip of the table behind the hinge so ramps and
    walls line up. OFF shows the entire table.
  * **RESET TO BASE** restores both sizes to 100% and the gap to 24.
    Choose **CONFIRM CHANGES** to save.
* If you already customized the hinge gap or table size, the game starts
  in MANUAL to keep those adjustments.
* **ROTATION** (Android): PORTRAIT or LANDSCAPE.
* **FULLSCREEN** (Windows): the same as Alt+Enter or F11.
* **TATE MODE** (Windows): for a monitor stood on its side, with Windows left
  in landscape. ON = the monitor turned clockwise, REVERSE = turned the other
  way. The picture is turned so it fills the monitor.
* **FILTER** defaults to OFF. Try **SHARP** (sharp bilinear) if pixels look
  uneven or shimmer as the ball moves at FILL. It smooths the edges between
  pixels and keeps the original colors. LCD adds a pixel grid and GBA adds
  the original screen's colors to that grid. LCD and GBA look best at
  SNAP FILL or 2X and above. On the main screen, LCD and GBA already
  use sharp bilinear scaling at fractional sizes when the grid is active.
  If the grid looks striped, try SNAP FILL or switch to SHARP.
* **FILTER ON** (Android devices with two screens): BOTH (default) or MAIN, the
  main screen only. With a filter on both screens, the second one may run
  below full speed on slower devices: try MAIN then, or no filter.
* **SCALE**: FILL, SNAP FILL or a whole number (1X, 2X, …). With DUAL SCREEN
  on SPLIT, choose FILL or SNAP FILL. Matching the widths or
  adjusting either size can give a fractional scale even at SNAP FILL.
* **BONUS STAGE**: FULL (default) shows each bonus stage in full; ORIGINAL
  shows the GBA's window onto it, which scrolls a little. The ball plays the
  same either way.
* **CONFIRM CHANGES**: changes in this box take effect only when you pick
  this. If the picture changes, a **KEEP CHANGES?** window counts down from
  10 seconds; if you don't answer, the old settings come back, so a setting
  that doesn't work on your screen undoes itself. Leaving Options with
  unconfirmed changes asks whether to **SAVE** or **DISCARD** them.

**Wallpaper (Windows):** put a picture named `wallpaper.png` in the data
folder (`%APPDATA%\JVPPBPort\`, or next to `JVPPBPort.exe` in
[portable mode](#your-files)) and it shows behind the game, in the bars
beside the table: in fullscreen, or in a window that's wider than the game
(for example maximized). It's fitted to the screen or window (shown whole,
never stretched or cropped; black where it doesn't reach) and turns with
TATE MODE. PNG only, up to 8192 pixels a side. To change it, swap the file
and click back on the game. If it doesn't show, `jvppbport.log` says why.

## Ball speed

Field Select (and Bonus Field Select) has **SLOW**, **NORMAL** and **FAST**.
SLOW and NORMAL are the original game's speeds and play exactly like the GBA.

**FAST is experimental and a work in progress.** It makes every ball value
35% stronger than NORMAL (speed limits, gravity, bounces), which is faster
than the original game was ever built for. The ball can sometimes squeeze
into a wall or leave the table; when it leaves, the game puts it back on the
launcher. Expect the odd glitch, and please
[report anything strange](../../issues) with the table and where on it it
happened. FAST only exists in this port: if you load your save in an
emulator, it won't play at FAST there.

## RetroAchievements

With a free account from [retroachievements.org](https://retroachievements.org)
you can earn the game's retroachievements from this port
([casual mode only](https://retroachievements.org/forums/topic/38675), hardcore
mode isn't available in ports). Log in under Options → TROPHIES.

While achievements are on, bonus stages are shown as on the GBA and the FAST
ball speed isn't offered, so the game is the one the achievements were made
for. Turn them off on the same page and your own choices come back. A game you
saved at FAST continues at FAST, without achievements.

**Playing offline:** if you start the game without a connection, you don't earn
achievements until it's connected. That's
[RetroAchievements' rule](https://docs.retroachievements.org/general/faq.html#can-i-earn-achievements-offline):
you must be online when you start playing. If you start online and lose the
connection later, what you earn is saved, even if you close the game. It's sent
when the connection comes back, or the next time you start the game with one.
Do that within 14 days: RetroAchievements can't give older unlocks their right
date.

**Privacy:** nothing is sent until you log in. After that the program talks
only to retroachievements.org, always encrypted, and sends your user name,
which game it is, the achievements you earn, every few minutes a short line
about what you're doing in the game (shown on your profile there), and the
program's name and version with your system's. Your password is used once to
log in and never saved. What's saved is a log-in token, in `jvppbport.ini`:
don't share that file while you're logged in. **LOG OUT** deletes the token.
In portable mode the file is next to the `.exe`, so whoever has the USB stick
has the token.

## Super-rare Pokémon and the e-Reader exclusives

The game has six super-rare Pokémon that can turn up in Catch 'Em mode:
**Latios** (Ruby table) or **Latias** (Sapphire table), and four e-Reader
exclusives: **Chikorita, Cyndaquil, Totodile and Aerodactyl** (they can't
evolve, both in the original and in JVPPBPort). This port changes none of the rules below; they are
the original game's.

**When they can appear:**

* You have at least **100 Pokémon registered as caught** in the Pokédex.
  The table only checks this when it loads: a new game, entering and leaving
  a bonus stage, or saving and continuing.
* You have caught, hatched or evolved **5 Pokémon in the current game**.
* Then each Catch 'Em mode has a **1% chance** of a super-rare Pokémon, or
  **2%** after you clear the bonus stages all the way to Rayquaza (until you
  close the game).

**Which one:** always the first one you haven't caught yet, in this order:
Latios / Latias, then Cyndaquil, Totodile, Chikorita, Aerodactyl. Once you
have them all, it's a random one of them.

**The e-Reader exclusives only join if they're in your Pokédex.** In the
original game, that meant the *GET Special Guests* e-Reader card (09-A002):
a demo card placed in selected stores in Japan during September 2003 only.
It wasn't given out: the cards were laminated and chained to the in-store
kiosks, so players scanned them there. Everyone else needed a Pokédex link
(over a Game Link Cable) with someone who already had them.

**Options → EXTRAS → UNLOCK E-READER EXCLUSIVES** does what that link did:
it marks the four as shared in your Pokédex, so they can appear by the rules
above. **LOCK** takes the marks away again (any you've already caught stay
caught). Latios and Latias need no unlock.

## Your files

**Windows:** saves, settings and the data taken from your ROM are kept in
`%APPDATA%\JVPPBPort\` (paste that into the Explorer address bar).

**Portable mode (Windows):** put an empty file named `portable.txt` next to
`JVPPBPort.exe` (for example on a USB stick). The program then keeps
everything listed below in its own folder instead, and asks for the ROM once
there. The folder must be writable: in a folder like Program Files, or on a
read-only stick, the program uses `%APPDATA%\JVPPBPort\` as usual (the log
says why). Nothing is moved over by itself: to bring an existing save and
settings along, copy the files from `%APPDATA%\JVPPBPort\` next to the `.exe`
yourself.

**Android:** `Android/data/com.jvppbport/files/` on the device's storage.
The easiest way to reach it is to connect the device to a computer by USB
(choose "File transfer" on the device). Many phones can't open
`Android/data` on the device itself.

**iOS:** the app's **Documents** folder, visible in the Files app under **On My
iPhone** (or **On My iPad**) → **JVPPBPort**. You can copy saves and logs out
from there, and put files in.

* `jvppbport.sav`: your save (a GBA save file, works in emulators).
* `jvppbport.ini`: the port's settings (keys, screen, window), and your
  RetroAchievements log-in token if you're logged in (don't share it then).
* `gamedata.bin`, `tables.bin`: taken from your ROM at the first start. They
  contain game data: don't share them.
* `jvppbport.log`: messages and crash reports.
* `wallpaper.png` (Windows, optional, yours): shown behind the game (see
  [Screen options](#screen-options)).
* `bug_<number>.bmp`, `.txt`, `.bin`: bug snapshots made with F12 (see
  [Reporting bugs](#reporting-bugs)). They hold no game data. Delete them
  whenever you like.

### Hidden settings

A few rarely needed settings are only in `jvppbport.ini`. Close the game
before editing it, then add the line under its section (add the section if
it isn't there).

**Older controllers on Windows:**

```ini
[Controls]
DirectInput=1
```

Xbox, PlayStation and Switch controllers work without this. Some older or
generic USB controllers (cheap SNES-style pads, some arcade sticks) only
work through Windows' old DirectInput system, which is off by default
because searching for DirectInput devices can freeze the game for a few
seconds at every start on some PCs. If your controller isn't recognized,
set `DirectInput=1`. Startup may be slower.

## Reporting bugs

[Open an issue](../../issues) and say what happened and what you expected,
plus the version (the first line of `jvppbport.log`).

For anything you can see, attach a normal screenshot of the problem. If the
game crashed, attach `jvppbport.log` from the data folder (see
[Your files](#your-files)). On Android or iOS, also say which device and
system version you have.

Optional, but a big help: press **F12** while the problem is on screen (on
Android and iOS this needs a keyboard connected to the device). That saves a bug
snapshot in the data folder: `bug_<number>.bmp` (a screenshot), `.txt` and
`.bin` (the game's state at that moment, with no game data in it). Put the
three files in a zip and attach it along with `jvppbport.log`.

## How this was made

[jonnisvibes](https://github.com/jonnisvibes) directs and playtests this
port. Through 0.5.0, Anthropic's Claude wrote the platform layer and the
marked changes to the game code using Claude Code. Starting with 0.6.0,
development continues with OpenAI's Codex. This includes the port's
rendering, sound, input, menus and ROM setup.

The game code itself (`src/`, `include/`) is the work of the people of
[pret](https://github.com/pret/pokepinballrs), who decompiled the game by
hand. This project is not part of pret, and pret did not review it: please
don't take questions about this port to them.

## Credits and license

* [pret/pokepinballrs](https://github.com/pret/pokepinballrs): the
  decompilation this port is built on.
* [SDL3](https://www.libsdl.org/): window, input, sound and controllers.
* [rcheevos](https://github.com/RetroAchievements/rcheevos) by
  RetroAchievements: the achievements.
* [stb_image](https://github.com/nothings/stb) by Sean Barrett: reads the
  wallpaper picture (Windows).
* Pokefan531: the measured GBA screen colors used by the GBA filter.

See [LICENSE.md](LICENSE.md) for what license covers which files, and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the licenses of the
code included in the program.
