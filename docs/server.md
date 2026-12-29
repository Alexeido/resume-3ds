# Your own server

    cd server
    docker compose up -d --build
    docker compose exec savesync python3 /app/savesync_server.py adduser YOUR_NAME

Or without Docker: `python3 savesync_server.py adduser YOUR_NAME` and then `serve`.
The panel is at `http://SERVER-IP:8380`. This way it only works inside your network, and
unencrypted: nobody can impersonate a console or alter a save, but anyone listening on the network
can read them, and the panel password too. **Don't open port 8380 to the internet**: that is what
the tunnel is for. It encrypts, and needs no open ports on your router.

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
