# Servidor propio

    cd server
    docker compose up -d --build
    docker compose exec savesync python3 /app/savesync_server.py adduser TU_NOMBRE

O sin Docker: `python3 savesync_server.py adduser TU_NOMBRE` y luego `serve`.
Panel en `http://IP-DEL-SERVIDOR:8380`. Así funciona solo dentro de tu red, y sin cifrar:
nadie puede suplantar una consola ni alterar una partida, pero quien escuche la red puede
leerlas, y también la contraseña del panel. **No abras el puerto 8380 a internet**: para
eso está el túnel, que cifra y no necesita abrir nada en el router.

## Con un túnel de Cloudflare y tu dominio

1. En el panel de Cloudflare: Zero Trust → Networks → Tunnels → crear uno de tipo
   *Cloudflared*. Copia su token.
2. `cp .env.example .env` y pega el token en `TUNNEL_TOKEN`.
3. En el túnel añade un *Public hostname*, por ejemplo `saves.tudominio.com`, con servicio
   **HTTP** y dirección **`savesync:8381`** (8381, no 8380: ahí el servidor sabe la IP real
   de cada visitante y puede frenar a quien pruebe contraseñas).
4. En `.env` pon también `SAVESYNC_URL=saves.tudominio.com`: es la dirección que llevará el QR.
5. `docker compose --profile tunel up -d --build`

En la app escanea el QR o escribe `saves.tudominio.com`, sin nada más. Si algo falla:

- No pongas **Cloudflare Access** delante de `/v1/`: la consola no puede pasar su login.
- Si activas *Bot Fight Mode* o reglas parecidas, pueden bloquear a la consola.

## Túnel de prueba, sin cuenta ni dominio

    docker compose --profile rapido up -d --build
    docker compose logs rapido | grep trycloudflare.com

La dirección cambia cada vez que se reinicia, así que solo sirve para probar. Se cambia en
la app, en Ajustes → Servidor, escaneando el QR otra vez.
