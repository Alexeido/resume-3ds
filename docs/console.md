# On the console

The app follows the console's language: English, Spanish, French, German, Italian, Portuguese or Japanese (it can be changed in Settings). Its buttons are quoted here in Spanish, with a translation.

1. Back up your SD card.
2. In Luma's settings (hold SELECT at boot), turn on "Enable loading external FIRMs and modules".
3. Install `Resume.cia` with FBI, or copy `Resume.3dsx` to `/3ds/` and open it
   from the Homebrew Launcher. They are the same app: one is enough.
4. With your own server, press "Emparejar una consola" (Pair a console) on its web page: it shows a
   QR code with the address and the code below it.
5. The app guides you: GitHub or server (scan the QR code or type it in), whether the console is new
   or [one you already had](#getting-a-console-back), its picture and name (the model, unless you type
   another one with Y), and whether to sync all your official games or pick them yourself. If a game has
   a save both here and in the cloud, it asks which one to keep.
6. Once you trust it, turn on *Ajustes → Arranque automático* (Settings → Autostart) and reboot. The
   first time it syncs on its own, a notification in the HOME menu tells you so. After that one, they
   only come when you have something to do, such as choosing between two different saves.

The list has two sections, and L and R switch between them: *Oficiales* (official games) and *Homebrew
y otros* (homebrew, ports, GBA games made into titles...). In both, the chosen ones come first. It goes by the number Nintendo gives
each game, so the odd one may be on the wrong side; it changes nothing about how they sync. Many
ports keep their saves in a folder of the SD card instead of in the console. Resume only sees those of
[the ports it knows](#ports-that-save-on-the-sd-card).

*Ajustes → Todos los juegos oficiales* (Settings → All the official games) selects every official game
installed. The ones you install later are added the next time you open Resume. If you deselect one, it
stays that way. Homebrew is never included, but you can still select it by hand.

The list also shows games that are only on other consoles, in grey and with a cloud in the corner;
the top screen says which consoles have them. You can
select them too: if you install them here later, the save downloads on its own, without having to
open the game first.

The address can be a domain (uses HTTPS) or an IP address on your network (uses HTTP and port
8380). Use `http://`, `https://` or `:port` to change that.

Without autostart, the module uploads saves for as long as it stays alive, but only **downloads**
with the app open (Y button): without the modified `pm` there is no safe way to keep a game from
opening in the middle of a write.

## Getting a console back

If the SD card dies or you format it, set Luma and Resume up again and sign in to the same account.
The app recognises the console and asks "¿Eres tú?" (Is that you?) with its name and picture:

![The app asking "¿Eres tú, Salón?"](recover.png)

- **"Sí, soy yo"** (Yes, it's me): it gets its name, picture and chosen games back, and downloads the
  latest save of each one, even if the game hasn't been opened yet. The saves of games that aren't
  installed come down when you install them.
- **"No, es otra"** (No, it's another one): it shows the other consoles in the account, in case this
  one replaces one that broke, or you can add it as a new one.

If a game already has a save on the new card, the app asks which one to keep and preselects the cloud
one, even if the local one is newer: it is probably a game you had just started.

An entry in the account belongs to one console only. If you pick one that is still in use somewhere
else, that other console stops syncing until you set it up again. Nothing on it is deleted.

**How it recognises it.** By the device ID, which belongs to the hardware and doesn't change with the
SD card. The ID itself isn't sent: your account only gets a fingerprint worked out from it, different
for every account. It is stored the first time a version with this feature reads the account, so
consoles that haven't connected since then have to be picked from the list. It is only there to
suggest which console this is: signing in still takes your account.

With your own server, both the server and the app need this version.

## Your devices

*Ajustes, Tus equipos* (Settings, Your devices) lists the consoles and computers that use your account. Choose one to
remove it: it stops syncing at once, and the next time it connects it signs itself out. On this console it signs out
here. No save is deleted, on it or in the cloud, and it can always come back by signing in again.

If you lost it or it was stolen, and your saves are on GitHub, also revoke Resume in GitHub → Settings → Applications:
the permission is on its SD card, and only GitHub can cancel it. That signs out all your devices, so you have to sign in
again on the others. With your own server this isn't needed: its key stops working as soon as you remove it.

Versions before 0.5.7 stop syncing when they are removed, but don't delete the permission from their SD card.

## At boot

About 20 seconds after turning the console on, if there is Wi-Fi, everything pending is downloaded
without opening any game. It checks again when you open a game, just in case. This needs autostart.

## Syncing from the app

Y syncs everything. While it lasts, the top screen shows the game it is on, how much has gone up or come down,
the speed and how long that game has left, with a bar that has a section for each game. The bottom screen shows the
icons of all of them, and how each one ended.

It can be canceled at any time by holding B, or the button on the touch screen. The console doesn't go to sleep with the lid
closed until it finishes. Nothing is lost: the rest goes up later. The first time all the official games
are uploaded it takes longer, so leave the console charging. If you cancel that first one, "Todos los juegos
oficiales" (All official games) is turned off, and only the games that already have a save in the cloud stay selected.
With slow Wi-Fi, opening a game never waits for an upload.

## While you play

There is no need to close the game for its save to go up. With autostart on:

- About a minute after the game saves, the save is uploaded. After that, at most once every 15 minutes.
- **On closing the lid**, right away if there is anything new. The console goes to sleep when the
  upload finishes. If it can tell that there isn't enough time, or after a minute, the upload is cut off and done on
  opening it. The network is always let go of before sleeping, and nothing starts until the lid is opened.
- **With slow Wi-Fi** (less than 30 KB/s), nothing is uploaded while you play, in case the game needs it: it waits until
  you close the game or open the lid.
- **On opening it**, everything is synced a few seconds later, when the Wi-Fi is back. The save of a
  game that is open is never replaced: a newer one from another console has to wait until you close it.
- When the battery light starts blinking red, right away as well.
- On closing the game, always.

The save of the open game is only read. If two reads in a row don't match, the game was saving, and it
is tried again later. What you haven't saved in the game can't be uploaded.

To turn it off: *Ajustes → Subir mientras juegas* (Settings → Upload while playing). Saves then go up
only when you close the game, and the lid is no longer watched.

## Ports that save on the SD card

Resume knows where these ones, all by [EstebanPdN](https://github.com/EstebanPdN), keep their saves. Select them
like any other game: they are in *Homebrew y otros* (homebrew and others).

| Port | What is synced |
|---|---|
| Twilight Princess 3D | The save of each region, in `/3ds/zeldatp` |
| Wind Waker 3D | The save of each region, in `/3ds/WindWaker` |
| Zelda 3DS (A Link to the Past) | `/3ds/Zelda 3DS/saves`: saves, states, quests and randomizer |
| The Minish Cap 3DS | The `tmc*.sav` files and the extra buttons, in `/3ds/The Minish Cap 3DS` |
| Super Mario 64 3DS | The save, in `/3ds/sm64ds` |
| Mario Kart 64 3DS | Progress and ghosts, in `/3ds/MK64` |
| Starwing 3DS | Saves and checkpoints, in `/3ds/Starwing` |
| Legend of Doom 3DS | `/3ds/legend-of-doom/saves` |
| Mutiny 3DS | `/3ds/mutiny/mutiny.sav` |
| Worms 3DS | The memory card, in `/3ds/worms3ds/card` |
| Red Viper Color | The `.ram` files next to the games, in `/vb` and the folders inside it |

- Only those files are read, written or deleted. The game's data and settings, in the same folder, are left
  alone and aren't copied to the other consoles.
- They are uploaded when you close the game, not while you play or when you close the lid.
- While any game is open they wait, because a port started from the Homebrew Launcher can't be told apart.
- All your consoles need Resume 0.5.0 or later.

To add another one, see [Development](development.md#ports-that-save-on-the-sd-card).

## Light and notifications

While a save is being uploaded, downloaded or written, the notification light breathes in a dim **turquoise**: better not to
turn the console off. When it finishes, it pulses once, a bit brighter, and goes off. In Settings, *Light*, each console can
have its own colour (eight of them, none like those of SpotPass and StreetPass), blink twice instead, or keep it off.
If another light was pending (SpotPass, StreetPass), it goes off until the next notification.

The HOME menu notifications only show what you have to sort out yourself: a conflict between two
saves, a save that couldn't be put in place, or the console losing access to GitHub or your server.
The notification carries the Resume icon if the `.cia` is installed.

The app opens on **Novedades** (News) if other consoles have uploaded something since last time.

## New versions

When you open the app it checks whether there is a new version on GitHub, and offers it once. After
that it stays in *Ajustes → Actualizar Resume* (Settings → Update Resume), where you can also check
by hand. Nothing is installed without asking.

The download is checked against the hash published with the release before anything is replaced. The
`.cia` is installed and the app reopens; with the `.3dsx`, you have to open it again yourself. If the
background modules have changed, the app updates them the next time it opens and offers to reboot.
Until then, the old ones keep running.

The app can't update your own server: when the release notes ask for it, do that first.

## Music and sounds

Two quiet songs take turns while the app is open. *Ajustes → Música* (Settings → Music) turns them off.
The sounds of the buttons have their own switch, *Ajustes → Sonidos* (Settings → Sounds).

If there is no sound, `/3ds/dspfirm.cdc` is missing: the console's own sound program, which can't be
handed out with the app. Press L + down + SELECT and choose *Miscellaneous options → Dump DSP
firmware*, then open Resume again. It only has to be done once, and most homebrew needs it too.

## Clock

The clock is off until you turn it on, and you can turn it off again whenever you like. With it off,
Resume never touches the console's time.

**Any date will do.** You can keep the console years ahead or behind. When a save is uploaded, the
console says when it was saved and what time it has now; from the difference, the real date is
worked out and stored. Each console then sees the dates in its own time. The one thing it can't know
is that you changed the clock between saving and uploading: that save gets a wrong date, or none.

*Ajustes → Reloj* (Settings → Clock): choose a city. At boot, once there is Wi-Fi and no game open,
it gets the time from the internet (NTP), including daylight saving, and corrects the console if it
is more than 10 seconds off. "Poner en hora ahora" (Set the time now) does it right away. Keep in
mind that:

- If you turn the console on and open a game straight away, the time is corrected when you close it.
- To a game, a large correction looks like changing the time by hand. If the console lost its time,
  let it be corrected before opening Animal Crossing.
- It needs autostart to do this on its own.

## Which save is recommended

The dates on which each save was written are compared, and the newest one is recommended. If a date
is unknown, the app says so and preselects the cloud one. It doesn't matter if
the consoles are set to different times. The save you don't choose isn't lost: it stays in the history or in the
backup on the SD card. When [getting a console back](#getting-a-console-back), the cloud one is
preselected instead.

## What it does with each save

| Situation | What happens |
|---|---|
| Only changed here | It is uploaded |
| Only changed in the cloud | The local one is backed up and the cloud one is downloaded |
| Both changed, or it is the first time on this console | The app asks |
| The game suddenly lost its save | It asks; nothing is uploaded over the good one |
| The game has never been opened on this console | The save is created and the cloud one is downloaded. If that isn't possible, it tells you: open the game once |
| The local one is empty and was never synced | The cloud one is downloaded without asking |
| No save here or in the cloud | Nothing: it will be uploaded when there is one |

## History

Open a game with A → *Historial de partidas* (Save history). A goes back to that save on every
console; X pins it with a star. The last 30 are kept, plus up to 50 pinned ones per game, which
never expire. Going back deletes nothing: the save you had stays in the history. The server's web
page can do the same, and download them too.

Every download first makes a backup in `/3ds/SaveSync/backups` (last 5 per game; "Deshacer la última
descarga", Undo the last download).

## Waiting times

- Turning on the console and opening games you haven't selected never waits for anything.
- Without Wi-Fi there is no waiting: the save is uploaded when it comes back.
- When you open a selected game, the server has 5 seconds to answer. If it does, there are up to 15
  in total to download the save; if not, the game starts anyway, and for about five minutes it isn't even tried. A save
  too big to arrive in that time isn't waited for either: it is downloaded from the HOME menu.
- If you open any other game halfway through a sync, it starts at once. What was going up or coming down has 30 seconds to
  finish, and nothing else starts until you close the game.
- If you open the lid again while the console was still uploading before going to sleep, it stops waiting right away and
  stays awake.
- If the cloud rejects a save, or it can't be read, that save is left alone for an hour, or until it changes. The others
  carry on, and syncing from the app tries them all.
- Opening a game never waits for an upload. If one was under way it is cut off when the game is a selected one, and starts
  again later: the save stays on the console meanwhile.
- It only waits longer if the save was already being written: stopping there would break it.
- With a game open, the module only uses the network to upload its save (*Subir mientras juegas*, Upload while you play) and
  to sync on opening the lid.

On an Old 3DS, games that reboot the console when opened may start before there is Wi-Fi: for those,
what counts is what was synced before opening them.

## If games freeze or run slowly

Check for Luma plugins first: they load along with the games, and are easily forgotten. They are the `.3gx` files in
`/luma/plugins`, and they are turned off in Rosalina (L + Down + SELECT, *Plugin Loader*). When you report a problem,
Resume tells you if there are any, and the report says which games they are for.

## If the console won't boot

Put the SD card in a PC and delete `/luma/sysmodules/pm.cxi`,
`/luma/sysmodules/00040130005A5C02.cxi` and `/luma/sysmodules/00040130005A5E02.cxi`. To disable only
the sync module, create an empty file `/3ds/SaveSync/disabled`.

Without a PC: hold SELECT while turning the console on and, in Luma's menu, turn off "Enable loading external
FIRMs and modules". That menu comes before `pm.cxi` is loaded.

## Updating Luma

Autostart works with Luma 13.0 to 13.5, and `pm.cxi` depends on the version. *Ajustes → Luma3DS* (Settings) says
which one you have and how far you can go: **don't move to a newer one until Resume supports it**.

If Luma changes anyway, `pm.cxi` notices when the console boots, moves itself to `/3ds/SaveSync/pm.off` and reboots:

- If Resume has the right one for the new version, it takes its place and autostart goes on working.
- If it doesn't, Luma starts with its own and autostart is off. **Resume opens by itself**, to tell you and to check
  whether it can be turned on again. You can still sync with the Y button. With only the `.3dsx`, which isn't in the
  HOME Menu, you will see it the next time you open Resume.

Once a week, with autostart on and no game open, the console asks GitHub whether there is a new Luma. If its `pm` is
the same one as in 13.5, it writes that down and you can update without autostart turning off. If it isn't, a
notification in the HOME Menu tells you not to update yet, once for each version.

If you updated before that, *Comprobar* (Check), in *Luma3DS*, asks the same thing right then.

Turning autostart off before updating Luma is still the safest way: a very different Luma could fail before
`pm.cxi` gets to check anything.

If something fails, *Informar de un error* (Report a problem), in the settings, sends the log to this repository as an
issue, under your GitHub username. **It is public.** It carries the errors, the model, your consoles' names and the IDs of the
games you sync, but not your saves, the access to your account, the console's address or your server's. The same version on the same
console keeps adding to its issue. It needs automatic GitHub: with another option, the app says how to do it by hand.

The log is in `/3ds/SaveSync/log.txt`: the version, the console model, and what the cloud answers when it
rejects a save. Past 256 KB it becomes `log.old.txt` and starts again. The app's connection errors are in `/3ds/SaveSync/red.txt`, and
its exchanges with the module in `modulo.txt`. `server.txt` contains the console's key: don't share it.
If you lose the SD card, remove the console from the web page.
