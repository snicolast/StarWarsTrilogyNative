<h1 align="center">Nico SWT</h1>

<p align="center">
  <b>An unofficial, fan-made recompilation of the 1998 arcade game Star Wars Trilogy Arcade.</b><br>
  Not an emulator: the original program, recompiled to C++ on your own PC from your own copy, with a modern Vulkan renderer.<br>
  For Windows PC, Mac (Apple silicon) and Linux.
</p>

> [!IMPORTANT]
> **Unofficial fan project.** Not affiliated with, endorsed or sponsored by SEGA, Lucasfilm or Disney.
> Nothing from the original game is in this repository: no ROM, no code, no music or voices. To play
> you need your own copy of the arcade game (`swtrilgy.zip`), and the game is built from it on your PC.

<p align="center">
  <a href="https://www.youtube.com/@snicolast"><img src="https://img.shields.io/badge/YouTube-@snicolast-red?logo=youtube&logoColor=white" alt="YouTube: snicolast"></a>
  <a href="https://buymeacoffee.com/snicolast8u"><img src="https://img.shields.io/badge/Buy_me_a_coffee-snicolast8u-FFDD00?logo=buymeacoffee&logoColor=black" alt="Buy me a coffee"></a>
</p>

## What you get

- **True widescreen**, not stretched: 16:9, 21:9, 32:9, 48:9 for three monitors, or AUTO to fill any window.
- **Ray-traced sun shadows** and ambient occlusion, haze, bloom, light shafts and HDR lighting.
- **New looks, made for this port**:
  - New explosions in Yavin: billowing fireballs, sparks, burning debris and TIE fighters breaking
    into pieces of themselves, with a louder, deeper sound panned to where they are
    (OPTIONS > GRAPHICS > EXPLOSIONS: ARCADE for the original ones).
  - Space redrawn with a deep star field and the Milky Way; the Death Star as in the films, with
    thousands of lights in its trenches.
  - Lightsabers, lasers and explosions light what is around them; Vader's suit shines; Boba
    Fett's desert has wind ripples.
- **Sharp and smooth**: MSAA, FXAA or NVIDIA DLAA and DLSS (with dynamic resolution), and the 3D drawn between the game's frames at 120 / 144 Hz and above.
- **Arcade sound**, with the Digital Sound Board's music and voices, and surround and headphone modes.
- **Mouse, gamepad (gyro too), light gun or flight stick**, with aim assist and force feedback as rumble.
- **ARCADE ORIGINAL** (OPTIONS > EXPERIENCE): the cabinet as it was, straight to the SEGA logo and the
  attract, coin and START to play, with the original look and sound (in 4:3 or widescreen).
