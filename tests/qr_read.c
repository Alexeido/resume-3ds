// Lee por la entrada imagenes de 400x240 en gris y dice que codigo QR ve quirc, el lector de la app.
#include <quirc.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    static struct quirc_code code;
    static struct quirc_data data;
    static unsigned char px[400 * 240];
    struct quirc *q = quirc_new();
    if (!q || quirc_resize(q, 400, 240)) return 1;
    while (fread(px, sizeof(px), 1, stdin) == 1) {
        const char *got = "-";
        memcpy(quirc_begin(q, NULL, NULL), px, sizeof(px));
        quirc_end(q);
        for (int i = 0; i < quirc_count(q); i++) {
            quirc_extract(q, i, &code);
            if (quirc_decode(&code, &data) == QUIRC_SUCCESS) { got = (const char *)data.payload; break; }
        }
        puts(got);
    }
    quirc_destroy(q);
    return 0;
}
