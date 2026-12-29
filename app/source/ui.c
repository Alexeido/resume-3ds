#include "ui.h"
#include <stdio.h>
#include <string.h>
#include "designs.h"

#define Z 0.5f // everything at the same depth: the last thing drawn is on top

static C3D_RenderTarget *s_top, *s_bot;
static C2D_TextBuf s_buf;
static C2D_SpriteSheet s_art, s_consoles, s_big;
static int s_bigFor = -1;

bool uiInit(void)
{
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    s_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    s_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    s_buf = C2D_TextBufNew(8192);
    s_art = C2D_SpriteSheetLoad("romfs:/ui.t3x");
    s_consoles = C2D_SpriteSheetLoad("romfs:/consoles.t3x");
    return s_consoles && C2D_SpriteSheetCount(s_consoles) == DESIGN_COUNT && s_top && s_bot && s_buf && s_art && C2D_SpriteSheetCount(s_art) == I_COUNT;
}

void uiExit(void)
{
    if (s_art) C2D_SpriteSheetFree(s_art);
    if (s_consoles) C2D_SpriteSheetFree(s_consoles);
    if (s_big) C2D_SpriteSheetFree(s_big);
    C2D_TextBufDelete(s_buf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

void uiBegin(void)
{
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(s_buf);
    C2D_TargetClear(s_top, COL_BG);
    C2D_TargetClear(s_bot, COL_BG);
    C2D_SceneBegin(s_top);
}
void uiBottom(void) { C2D_SceneBegin(s_bot); }
void uiEnd(void) { C3D_FrameEnd(0); }

void uiRect(float x, float y, float w, float h, u32 color) { C2D_DrawRectSolid(x, y, Z, w, h, color); }

void uiIcon(Icon i, float x, float y, float size, u32 color)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_art, i);
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, color, 1.0f);
    C2D_DrawImageAt(img, x, y, Z, &t, size / img.subtex->width, size / img.subtex->height);
}

void uiLogo(float x, float y) { C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_art, I_LOGO), x, y, Z, NULL, 1, 1); }

void uiConsole(int d, float x, float y, float size)
{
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
    if (s_big && d >= 0) C2D_DrawImageAt(C2D_SpriteSheetGetImage(s_big, 0), x, y, Z, NULL, 1, 1);
}

int uiDesign(const char *slug)
{
    for (int i = 0; i < DESIGN_COUNT; i++) if (strcmp(g_designs[i].slug, slug) == 0) return i;
    return -1;
}

void uiRound(float x, float y, float w, float h, float r, u32 color)
{
    float d = 2 * r;
    uiIcon(I_DOT, x, y, d, color);
    uiIcon(I_DOT, x + w - d, y, d, color);
    uiIcon(I_DOT, x, y + h - d, d, color);
    uiIcon(I_DOT, x + w - d, y + h - d, d, color);
    uiRect(x + r, y, w - d, h, color);
    uiRect(x, y + r, w, h - d, color);
}

void uiSpinner(float cx, float cy, float size, u32 color)
{
    C2D_Image img = C2D_SpriteSheetGetImage(s_art, I_SPIN);
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, color, 1.0f);
    float step = (float)(osGetTime() / 90 % 8) * C3D_Angle(1.0f / 8);
    C2D_DrawImageAtRotated(img, cx, cy, Z, step, &t, size / img.subtex->width, size / img.subtex->height);
}

static float width(const char *s, float size, C2D_Text *t)
{
    float w = 0;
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
    }
    C2D_TextOptimize(&t);
    if (a == CENTER) x -= w / 2;
    if (a == RIGHT) x -= w;
    C2D_DrawText(&t, C2D_WithColor, (int)x, y, Z, size, size, color);
    return w;
}

void uiWrap(float x, float y, float size, u32 color, float w, const char *s)
{
    C2D_Text t;
    C2D_TextParse(&t, s_buf, s);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, x, y, Z, size, size, color, w);
}
