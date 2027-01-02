#include "ui.h"
#include <stdio.h>
#include <string.h>
#include "designs.h"
#include "pcs.h"

#include <math.h>

#define Z 0.5f // everything at the same depth: the last thing drawn is on top

static C3D_RenderTarget *s_top, *s_bot;
static C2D_TextBuf s_buf;
static C2D_SpriteSheet s_art, s_consoles, s_pcs, s_big;
static int s_bigFor = -1;

static float s_frame; // how long the last frame took, in seconds

static bool s_new;
bool uiNew3DS(void) { return s_new; }

// Some icons are also drawn at the sizes they are seen: shrinking or stretching blurs them. They go after the others in
// the sheet, in this order (UI_ART in the Makefile).
static const struct { u8 icon, size; } s_sized[] = {
    {I_DOT, 6}, {I_DOT, 16}, {I_DOT, 20}, {I_DOT, 26}, {I_CLOCK, 36}, {I_QR, 64},
    {I_CLOUD, 16}, {I_CHECK, 16}, {I_WARN, 16}, {I_UP, 16}, {I_DOWN, 16}, {I_STAR, 16},
    {I_CLOCK, 16}, {I_GEAR, 16}, {I_SYNC, 16}, {I_UNDO, 16}, {I_SERVER, 16}, {I_LINK, 16},
    {I_POWER, 16}, {I_GAME, 16}, {I_BELL, 16}, {I_CONSOLE, 16}, {I_PIN, 16}, {I_CALENDAR, 16},
    {I_QR, 16}, {I_PEN, 16}, {I_NOTE, 16}, {I_GLOBE, 16}, {I_SOUND, 16}, {I_LIGHT, 16},
    {I_CLOUD, 12}, {I_CHECK, 12}, {I_WARN, 12}, {I_UP, 12}, {I_DOWN, 12}, {I_SYNC, 12},
    {I_POWER, 12},
};
#define SIZED (int)(sizeof(s_sized) / sizeof(*s_sized))

// The closest one at least as large, or the largest there is.
static int sheetIndex(Icon i, float size)
{
    int best = i, had = i == I_DOT ? 48 : 24;
    for (int k = 0; k < SIZED; k++) {
        int n = s_sized[k].size;
        if (s_sized[k].icon != i || n == had) continue;
        if (had < size ? n > had : n < had && n + 0.5f >= size) { best = I_COUNT + k; had = n; }
    }
    return best;
}

bool uiInit(void)
{
    APT_CheckNew3DS(&s_new);
    osSetSpeedupEnable(true); // New 3DS
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    s_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    s_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    s_buf = C2D_TextBufNew(8192);
    s_art = C2D_SpriteSheetLoad("romfs:/ui.t3x");
    s_consoles = C2D_SpriteSheetLoad("romfs:/consoles.t3x");
    s_pcs = C2D_SpriteSheetLoad("romfs:/pcs.t3x");
    // Smoothed: otherwise what moves slowly goes pixel by pixel, and what changes size looks jagged.
    C2D_SpriteSheet all[] = {s_art, s_consoles, s_pcs};
    for (int i = 0; i < 3; i++) if (all[i]) C3D_TexSetFilter((C3D_Tex *)C2D_SpriteSheetGetImage(all[i], 0).tex, GPU_LINEAR, GPU_LINEAR);
    return s_consoles && C2D_SpriteSheetCount(s_consoles) == DESIGN_COUNT && s_pcs && C2D_SpriteSheetCount(s_pcs) == PC_COUNT && s_top && s_bot && s_buf && s_art && C2D_SpriteSheetCount(s_art) == (size_t)(I_COUNT + SIZED);
}

