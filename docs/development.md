# Development

It used to be called *Save Sync*. The old name lives on inside (`/3ds/SaveSync/` on the SD card, the
server's files and the repository's), so that updating never loses anything.

    ./build.sh          # build/Resume.cia and .3dsx (Docker and internet)
    make -j3 test       # the engine against the real server, with simulated power cuts
    ./build.sh emu      # and tests/test_emu.py: the console layer in the Azahar emulator
    python3 app/art/make_art.py   # icon, banner and app icons (Pillow)
    python3 app/art/sounds.py     # sounds of the buttons (numpy)
    python3 app/art/logo.py       # logo, for the app, the web and the HOME menu
    python3 app/art/banner3d.py PYCGFX_FOLDER preview.png   # 3D model for the HOME menu
    python3 app/art/icondb.py   # list of the games with a public icon: see inside
    python3 app/art/consoles.py   # console pictures, for the app and the web
    python3 app/art/pcs.py        # the PCs' ones, in layers, for the app: see inside

The program for PC has [its own page](pc.md).

## Issues

`.github/labels.py` labels each new issue (3DS or PC, which kind, report or idea) from what the programs and the forms in
`.github/ISSUE_TEMPLATE` write. If the text of a report or of the form changes, it has to change too. For the ones that have
no labels: Actions, *Labels*, *Run workflow*.

## Releasing

One release for everything, as most projects do: the consoles, Windows, Linux and the server. The console app's number is
`VERSION` in the `Makefile`, and the PC program's is `version` in `pc/Cargo.toml`.

What tells people that there is a new version is not the release but the files in [`metadata/`](../metadata): `3ds.txt`,
`windows.txt` and `linux.txt`. Each program reads its own from the main branch, and finds there the last version, the
release it is in and the SHA-256 of its file. So if only one of them changes, only that one offers it. In order:

1. Publish the release. The tag is `v` plus the number, and it **isn't marked as a pre-release**: the QR code in the README
   looks for `releases/latest`.
2. It has `Resume.cia` and `Resume.3dsx`, with those names; the two packages `pc/build.sh` makes, with theirs; and the
   server's `.zip`, which carries a copy of `LICENSE`. If one of the programs hasn't changed, attach the file of the previous
   release. The notes link to `LICENSE` and `THIRD-PARTY-LICENSES.txt`, which are in the source code of the same release.
3. `python3 metadata/update.py v0.5.7`. It downloads what has been published and fills in the files of what has changed.
4. Commit `metadata/` to main. From then on, Resume offers it.

No program changes to anything whose hash isn't the one in its file, nor the one for PC to one that can't start there.

**Older versions look elsewhere**, and have to be thought of while there are people with them:

- Consoles with 0.5.6 or earlier look at the version of `releases/latest`, and at its `SHA256SUMS.txt` (from `sha256sum`),
  with both `Resume` files. Without it they can't update by themselves. The latest release always has to be one with them.
- Resume for PC 0.1.5 looks for the highest `pc-v` tag, such as `pc-v0.5.7`, whose release has the package with that same
  number in its name and in its `SHA256SUMS.txt`. It needs one last release like that, with `--latest=false`, to get to one
  that reads `metadata/`.

The repository is public. A fork changes `REPO` in the `Makefile` and in `pc/build.rs`, and the QR code with
`python3 app/art/qr_fbi.py`.

The app only asks for a reboot if the module that is running, or `pm`, isn't the one it brings, byte by byte.
With the same code they come out the same, whenever and wherever they are built; that is why `BUILD_TIME` in the
`Makefile` is a fixed date. To see whether a release needs a reboot, compare `build/romfs/savesync.cxi` and
`build/romfs/pm-*.cxi` with those of the previous one.

## Supporting another version of Luma

`common/luma_versions.h` says which versions each `pm.cxi` is good for. The app reads it, and so does `pm` itself, which
steps aside if it finds itself in another one (`luma-pm/resume.c`). For a new version, compare its `sysmodules/pm` with
the last one's:

- **It comes out the same**, or only the comments change: extend the range of the last one.
- **It changes**: add it to `LUMAS` and `LUMA_COMMIT_` in the `Makefile`, to `LUMA_PMS` with its own number, and to
  `tests/check_cxi.py`. See that `luma-pm/autostart.patch` still applies.

Until then, Resume can find out by itself whether the first case applies: it compares git's hash of `sysmodules/pm` in
the user's version with `LUMA_NEWEST_TREE` (`common/luma.c`), and leaves the answer in
`/3ds/SaveSync/luma.ok`, which `pm` reads when it boots in a version it doesn't know. The module asks once a week, and the
app when the user presses the button.

When `pm` steps aside (`luma-pm/resume.c`), it puts the right one in place from the copies that the app leaves in
`/3ds/SaveSync/pm-*.cxi`. If there is none, it opens Resume in the next boot, with the same parameters that Luma uses for
its "Hbmenu autoboot": with Luma's own `pm` nothing of ours runs, so no module could post a notification.

Whether it is the same or it changes, update `LUMA_NEWEST`, `LUMA_NEWEST_PM`, `LUMA_NEWEST_TREE` (the build checks it), the versions in `tests/test_pm.c`, and the README. The `pm` of 13.0, 13.1 and 13.4,
compiled, are the same byte by byte, and its code didn't change from 13.1 to 13.3.3: that is why there is one for all of them.

If Docker Desktop isn't running, use `DOCKER_CONTEXT=default ./build.sh`.

## Ports that save on the SD card

They are listed in `common/folder.c`: title ID, folder, and which files are the save. Anything not on that list is
never touched, so list the save and nothing else: no game data, no settings that depend on the console, and none of
the copies the game makes for itself while saving. Take the paths from the port's code or its released file, and
add a few of them, good and bad, to `folders()` in `tests/test_common.c`.

## Connection security

With GitHub, the console validates the certificate: the authorities it trusts are in
`common/roots.h`, and if GitHub switched to another one it would have to be added. If the certificate
isn't valid on the console's date, it asks for the real one over plain HTTP and tries again, never
accepting a date before the build. That way it works with the clock set to anything.
`tests/fake_github.py` imitates GitHub for the tests.

With your own server it speaks TLS 1.2 through BearSSL and **doesn't validate the certificate**. It
doesn't need to, because every request and response is signed with a key only the console and the
server have. That way it doesn't depend on the 3DS having the right time or an up-to-date list of
authorities. Cloudflare can see the contents, as with any website that goes through it.
