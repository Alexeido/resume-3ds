<p align="center"><img src="docs/header.png" alt="Resume" width="640"></p>

<p align="center"><b>Your 3DS saves, backed up on their own and the same on all your consoles.</b><br>
Free, with no server to set up: they go to a private repository in your own GitHub account.</p>

<img src="docs/qr-fbi.png" alt="QR code to install Resume with FBI" width="200" align="right">

### Install it from the console

1. In FBI, go to **Remote Install → Scan QR Code** and point the console at this code.
2. Open Resume and follow its three steps.

You need [Luma3DS](https://github.com/LumaTeam/Luma3DS). First time? Read [the whole guide](#installing-it) below.

> [!WARNING]
> **This is a beta, barely tested on real consoles.** Back up your SD card first, and start with a game
> you don't mind losing.

<br clear="right">

## What is it for?

<table>
<tr>
<td width="33%" align="center" valign="top"><b>Play on any of your consoles</b><br><br><img src="docs/home.png" alt="The list of games, all up to date. In grey, the ones only other consoles have"><br><br>Leave a game on one and carry on from the same point on another. In grey, what only the others have.</td>
<td width="33%" align="center" valign="top"><b>Go back in time</b><br><br><img src="docs/history.png" alt="Save history of Majora's Mask, with saves from two consoles over several days"><br><br>It keeps the last 30 saves of each game, and the ones you pin with a star for good.</td>
<td width="33%" align="center" valign="top"><b>Nothing gets lost</b><br><br><img src="docs/choose.png" alt="Mario Kart 7 with two different saves, one on each console, to choose from"><br><br>Played on two consoles at once? It asks you which save to keep. The other one stays in the history.</td>
</tr>
</table>

- **It works on its own.** When you close a game or the lid, its save is copied off the console. A dim
  turquoise light tells you that it is at work, and a last pulse that it is done.
- **If the SD card dies**, put in a new one and open Resume: it recognises your console and gives your saves back.
- **You choose which games**, or tell it to take all the official ones.
- **It speaks your console's language**: English, Spanish, French, German, Italian, Portuguese or Japanese. Is a
  translation off? They are plain text files in [app/lang](app/lang), and in [pc/lang](pc/lang) for the computer.

## What you need

- **A 3DS or 2DS, any model, with [Luma3DS](https://github.com/LumaTeam/Luma3DS)** (custom firmware). For it
  to work on its own, any version from 13.0 to 13.5. If you don't have it yet, follow [this guide](https://3ds.hacks.guide/).
  I use it on New 3DS consoles. **I haven't tested it on any Old 3DS or Old 2DS yet**: it is made to work there, but they
  have less free memory. If you try it, [tell me how it goes](https://github.com/Alexeido/resume-3ds/issues).
- **Wi-Fi.**
- **A [GitHub](https://github.com/signup) account**, which is free. If you'd rather keep your saves at home, you
  can use [your own server](docs/server.md) instead.

It works with games installed on the console, and with [EstebanPdN's ports](docs/console.md#ports-that-save-on-the-sd-card),
which save on the SD card: Twilight Princess, Wind Waker, Minish Cap, Mario Kart 64... It **doesn't** cover cartridges, DSiWare, or system apps
such as the camera, nor the extra data a few games store apart from the save.

## Installing it

1. **Get the console ready.** Turn it on holding SELECT, turn on *Enable loading external FIRMs and
   modules*, and save with START.
2. **Install Resume** with the QR code [at the top](#install-it-from-the-console).
3. **Open Resume** and choose *GitHub, automatic*. Scan the code on the screen with your phone, sign in, and
   type the letters and numbers the console shows.
4. **Say which console it is**, and whether you want all your official games synced or would rather pick
   them.
5. **Let it work on its own.** When you trust it, turn on *Settings → Autostart* and reboot.

On your other consoles, do the same with the same account. From then on, the app tells you when there is a
new version and installs it if you say yes.

> [!NOTE]
> GitHub will ask you to let Resume into **all your repositories**: that is what lets it create its own.
> The permission is stored on the SD card. If you lose the card, remove it in GitHub → *Settings →
> Applications*. If that is too much for you, use [your own server](docs/server.md).

> [!IMPORTANT]
> **Turn autostart off before updating Luma.** If the console ever won't boot,
> [deleting three files from the SD card fixes it](docs/console.md#if-the-console-wont-boot).

**No FBI?** Download `Resume.3dsx` from [Releases](https://github.com/Alexeido/resume-3ds/releases/latest),
copy it to the `3ds` folder on the SD card and open it from the Homebrew Launcher. You only need one of
the two.

## And on your computer

**Resume for PC** brings the same saves to the [Azahar](https://azahar-emu.org) emulator, and the other way round: play on
the 3DS, and carry on from the same point on the computer. It uses the same account, finds your games, and has a button to play them.

<p align="center"><a href="https://github.com/Alexeido/resume-3ds/releases/latest"><b>Download it for Windows or Linux</b></a> · <a href="docs/pc.md">How it works</a></p>

It is even newer than the console app, so it has been tried on very few computers. It doesn't bring any games or keys.

## Questions

**Any questions?** [How it works on the console](docs/console.md) covers getting a console back, the
history, the clock, and what happens in each case.

**Resume is free.** If you paid for it, you were ripped off: get it here for nothing.

## What's next

1. **Azahar on Android.**
2. **Several playthroughs of the same game**, each with its own timeline. Want to start Pokémon X again without giving up
   your old save? Choose which one you are playing, and all your consoles switch to it.
3. **RetroArch**, besides Azahar.

Just ideas for now, which may never happen:

- DS games played with TWiLight Menu++.
- Resume for the Switch.

---

## For the technically minded

### Where the saves go

| | What you have to do | What the console can access |
|---|---|---|
| **Automatic GitHub** | Scan a QR code and sign in | All your repositories |
| **Your own server** | Keep a PC or a Raspberry Pi running | Only your server |
| **GitHub, one repository** | The same as automatic, and create the repository yourself | Only that repository |

The last one is written but hidden in the released files: it needs
[another registration with GitHub](docs/github.md#if-you-build-the-app).

What real hardware has done so far: set its clock, upload saves to GitHub, even with the game open, and
download one at boot on another console that had never opened the game. The rest has only run on a PC and
in an emulator.

### Documentation

- [On the console](docs/console.md): what it does in each case, waiting times and troubleshooting.
- [On the PC](docs/pc.md): the same saves in the Azahar emulator, on Linux and Windows.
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
| `pc/` | Resume for PC: the same account, with the saves of Azahar |
| `server/` | Server with a web panel. Python, no dependencies |
| `tests/` | The engine against the real server and a simulated GitHub, with power cuts |

### Licence

Copyright (C) 2026 Alexeido. Resume is free software under the
[GNU Affero General Public License, version 3](LICENSE). You can use it, change it and share it. If you
share it, changed or not, or let others use a modified server over a network, you have to give them the
full source code under this same licence. It comes with no warranty.

**The music is the exception.** The two songs in `app/art/music` were made with [Suno](https://suno.com)
and are not under the AGPL: they are only for non-commercial use, under Suno's terms. For anything
commercial, take them out or put your own in their place.

### Third-party licences

The parts below keep their own.

Full texts in [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

- [BearSSL](https://www.bearssl.org/), by Thomas Pornin: MIT.
- [quirc](https://github.com/dlbeer/quirc), by Daniel Beer, to read QR codes: ISC.
- [stb_image](https://github.com/nothings/stb), by Sean Barrett, to read JPEG icons: MIT.
- [Tremor and libogg](https://xiph.org/vorbis/), by Xiph.Org, for the music: BSD.
- The `pm` module from [Luma3DS](https://github.com/LumaTeam/Luma3DS), by TuxSH: MIT.
- The `pm:app` call is based on ideas from tcp3ds (MIT), and secure value handling on DaeMoon (MIT).
- The HOME menu model is converted with pycgfx, by skyfloogle: MIT.
- The typeface is Nunito: OFL (`app/art/Nunito-OFL.txt`).
- Resume for PC: the window is made with [Slint](https://slint.dev) (GPL-3.0), and the icons are enlarged with
  [xBRZ](https://sourceforge.net/projects/xbrz/), by Zenju, in the version of Thomas Bell (GPL-3.0). The logos of the systems come from
  [Simple Icons](https://simpleicons.org) and [Bazzite](https://bazzite.gg), and belong to their owners.

The icons of official games on your other consoles come from [3dsdb](https://github.com/ghost-land/3dsdb).

A hobby project, not affiliated with Nintendo or GitHub. Trademarks belong to their owners.
