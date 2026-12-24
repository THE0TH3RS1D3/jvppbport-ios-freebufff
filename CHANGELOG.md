# Changelog

## Unreleased

### New
* **iOS app** (iPhone and iPad, iOS 15 or newer): a native Xcode project in
  `JVPPBPort/ios/` with SDL3's UIKit backend, the same on-screen touch
  controls as Android (buttons, plain, zones, off, tilt swipes, BACK, Mart
  and Field Select arrows), the iOS document picker for the ROM and Taptic
  Engine rumble. The layout keeps clear of the notch, Dynamic Island and home
  indicator. Building it needs macOS and Xcode; see `docs/BUILDING.md`.
* **GitHub Actions iOS build**: `.github/workflows/ios.yml` builds an
  unsigned iOS `.ipa` on GitHub's macOS runners (`make ios-ipa`), so a Mac
  is not needed. See `docs/BUILDING.md`.
* On iOS, the game is saved and paused when the app goes to the background,
  and comes back paused.
* The iOS port is updated to 0.6.0: RetroAchievements, the sharp bilinear
  filter and the new Options pages are included.

## 0.6.0

* **Sharp bilinear filter** ([#9](../../issues/9)). Choose Options → SCREEN →
  FILTER → SHARP to reduce pixel shimmer at FILL without adding an LCD grid.
* **Adjustable table width in SPLIT** ([#8](../../issues/8)). On some
  devices, including the AYN Thor, the upper half of the table looked wider
  than the lower half. **AUTO** now tries to match both halves using a
  device preset or an estimate based on your screens.

  If the widths still look uneven, go to **Options → SCREEN → PRESET**.
  You can choose the AYN Thor, Retroid Pocket Duo or Duo Lite, Anbernic
  RG DDS or RG DS, or AYANEO Pocket DS. Choose **MANUAL** to fine-tune
  either half and the hinge gap.

  I only have a Duo Lite to test on, so please report any issues and let
  me know which device you’re using!
* **Android audio** keeps low latency on by default. If sound cuts out after
  launch, as reported on certain devices, try turning LOW LATENCY off in
  Options → SOUND. You can switch back without restarting the game.

## 0.5.0

The Performance, RetroAchievements and Android Handheld Update.

### Faster
* **Performance update**: drawing the table is 6 to 8 times faster (measured
  on a PC and on an Android build), for smoother play on slower phones and
  handhelds, most of all with two screens. The picture is the same.

### New
* **RetroAchievements** (Options -> TROPHIES), in casual mode. Off until you
  log in. While achievements are on, bonus stages are shown as on the GBA and
  the FAST ball speed isn't offered; your own choices come back when you turn
  them off. If the connection drops while you play, what you earn is saved and
  sent the next time you're connected.
* **Camera view** (Options -> SCREEN -> VIEW): the table fills the width of
  the screen and the picture follows the ball. For square and wide screens;
  it's the default on Android devices with such a screen.
* **Two screens** (Android, experimental; Options -> SCREEN -> DUAL SCREEN):
  SPLIT runs the table across both screens, SCORE shows the score and big
  flipper buttons on the other one. SWAP changes the screens over, HINGE GAP
  lines the two halves up, FILTER ON picks whether the LCD / GBA filter is on
  both screens or only the main one. With a filter on both, the second screen
  may run below full speed on slower devices.
* **Rotation** (Android, Options -> SCREEN): the game can now be played in
  landscape.

### Changed
* Options has pages: SOUND, CONTROLS, SCREEN, TROPHIES and EXTRAS. Switch
  with L / R, or tap or click a tab. In CONTROLS,
  the cursor also stops on the KEYS / PAD tabs: Left / Right switches them.
* The Android app now has the internet permission. It's only used for
  RetroAchievements, after you log in.

## 0.4.0

### New
* **Volume** (Options -> SOUND): **MUSIC** and **EFFECTS** sliders, from off
  to 10 (the default). Effects are everything that isn't music: the table's
  sounds, menu sounds and Pokémon cries. Changes are heard at once and kept.
  The old BGM / SE rows are the game's own sound test (pick a song and play
  it), as on the GBA: they never set the volume.
* **Steam Controller (2026)**: the program now uses SDL3, which knows the new
  Steam Controller, on Windows without Steam running.

### Changed
* Built on **SDL3** (was SDL2) on Windows and Android. Nothing should look,
  sound or play differently. One small thing: a key bound to a media or
  system key (Play, Mail, brightness and the like) goes back to its default,
  as SDL3 names those keys differently.
* Options on PC scrolls (the new SOUND box made it taller than the window),
  following the cursor, as it already did on Android.
* The Windows program's file version (Properties -> Details) now matches its
  version.
* Field Select on touch screens: only the big round arrows beside the Ball
  Speed box change the speed. A tap anywhere in the box (its small arrows
  included) starts the game, so it's easy to confirm.

### Fixed
* **Pause menu**: tapping or clicking SAVE or CANCEL did nothing while the
  game was paused during the center hole's slot, an evolution, a catch, a
  hatch or the Ball Saver. Keys and controllers were never affected.
* **Options ran slowly**, most noticeably on phones: drawing its boxes took
  far longer than it should (about 7 times longer on PC), so the frame rate
  dropped there and the sound could stutter. It now looks exactly the same
  and draws quickly.
* The intro wrote past the end of a list in memory on PC (a quirk of the
  original game that's harmless on the GBA). Depending on the build, it
  could disturb the intro or the title screen's jingle.

## 0.3.0

### New
* **Portable mode** (Windows): an empty `portable.txt` next to
  `JVPPBPort.exe` makes the program keep everything (save, settings,
  `gamedata.bin`, `tables.bin`, log, bug snapshots) in its own folder. If
  that folder can't be written to (Program Files, a read-only stick), the
  usual `%APPDATA%\JVPPBPort\` is used and the log says why. Nothing is moved
  over by itself.
* **Wallpaper** (Windows): a `wallpaper.png` in the data folder shows behind
  the game, in the bars beside the table: in fullscreen, or in a window
  wider than the game (for example maximized). It's fitted to the screen or
  window (shown whole, never stretched or cropped), turns with TATE MODE,
  and doesn't change how the game itself looks. A new picture shows after
  clicking back on the game. PNG only, up to 8192 pixels a side.
* **Android: Back on the main menu closes the app** (on PRESS START and the
  open menu). Settings are saved first. Back works as before everywhere
  else, and the on-screen pause button never closes the app.

### Changed
* **Android flipper buttons** (BUTTONS and PLAIN): a finger that lands on the
  table or beside the pause button and slides onto a flipper button now
  presses it, and a touch just above the buttons counts as that button. The
  gap beside the pause button is smaller. Sliding never pauses the game:
  only a direct tap does. ZONES is unchanged.
* **F12 bug snapshots hold no game data:** the `.bin` keeps the game's state
  but no graphics or palettes, and is about a quarter of its old size.
* `jvppbport.log` now says at start which data folder is in use.

### Fixed
* F12 outside a game (for example on the title screen) crashed the program.

### Docs
* README: portable mode, the wallpaper, and F12 bug snapshots back in
  "Reporting bugs" and the bug report form.
* stb_image (reads the wallpaper) added to the credits, LICENSE.md and
  THIRD_PARTY_NOTICES.md.

## 0.2.0

### New
* **Android version (experimental public playtest).** The same game on phones
  and tablets (Android 8.0+, 64-bit ARM), asking for your ROM at first start,
  and containing no assets like the Windows version. Only tested on a handful
  of Samsung devices so far: please report problems.
  * On-screen controls, chosen in Options → PINBALL KEYS → TOUCH: **BUTTONS**
    (flipper and pause buttons under the table), **PLAIN** (the same without
    the flipper pictures), **ZONES** (left / right half of the screen) or
    **OFF** (for a controller or keyboard).
  * Swipe on the table to tilt; hold Spoink or the right flipper button to
    launch.
  * Big arrow buttons in the Mart and Evolution Select, a BACK button under
    the Mart, and a BACK button in the corner of every menu.
  * Bigger rows and arrows in Options, which scroll by dragging.
  * Big arrows beside the Ball Speed box in Field Select.
  * Options → SCREEN → SCALE: FILL, SNAP FILL or a fixed size.
  * Controllers and keyboards work, with rumble on the controller or the
    phone's vibration.
  * The game is saved when you leave the app; CONTINUE picks it up if Android
    closed the app meanwhile.
* **Full-size bonus stages:** Options → SCREEN → BONUS STAGE. FULL (the new
  default) shows the whole stage at once; ORIGINAL keeps the GBA's
  scrolling window. The ball plays the same in both.
* **Tate mode** (Windows): Options → SCREEN → TATE MODE, for a monitor turned
  on its side (ON = clockwise, REVERSE = the other way).
* **Safer screen settings:** changes in the SCREEN box now wait for
  **CONFIRM CHANGES**. If the picture changes, **KEEP CHANGES?** counts down
  10 seconds and undoes the change if you don't answer. Leaving Options with
  unconfirmed changes asks to **SAVE** or **DISCARD** them.

### Changed
* **FAST ball speed** is now 35% above NORMAL (was 50%) to reduce occurrences
  of the ball leaving the field, and is still **experimental**.
* The arrows in Options are white with a black outline, like the Options text.

### Fixed
* FAST: when a ball that had left the table was put back on the launcher,
  Ruby's launch ramp could stay closed, so every launch bounced back at the
  overpass by the Mart (and saves kept it that way). The ball is now put back
  like a new ball, and saves stuck this way fix themselves. Each time a ball
  is put back, a line is written to `jvppbport.log`.

### Docs
* README: the Android version and its touch controls, the screen options,
  and how the super-rare Pokémon and e-Reader exclusives work.

## 0.1.0

First public beta (Windows): the whole table on screen at once, no scrolling
camera. Needs your own US ROM; the download contains no game data.
Keyboard, mouse and controllers (all configurable), rumble, LCD / GBA
filters and scaling, real GBA saves, the FAST ball speed, and the
E-READER unlock.
