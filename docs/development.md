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

## Releasing

The version number is `VERSION` in the `Makefile`. The app and the QR code in the README look for
`releases/latest`, so for people to get a version:

- The tag is `v` plus the number, and the release **isn't marked as a pre-release**.
- It has `Resume.cia`, `Resume.3dsx` and `SHA256SUMS.txt` (from `sha256sum`), with those names. The
  app doesn't install anything whose hash isn't in that file.
- It also has `THIRD-PARTY-LICENSES.txt`, `LICENSE` and the server's `.zip`, which carries a copy of `LICENSE`.
- The repository is public. A fork changes `REPO` in the `Makefile`, and the QR code with
  `python3 app/art/qr_fbi.py`.

The app only asks for a reboot if the module that is running, or `pm`, isn't the one it brings, byte by byte.
With the same code they come out the same, whenever and wherever they are built; that is why `BUILD_TIME` in the
`Makefile` is a fixed date. To see whether a release needs a reboot, compare `build/romfs/savesync.cxi` and
`build/romfs/pm-*.cxi` with those of the previous one.

### The program for PC

Its number is `version` in `pc/Cargo.toml`, and its releases are apart from the consoles':

- The tag is `pc-v` plus the number, and the release **must not be the latest one**: that is where the consoles look for
  theirs. With `gh`, `gh release create pc-v0.1.5 --latest=false`.
- It has the two packages `pc/build.sh` makes, with their names as they are, and a `SHA256SUMS.txt` with both. The program
  doesn't change to anything whose hash isn't in that file, nor to one that can't start on that computer.
- If the computer's package isn't in `SHA256SUMS.txt`, it isn't offered there: a release can be for one system only.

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
