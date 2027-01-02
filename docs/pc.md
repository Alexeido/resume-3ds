# Resume for PC

Your computer as one more console: the saves you make on your 3DS show up in the
[Azahar](https://azahar-emu.org) emulator, and the other way round. It uses the same account as the consoles,
be it GitHub or your own server.

It is for **Linux** (x86-64: any distribution from 2020 on, and the Steam Deck) and **Windows** 10 and 11 (64 bits), in the
same languages as the console app: English, Spanish, French, German, Italian, Portuguese and Japanese.

> [!NOTE]
> A beta, tried on very few computers: on Windows, only on one. [Download it here](https://github.com/Alexeido/resume-3ds/releases/latest).

## Using it

1. [Download](https://github.com/Alexeido/resume-3ds/releases/latest) the `.zip` for Windows or the
   `.tar.gz` for Linux, uncompress it, and open `Resume.exe` or `resume`. It offers to install itself in your
   application menu; it works just as well without it, and never asks for an administrator's password.
2. Sign in with GitHub. If the `gh` tool is on the computer, it offers the account you have there. It isn't needed.
3. Give the computer a name and build its picture: shape, colour, window, lights and system.
4. Check that the emulator's folder is the right one, and choose the games.

**Your games.** The first tab is what can be played on this computer: the games installed in Azahar, those in the
folders it lists, and those in the folders you add in *Settings, Games folders*, with everything inside them. Azahar
only writes its list down when it opens a game or is closed, so a folder just added there may take a while to be seen
here. A game you open by hand in Azahar is remembered too. The games in grey are in your account, but not here.

*Play* downloads the newest save first and then opens the game in the emulator. With a game
open, *Close game* closes the emulator as the X of its window does: if it is set to, it asks first. That is all Resume
does as a launcher: the emulator's settings are changed in the emulator.

The game has to be on the computer: Resume moves saves, not games. It doesn't decrypt anything, nor does it have or
ask for keys.

**In the background.** By default Resume only works while its window is open. In *Settings* you can have it stay
next to the clock when you close it, and open with the computer. In that mode it loads no window at all, and takes up
2 to 4 MB of memory. GNOME needs the *AppIndicator* extension to show the icon; without it, open Resume again from the
menu. While a save is being uploaded or downloaded, the icon has a turquoise dot.

**New versions.** Once a day, Resume looks on GitHub for a newer version, and lets you know. *Update Resume* downloads it,
checks it, and opens the new one in the place of the old. *Settings, New versions* looks right now. Nothing changes until
you press the button, and your saves aren't touched.

**On Windows**, the first time, it may say that it *protected your PC*: the program isn't signed, because the
certificate costs money every year. *More info*, *Run anyway*. If you start Azahar as administrator, Resume can't see
which game is open, and leaves every save alone until you close it.

## When it syncs

- On opening Resume, every 15 minutes, and when you press the button.
- When you open the emulator, and when you open or close a game.
- A few seconds after you copy a new game to one of your games folders, or to one inside it.
- While you play: what you save goes up by itself once the game has been quiet for 20 seconds, 15 minutes apart at least.

The saves of all the games you sync are kept here, even those of games that aren't on this computer, so that they are
ready when you add the game. If together they are over 100 MB, only those of the games that are here.

With a game open, its save is never touched. If there is something newer, a notification tells you to close the game,
and then it is downloaded. If there are two different saves, it asks which one to keep, as on the console.

## Your devices

*Devices* shows the consoles and computers of your account. *Remove* takes one out: it stops syncing, and signs itself
out the next time it connects. *Sign out* does the same with this computer. No save is deleted. If you lost one, see
[what else to do](console.md#your-devices).

## If something fails

*Settings, Report a problem* sends the log to this repository as an issue, under your GitHub username. **It is public**: it
has the errors, your version of Windows or Linux, your devices' names and the IDs of your games, but not your saves, the
access to your account or your user's folder. If Resume ever closes because of an error, it says so the next time and
offers to send it. With your own server there is no GitHub account to send it with: it opens the page and the folder of the log.

## Your saves are safe

- Before replacing a save, the one that was there is kept, and *Go back to the previous save* puts it back.
- *See the history* lists the last 30 saves of each game, on any device, to go back to one. The ones you pin, with the
  star, are never deleted: up to 50 of each game.
- *Export* takes a save out as a `.zip` with its files; *Import* brings in one of those, or one from the console
  (`.sspk`).
- Where: `~/.local/share/resume-3ds`, or `%LOCALAPPDATA%\resume-3ds` on Windows, with the backups and the log. The
  permission for your account is kept in the system's keyring (the *Credential Manager* on Windows), or, if there is
  none, in a file that only you can read.

## How it knows what is open

Azahar keeps the game's file open while it runs. Resume looks at which files the emulator's process has open and reads
the game's number in their header. If it finds something it can't recognise, it doesn't write anything until it is closed.

## For the technically minded

`pc/` is in Rust, with the window in [Slint](https://slint.dev), and the sync engine is the consoles' own: the C
code in `common/`, compiled inside.

    pc/build.sh     # both packages, in build/ (Docker and internet). Only one: pc/build.sh linux, or windows
    cd pc && cargo build --release --features test-hooks
    python3 pc/tests/test_pc.py pc/target/release/resume build/simcon_gh   # with a simulated console and GitHub
    python3 pc/tests/test_pc.py resume.exe build/simcon_gh                 # the Windows one, in Wine
    python3 pc/tests/texts.py                                              # every text has its translation

| File | What it is |
|---|---|
| `csrc/shim.c` | What the engine shows to Rust |
| `src/plat.rs`, `src/net.rs` | What the engine asks of the machine: files, saves and network |
| `src/azahar.rs`, `src/ncch.rs` | The emulator's folders, games, and which one is open |
| `src/worker.rs` | The only thread that uses the engine |
| `src/os/linux.rs`, `src/os/windows.rs` | What each system does in its own way: open files, icon, notifications, installing |
| `src/update.rs` | New versions: how to publish one is in [Development](development.md#releasing) |
| `src/lang.rs`, `lang/` | The languages. To add one, copy `en.json`, translate it and add it to `ALL` |
| `src/tray.rs` | The background mode, without a window |
| `src/pcart.rs`, `art/os.json` | The pictures of computers |

`RESUME_DATA` changes the data folder.
