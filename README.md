# D2Pocket

**Diablo II: Lord of Destruction on your Android phone.** Not an emulator and not a stream: the 1.14d game itself,
running natively, in widescreen, with touch and controller play built in.

**[Download the APK](https://github.com/Nugwa628/d2pocket/releases/latest)** · [Install](#install) · [Mods](#mods) · [Stash](#the-bigger-stash) · [Play together](#play-together-over-wi-fi) ·
[Controls](#controls) · [What to expect](#what-to-expect) · [Build it](#build-it-yourself)

![A Sorceress casting Chain Lightning at zombies in front of the Den of Evil, with the touch buttons on both sides](docs/images/play-touch.jpg)

D2Pocket builds on [Redivivus](https://github.com/jaenster/redivivus), which recovered Diablo II 1.14d as C++ source.
The game rules, monsters, drops and save files are the original's. D2Pocket adds what a phone needs.

**Bring your own game.** The APK contains no game data and none is offered here. You need your own, legally owned
Diablo II with Lord of Destruction, version 1.14d.

## What it does

- **Fills the screen.** The game plays in 16:9 instead of 4:3, with the bottom bar and potion belt made to fit. The
  title and character screens stay 4:3.
- **Made for touch.** A thumb stick, a ring of skill buttons, potions and a map button. Tapping the world still works.
- **Plays like a console game with a controller.** Skills go to the nearest monster, the right stick aims by hand, and
  the D-pad moves through the inventory, shops, stash, skill tree and menus. Every button can be changed.
- **Less busywork.** Gold is picked up as you walk over it and item names on the ground stay visible. Both can be
  switched off. If you like, scrolls, arrows and potions refill your books, quiver and belt the same way.
- **A loot filter.** Hide the names of junk on the ground, with two ready-made lists or your own. It is off until you
  [switch it on](#loot-and-players).
- **A bigger stash.** Five pages that all your characters share, and tabs where gems, runes and materials stack.
  [More about it](#the-bigger-stash).
- **Play together over Wi-Fi.** New: up to 8 players, each on their own phone. One hosts, the others join.
  [How it works](#play-together-over-wi-fi).
- **Players 1 to 8.** Tougher monsters with more experience and more drops, without typing `/players`.
- **Shows you the controls.** A picture of what every button does opens the first time you are in town, and any time
  from the game menu.
- **Gets the game from your PC over Wi-Fi.** Open a page in the PC's browser and drag your Diablo II folder in. No
  cable, no PC program, no account. Files that are on the phone, an SD card or a USB stick already can be copied from there.
- **Moves your characters too.** Back them up to the PC, or bring your old single-player ones to the phone.
- **Saves when you leave.** A call, the Home button or another app: the character is saved and the game stands still.
  In a Wi-Fi game it waits [two minutes for the host](#when-somebody-leaves).
- **Plays mods made of data files,** such as Median XL 2012, beside the normal game. Each has its own characters.

|Fighting with a controller|The inventory with a controller|
|-|-|
|![Frozen Orb and Chain Lightning, with a list of what each button casts](docs/images/play-controller.jpg)|![The inventory in Harrogath, with the buttons to pick up, use and close at the top](docs/images/inventory-controller.jpg)|

The game pictures show a test character and were taken on a PC running the same code, the first at a phone's screen shape.

## Install

You need a 64-bit phone with Android 8.0 or newer, about 2 GB of free space, and a PC with Diablo II on the
same Wi-Fi.

1. On the phone, download the APK from the [Releases page](https://github.com/Nugwa628/d2pocket/releases/latest) and open
   it. Android asks you to allow installs from your browser. In some countries it also has extra steps for apps from
   [developers Google has not verified](https://developer.android.com/developer-verification).
2. Open D2Pocket. It shows an address and a PIN.
3. Type the address into your PC's browser, enter the PIN, and drag in your Diablo II folder.
4. When it is done, press **Play**.

![The phone: the address and PIN to type on the PC, and the progress while it copies](docs/images/setup-phone.png)

<img src="docs/images/setup-pc.png" width="600" alt="The page in the PC's browser: drag the Diablo II folder in, and download or add characters">

About 1.5 GB is copied. If the connection drops, it continues where it stopped. The cutscene videos are an optional
0.5 GB, and D2Pocket does not play them yet. Use a Wi-Fi you trust: the transfer is protected by the PIN but not
encrypted.

**Are the files on the phone already,** or on an SD card or USB stick? Choose **Copy from this phone** and pick your
Diablo II folder. The files are copied, so you need the space for both until you delete the originals. Without Wi-Fi,
copy the folder from your PC to the phone with a USB cable first, then pick it the same way. If the folder has your
characters in it too, D2Pocket offers to bring them over.

If the folder's `Patch_D2.mpq` is not the original of 1.14d, for example because a mod replaced it, D2Pocket says so and
offers to add it as a [mod](#mods). Diablo II itself still needs the original file.

### Your characters

Choose **Files and Characters** in the game's title menu. The same PC page then lists your characters: download them all
as a zip, or drag save files in. When a name is already taken it asks first, and keeps the old one inside the app,
where a file manager or a cable can't get to it: download it first if you may want it back. The zip holds the
[shared stash](#the-bigger-stash) too. Drag it in again and you choose: characters and shared stash as they were that day,
or only the characters. With a mod installed, the page has a list to pick whose characters you see.

**Uninstalling the app deletes its characters and the shared stash,** those of mods too, and saves it
keeps for friends from [Wi-Fi games](#your-characters-and-your-shared-stash). Download yours first.

## Mods

**What works:** mods made only of data files, which is a `patch_d2.mpq` of their own. Median XL 2012 is the one this was
made and tested with. **What does not:** mods with their own program, such as Median XL Sigma. They need Windows, and
D2Pocket says so before it copies anything. Mods with other archives beside the patch, or with only a loose `data`
folder, are not supported yet.

No mod is included or offered here. Download it from its makers and unpack it if it is a `.zip`. You need the normal
Diablo II files on the phone as well.

1. Choose **Mods** in the game's title menu, then **Add a mod**.
2. From the PC: open the address, enter the PIN and drag in the mod's folder or its `patch_d2.mpq`. From the phone: tap
   **Choose on this phone** and pick the folder or the file.
3. Give it a name and press **Add mod**.

From then on D2Pocket asks at each start what you want to play. **Mods** in the title menu takes you back to that choice.

- **Each game has its own characters and shared stash.** A Diablo II character can't be used in a mod, nor the other way
  round. Nothing you do in a mod changes your Diablo II files or characters.
- **Back up a mod's characters** in the list under **Mods**, as a zip where you choose, or on the PC page.
- **Remove** takes the mod off the phone with its characters, its shared stash and their backups. It asks first
  and offers a backup.
- **A newer version of a mod:** back up its characters, remove it, add the new one and bring the characters back with the PC page.

## The bigger stash

Open the stash in town and it has tabs. It is on from the start.

|Tab|What it holds|
|-|-|
|Personal|This character's own stash, the same size as in the original game|
|Shared|Five pages of 10x10 and up to 12,500,000 gold, for all your characters|
|Gems, Materials, Runes|A place for each kind, up to 99 of it|
|Median, Orbs|Only in Median XL 2012: elixirs, signets, trophies and shrines, and the Mystic Orbs|

With Median's seven tabs there is less room, so Personal is called **Own** there and Materials **Mats**.

Hardcore characters have a shared stash of their own, apart from the others, and so does each mod. Quest items and the Horadric Cube
can't be shared. With the cube in your bag or stash you can also use it on the Gems, Materials and Runes tabs: take what a
recipe needs from the stacks and press **Transmute**.

|To do|Controller|Touch|Mouse|
|-|-|-|-|
|Change the tab|LB, RB|tap|click|
|Turn the shared page|LT + LB, LT + RB|tap the arrows|click the arrows|
|Send an item to the other side|Y|**Move** on, then tap items|Ctrl + click|
|Take 1 or 3 from a stack to the bag|Y, LT + Y|tap it, choose 1, 3 or Max, then the arrow|the same buttons|
|The same to the cube|choose it with A, then X, LT + X|the arrow to the cube|the arrow to the cube|
|Put in or take out gold|A on the gold|tap the gold|click the gold|

The button with the small arrows puts everything that stacks from the bag onto its stack, except
rejuvenation potions.

Sending an item to the other side also works between your bag and the original stash, and between your bag and the open Horadric
Cube. If there is no room there, the item stays where it is. At a vendor, Ctrl + click sells, as in the original game.

**Bigger stash** in the game menu under **Options** switches back to the original stash, for Diablo II and for each mod by
itself. What is in the shared tabs stays stored and is back when you switch it on again. Classic characters
always have the original stash. In a Wi-Fi game you choose whether your shared stash comes along.

**Taking a character to a PC.** What is in the Personal tab goes along, and the original game opens the character as before.
The shared tabs stay on the phone, so move items to Personal first. The original opens characters of up to 8,192 bytes. A very
full one, above all in Median, can be larger: the PC page says so, and moving items to the shared stash makes it smaller.

## Play together over Wi-Fi

Up to 8 players can play in one game, each on their own phone. One phone hosts, the others join. All of them must be on
the same Wi-Fi. There is no account and no server, and you don't need the internet. It does not work over the internet
or with Diablo II on a PC.

**This is new and hasn't been tried between real phones yet,** only on Android emulators and a PC. How fast a game with
eight players runs on a phone was never measured. D2Pocket copies your characters before each Wi-Fi game, and
[you can bring a copy back](#your-characters-and-your-shared-stash). If something goes wrong, please
[report it](https://github.com/Nugwa628/d2pocket/issues).

### What every phone needs

- D2Pocket with its own Diablo II files, as in [Install](#install).
- The newest version of D2Pocket.
- The same game: all play Diablo II, or all play the same version of the same [mod](#mods).
- A character that fits the host's: both Expansion or both Classic, both Hardcore or both not. Hardcore characters who
  die in a Wi-Fi game stay dead.

**Before the first game together,** back up your characters once: **Files and Characters** in the title menu, then
**Download all** on the PC page.

### Host a game

1. Choose **Multiplayer** in the title menu, then **Host a game**.
2. Pick your character, the difficulty and who can join. **Only with the PIN** is best: only people you tell the PIN get in.
3. Press **Start the game**.
4. The game shows the PIN when it opens. Tell it to your friends. You find it again in the game menu, under **Wi-Fi game**.

The PIN is new each time you host. The same page shows who is playing. There you can also remove a player, make a new
PIN, or let nobody else in.

With **No PIN, ask me** there is no PIN. Your phone asks you about each player instead, and you have a minute to
answer. The joining phone can't check who is hosting then, so use this only on a Wi-Fi you trust.

### Join a game

1. Choose **Multiplayer** in the title menu. Games on your Wi-Fi appear by themselves.
2. Choose your friend's game and enter the PIN.
3. Pick your character, choose whether your shared stash comes along, and press **Join**.

### If the game isn't found

1. Has the host pressed **Start the game**, and are they in the game now?
2. Are both phones on the same Wi-Fi? Mobile data doesn't work, and a guest network often doesn't either.
3. Choose **Enter address** and type the address from the host's **Wi-Fi game** page.
4. Some networks keep phones apart, often in hotels and schools. Let one phone open its hotspot and connect the others
   to it. Any of the phones can host.

If red words stand beside a game in the list, they say why you can't join, for example an older D2Pocket.

### Your characters and your shared stash

- **They stay yours.** You play with your normal characters. What they win or lose in a Wi-Fi game is saved on your
  own phone, about once a minute, after each trade and when you leave.
- **Everyone has their own shared stash.** Nobody else can open yours. Choose **Leave it at home** and it isn't used in
  that game at all; only the Personal tab opens. For a game without a PIN, that is already chosen for you.
- **D2Pocket makes a copy first.** Before each Wi-Fi game it copies your character and your shared stash, and keeps
  the newest three for each character. To go back to one, open **Files and Characters**, look on the PC page under **Copies from before
  Wi-Fi games** and choose **Bring back**.

**If your phone loses the connection,** the host's phone keeps your newest save for at least 30 days. To get it:

- Choose **Join again** in the box that appears, or
- later, choose any game that this phone hosts, with the same game or mod. D2Pocket fetches the save before you join.

Get it before you play that character alone, or items can exist twice or be missing. D2Pocket reminds you. The save is
on the host's phone only, so it is gone if the host uninstalls D2Pocket.

**Are you the host?** **Files and Characters** shows the saves your phone still keeps for others, on the PC page under
**Saves from Wi-Fi games**. Don't delete one unless its player no longer needs it.

### How safe is it

Wi-Fi games are encrypted. The PIN connection uses a method that its encryption library still calls experimental, so
use a Wi-Fi you trust.

### When somebody leaves

- **The host leaves the app** (Home button, a call, the screen goes off): the game stands still for everybody and waits
  two minutes. If the host isn't back by then, the game ends and everybody's progress is saved.
- **Battery use set to Restricted** for D2Pocket in Android's settings on the host's phone: Android ends the game after
  about one minute.
- **The host chooses Save and Exit:** the game ends for everybody. Nobody else can take over as host.
- **Another player leaves the app:** the others play on. After 20 seconds without contact that player leaves the game
  and can use **Join again**.

## Controls

### Controller

Made for Xbox-style controllers. This is the default layout, as the game shows it:

![The Controls page in the game: a controller with what each button does](docs/images/controller.png)

|Button|Action|
|-|-|
|Left stick, pressed|Move, run on or off|
|Right stick, pressed|Aim, or choose an item on the ground; swap weapons|
|A|Talk, open or pick up what is near. By itself it never attacks|
|X, B, Y, RB, RT|Skills 2 to 6. While X has no skill, it uses skill 1 or the normal attack|
|LT + A, X, B, Y, RB, RT|Skills 7 to 12|
|LB|Item names on the ground on or off; with a loot filter, first shows everything for 10 seconds|
|D-pad left, up, right, down|Potions 1 to 4; with LB held, for the mercenary|
|LT + D-pad up, left, right, down|Inventory, character, skills, quests|
|LT + View|Choose skills: point at one and press the button that should have it|
|LT, in the inventory|Your mercenary's inventory|
|View, Menu|Map, close or game menu|

In menus and panels the D-pad jumps from place to place, A clicks, X is the right click and B goes back.
RT sells the item under the pointer or in the hand at a vendor, else it drops it.

### Touch

- The left thumb is a stick: put it down anywhere on the left and push.
- Tap the world to walk, attack, talk or pick up.
- **Act** talks, picks up and opens, else it uses skill 1. The ring around it holds skills 2 to 6, and **II** switches to 7 to 12.
- Tap an empty skill button to choose its skill. Drag off a skill button to aim.
- In bags and menus, tap to select and hold to use.
- Tap your mercenary's portrait to open its inventory.

The touch buttons hide while a controller or a mouse is in use.

### Change it

**Controls** in the game menu shows what every button does now. **Change buttons**, on that page and with a controller
also in the menu, is where you change them. The switches for the button hints and the touch buttons with their size and
opacity are there too, under **Options**, and everything about items is under **Items**. A mouse works there as well.

A mouse and keyboard work as in the original game, with gold pickup and item names on for them too.

### Loot and players

All of this is off, or at 1 player, until you change it; only **Right stick picks items** is on from the start.
**Reset to defaults** takes it back.

**Loot filter,** under **Items**. **Hide junk** hides plain weapons and armor, arrows, chipped gems and the like.
**Good stuff** leaves little more than rare items, bases with sockets, good gems and the best potions. **My own** lets you
choose for each of 16 kinds.

- A hidden item has no name and can't be picked up by accident. The **Item** button, LB or Alt shows everything for 10
  seconds, and then you can pick it up.
- Uniques, sets, runes, charms, jewels, quest items, Median's sacred items and whatever you dropped yourself, except
  gold, always keep their names. So does anything the filter does not know.

**Pick up** scrolls, belt potions, or arrows, throwing weapons and keys, under **Items**. They are taken as you walk by,
and only when they fit into your book, an equal stack or a belt column of the same kind; never into free space in the bag.
In single player, a stack of arrows or bolts also fills the quiver you wear once a quarter of it is empty, and the rest
stays on the ground. What you dropped stays there too. Throwing weapons fill only a stack in the bag, not the one in your
hand: that is how the original game does it.

**Right stick picks items,** under **Items**, is on from the start. While no enemy is on screen, tilt the right stick to
choose an item on the ground by its name and press A to pick it up. When an enemy comes, the stick aims again.

**Players,** under **Options**, for single player. It counts for monsters in places you have not entered yet, and is
remembered for Diablo II and for each mod. Typing `/players 3` still works too, but only until you leave that game.

## What to expect

This is an early version.

|Works|Not yet|
|-|-|
|Single player in widescreen|Cutscenes|
|Touch, controller, mouse and keyboard|Playing over the internet|
|Game files and characters over Wi-Fi, or from a folder on the phone, an SD card or a USB stick|Mods with their own program|
|Saving by itself when you leave the app|Updating a mod in place|
|Mods made only of data files|Loot filters from a file|
|Loot filter, refilling and players 1 to 8||
|A bigger stash, shared by your characters||
|New: playing together over one Wi-Fi, up to 8 players||

**How it was tested.** Mostly on the Android 15 emulator at a Pixel 6 Pro's screen size, and on Linux. Version 0.2.0 was
also tried briefly on a Pixel 6 Pro: updating, saving when you leave, adding a mod, bringing characters over and backing
them up to the PC. A controller, sound and copying the whole game over Wi-Fi have not been checked on a real phone.
Playing together was tested on Android emulators and on a PC. Two real phones in one game, a hotspot between phones, and
the speed with eight players on a phone have not been tried.
If something goes wrong, or simply works on your phone, please say so in an
[issue](https://github.com/Nugwa628/d2pocket/issues), with your phone model and Android version. Report Android problems
here, not to Redivivus.

**iPhone.** Redivivus can be built for the iPhone since December 2026. Bringing that to D2Pocket is in progress; there
is nothing to download yet.

## Build it yourself

You need the Android SDK, NDK 27.2.12479018, a JDK, CMake and Ninja, and SDL 3.4.12 built once for each ABI from its
source release:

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

Playing over Wi-Fi also needs the source of Mbed TLS 4.1.2. This downloads and checks it; without it, the APK is built
without playing over Wi-Fi:

```sh
android/get-mbedtls.sh "$ANDROID_SDK_ROOT/mbedtls-4.1.2"
export D2_MBEDTLS_DIR="$ANDROID_SDK_ROOT/mbedtls-4.1.2"
```

Then build the APK for both ABIs and install it:

```sh
android/build-apk.sh
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
```

Your own build is signed with your own key, so it cannot be installed over the one from the Releases page. Back up
your characters and uninstall that one first.

|Where|What|
|-|-|
|`android/`|the Android app: the setup screens, the manifest, the build script|
|`Source/StormMac/Win32Posix/`|the layer that gives the game its window, input, sound and files on Android; also touch, controller and the PC transfer|
|`Source/D2Client/Input/`|what the controller and touch buttons do in the game|
|`Source/`, `Redivivus/`|the game itself, from Redivivus|

The same tree still builds Redivivus for Windows, Linux and macOS: see [Redivivus's own README](docs/redivivus.md).

## Credits

- [Redivivus](https://github.com/jaenster/redivivus) by jaenster and its contributors: the game's source, which all of
  this stands on. Its own credits are [here](docs/redivivus.md#credits).
- [SDL](https://libsdl.org) for the window, sound and input on Android.
- The controller play owes ideas, not code, to PyreFly's controller-qol.

## License

MIT, see [LICENSE](LICENSE). Vendored code keeps its own license in `3rdparty/`; SDL is under the zlib license.
Mbed TLS, Copyright The Mbed TLS Contributors, is used under Apache-2.0; the build puts its license text into the program.

Diablo and Blizzard Entertainment are trademarks of Blizzard Entertainment, Inc., and the game art in the pictures above is
theirs. This project is not affiliated with or endorsed by Blizzard.
