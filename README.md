<p align="center"><img src="docs/logo.png" alt="Resume" width="420"></p>

<p align="center"><b>Your 3DS saves, safe in the cloud and on all your consoles.</b></p>

Resume keeps the save data of your Nintendo 3DS in the cloud, on consoles running
[Luma3DS](https://github.com/LumaTeam/Luma3DS). Close a game and its save is uploaded.

- **With one console**, it is your backup: if the SD card dies, put in a new one, open Resume and get
  your saves back.
- **With several**, it also keeps them in sync: turn on another one and the save is already there.

![The app: signing in to GitHub, choosing a console and games; news, history and clock](docs/app.png)

> [!WARNING]
> **Barely tested on real consoles.** So far, real hardware has set its clock, uploaded a save from
> one console, and had another one download it at boot without ever having opened the game. Everything
> else has only run on a PC and in an emulator, and saving to GitHub hasn't been tried on a console
> yet. Back up your SD card and start with a game you don't mind losing.

## What it does

- **Only the games you choose.** Nothing is synced until you select it.
- **On its own, if you want.** With autostart on, it downloads whatever is pending at boot and uploads
  each save when you close the game. A purple light tells you that something was synced.
- **Without losing saves.** If there are two different ones, it asks which to keep. It makes a backup
  on the SD card before every download.
- **It knows your console.** Come back with an empty SD card and it asks "¿Eres tú?" (Is that you?).
  Say yes and it gets back its name, its games and all their saves.
- **History.** 30 versions per game, plus up to 50 pinned ones that never expire.
- **Your saves stay yours.** They go to a private repository in your GitHub account or to a server
  you run yourself.
- **The right time, or yours.** If you want, a separate module gets the time from the internet at boot,
  including daylight saving. If you'd rather keep your console on another date, that's fine too: the
  dates of your saves are corrected when they are uploaded.
- **Updates itself.** When there is a new version, the app offers to install it.

Not covered: cartridges (their save travels with them), system apps such as the camera, DSiWare, and
the extra data (*extdata*) some games store separately.

The app and the server's web panel are only in Spanish for now.

## What you need

- Any 3DS or 2DS model with Luma3DS. Autostart needs version 13.4 or 13.5.
- Wi-Fi.
- Somewhere to keep the saves:

| | What you have to do | What the console can access |
|---|---|---|
| **Automatic GitHub** | Scan a QR code and sign in | All your repositories |
| **GitHub, one repository** | The same, and create the repository yourself | Only that repository |
| **Your own server** | Keep a PC or a Raspberry Pi running | Only your server |

The GitHub options don't show up in the app until whoever builds it
[registers it with GitHub](docs/github.md#if-you-build-the-app). That hasn't been done yet, so for
now the released files only work with your own server.

## Getting started

<img src="docs/qr-fbi.png" alt="QR code to install Resume.cia with FBI" width="220" align="right">

With FBI on the console, choose *Remote Install → Scan QR Code* and point it at this code: it installs
the latest `Resume.cia`. That file is all you need on the console: the background modules come inside.

You can also download it from [Releases](https://github.com/Alexeido/resume-3ds/releases). If you
prefer the Homebrew Launcher, use `Resume.3dsx` **instead**: it is the same app without the HOME menu
icon.

1. Back up your SD card.
2. In Luma's settings (hold SELECT at boot), turn on *Enable loading external FIRMs and modules*.
3. Install `Resume.cia` with the QR code, or copy `Resume.3dsx` to `/3ds/`.
4. Open Resume and follow the steps.
5. Once you trust it, turn on *Ajustes → Arranque automático* (Settings → Autostart) and reboot.

To build it yourself you need Docker and an internet connection: `./build.sh` leaves both files in
`build/`.

> [!IMPORTANT]
> Turn autostart off **before updating Luma**. If the console won't boot,
> [deleting three files from the SD card fixes it](docs/console.md#if-the-console-wont-boot).

## Documentation

- [On the console](docs/console.md): what it does in each case, history, clock, waiting times and troubleshooting.
- [Saving to GitHub](docs/github.md): the two ways, what access they give and how to register the app.
- [Your own server](docs/server.md): Docker, Cloudflare tunnel and your domain.
- [Development](docs/development.md): building, tests and connection security.

## How it is built

| Folder | What it is |
|---|---|
| `app/` | The 3DS app (`.cia` and `.3dsx`) |
| `sysmodule/` | Background process: notices when a game opens or closes, and syncs |
| `clock/` | Another process: sets the console's clock at boot and exits |
| `luma-pm/` | Patch for Luma3DS's `pm`: starts both and waits until the save is ready |
| `common/` | Engine, protocol and formats, shared and portable |
| `server/` | Server with a web panel. Python, no dependencies |
| `tests/` | The engine against the real server and a simulated GitHub, with power cuts |

<p align="center"><img src="docs/banner3d.png" alt="Resume in the HOME menu, in 3D" width="600"></p>

## Third-party licences

Full texts in [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

- [BearSSL](https://www.bearssl.org/), by Thomas Pornin: MIT.
- [quirc](https://github.com/dlbeer/quirc), by Daniel Beer, to read QR codes: ISC.
- The `pm` module from [Luma3DS](https://github.com/LumaTeam/Luma3DS), by TuxSH: MIT.
- The `pm:app` call is based on ideas from tcp3ds (MIT), and secure value handling on DaeMoon (MIT).
- The HOME menu model is converted with pycgfx, by skyfloogle: MIT.
- The typeface is Nunito: OFL (`app/art/Nunito-OFL.txt`).

A hobby project, not affiliated with Nintendo or GitHub. Trademarks belong to their owners.
