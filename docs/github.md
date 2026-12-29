# Guardar las partidas en GitHub

No hay que montar nada: la consola habla directamente con GitHub. Hay dos formas.

**GitHub automático.** Escaneas el QR con el móvil, entras en tu cuenta y escribes el código.
La app crea sola un repositorio privado, `partidas-3ds`, y no hay que hacer nada más. A cambio,
el permiso vale para **todos tus repositorios** (leer y cambiar, no borrar) y se guarda en la SD.

**GitHub, un repositorio.** Un poco más largo, pero el permiso es solo para ese repositorio:

1. En la app elige **GitHub, un repositorio**. Sale un QR y un código: escanéalo con el móvil, entra en tu
   cuenta y escribe el código.
2. Con los otros dos QR, crea un repositorio **privado** y dale permiso a Resume solo en ese
   (*Only select repositories*). La app no acepta repositorios públicos.
3. En las demás consolas basta con el código: el repositorio ya aparece.

Cada partida es un commit, con el juego y la consola en el mensaje. Si dos consolas guardan a
la vez, GitHub rechaza la segunda y la consola vuelve a mirar: no se pierde nada. En el
repositorio, `index.txt` tiene la última partida de cada juego, `history/` las versiones,
`saves/` las partidas, y `library.txt` e `icons/` los juegos de cada consola.

Hay que saber que:

- **El permiso se guarda en la SD** (`/3ds/SaveSync/github.txt`). Quien tenga la SD puede leer y
  cambiar ese repositorio (con el automático, todos los tuyos). Se retira en GitHub → Settings → Applications.
- Las partidas van sin cifrar dentro del repositorio.
- Se guardan 30 versiones de cada juego y las fijadas (hasta 50). Las que se quitan siguen en el
  historial de git, así que el repositorio solo crece. Si algún día pesa demasiado, crea otro.
- La consola debe tener bien la fecha, o no podrá comprobar que habla con GitHub.
- Al pasar de un servidor a GitHub, o al revés, no se copia el historial. Cada consola sube lo
  que tiene y, si no coincide, pregunta.

## Para quien compile la app

Hay que registrar la app en GitHub, una vez para todos los que usen ese `.cia`. No hacen falta
secretos ni claves. Lo que se deje vacío en `github.mk` no sale en la app.

Para *GitHub automático*, una *OAuth App*: Settings → Developer settings → OAuth Apps → New OAuth
App, con cualquier nombre y direcciones, y **Enable Device Flow** marcado. Su *Client ID* va en
`GH_OAUTH_ID`.

Para *GitHub, un repositorio*, una *GitHub App*:

1. En GitHub → Settings → Developer settings → GitHub Apps → New GitHub App: cualquier nombre y
   página, sin *Webhook*, permiso de repositorio **Contents: Read and write**, y *Any account*
   si la van a usar otras personas.
2. Marca **Enable Device Flow**.
3. Pon el *Client ID* y el nombre que sale en su dirección en `github.mk`, y compila.
