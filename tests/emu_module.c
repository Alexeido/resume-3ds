// El modulo de sincronizacion entero, tal cual, como .3dsx: mismo arranque, mismo monton
// de memoria y mismos hilos. Otro hilo hace de app: se conecta al puerto y pide una vuelta.
// Lo maneja tests/test_emu.py. Escribe sdmc:/emu.out.
#include <3ds.h>
// El emulador no tiene puertos con nombre: se le da uno anonimo y se guarda el otro extremo.
static volatile Handle s_door;
static Result testPort(Handle *server, Handle *client, const char *name, s32 max)
{
    (void)name;
    Handle keep = 0;
    Result res = svcCreatePort(server, client, NULL, max);
    if (R_SUCCEEDED(res) && R_SUCCEEDED(svcDuplicateHandle(&keep, *client))) s_door = keep;
    return res;
}
#define svcCreatePort testPort
#define main moduleMain
#include "../sysmodule/source/main.c"
#undef main

static u8 s_stack[0x2000] __attribute__((aligned(8))); // fuera del monton, que es lo que se prueba
static u32 s_state[4]; // conectado, vueltas, ultimo resultado, respuestas
static volatile bool s_over;

// Sin libctru: este hilo no tiene lo que ella prepara en los suyos.
static void client(void *arg)
{
    (void)arg;
    Handle port = 0;
    u32 *cmd = getThreadCommandBuffer();
    for (int i = 0; i < 100 && (!s_door || R_FAILED(svcCreateSessionToPort(&port, s_door))); i++) svcSleepThread(100 * 1000 * 1000LL);
    s_state[0] = port != 0;
    cmd[0] = IPC_MakeHeader(SS_CMD_APPSYNC, 0, 0);
    if (port && R_SUCCEEDED(svcSendSyncRequest(port)))
        for (int i = 0; i < 600; i++) {
            svcSleepThread(100 * 1000 * 1000LL);
            cmd[0] = IPC_MakeHeader(SS_CMD_STATUS, 0, 0);
            if (R_FAILED(svcSendSyncRequest(port))) break;
            s_state[3]++;
            s_state[1] = cmd[3];
            s_state[2] = cmd[4];
            if (!cmd[2] && cmd[3]) break;
        }
    g_quit = true;
    svcCloseHandle(port); // despierta al hilo que atiende el puerto
    s_over = true;
    svcExitThread();
}

int main(void)
{
    Handle th;
    char text[80];
    svcCreateThread(&th, client, 0, (u32 *)(s_stack + sizeof(s_stack)), 0x31, -2);
    moduleMain();
    for (int i = 0; i < 150 && !s_over; i++) svcSleepThread(100 * 1000 * 1000LL);
    FS_Archive sd;
    Handle f;
    u32 done;
    FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    int n = sniprintf(text, sizeof(text), "FIN conectado=%lu vueltas=%lu resultado=%lu respuestas=%lu acabado=%d\n",
                      s_state[0], s_state[1], s_state[2], s_state[3], s_over);
    if (R_SUCCEEDED(FSUSER_OpenFile(&f, sd, fsMakePath(PATH_ASCII, "/emu.out"), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
        FSFILE_Write(f, &done, 0, text, n, FS_WRITE_FLUSH);
        FSFILE_Close(f);
    }
    while (true) svcSleepThread(1000 * 1000 * 1000LL);
}