void uiExit(void)
{
    if (s_art) C2D_SpriteSheetFree(s_art);
    if (s_consoles) C2D_SpriteSheetFree(s_consoles);
    if (s_pcs) C2D_SpriteSheetFree(s_pcs);
    if (s_big) C2D_SpriteSheetFree(s_big);
    C2D_TextBufDelete(s_buf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

void uiBegin(void)
{
    static u64 last;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    u64 now = svcGetSystemTick();
    s_frame = last ? (float)(now - last) / SYSCLOCK_ARM11 : 0;
    if (s_frame > 0.05f) s_frame = 0.05f; // after a stop, go on from where it was
    last = now;
    C2D_TextBufClear(s_buf);
    C2D_TargetClear(s_top, COL_BG);
    C2D_TargetClear(s_bot, COL_BG);
    C2D_SceneBegin(s_top);
}
void uiBottom(void)
{
    C2D_SceneBegin(s_bot);
    uiGrad(0, 0, 320, 240, RGB(0xF3F8FC), RGB(0xD9E9F5));
}
void uiEnd(void) { C3D_FrameEnd(0); }

void uiRect(float x, float y, float w, float h, u32 color) { C2D_DrawRectSolid(x, y, Z, w, h, color); }

void uiGrad(float x, float y, float w, float h, u32 a, u32 b) { C2D_DrawRectangle(x, y, Z, w, h, a, a, b, b); }

u32 uiMix(u32 a, u32 b, float t)
{
    u32 out = 0;
    for (int i = 0; i < 32; i += 8) out |= (u32)((a >> i & 0xFF) * (1 - t) + (b >> i & 0xFF) * t + 0.5f) << i;
    return out;
}

static float seconds(void) { return (float)(svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000) % 3600000) / 1000; }
float uiWave(float s) { return 0.5f - 0.5f * cosf(6.2832f * fmodf(seconds(), s) / s); }

float uiFrame(void) { return s_frame; }

bool uiEase(float *v, float to, float speed)
{
    *v += (to - *v) * (1 - expf(-speed * s_frame));
    float left = to - *v;
    if (left < 0.01f && left > -0.01f) *v = to;
    return *v == to;
}

void uiShift(float x, float y) { C2D_ViewReset(); if (x || y) C2D_ViewTranslate(x, y); }

void uiZoom(float cx, float cy, float k)
{
    C2D_ViewReset();
    if (k == 1) return;
    C2D_ViewTranslate(cx, cy);
    C2D_ViewScale(k, k);
    C2D_ViewTranslate(-cx, -cy);
}

void uiClip(float y, float h)
{
    C2D_Flush(); // the screens are drawn turned on their side
    if (h) C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)(240 - y - h), 0, (u32)(240 - y), 320);
    else C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}

void uiSky(void)
{
    static const struct { float y, size, speed, from; } puffs[] = {{128, 130, 5, 40}, {146, 96, 8, 290}, {172, 150, 3.5f, 200}};
    uiGrad(0, 34, 400, 206, RGB(0xBBE1F9), RGB(0xEEF7FD));
    for (u32 i = 0; i < sizeof(puffs) / sizeof(*puffs); i++) {
        float w = puffs[i].size;
        uiIcon(I_PUFF, fmodf(puffs[i].from + seconds() * puffs[i].speed, 400 + w) - w, puffs[i].y, w, C2D_Color32(255, 255, 255, 120));
    }
}

void uiBuddy(float x, float y, bool worried)
{
    bool blink = !worried && fmodf(seconds(), 4.2f) < 0.14f;
    y += 3 * uiWave(3) - 1.5f;
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_art, blink ? I_BUDDY2 : worried ? I_BUDDY3 : I_BUDDY), x, y, Z, NULL, 1, 1);
}

void uiIcon(Icon i, float x, float y, float size, u32 color)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_art, sheetIndex(i, size));
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, color, 1.0f);
    C2D_DrawImageAt(img, x, y, Z, &t, size / img.subtex->width, size / img.subtex->width);
}

void uiKey(Icon i, float x, float y, u32 color)
{
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, color, 1.0f);
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_art, i), (int)(x + 0.5f), (int)(y + 0.5f), Z, &t, 1, 1);
}

void uiLogo(float x, float y) { C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_art, I_LOGO), x, y, Z, NULL, 1, 1); }

// A PC is drawn in layers: see app/art/pcs.py. In its number: shape, color, lights and system.
#define PC_OF(form, color, light, sys) (DESIGN_PC | (form) | (color) << 3 | (light) << 5 | (sys) << 9)

