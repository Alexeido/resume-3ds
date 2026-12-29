# Desarrollo

Antes se llamaba *Save Sync*. Por dentro sigue el nombre antiguo (`/3ds/SaveSync/` en la SD, los
ficheros del servidor y del repositorio): así una actualización no pierde nada.

    ./build.sh          # build/Resume.cia y .3dsx (Docker e internet)
    make -j3 test       # motor contra el servidor real, con apagones simulados
    ./build.sh emu      # y tests/test_emu.py: capa de consola en el emulador Azahar
    python3 app/art/make_art.py   # icono, banner e iconos (Pillow)
    python3 app/art/logo.py       # logotipo, para la app, la web y el menú HOME
    python3 app/art/banner3d.py CARPETA_DE_PYCGFX vista.png   # modelo 3D del menu HOME
    python3 app/art/consoles.py   # dibujos de consolas, para la app y la web

Si Docker Desktop no está en marcha, usa `DOCKER_CONTEXT=default ./build.sh`.

Con GitHub, la consola valida el certificado: las autoridades en las que confía están en
`common/roots.h`, y si GitHub cambiara a otra habría que añadirla. `tests/fake_github.py` imita a
GitHub para las pruebas.

Con un servidor propio habla TLS 1.2 con BearSSL y **no valida el certificado**: no hace falta, porque
cada petición y respuesta va firmada con una clave que solo tienen la consola y el
servidor. Así no depende de que la 3DS tenga bien la hora ni las autoridades al día.
Cloudflare, como en cualquier web que pase por él, sí puede ver el contenido.
