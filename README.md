# D2Pocket

D2Pocket is an Android port of [Redivivus](https://github.com/jaenster/redivivus), which is Diablo II:
Lord of Destruction 1.14d recovered as C++ source that builds. It runs the game natively through SDL3
and the software renderer. It is not an official Redivivus build: please report Android problems here,
not upstream.

**State:** early. Single player plays in 16:9 widescreen, by touch or with an Xbox-style controller. It is
tested on the x86_64 Android emulator (API 35) at the Pixel 6 Pro's 3120x1440, and on Linux. On a real
phone the arm64 build has only been played briefly. Cutscenes do not play, and
there is no protection yet against losing progress when Android closes
the app in the background: use Save and Exit first. Uninstalling the app deletes its characters.

**Download.** Ready-made APKs will be on this repository's
[Releases page](https://github.com/Nugwa628/d2pocket/releases). The first one is not out yet; until then, build it
as described below.

**Bring your own game.** The APK contains no game data, and none is offered here. You need your own, legally
owned Diablo II: Lord of Destruction 1.14d.

Building needs the Android SDK, NDK 27.2.12479018, a JDK, CMake and Ninja, and SDL 3.4.12 built once
for each ABI from its source release:

```sh
export ANDROID_SDK_ROOT=/path/to/android-sdk
for ABI in arm64-v8a x86_64; do
  cmake -S SDL3-3.4.12 -B "sdl3-$ABI" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_SDK_ROOT/ndk/27.2.12479018/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-26 \
    -DCMAKE_INSTALL_PREFIX="$ANDROID_SDK_ROOT/sdl3-install/$ABI"
  cmake --build "sdl3-$ABI" --target install
done
```

Then build the APK for both ABIs and install it:

```sh
android/build-apk.sh
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
```

### First start

You need your own Diablo II 1.14d with Lord of Destruction on a PC. Open D2Pocket with the phone on the same Wi-Fi as
the PC, type the address the phone shows into the PC's browser, enter the PIN and drag in your Diablo II folder. About
1.5 GB is copied; if the connection drops, it continues where it stopped. Then press Play. The videos are optional, as
D2Pocket does not play them yet. Use a Wi-Fi you trust: the transfer is not encrypted.

**Characters.** Close the game, long-press the app's icon and choose "Files and characters" to back up your characters
to the PC or to bring some over.

**Without Wi-Fi.** The files can also be copied by USB into `Android/data/com.d2pocket.app/files`.

### Controls

**Touch.** The left thumb is a stick, a tap in the world walks, attacks, talks or picks up, and the on-screen
buttons are skills, belt, map, inventory and the rest. They hide while a controller or a mouse is in use.

**Controller.** Skills are cast at the nearest monster; the right stick aims elsewhere. The default layout:

|Button|Action|
|-|-|
|Left stick, pressed|Move, run on or off|
|Right stick, pressed|Aim, swap weapons|
|A|Talk, open or pick up what is near, else skill 1|
|X, B, Y, RB, RT|Skills 2 to 6; with LT held, 7 to 12|
|LB|Item names on the ground on or off|
|D-pad left, up, right, down|Belt 1 to 4; with LB held, for the mercenary|
|LT + D-pad up, left, right, down|Inventory, character, skills, quests|
|LT + View|Skill list|
|View, Menu|Map, close or game menu|

In menus and panels the D-pad jumps from place to place, A clicks, X is the right click and B goes back.

The game menu's "Controls" (also View there, or the gear by touch) shows what every button does now; it opens by
itself the first time in a town. From it, or with "Change buttons" in the menu, comes the screen where every button
can be changed, and where the button hints, the touch controls with their size and opacity, automatic gold pickup
and the item names (always, or only while the button is held) are switched. Gold pickup and item names are on for a
mouse and a keyboard too; everything else works with them as in the original.

The rest of this file is Redivivus's own README.

# Redivivus

[![Discord](https://img.shields.io/badge/Discord-join%20the%20chat-5865F2?logo=discord&logoColor=white)](https://discord.gg/MHK2Dg9)
[![redivivus.app](https://img.shields.io/badge/redivivus.app-site-8f2b2b)](https://redivivus.app)

[![Byte-matched build: branch byte-match](https://img.shields.io/badge/byte--matched%20build-branch%20byte--match-1565c0?style=for-the-badge)](https://github.com/jaenster/redivivus/tree/byte-match)
[![Test coverage](https://img.shields.io/badge/test%20coverage-85.11%25-2e7d32?style=for-the-badge)](Redivivus/tools/coverage.sh)

Redivivus is Diablo II: Lord of Destruction 1.14d recovered as C++ source that builds. It is
not a remake or a lookalike engine: it is the shipped 1.14d program, reverse-engineered function
by function and rebuilt, so the game logic is the original's. On top of that it runs on systems
the original never did, and its game server can run on its own.

It is a single-player project, made to study and preserve the game. Online play on
Battle.net is outside its scope.

**Bring your own game.** This repository contains no game data and no Blizzard binaries, and no
builds are distributed. You need your own, legally owned Diablo II: Lord of Destruction (1.14);
Redivivus reads the MPQ archives from your installation.

At this commit (Ghidra database v2139):

- Builds strict (`-std=c++17`, no `-fpermissive`) and links with no undefined symbol.
- Single player works. A full playthrough has been completed on the Visual C++ 2005 build.
- The byte-matched build, where every function compiles with Visual C++ 2005 SP1 to the same bytes as 1.14d (14,887 of 14,887), is the [`byte-match`](https://github.com/jaenster/redivivus/tree/byte-match) branch. Main is where the game is developed; it keeps 1.14d's behaviour, wire and save format, but no longer its exact bytes.
- A 64-bit build links (mingw x86-64, strict); its dedicated server loads the game data and shuts down cleanly under Wine. 7 pointer-width casts left, from 7,955.
- The game server is also a library with a C API (`redivivus_server`, [docs/server-api.md](docs/server-api.md)): a host brings its own realm through callbacks. Built for Linux, macOS and Windows (mingw); the Linux tarball ships the header, the libraries and a pkg-config file.

## What it does

|Part|What you get|
|-|-|
|The game|`d2.exe`, a drop-in for `Game.exe`: single player works, and a full playthrough has been completed on the Visual C++ 2005 build|
|Dedicated server|`d2host`, the game server with no window or sound, for Windows, Linux and macOS. It runs in a slim container|
|Server library|The same server as a library with a C API, so a host program brings its own realm: [docs/server-api.md](docs/server-api.md)|
|Renderers|The original DirectDraw, Direct3D, Glide and GDI modes on Windows; D2OpenGL (`-opengl`, opt-in on Windows, the default on Linux); a software renderer on SDL3 for macOS and Linux|
|Videos on new systems|Bink and Smacker videos play through FFmpeg where the original video DLLs do not exist (64-bit, macOS, Linux)|
|Extras|Opt-in rebuilds of the launcher (`Diablo II.exe`), the 1.07 beta telnet console, the video test, the installer, the Battle.net patcher and Blizzard's MPQ tools|
|Crash reports|A crash writes a report with a stack trace next to the executable: [docs/crash-reports.md](docs/crash-reports.md)|

There is no mod system in this tree.

## Platforms

|Platform|What builds|State|CI|
|-|-|-|-|
|Windows 32-bit (mingw)|game, server|the reference build; plays|builds from a clean clone|
|Windows, Visual Studio 2022 / 2026|game, server|for stepping through the source in the debugger|builds x86 and x64 debug|
|macOS arm64|`Diablo II.app`, server|reaches Act 1, saves and loads; some 64-bit bugs left|builds, runs the tests|
|Linux x86_64 and arm64 (clang)|game, server, server library|builds; the server starts in a slim container|builds, runs the tests, packs a tarball|
|Windows 64-bit (mingw)|game, server|an experiment, not a release: the game plays under Wine, not yet tested on Windows|links the server|
|Visual C++ 2005 SP1|objects only|the byte-matching measurement, on the [`byte-match`](https://github.com/jaenster/redivivus/tree/byte-match) branch|on `byte-match`|
|Original Mac i386 compiler|objects only|compiles the Mac-only code; the comparison with the Mac release is on `byte-match`|none|

What each build produces, its toolchain and its exact status: [docs/build-targets.md](docs/build-targets.md).

## Building

The usual build is the 32-bit Windows one, with a mingw-w64 cross compiler, CMake and Ninja,
from macOS, Linux or Windows:

```sh
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake
cmake --build build
```

Copy `build/d2.exe` next to `Game.exe` in your Diablo II folder and run `d2.exe -w`.

|Guide|For|
|-|-|
|[docs/building.md](docs/building.md)|the Windows build, step by step, and running it|
|[docs/building-msvc.md](docs/building-msvc.md)|Visual Studio|
|[docs/building-x64.md](docs/building-x64.md)|the 64-bit experiment and the video DLL replacements|
|[docs/build-targets.md](docs/build-targets.md)|macOS, Linux, the server and every other target|
|[docs/original-compilers.md](docs/original-compilers.md)|building with the compilers that built the original|
|[docs/testing.md](docs/testing.md)|the test programs|

It can still crash, rarely. Please attach the crash report to an
[issue](https://github.com/jaenster/redivivus/issues).

## Byte matching

How do we know the source is faithful? Each function was compiled with the compiler Blizzard
used, Visual C++ 2005 SP1, and its machine code compared with the shipped `Game.exe` until all
14,887 matched. That build, its oracle and the figures live on the [`byte-match`](https://github.com/jaenster/redivivus/tree/byte-match) branch,
which is maintained. Main started from it and now fixes bugs, so its bytes drift; its behaviour,
its network protocol and its save files stay 1.14d's.

The names, types and structure layouts are reconstructions from the Ghidra databases; the
function bodies are maintained in this tree.
How the tree is laid out: [docs/layout.md](docs/layout.md). How it came about:
[redivivus.app/about](https://redivivus.app/about).

## Contributing

Fixes to the game are welcome as pull requests against main; the rules (1.14d behaviour, which bugs
are fixed outright and which behind an option, wire and save compatibility) are in CONTRIBUTING.md.
A function body that compiles to the original goes to the `byte-match` branch. A fix to a declaration (a wrong type, a missing parameter) is sent as a proposal against the Ghidra
databases and applied with you as the git author. The rules, the tools and which door a finding takes:
[CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

- Much of the 1.14d reverse-engineering comes from [blizzhackers](https://blizzhackers.dev),
  dzik in particular.
- The byte-match oracle (`asm_matching/` on the `byte-match` branch) is Niehztog's, and Nugwa628 found many of the
  difference classes it measures.
- [D2MOO](https://github.com/ThePhrozenKeep/D2MOO) supplied many of the structure layouts
  this work started from in 2021, though it went another direction since.
- D2Pocket's controller play owes ideas, not code, to PyreFly's controller-qol.

## License

MIT, see [LICENSE](LICENSE). Vendored code keeps its own license: `3rdparty/libbacktrace/`.

The `.cpp.map` files map every function and line back to its address in 1.14d `Game.exe`. They
are part of this work under the same license: if you use them, credit Redivivus and link here.

Diablo and Blizzard Entertainment are trademarks of Blizzard Entertainment, Inc. This
project is not affiliated with or endorsed by Blizzard.
