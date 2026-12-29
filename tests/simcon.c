// Una consola simulada por linea de comandos; la maneja tests/test_sync.py.
//   simcon pair DIRECCION CODIGO NOMBRE | simcon sync [TID] | simcon recover | simcon api METODO RUTA
// Sale con el numero de SsResult (+100 si queda algo pendiente).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/engine.h"
#include "../common/github.h"
#include "../common/plat.h"

int simWrites(void);

static bool save(const char *path, const char *s, size_t n)
{
    PlFile f;
    return plOpenWrite(path, &f) && plWrite(f, 0, s, (uint32_t)n) && plClose(f);
}

static char s_mem[262144];
static uint32_t s_memLen;
static bool toMem(void *ctx, const void *d, uint32_t n) { (void)ctx; memcpy(s_mem + s_memLen, d, n); s_memLen += n; return true; }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (getenv("SIM_GITHUB")) { g_ghApi = g_ghWeb = "127.0.0.1"; g_ghPort = (uint16_t)atoi(getenv("SIM_GITHUB")); g_ghKind = NET_PLAIN; }
    if (argc >= 3 && !strncmp(argv[1], "github", 6)) { // github NOMBRE [REPO]: entrar, elegir y apuntarse; github-todo NOMBRE
        bool all = !strcmp(argv[1], "github-todo");
        int status = 200;
        static GhLogin l;
        static GhRepo repos[30];
        GhAnswer a = GH_WAIT;
        SsConfig c, old;
        PlFile f;
        char buf[512];
        uint32_t n = 0, pick = 0;
        bool had = plOpenRead(SS_CONFIG_FILE, &f, &n) && n < sizeof(buf) && plRead(f, 0, buf, n) && plClose(f) && ssConfigParse(&old, buf, n);
        SsResult r = ghLoginStart(all ? "Ov23prueba" : "Iv23prueba", all ? "repo" : NULL, &l);
        for (int i = 0; r == SS_OK && a == GH_WAIT && i < 9; i++) r = ghLoginPoll(&l, &a);
        if (r == SS_OK && a != GH_YES) return 40 + (int)a;
        if (r == SS_OK && all) { r = ghAuto(had ? old.repo : "", &repos[0], &status); n = 1; }
        else if (r == SS_OK) r = ghRepos(repos, 30, &n);
        if (r != SS_OK) return r;
        if (status != 200) return 51;
        if (all && !repos[0].closed) return 52;
        for (uint32_t i = 0; i < n; i++) printf("REPO %s %s %d\n", repos[i].name, repos[i].branch, repos[i].closed);
        if (!n) return 50;
        for (uint32_t i = 0; argc > 3 && i < n; i++) if (!strcmp(repos[i].name, argv[3])) pick = i;
        r = ghJoin(&repos[pick], argv[2], had ? &old : NULL, &c);
        ssClose();
        if (r != SS_OK) return r;
        return save(SS_CONFIG_FILE, buf, ssConfigFormat(&c, buf, sizeof(buf))) ? 0 : SS_ERR_IO;
    }
    if (argc == 3 && !strcmp(argv[1], "tls")) { // se fia de este sitio? "tls MAQUINA:PUERTO"
        char host[80];
        snprintf(host, sizeof(host), "%s", argv[2]);
        char *colon = strchr(host, ':');
        *colon = '\0';
        SsResult r = netOpen(host, (uint16_t)atoi(colon + 1), NET_TLS_CHECK);
        printf("%s hora mal %d\n", netFailed(), netClockWrong());
        netClose();
        return r;
    }
    if (argc == 5 && !strcmp(argv[1], "pair")) {
        SsConfig c;
        char buf[512];
        SsResult r = ssPair(argv[2], argv[3], argv[4], &c);
        if (r != SS_OK) return r;
        return save(SS_CONFIG_FILE, buf, ssConfigFormat(&c, buf, sizeof(buf))) ? 0 : SS_ERR_IO;
    }
    if (argc >= 4 && !strcmp(argv[1], "api")) { // peticion firmada suelta, como hace la app; el cuerpo, de un fichero
        SsConfig c;
        SsSession ses;
        PlFile f;
        char buf[512];
        uint32_t n;
        int status;
        if (!plOpenRead(SS_CONFIG_FILE, &f, &n) || n > sizeof(buf) || !plRead(f, 0, buf, n) || !plClose(f) ||
            !ssConfigParse(&c, buf, n)) return SS_NOT_PAIRED;
        SsReq q = {.method = argv[2], .path = argv[3], .text = "", .maxReply = sizeof(s_mem), .sink = toMem};
        static char body[262144];
        FILE *in = argc == 5 ? fopen(argv[4], "rb") : NULL;
        if (in) { q.text = body; q.len = (uint32_t)fread(body, 1, sizeof(body), in); fclose(in); }
        SsResult r = ssHello(&ses, &c);
        if (r == SS_OK) r = ssRequest(&ses, &q, &status);
        ssClose();
        if (r == SS_OK) { printf("%d\n", status); fwrite(s_mem, 1, s_memLen, stdout); }
        return r;
    }
    if (argc == 2 && !strcmp(argv[1], "recover")) return ssRecover();
    if (argc >= 2 && !strcmp(argv[1], "sync")) {
        uint64_t tid = 0;
        bool pending;
        if (argc == 3) ssParseTid(argv[2], strlen(argv[2]), &tid);
        SsResult r = ssSync(tid, &pending);
        if (getenv("SIM_AGAIN")) r = ssSync(tid, &pending); // la segunda vuelta no debe leer nada
        if (getenv("SIM_COUNT")) {
            FILE *f = fopen(getenv("SIM_COUNT"), "w");
            if (f) { fprintf(f, "%d", simWrites()); fclose(f); }
        }
        return (int)r + (pending ? 100 : 0);
    }
    return 99;
}