- **Settings for every effect**, from laptops to RTX cards, and **achievements and stats** in Records.
  The achievements are also written to `achievements/achievements.csv` for [PlayniteAchievements](https://github.com/justin-delano/PlayniteAchievements) (Editor, Spreadsheet Import).

<table>
  <tr>
    <td><img src="docs/img/death_star.jpg" alt="TIE fighters locked on in front of the Death Star"></td>
    <td><img src="docs/img/hoth.jpg" alt="Walkers on Hoth in true widescreen"></td>
  </tr>
  <tr>
    <td><img src="docs/img/endor.jpg" alt="Speeder bike chase on Endor"></td>
    <td><img src="docs/img/yavin.jpg" alt="X-wings over the Death Star in Yavin"></td>
  </tr>
</table>

## New: Dogfight (preview)

A game mode made for this port, under **Play > DOGFIGHT**: first-person space combat in an X-wing,
from its cockpit, with the game's own ships, sounds and music.

- **SQUADRON BATTLE**: your squadron against the TIE fighters in three rounds, each bigger and
  harder, with aces among them. Save your wingmen, chain kills for the multiplier, and enter your
  initials among the TOP 5.
- A short **tutorial** before the first battle teaches the controls (it can be repeated from the pause menu).
- Gamepad: left stick steers, right stick rolls, LB / RB slower and faster, right trigger fires, X locks on,
  LT is the braking turn, Y hides the cockpit. Keyboard and mouse: arrows or mouse steer, A / D roll,
  W / S speed, Space or click fires, T or right click locks on, Shift brakes, C changes the view.

A first version: wider controller support and more modes will follow.

## ⚠️ ROM not included

You need your own **`swtrilgy.zip`**, the *Rev. A* set (Sega Model 3 Step 2.1, files like
`epr-21379a.17`). Nothing from it is in this repository, and other versions will not work.
It must include `epr-21119.ic8` (the force feedback board), which some older sets lack: without it
the game stops at *FAILED FEEDBACK LEVER INITIALIZE*. `build.bat` says which chips are missing.

## Install

<p align="center">
  <a href="https://github.com/snicolast/NicoLauncher-Hub"><img src="docs/img/nicolauncher.png" alt="NicoLauncher" width="480"></a>
</p>

You need Windows 10/11 (64-bit) and a GPU with a Vulkan 1.3 driver (most from 2016 on).
DLAA and DLSS need an NVIDIA RTX; on other cards ANTI-ALIASING offers FXAA instead, and the game builds the same on any GPU.

Install it with **[NicoLauncher](https://github.com/snicolast/NicoLauncher-Hub)**, a free app that
downloads, builds, updates and starts the game for you. No Visual Studio, nothing to set up by hand.

1. Download NicoLauncher, either one:
   - **[NicoLauncher-setup.exe](https://github.com/snicolast/NicoLauncher-Hub/releases/latest/download/NicoLauncher-setup.exe)**, the installer: run it.
   - **[NicoLauncher-portable.zip](https://github.com/snicolast/NicoLauncher-Hub/releases/latest/download/NicoLauncher-portable.zip)**, everything in one folder: unzip it anywhere and run `NicoLauncher.exe`
     ([portable mode](https://github.com/snicolast/NicoLauncher-Hub/blob/main/docs/portable.md)).
2. In the launcher, open **Nico SWT**, press **Install** and choose your `swtrilgy.zip` when it asks.
3. Press **Play**.

On a Mac with Apple silicon, see [docs/MACOS.md](docs/MACOS.md); on Linux (x86_64 or arm64, Raspberry Pi 5 too),
see [docs/LINUX.md](docs/LINUX.md). Both are maintained by contributors.

### Update

NicoLauncher tells you when there is something new. Press **Update**.

## Controls

| | Mouse and keyboard | Gamepad |
|---|---|---|
| Aim | Move (or the arrow keys) | Sticks, or gyro (turn on GYRO AIM in CONTROLS) |
| Fire (trigger) | Left click or Space | R2 / R1 / A |
| Second trigger | Right click or Ctrl | L2 / L1 / B |
| EVENT button | E or middle click | X |
| Coin + start | 5, then 1 | BACK, then START |
| Pause | Esc | START |

F11 or Alt+Enter switches between the window and full screen (**Options > Display > Mode**: window, borderless or
exclusive fullscreen at the **Resolution** you pick). Everything else is in **Options**.

- **Mouse / light gun**: the sight goes where you point (Sinden, Gun4IR and other guns seen as a
  mouse work as is). OPTIONS > CONTROLS can make the mouse move the flight lever instead.
- **Gun outputs** (OPTIONS > CONTROLS > GUN OUTPUTS) sends the recoil, the hits and the shield to Hook Of The Reaper or
  QMamehook (MAME network outputs on port 8000, game `swtrilgy`), for a GUN4IR's, an OpenFIRE's or a Sinden's recoil and rumble.
- **Flight sticks** (T.Flight HOTAS, Extreme 3D...) are the cabinet's lever: buttons 1 fire,
  2 second trigger, 3 EVENT, 4 coin, 5 start. Plug the stick in its PC mode.
- **Invert in duels** (OPTIONS > CONTROLS) turns the aim round in the lightsaber duels only.

## Experimental

Untested on real hardware. Feedback welcome in the issues.

- **Telemetry** (OPTIONS > EXPERIENCE > EXPERIMENTAL): sends the craft's motion in the flights, the shield, the score
  and every hit, for a motion rig or haptics. [OGS-TS](https://github.com/Open-Game-Standards/OGS-Telemetry-Standard) format,
  multicast `239.255.17.17:40123`. Thanks to Brian Gilbert.

## More

- Other recompiled arcade games: [The Lost World](https://github.com/snicolast/LostWorldNative)
  and [Sega Rally 2](https://github.com/snicolast/SegaRally2Native).
- [How it works](docs/ARCHITECTURE.md): the PowerPC to C++ recompiler and the hardware.

## Support

If you enjoy the port and want to help with the time and tools behind it, you can buy me a coffee.
Entirely optional: it supports the work on this project, not the game, which belongs to Sega.

<a href="https://buymeacoffee.com/snicolast8u"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="50"></a>

## License

The code in this repository is under the [MIT License, with additional terms](LICENSE). The libraries and fonts in
`third_party/` keep their own licenses. The port's own art (the menus' pictures and the gamepad
button pictures) is in [Nico HD Packs](https://github.com/snicolast/nicohdpacks), downloaded when the game is built; the
button pictures are [Controller Input Icons](https://opengameart.org/content/controller-input-icons) by ElDuderino (CC0), and a PlayStation pad's are drawn from them in [NicoEngine](https://github.com/snicolast/NicoEngine). DOGFIGHT's cockpit (`models/cockpit`) is "X-Wing Cockpit Version 3" by MichaelEGA, from the
[Open Galaxy](https://github.com/MichaelEGA/Open-Galaxy) project ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), converted for this game. The game itself (ROM, code, data, music and voices) is
not included and stays the property of its owners: you need your own copy of `swtrilgy.zip`.

DLAA and DLSS use the [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS), under NVIDIA's own license.
NVIDIA's `nvngx_dlss.dll` is always downloaded from NVIDIA. The `dlss_bridge.dll` that NicoLauncher installs get
is built from `tools/dlss_bridge` and kept, with NVIDIA's license and notice, in
[NicoLauncher-Hub](https://github.com/snicolast/NicoLauncher-Hub/tree/main/dlss). NVIDIA, DLSS and RTX are
trademarks of NVIDIA Corporation.

**No prebuilt downloads.** The license does not allow anyone to share a compiled build of this
port, a ROM, or anything made from one. I have never published any of them: everyone builds the
game themselves from their own `swtrilgy.zip`. Any ready-to-play download you find elsewhere is
not from me, breaks the license, and is at your own risk.

<sub>A fan project for personal use, not affiliated with or endorsed by SEGA, Lucasfilm or Disney.
Star Wars is a trademark of Lucasfilm Ltd.</sub>
