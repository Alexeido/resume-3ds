// Resume - reloj. Sysmodule aparte: al encender espera a la wifi, pregunta la hora
// a internet (NTP), la pone con el horario de la ciudad elegida y se cierra.
//
// No cambia la hora con un juego abierto. La app puede pedirlo en el momento dejando el
// fichero SS_CLOCK_NOW, porque ella tambien cuenta como aplicacion abierta.
#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "savesync.h"
#include "tz.h"

#define NOTIF_TERMINATE 0x100u
#ifndef SOC_ADDR
#define SOC_ADDR  0x08000000
#endif
#define SOC_SIZE  0x60000
#define MS_1900_2000 3155673600000LL
#define UNIX_2000    946684800LL
#define UNIX_1900    2208988800u
#define SANE_AFTER   1767225600u // 1-1-2026: antes de eso la respuesta esta mal
#define TOLERANCE_MS 10000 // hay juegos que castigan cambiar la hora: por unos segundos no merece la pena
#define GIVE_UP_S    (6 * 3600)

u32 __stacksize__ = 0x4000; // libctru la saca de este monton: tiene que sobrar sitio
static u8 g_heap[0x8000] __attribute__((aligned(16)));
void __system_allocateHeaps(void)
{
    extern char *fake_heap_start, *fake_heap_end;
    fake_heap_start = (char *)g_heap;
    fake_heap_end = (char *)g_heap + sizeof(g_heap);
}
void __appInit(void) { if (R_FAILED(srvInit()) || R_FAILED(fsInit())) svcExitProcess(); }
void __appExit(void) { fsExit(); srvExit(); }

static FS_Archive s_sd;
static FS_Path path(const char *p) { return fsMakePath(PATH_ASCII, p); }

static u32 readFile(const char *p, char *buf, u32 cap)
{
    Handle f;
    u32 got = 0;
    if (R_FAILED(FSUSER_OpenFile(&f, s_sd, path(p), FS_OPEN_READ, 0))) return 0;
    if (R_FAILED(FSFILE_Read(f, &got, 0, buf, cap - 1))) got = 0;
    FSFILE_Close(f);
    buf[got] = '\0';
    return got;
}

static void writeFile(const char *p, const char *text)
{
    Handle f;
    u32 done;
    FSUSER_DeleteFile(s_sd, path(p));
    if (R_FAILED(FSUSER_OpenFile(&f, s_sd, path(p), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) return;
    FSFILE_Write(f, &done, 0, text, strlen(text), FS_WRITE_FLUSH);
    FSFILE_Close(f);
}

static bool registered(const char *name)
{
#ifdef SS_EMU // el emulador no implementa esta consulta
    (void)name;
    return true;
#endif
    bool yes = false;
    return R_SUCCEEDED(srvIsServiceRegistered(&yes, name)) && yes;
}

static bool online(void)
{
    u32 st = 0, wifi = 0;
    if (!registered("ac:u") || !registered("soc:U") || R_FAILED(acInit())) return false;
    Result res = ACU_GetStatus(&st);
    if (R_SUCCEEDED(res)) res = ACU_GetWifiStatus(&wifi);
    acExit();
    return R_SUCCEEDED(res) && wifi && st != 1; // como lo mira Rosalina
}

// true tambien si pm no contesta: ante la duda, no se toca la hora.
static bool appRunning(void)
{
    Handle pm;
    if (R_FAILED(srvGetServiceHandle(&pm, "pm:dbg"))) return true;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x100, 0, 0); // extension de Luma: que aplicacion hay abierta
    Result res = svcSendSyncRequest(pm);
    if (R_SUCCEEDED(res)) res = (Result)cmd[1];
    svcCloseHandle(pm);
    return R_SUCCEEDED(res) || R_SUMMARY(res) != RS_NOTFOUND;
}

// Milisegundos UTC desde 1970 en el momento `tick`.
static bool askTime(const char *host, s64 *utcMs, u64 *tick)
{
    u32 pkt[12] = {0};
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(123)};
    struct hostent *h = gethostbyname(host);
    if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0]) return false;
    memcpy(&a.sin_addr, h->h_addr_list[0], 4);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    u64 sent = svcGetSystemTick();
    pkt[0] = htonl(0x23000000); // version 4, cliente
    pkt[10] = (u32)sent;        // vuelve en la respuesta: asi se sabe que es la nuestra
    pkt[11] = (u32)(sent >> 32) ^ 0x53415645;
    u32 want[2] = {pkt[10], pkt[11]};
    bool ok = false;
    if (sendto(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&a, sizeof(a)) == sizeof(pkt)) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, 3000) > 0 && recv(fd, pkt, sizeof(pkt), 0) == sizeof(pkt)) {
            u32 first = ntohl(pkt[0]), stratum = first >> 16 & 0xFF;
            *tick = svcGetSystemTick();
            u32 secs = ntohl(pkt[10]) - UNIX_1900; // sigue valiendo cuando el contador da la vuelta en 2036
            ok = (first >> 24 & 7) == 4 && first >> 30 != 3 && stratum >= 1 && stratum <= 15 &&
                 pkt[6] == want[0] && pkt[7] == want[1] && secs > SANE_AFTER;
            *utcMs = (s64)secs * 1000 + (s64)(((u64)ntohl(pkt[11]) * 1000) >> 32) +
                     (s64)((*tick - sent) * 1000 / SYSCLOCK_ARM11 / 2);
        }
    }
    close(fd);
    return ok;
}