static int pcDesign(const char *slug)
{
    char form[10], color[10], sys[16], window, light;
    int f = 0, c = 0, s = 0;
    // One from a newer version than this one is still a PC.
    if (sscanf(slug, "pc-%9[a-z]-%9[a-z]-%c%c-%15[a-z0-9]", form, color, &window, &light, sys) != 5) return PC_OF(0, 2, 0, PC_SYSTEMS);
    while (f < PC_FORMS && strcmp(g_pcForms[f], form) != 0) f++;
    while (c < 3 && strcmp(g_pcColors[c], color) != 0) c++;
    while (s < PC_SYSTEMS && strcmp(g_pcSystems[s], sys) != 0) s++; // if it isn't there, without a logo
    const char *l = strchr(g_pcLights, light);
    if (f == PC_FORMS) f = 0;
    if (f == 0 && window == '1') f = PC_FORMS - 1;
    return PC_OF(f, c < 3 ? c : 2, l ? (int)(l - g_pcLights) : 0, s);
}

static void pcLayer(int i, float x, float y, float size, const C2D_ImageTint *t)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_pcs, i);
    C2D_DrawImageAt(img, x, y, Z, t, size / img.subtex->width, size / img.subtex->width);
}

static void drawPc(int d, float x, float y, float size)
{
    int form = d & 7, color = d >> 3 & 3, light = d >> 5 & 15, sys = d >> 9 & 63;
    const float *logo = g_pcLogos[form], k = size / 48;
    pcLayer((form * 3 + color) * 2 + (light != 0), x, y, size, NULL);
    if (light && !g_pcLights[light + 1]) pcLayer(PC_RAINBOW + form, x, y, size, NULL);
    else if (light) {
        u32 c = g_pcTints[light];
        C2D_ImageTint t;
        C2D_PlainImageTint(&t, C2D_Color32(c >> 16, c >> 8 & 255, c & 255, 255), 1.0f);
        pcLayer(PC_LIGHT + form, x, y, size, &t);
    }
    if (sys < PC_SYSTEMS) pcLayer(PC_LOGO + sys, x + logo[0] * k, y + logo[1] * k, logo[2] * k, NULL);
}

void uiConsole(int d, float x, float y, float size)
{
    if (uiIsPc(d)) { drawPc(d, x, y, size); return; }
    if (d < 0 || d >= DESIGN_COUNT) { uiIcon(I_CONSOLE, x + size * .15f, y + size * .15f, size * .7f, COL_DIM); return; }
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_consoles, d), x, y, Z, NULL, size / 48, size / 48);
}

void uiConsoleBig(int d, float x, float y)
{
    if (d != s_bigFor && d >= 0 && d < DESIGN_COUNT) {
        char path[64];
        snprintf(path, sizeof(path), "romfs:/c/%s.t3x", g_designs[d].slug);
        if (s_big) C2D_SpriteSheetFree(s_big); // the previous frame is already finished: see uiBegin
        s_big = C2D_SpriteSheetLoad(path);
        s_bigFor = d;
    }
    if (s_big && d == s_bigFor) C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_big, 0), x, y, Z, NULL, 1, 1);
}

int uiDesign(const char *slug)
{
    for (int i = 0; i < DESIGN_COUNT; i++) if (strcmp(g_designs[i].slug, slug) == 0) return i;
    return strncmp(slug, "pc-", 3) == 0 ? pcDesign(slug) : -1;
}

void uiRound(float x, float y, float w, float h, float r, u32 color)
{
    float d = 2 * r;
    uiIcon(I_DOT, x, y, d, color);
    // Not twice in the same place: that hardens the soft edges.
    bool wide = w > d, tall = h > d;
    if (wide) uiIcon(I_DOT, x + w - d, y, d, color);
    if (tall) uiIcon(I_DOT, x, y + h - d, d, color);
    if (wide && tall) uiIcon(I_DOT, x + w - d, y + h - d, d, color);
    if (wide) uiRect(x + r, y, w - d, h, color);
    if (tall) uiRect(x, y + r, w, h - d, color);
}

void uiCard(float x, float y, float w, float h, float r)
{
    uiRound(x, y + 2, w, h, r, COL_SHADE);
    uiRound(x, y, w, h, r, COL_CARD);
}

void uiButton(float x, float y, float w, float h, u32 color, const char *text)
{
    uiRound(x, y + 2, w, h, 9, uiMix(color, COL_INK, 0.35f));
    uiRound(x, y, w, h, 9, color);
    uiText(x + w / 2, y + h / 2 - 8, 0.52f, COL_WHITE, CENTER, w - 14, text);
}

