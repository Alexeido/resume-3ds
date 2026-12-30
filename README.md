<p align="center"><img src="docs/logo.png" alt="Resume" width="420"></p>

<p align="center"><b>Your 3DS saves, safe and on all your consoles.</b></p>

<p align="center"><img src="docs/banner3d.png" alt="Resume in the HOME menu, in 3D" width="600"></p>

## What is it for?

- **Not losing your saves.** When you close a game, its save is copied off the console. If the SD card
  dies, put in a new one, open Resume, and it recognises your console and gives your saves back.
- **Playing on more than one 3DS.** Leave a game on one console and carry on from the same point on
  another.
- **Going back in time.** It keeps the last 30 saves of each game, in case you regret something.

You choose which games. Once set up it works on its own, and a purple light tells you that it has
saved or downloaded something. If two consoles have different saves, it asks you which one to keep.

![The app: setup, choosing a console and games, news, history and clock](docs/app.png)

<sub>The first screen, signing in to GitHub, isn't available yet: for now you pair the console with your own server.</sub>

## What you need

- **A 3DS or 2DS, any model, with [Luma3DS](https://github.com/LumaTeam/Luma3DS)** (custom firmware).
  For it to work on its own, Luma must be version 13.4 or 13.5. If you don't have it yet, follow
  [this guide](https://3ds.hacks.guide/).
- **Wi-Fi.**
- **A computer or Raspberry Pi at home to keep the saves**, turned on while you want them to sync.
  Saving to your GitHub account, with no computer needed, is on its way.

It works with games installed on the console. It **doesn't** cover cartridges, DSiWare, or system apps
such as the camera, nor the extra data a few games store apart from the save. The app is only in
Spanish for now.

> [!WARNING]
> **This is a beta, barely tested on real consoles.** Back up your SD card first, and start with a game
> you don't mind losing.

## Installing it

<img src="docs/qr-fbi.png" alt="QR code to install Resume with FBI" width="220" align="right">

1. **Get the computer ready.** Follow [these steps](docs/server.md) to start the server and create your
   user.
2. **Get the console ready.** Turn it on holding SELECT, turn on *Enable loading external FIRMs and
   modules*, and save with START.
3. **Install Resume.** Open FBI, go to *Remote Install → Scan QR Code* and point the console at this
   code.
4. **Open Resume** and follow the steps on screen. To connect it, press *Emparejar una consola* (Pair a
   console) on the server's web page and scan the code it shows.
5. **Let it work on its own.** When you trust it, turn on *Ajustes → Arranque automático* (Settings →
   Autostart) and reboot.

From then on, the app tells you when there is a new version and installs it if you say yes.

No FBI? Download `Resume.3dsx` from [Releases](https://github.com/Alexeido/resume-3ds/releases/latest),
copy it to the `3ds` folder on the SD card and open it from the Homebrew Launcher. You only need one of
the two.

> [!IMPORTANT]
> **Turn autostart off before updating Luma.** If the console ever won't boot,
> [deleting three files from the SD card fixes it](docs/console.md#if-the-console-wont-boot).

**Resume is free.** If you paid for it, you were ripped off: get it here for nothing.

Any questions? [How it works on the console](docs/console.md) covers getting a console back, the
history, the clock, and what happens in each case.

---

## For the technically minded

### Where the saves go

| | What you have to do | What the console can access |
|---|---|---|
| **Your own server** | Keep a PC or a Raspberry Pi running | Only your server |
| **Automatic GitHub** | Scan a QR code and sign in | All your repositories |
| **GitHub, one repository** | The same, and create the repository yourself | Only that repository |

The GitHub options are written but hidden in the released files, because the app still has to be
[registered with GitHub](docs/github.md#if-you-build-the-app). Saving to GitHub hasn't been tried on a
real console yet.

What real hardware has done so far: set its clock, upload a save from one console, and download it at
boot on another one that had never opened the game. The rest has only run on a PC and in an emulator.

### Documentation

- [On the console](docs/console.md): what it does in each case, waiting times and troubleshooting.
- [Your own server](docs/server.md): Docker, Cloudflare tunnel and your domain.
- [Saving to GitHub](docs/github.md): the two ways, what access they give and how to register the app.
- [Development](docs/development.md): building, tests, releases and connection security.

### Building it

With Docker and an internet connection, `./build.sh` leaves `Resume.cia` and `Resume.3dsx` in `build/`.

| Folder | What it is |
|---|---|
| `app/` | The 3DS app (`.cia` and `.3dsx`) |
| `sysmodule/` | Background process: notices when a game opens or closes, and syncs |
| `clock/` | Another process: sets the console's clock at boot and exits |
| `luma-pm/` | Patch for Luma3DS's `pm`: starts both and waits until the save is ready |
| `common/` | Engine, protocol and formats, shared and portable |
| `server/` | Server with a web panel. Python, no dependencies |
| `tests/` | The engine against the real server and a simulated GitHub, with power cuts |

### Licence

Copyright (C) 2026 Alexeido. Resume is free software under the
[GNU Affero General Public License, version 3](LICENSE). You can use it, change it and share it. If you
share it, changed or not, or let others use a modified server over a network, you have to give them the
full source code under this same licence. It comes with no warranty.

### Third-party licences

The parts below keep their own.

Full texts in [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

- [BearSSL](https://www.bearssl.org/), by Thomas Pornin: MIT.
- [quirc](https://github.com/dlbeer/quirc), by Daniel Beer, to read QR codes: ISC.
- The `pm` module from [Luma3DS](https://github.com/LumaTeam/Luma3DS), by TuxSH: MIT.
- The `pm:app` call is based on ideas from tcp3ds (MIT), and secure value handling on DaeMoon (MIT).
- The HOME menu model is converted with pycgfx, by skyfloogle: MIT.
- The typeface is Nunito: OFL (`app/art/Nunito-OFL.txt`).

A hobby project, not affiliated with Nintendo or GitHub. Trademarks belong to their owners.
