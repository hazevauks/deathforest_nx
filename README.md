<div align="center">

<img src="launcher/icon.jpg" alt="Death Forest" width="160">

# deathforest_nx

**Death Forest on Nintendo Switch**

An unofficial Nintendo Switch wrapper for the Android version of
**Death Forest**.

[![Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Version](https://img.shields.io/badge/Version-0.0.1-4C8BF5?style=for-the-badge)](#)
[![Unity](https://img.shields.io/badge/Unity-6000.0.46f1-000000?style=for-the-badge&logo=unity&logoColor=white)](#)
[![ARM32](https://img.shields.io/badge/Android-armeabi--v7a_(32--bit)-3DDC84?style=for-the-badge&logo=android&logoColor=white)](#)
[![Downloads](https://img.shields.io/github/downloads/hazevauks/deathforest_nx/total?style=for-the-badge&label=Downloads&color=8A2BE2)](https://github.com/hazevauks/deathforest_nx/releases)

</div>

---

The port is built on the [android32](https://github.com/aks796/android32)
runtime. It is in early testing: [NOTES.md](NOTES.md) says how it works and what
has been checked on a console so far.

The port is a wrapper: it loads the game's own code from your APK and gives it
what it expects from Android. **No game files are included.** You need your own
copy of the game.

## What you need

- A Switch with Atmosphère and [sphaira](https://github.com/ITotalJustice/sphaira)
- Your own APK of **Death Forest** (`com.Copygame.TheDeathForest`, armeabi-v7a)
- About 100 MB free on the SD card besides the APK, for the first start

## Installing

1. Copy `deathforest_nx.nro` to `sd:/switch/deathforest_nx/`.
2. Copy your APK into the same folder (any file name ending in `.apk`).
3. In sphaira: **Homebrew › Death Forest › Install Forwarder**.
4. Start the new icon on the HOME menu. The first start unpacks the game's
   libraries from the APK, once.

To update, replace the NRO in the folder and start the icon: the port updates
itself.

To remove it, delete `sd:/switch/deathforest_nx/` and the folder under
`atmosphere/contents/` named in `title_id.txt`.

## Controls

| Switch | Game |
| --- | --- |
| Left stick / D-pad | walk (on the motorbike: steer) |
| Right stick | look |
| A, B, L, R | flashlight on / off |
| + | pause |
| Touch screen | as on a phone (handheld) |

In the menus the sticks and the D-pad move a pointer, and **A**, **X**, **Y**,
**ZL** or **ZR** touch what is under it.

The game itself has no interact button: it picks items up and opens doors when
you walk into them. The flashlight switch is the port's: on the phone the light
stays on until its batteries are gone. While it is off the battery does not run
down (`flashlight_saves_battery` in the settings).

## Settings

`sd:/switch/deathforest_nx/config.ini`, written on the first start: the camera's
speed and direction, the pointer's speed, the resolution. Each option is
explained in the file.

## Reporting a problem

Open an issue with `debug.log` (and `crash.log`, if there is one) from the game's
folder. The logs carry an identifier of the port's install on your console.

## Building

GitHub Actions builds every push (`.github/workflows/build.yml`); the
`deathforest_nx_sd` artifact is the SD card layout. Locally, with Docker:
`git submodule update --init`, libnx32 and mesa32 as the android32 README says,
`python3 runtime/tools/gen_imports.py`, `./build.sh`, then `launcher/build.sh`.

## Credits

- [android32](https://github.com/aks796/android32), libnx32 and mesa32 by aks796
- [dcr_sea_nx](https://github.com/aks796/dcr_sea_nx) by aks796: the Mono JIT,
  garbage collector and Unity layers this port grew from
- The `.so` loader derives from the work of Andy Nguyen (TheOfficialFloW) and fgsfds

## Disclaimer

Death Forest belongs to its authors. This project is not affiliated with,
endorsed or sponsored by them. It contains no code, executables or assets of the
game.

## License

MIT, see [LICENSE](LICENSE).
