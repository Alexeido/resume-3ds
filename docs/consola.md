# En la consola

1. Haz una copia de la SD.
2. En Luma (SELECT al encender) activa "Enable loading external FIRMs and modules".
3. Instala `build/Resume.cia` con FBI, o copia `build/Resume.3dsx` a `/3ds/` y ábrelo
   desde Homebrew Launcher. Es la misma app: con una basta.
4. Con servidor propio, pulsa "Emparejar una consola" en su web: sale un QR y, debajo, la
   dirección y el código.
5. La app te guía: GitHub o servidor (escanear el QR o escribirlo a mano), nombre de la consola,
   dibujo, qué juegos sincronizar y, si un juego tiene partida aquí y en la nube, cuál se
   queda.
6. Cuando te fíes, Ajustes → Arranque automático, y reinicia.

En la lista salen también los juegos que solo están en otras consolas, con una nube en la
esquina. Se pueden marcar igual: si luego los instalas aquí, la partida se baja sola, sin
tener que abrir el juego antes.

La dirección puede ser un dominio (usa HTTPS) o una IP de tu red (usa HTTP y el puerto
8380). Con `http://`, `https://` o `:puerto` se cambia lo que haga falta.

Sin arranque automático el módulo sube partidas mientras siga vivo, pero solo **baja**
con la app abierta (botón Y): sin el `pm` modificado no hay forma segura de evitar que un
juego se abra en plena escritura.

## Al encender

Unos 20 segundos después de encender, si hay wifi, se baja todo lo pendiente sin abrir
ningún juego. Al abrir un juego se vuelve a mirar, por si acaso. Hace falta el arranque
automático.

## Luz y avisos

Cada vez que se sube o se baja una partida, la luz de notificaciones da tres latidos
**morados**. Si había otra luz pendiente (SpotPass, StreetPass), se apaga hasta el siguiente
aviso.

En las notificaciones del menú HOME solo sale lo que tienes que resolver tú: un conflicto
entre dos partidas, una partida que no se ha podido poner, o que la consola ya no puede
entrar en GitHub o en tu servidor. El aviso lleva el icono de Resume si está instalado el `.cia`.

La app abre en **Novedades** si otras consolas han subido algo desde la última vez.

## Reloj

Ajustes → Reloj: elige ciudad. Al encender, cuando haya wifi y ningún juego abierto, coge
la hora de internet (NTP), con el cambio de verano, y corrige la consola si va mal más de
10 segundos. "Poner en hora ahora" lo hace en el momento. Hay que saber que:

- Si enciendes y abres un juego enseguida, la hora se corrige al cerrarlo.
- Para un juego, una corrección grande es como cambiar la hora a mano. Si la consola perdió
  la hora, deja que se corrija antes de abrir Animal Crossing.
- Para que lo haga solo, hace falta el arranque automático.

## Qué partida se recomienda

Se compara la fecha en que se escribió cada partida y se recomienda la más nueva. Si no se
sabe alguna fecha, la app lo dice y deja preparada la de la nube. La fecha depende de que
el reloj estuviera bien al guardar. La que no se elige no se pierde: queda en el historial
o en la copia de la SD.

## Qué hace con cada partida

| Situación | Qué pasa |
|---|---|
| Solo cambió aquí | Se sube |
| Solo cambió en la nube | Copia de la de aquí y se baja |
| Cambiaron las dos, o es la primera vez en esta consola | Pregunta en la app |
| El juego se quedó sin partida de golpe | Pregunta; no se sube encima de la buena |
| Nunca se ha abierto el juego en esta consola | Se crea la partida y se baja la de la nube. Si no se puede, avisa: ábrelo una vez |
| Aquí está vacía y nunca se ha sincronizado | Se baja la de la nube sin preguntar |
| No hay partida ni aquí ni en la nube | Nada: se subirá cuando la haya |

## Historial

Abre un juego con A → Historial de partidas. A vuelve a esa partida en todas las consolas;
X la fija con una estrella. Se guardan las 30 últimas y, aparte, hasta 50 fijadas por
juego, que no caducan. Volver atrás no borra nada: la que había queda en el historial.
Desde la web se puede hacer lo mismo y además descargarlas.

Cada descarga guarda antes una copia en `/3ds/SaveSync/backups` (últimas 5 por juego;
"Deshacer la última descarga").

## Esperas

- Encender la consola y abrir juegos sin marcar no espera a nada.
- Sin wifi no se espera: la partida se sube cuando vuelva.
- Al abrir un juego marcado, el servidor tiene 5 segundos para contestar. Si contesta, hay
  hasta 15 en total para bajar la partida; si no, el juego arranca igual, y durante dos
  minutos ni se intenta.
- Solo se espera más si ya se estaba escribiendo la partida: cortar ahí la rompería.
- Con un juego abierto el módulo no usa la red.

En Old 3DS, los juegos que reinician la consola al abrirse pueden arrancar
antes de que haya wifi: en esos cuenta lo sincronizado antes de abrirlos.

## Si la consola no enciende

Mete la SD en un PC y borra `/luma/sysmodules/pm.cxi`,
`/luma/sysmodules/00040130005A5C02.cxi` y `/luma/sysmodules/00040130005A5E02.cxi`. Para dejar solo el módulo sin efecto, crea un
archivo vacío `/3ds/SaveSync/disabled`.

**Desactiva el arranque automático antes de actualizar Luma**: cada `pm.cxi` solo vale para
su versión (13.4 o 13.5). Actualiza, y vuelve a activarlo desde la app: pone el que toca.

El registro está en `/3ds/SaveSync/log.txt`. Los fallos de conexión de la app, en
`/3ds/SaveSync/red.txt`, y lo que habla con el módulo, en `modulo.txt`. `server.txt` contiene la clave de la
consola: no lo compartas. Si pierdes la SD, quita la consola desde la web.