void uiSpinner(float cx, float cy, float size, u32 color)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_art, I_SPIN);
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, color, 1.0f);
    float step = fmodf(seconds(), 0.9f) / 0.9f * C3D_Angle(1);
    C2D_DrawImageAtRotated(img, cx, cy, Z, step, &t, size / img.subtex->width, size / img.subtex->height);
}

void uiRing(float cx, float cy, float r, float thick, float part, u32 color)
{
    int n = (int)(part * 64 + 0.5f); // dots: soft edges and round ends
    for (int i = 0; n && i <= n; i++) {
        float a = 6.2832f * part * i / n;
        uiIcon(I_DOT, cx + r * sinf(a) - thick / 2, cy - r * cosf(a) - thick / 2, thick, color);
    }
}

void uiReveal(Icon i, float x, float y, float part, u32 color)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_art, i);
    Tex3DS_SubTexture cut = *img.subtex;
    C2D_ImageTint t;
    cut.width = (u16)(img.subtex->width * part + 0.5f);
    if (!cut.width) return;
    float k = (float)cut.width / img.subtex->width;
    if (Tex3DS_SubTextureRotated(&cut)) cut.bottom = cut.top + (cut.bottom - cut.top) * k;
    else cut.right = cut.left + (cut.right - cut.left) * k;
    C2D_PlainImageTint(&t, color, 1.0f);
    C2D_DrawImageAt((C2D_Image){img.tex, &cut}, x, y, Z, &t, 1, 1);
}

void uiOutline(float x, float y, float w, float h, float r, float thick, u32 color)
{
    float in = r - thick / 2;
    for (int c = 0; c < 4; c++) {
        float cx = c & 1 ? x + w - r : x + r, cy = c & 2 ? y + h - r : y + r;
        int n = (int)(r * 1.5f);
        for (int i = 0; i <= n; i++) {
            float a = 1.5708f * i / n, dx = in * sinf(a), dy = in * cosf(a);
            uiIcon(I_DOT, cx + (c & 1 ? dx : -dx) - thick / 2, cy + (c & 2 ? dy : -dy) - thick / 2, thick, color);
        }
    }
    uiRect(x + r, y, w - 2 * r, thick, color);
    uiRect(x + r, y + h - thick, w - 2 * r, thick, color);
    uiRect(x, y + r, thick, h - 2 * r, color);
    uiRect(x + w - thick, y + r, thick, h - 2 * r, color);
}

// The buttons in the texts, from \uE000 (A) to \uE005 (R), are drawn with our own pictures: those in the system's font are
// made for more than twice this size, and get blurred.
#define KEY_GAP 1
static bool isKey(const char *s) { return (u8)s[0] == 0xEE && (u8)s[1] == 0x80 && (u8)s[2] >= 0x80 && (u8)s[2] <= 0x85; }
static const char *nextKey(const char *s)
{
    while ((s = strchr(s, 0xEE)) && !isKey(s)) s++;
    return s;
}
static Icon keyOf(const char *s) { return I_A + ((u8)s[2] - 0x80); }
static float keyWidth(Icon i) { return C2D_SpriteSheetGetImage(s_art, i).subtex->width + 2 * KEY_GAP; }

// A line with buttons in it. It is drawn if there is a colour, and its width is returned.
static float keyLine(float x, float y, float size, const u32 *color, const char *s)
{
    char part[400];
    float from = x;
    while (*s) {
        const char *key = nextKey(s);
        size_t n = key ? (size_t)(key - s) : strlen(s);
        if (n >= sizeof(part)) n = sizeof(part) - 1;
        if (n) {
            C2D_Text t;
            float w = 0;
            memcpy(part, s, n);
            part[n] = '\0';
            C2D_TextParse(&t, s_buf, part);
            C2D_TextGetDimensions(&t, size, size, &w, NULL);
            if (color) {
                C2D_TextOptimize(&t);
                C2D_DrawText(&t, C2D_WithColor, (int)x, y, Z, size, size, *color);
            }
            x += w;
            s += n;
        }
        if (key && s == key) {
            if (color) uiKey(keyOf(s), x + KEY_GAP, y + 15.5f * size - 6.5f, *color); // centred on the capital letters
            x += keyWidth(keyOf(s));
            s += 3;
        }
    }
    return x - from;
}