// Hay wifis que cortan NTP. La cabecera Date de una pagina web tiene un segundo de error: sobra.
// Solo vale si contesta 204: otra cosa es la pagina de entrada de una wifi publica.
static bool askWeb(s64 *utcMs, u64 *tick)
{
    static const char req[] = "GET /generate_204 HTTP/1.1\r\nHost: connectivitycheck.gstatic.com\r\nConnection: close\r\n\r\n";
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static char b[1024];
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(80)};
    struct hostent *h = gethostbyname("connectivitycheck.gstatic.com");
    char m[4] = "";
    int d, y, hh, mm, ss, code = 0, n = -1;
    if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0]) return false;
    memcpy(&a.sin_addr, h->h_addr_list[0], 4);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    connect(fd, (struct sockaddr *)&a, sizeof(a));
    struct pollfd p = {.fd = fd, .events = POLLOUT};
    bool up = poll(&p, 1, 4000) > 0;
    for (int i = 0; up && i < 100; i++) { // como en common/net.c
        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        if (getpeername(fd, (struct sockaddr *)&peer, &len) == 0 || errno != ENOTCONN) break;
        svcSleepThread(20 * 1000 * 1000LL);
    }
    if (up && send(fd, req, sizeof(req) - 1, 0) == sizeof(req) - 1) {
        p.events = POLLIN;
        if (poll(&p, 1, 4000) > 0) n = recv(fd, b, sizeof(b) - 1, 0);
        *tick = svcGetSystemTick();
    }
    close(fd);
    if (n <= 0) return false;
    b[n] = '\0';
    const char *date = strstr(b, "\r\nDate: ");
    if (!date) date = strstr(b, "\r\ndate: ");
    if (!date || sscanf(b, "HTTP/1.%*d %d", &code) != 1 || code != 204 ||
        sscanf(date + 8, "%*3s, %d %3s %d %d:%d:%d", &d, m, &y, &hh, &mm, &ss) != 6) return false;
    const char *at = strstr(mon, m);
    if (!at || strlen(m) != 3 || (at - mon) % 3 || y < 2026 || y > 2099 || d < 1 || d > 31) return false;
    *utcMs = (tzDays(y, (int)(at - mon) / 3 + 1, d) * 86400 + hh * 3600 + mm * 60 + ss) * 1000 + 500;
    return true;
}

