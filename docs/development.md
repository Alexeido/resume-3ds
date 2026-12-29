# Development

It used to be called *Save Sync*. The old name lives on inside (`/3ds/SaveSync/` on the SD card, the
server's files and the repository's), so that updating never loses anything.

    ./build.sh          # build/Resume.cia and .3dsx (Docker and internet)
    make -j3 test       # the engine against the real server, with simulated power cuts
    ./build.sh emu      # and tests/test_emu.py: the console layer in the Azahar emulator
    python3 app/art/make_art.py   # icon, banner and app icons (Pillow)
    python3 app/art/logo.py       # logo, for the app, the web and the HOME menu
    python3 app/art/banner3d.py PYCGFX_FOLDER preview.png   # 3D model for the HOME menu
    python3 app/art/consoles.py   # console pictures, for the app and the web

The version number is `VERSION` in the `Makefile`; releases are tagged `v` plus that number.

If Docker Desktop isn't running, use `DOCKER_CONTEXT=default ./build.sh`.

With GitHub, the console validates the certificate: the authorities it trusts are in
`common/roots.h`, and if GitHub switched to another one it would have to be added.
`tests/fake_github.py` imitates GitHub for the tests.

With your own server it speaks TLS 1.2 through BearSSL and **doesn't validate the certificate**. It
doesn't need to, because every request and response is signed with a key only the console and the
server have. That way it doesn't depend on the 3DS having the right time or an up-to-date list of
authorities. Cloudflare can see the contents, as with any website that goes through it.
