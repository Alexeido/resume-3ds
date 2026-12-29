<p align="center"><img src="docs/logo.png" alt="Resume" width="420"></p>

<p align="center"><b>Sigue tu partida donde la dejaste, en cualquiera de tus 3DS.</b></p>

Resume sincroniza las partidas guardadas entre varias Nintendo 3DS con
[Luma3DS](https://github.com/LumaTeam/Luma3DS). Cierras el juego en una consola y la partida se
sube; enciendes otra y ya está ahí.

![La app: entrar en GitHub, elegir consola y juegos; novedades, historial y reloj](docs/app.png)

> [!WARNING]
> **Poco probado en consolas reales.** Ahí ya se ha visto poner la hora, subir una partida desde
> una consola y que otra la baje al encender, sin haber abierto nunca el juego. Lo demás, solo en el
> PC y en emulador; guardar en GitHub todavía no se ha probado en una consola. Haz copia de la SD y
> empieza con un juego que no te importe.

## Qué hace

- **Solo los juegos que elijas.** De entrada no se sincroniza nada.
- **Sola, si quieres.** Con el arranque automático baja lo pendiente al encender y sube cada partida al
  cerrar el juego. Una luz morada avisa de que se ha movido algo.
- **Sin perder partidas.** Si hay dos distintas, pregunta cuál se queda. Antes de cada descarga
  guarda una copia en la SD.
- **Historial.** 30 versiones por juego, y hasta 50 fijadas que no caducan.
- **Tus partidas son tuyas.** Van a un repositorio privado de tu GitHub o a un servidor que montas tú.
- **Reloj en hora.** Un módulo aparte coge la hora de internet al encender, con el cambio de verano.

Quedan fuera los cartuchos (su partida viaja con ellos), las apps del sistema como la cámara, DSiWare
y los datos extra (*extdata*) que algunos juegos guardan aparte.

## Qué necesitas

- Una 3DS o 2DS, de cualquier modelo, con Luma3DS. El arranque automático pide la versión 13.4 o 13.5.
- Wifi.
- Un sitio donde guardar las partidas:

| | Qué hay que hacer | A qué tiene acceso la consola |
|---|---|---|
| **GitHub automático** | Escanear un QR y entrar en tu cuenta | A todos tus repositorios |
| **GitHub, un repositorio** | Lo mismo, y crear tú el repositorio | Solo a ese repositorio |
| **Servidor propio** | Tener un PC o una Raspberry Pi encendidos | Solo a tu servidor |

Las opciones de GitHub no salen en la app hasta que quien la compila
[la registra en GitHub](docs/github.md#para-quien-compile-la-app). En este repositorio todavía no lo está.

## Empezar

Hacen falta Docker e internet para compilar:

    git clone https://github.com/Alexeido/resume-3ds
    cd resume-3ds
    ./build.sh

1. Haz una copia de la SD.
2. En Luma (SELECT al encender) activa *Enable loading external FIRMs and modules*.
3. Instala `build/Resume.cia` con FBI, o copia `build/Resume.3dsx` a `/3ds/`.
4. Abre Resume y sigue los pasos.
5. Cuando te fíes, Ajustes → Arranque automático, y reinicia.

> [!IMPORTANT]
> Desactiva el arranque automático **antes de actualizar Luma**. Si la consola no enciende,
> [se arregla borrando tres ficheros de la SD](docs/consola.md#si-la-consola-no-enciende).

## Documentación

- [En la consola](docs/consola.md): qué hace en cada caso, historial, reloj, esperas y problemas.
- [Guardar en GitHub](docs/github.md): las dos formas, qué permisos dan y cómo registrar la app.
- [Servidor propio](docs/servidor.md): Docker, túnel de Cloudflare y tu dominio.
- [Desarrollo](docs/desarrollo.md): compilar, pruebas y seguridad de la conexión.

## Cómo está hecho

| Carpeta | Qué es |
|---|---|
| `app/` | La app de la 3DS (`.cia` y `.3dsx`) |
| `sysmodule/` | Proceso residente: detecta cuándo se abre y se cierra un juego, y sincroniza |
| `clock/` | Otro proceso: pone la consola en hora al encender y se cierra |
| `luma-pm/` | Parche al `pm` de Luma3DS: arranca los dos y espera a que la partida esté lista |
| `common/` | Motor, protocolo y formatos, compartidos y portables |
| `server/` | Servidor con panel web. Python, sin dependencias |
| `tests/` | Motor contra el servidor real y un GitHub simulado, con cortes de luz |

<p align="center"><img src="docs/banner3d.png" alt="Resume en el menú HOME, en 3D" width="600"></p>

## Licencias de terceros

- [BearSSL](https://www.bearssl.org/), de Thomas Pornin: MIT.
- [quirc](https://github.com/dlbeer/quirc), de Daniel Beer, para leer los QR: ISC.
- El `pm` de [Luma3DS](https://github.com/LumaTeam/Luma3DS), de TuxSH: MIT.
- La llamada a `pm:app` se basa en ideas de tcp3ds (MIT), y el tratamiento del valor seguro, en DaeMoon (MIT).
- El modelo del menú HOME se convierte con pycgfx, de skyfloogle: MIT.
- La letra es Nunito: OFL (`app/art/Nunito-OFL.txt`).

Proyecto de aficionado, sin relación con Nintendo ni con GitHub. Las marcas son de sus dueños.