static float width(const char *s, float size, C2D_Text *t)
{
    float w = 0;
    if (nextKey(s)) return keyLine(0, 0, size, NULL, s);
    C2D_TextParse(t, s_buf, s);
    C2D_TextGetDimensions(t, size, size, &w, NULL);
    return w;
}

float uiText(float x, float y, float size, u32 color, Align a, float max, const char *s)
{
    C2D_Text t;
    char cut[200];
    float w = width(s, size, &t);
    if (max > 0 && w > max) {
        size_t n = strlen(s);
        if (n > sizeof(cut) - 4) n = sizeof(cut) - 4;
        // First a guess, then letter by letter, so as not to fill the text buffer.
        n = n * max / w + 2 < n ? (size_t)(n * max / w) + 2 : n;
        do {
            if (n) n--;
            while (n && ((u8)s[n] & 0xC0) == 0x80) n--; // without splitting a UTF-8 character
            memcpy(cut, s, n);
            strcpy(cut + n, "...");
            w = width(cut, size, &t);
        } while (n && w > max);
        s = cut;
    }
    if (a == CENTER) x -= w / 2;
    if (a == RIGHT) x -= w;
    if (nextKey(s)) { keyLine((int)x, y, size, &color, s); return w; }
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, (int)x, y, Z, size, size, color);
    return w;
}

// Japanese has no spaces: the lines are cut here, never leaving a full stop or a closing bracket at the start of one.
static const char *cutLines(char *out, size_t cap, float size, float w, const char *s)
{
    static const char *const stay[] = {"、", "。", "）", "」", "！", "？", "ー", "っ", "ゃ", "ゅ", "ょ", ")", ".", ","};
    size_t n = 0, word = 0; // word: where the last Latin word starts, which isn't split
    float x = 0, atWord = 0;
    while (*s && n + 6 < cap) {
        u32 code;
        ssize_t len = decode_utf8(&code, (const u8 *)s);
        if (len <= 0) break;
        float adv = code == '\n' ? 0 : isKey(s) ? keyWidth(keyOf(s)) : fontGetCharWidthInfo(NULL, fontGlyphIndexFromCodePoint(NULL, code))->charWidth * size;
        bool latin = code > ' ' && code < 0x2E80, keep = false;
        for (u32 i = 0; i < sizeof(stay) / sizeof(*stay); i++) keep |= strncmp(s, stay[i], strlen(stay[i])) == 0;
        if (!latin) { word = n; atWord = x; }
        if (code == '\n') x = 0;
        else if (x + adv > w && !keep) {
            if (latin && word && atWord > 0 && n - word < 40) { // the whole word goes down
                memmove(out + word + 1, out + word, n - word);
                out[word] = '\n';
                x -= atWord;
            } else { out[n] = '\n'; x = 0; }
            n++;
            atWord = 0;
            if (code == ' ') { s += len; word = n; continue; } // not at the start of a line
        }
        memcpy(out + n, s, len);
        n += len; s += len; x += adv;
        if (!latin) { word = n; atWord = x; }
    }
    out[n] = '\0';
    return out;
}

static bool noSpaces(const char *s)
{
    for (; *s; s++) if ((u8)*s >= 0xE3 && (u8)*s <= 0xE9) return true; // kana and kanji, in UTF-8
    return false;
}

int uiLines(float size, float w, const char *s)
{
    C2D_Text t;
    if (noSpaces(s) || nextKey(s)) {
        char cut[900];
        int n = 1;
        for (const char *p = cutLines(cut, sizeof(cut), size, w, s); *p; p++) n += *p == '\n';
        return n;
    }
    return (int)(width(s, size, &t) * 1.06f / w) + 1; // words don't always reach the edge
}

void uiWrap(float x, float y, float size, u32 color, float w, const char *s)
{
    C2D_Text t;
    char cut[900];
    if (noSpaces(s) || nextKey(s)) s = cutLines(cut, sizeof(cut), size, w, s);
    if (nextKey(s)) { // line by line
        for (char *p = cut, *end; p; p = end, y += fontGetInfo(NULL)->lineFeed * size) {
            if ((end = strchr(p, '\n'))) *end++ = '\0';
            keyLine(x, y, size, &color, p);
        }
        return;
    }
    C2D_TextParse(&t, s_buf, s);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, x, y, Z, size, size, color, w);
}
