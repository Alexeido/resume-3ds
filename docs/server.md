# Your own server

It is a small program that keeps the saves on a computer or Raspberry Pi of yours.

1. Install [Docker](https://docs.docker.com/get-started/get-docker/).
2. Download `resume-server-….zip` from [Releases](https://github.com/Alexeido/resume-3ds/releases/latest)
   and unzip it.
3. Open a terminal in that folder and type this, with the name you want instead of `YOUR_NAME`. It asks
   you to make up a password, of 8 characters or more:

       docker compose up -d --build
       docker compose exec savesync python3 /app/savesync_server.py adduser YOUR_NAME

4. In a browser, open `http://SERVER-IP:8380` (the address of that computer on your network, such as
   `192.168.1.20`) and sign in. To add a console, press "Emparejar una consola" (Pair a console).

It starts again by itself with the computer, as long as Docker does.

Without Docker, with just Python: `python3 savesync_server.py adduser YOUR_NAME` and then
`python3 savesync_server.py serve`.

This way it only works inside your network, and unencrypted: nobody can impersonate a console or alter
a save, but anyone listening on the network can read them, and the panel password too. **Don't open
port 8380 to the internet**: to use it away from home there is the tunnel, which encrypts and needs no
open ports on your router.

## With a Cloudflare tunnel and your domain

1. In the Cloudflare dashboard: Zero Trust → Networks → Tunnels → create one of type
   *Cloudflared*. Copy its token.
2. `cp .env.example .env` and paste the token into `TUNNEL_TOKEN`.
3. Add a *Public hostname* to the tunnel, for example `saves.yourdomain.com`, with service **HTTP**
   and address **`savesync:8381`** (8381, not 8380: there the server knows each visitor's real IP
   address and can slow down anyone guessing passwords).
4. Also set `SAVESYNC_URL=saves.yourdomain.com` in `.env`: it is the address the QR code will carry.
5. `docker compose --profile tunnel up -d --build`

In the app, scan the QR code or type `saves.yourdomain.com`, nothing else. If something fails:

- Don't put **Cloudflare Access** in front of `/v1/`: the console can't get through its login.
- *Bot Fight Mode* and similar rules may block the console.

## Test tunnel, without an account or a domain

    docker compose --profile quick up -d --build
    docker compose logs quick | grep trycloudflare.com

The address changes every time it restarts, so it is only good for testing. To change it in the app,
go to *Ajustes → Servidor* (Settings → Server) and scan the QR code again.