static bool fetchTime(s64 *utcMs, u64 *tick)
{
    static const char *const hosts[] = {"time.cloudflare.com", "pool.ntp.org", "time.google.com"};
    u32 tmp;
    bool ok = false;
    if (R_FAILED(svcControlMemory(&tmp, SOC_ADDR, 0, SOC_SIZE, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE))) return false;
    if (R_SUCCEEDED(socInit((u32 *)SOC_ADDR, SOC_SIZE))) {
        for (int i = 0; i < 3 && !ok; i++) ok = askTime(hosts[i], utcMs, tick);
        if (!ok) ok = askWeb(utcMs, tick);
        socExit();
    }
    svcControlMemory(&tmp, SOC_ADDR, 0, SOC_SIZE, MEMOP_FREE, 0);
    return ok;
}

static void setTime(int city, s64 utcMs, u64 tick, s64 tolerance)
{
    char text[64];
    Result res = 0;
    utcMs += (s64)((svcGetSystemTick() - tick) * 1000 / SYSCLOCK_ARM11);
    s64 local = utcMs + (s64)tzOffset(city, utcMs / 1000) * 1000 - UNIX_2000 * 1000; // desde el 2000
    s64 off = local - ((s64)osGetTime() - MS_1900_2000);
    if (off > tolerance || off < -tolerance) {
        res = ptmSysmInit();
        if (R_SUCCEEDED(res)) {
            res = ptmSetsInit();
            if (R_SUCCEEDED(res)) {
                res = PTMSYSM_SetUserTime(local);
                if (R_SUCCEEDED(res)) res = PTMSETS_SetSystemTime(local);
                ptmSetsExit();
            }
            ptmSysmExit();
        }
    }
    // Hora local, segundos que iba mal (en positivo, atrasada) y si se pudo cambiar.
    snprintf(text, sizeof(text), "%lu %ld %08lX\n", (u32)(local / 1000 + UNIX_2000), (s32)(off / 1000), (u32)res);
    writeFile(SS_CLOCK_LAST, text);
}

static bool takeRequest(void)
{
    char now[4];
    if (!readFile(SS_CLOCK_NOW, now, sizeof(now))) return false;
    FSUSER_DeleteFile(s_sd, path(SS_CLOCK_NOW));
    return true;
}

static bool quitting(Handle sem, s64 ns)
{
    u32 id = 0;
    if (R_FAILED(svcWaitSynchronization(sem, ns))) return false;
    return R_SUCCEEDED(srvReceiveNotification(&id)) && id == NOTIF_TERMINATE;
}

int main(void)
{
    char zone[48];
    Handle sem;
    Result res = -1;
    if (R_FAILED(srvEnableNotification(&sem))) return 0;
    srvSetBlockingPolicy(true);
    for (int i = 0; i < 20 && R_FAILED(res); i++) { // al encender, la SD puede no estar aun
        if (i && quitting(sem, 500 * 1000 * 1000LL)) return 0;
        res = FSUSER_OpenArchive(&s_sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    }
    if (R_FAILED(res)) return 0;
    zone[0] = '\0';
    readFile(SS_CLOCK_FILE, zone, sizeof(zone));
    zone[strcspn(zone, "\r\n")] = '\0';
    bool asked = takeRequest();
    int city = tzFind(zone);

    u64 start = svcGetSystemTick();
    int why = 0; // 1: no hay wifi; 2: nadie da la hora
    while (city >= 0 && (svcGetSystemTick() - start) / SYSCLOCK_ARM11 < (asked ? 20u : GIVE_UP_S)) {
        s64 utc;
        u64 tick;
        // Si ya estaba esperando a la wifi, la app no puede lanzar otro: se atiende aqui.
        if (takeRequest()) { asked = true; start = svcGetSystemTick(); }
        if (asked || !appRunning()) {
            why = 1;
            if (online()) {
                why = 2;
                if (fetchTime(&utc, &tick) && (asked || !appRunning())) {
                    setTime(city, utc, tick, asked ? 1000 : TOLERANCE_MS);
                    why = 0;
                    break;
                }
            }
        }
        if (quitting(sem, 2 * 1000 * 1000 * 1000LL)) break;
    }
    if (asked && why) writeFile(SS_CLOCK_LAST, why == 1 ? "0 1 0\n" : "0 2 0\n"); // la app lo explica
    FSUSER_CloseArchive(s_sd);
    return 0;
}
