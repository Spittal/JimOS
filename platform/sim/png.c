#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];

static uint32_t crc(const uint8_t *data, size_t n, uint32_t c)
{
    if (!crc_table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) {
                v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            }
            crc_table[i] = v;
        }
    }
    c = ~c;
    for (size_t i = 0; i < n; i++) {
        c = crc_table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    }
    return ~c;
}

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n)
{
    uint8_t head[8];
    be32(head, n);
    memcpy(head + 4, type, 4);
    uint32_t c = crc(head + 4, 4, 0);
    c = crc(data, n, c);
    uint8_t tail[4];
    be32(tail, c);
    return fwrite(head, 1, 8, f) == 8 && fwrite(data, 1, n, f) == n && fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}

int jim_png_write(const char *path, int width, int height, const uint8_t *rgb)
{
    const size_t row = (size_t)width * 3 + 1, raw_n = row * (size_t)height;
    uint8_t *raw = malloc(raw_n);
    if (!raw) {
        return -1;
    }
    for (int y = 0; y < height; y++) {
        raw[y * row] = 0; /* filter: none */
        memcpy(raw + y * row + 1, rgb + (size_t)y * width * 3, (size_t)width * 3);
    }
    const size_t blocks = (raw_n + 65534) / 65535;
    const size_t z_n = 2 + raw_n + blocks * 5 + 4;
    uint8_t *z = malloc(z_n);
    if (!z) {
        free(raw);
        return -1;
    }
    size_t o = 0;
    z[o++] = 0x78;
    z[o++] = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) {
        a = (a + raw[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    for (size_t at = 0; at < raw_n; at += 65535) {
        const size_t n = raw_n - at < 65535 ? raw_n - at : 65535;
        z[o++] = at + n == raw_n ? 1 : 0;
        z[o++] = (uint8_t)n;
        z[o++] = (uint8_t)(n >> 8);
        z[o++] = (uint8_t)~n;
        z[o++] = (uint8_t)(~n >> 8);
        memcpy(z + o, raw + at, n);
        o += n;
    }
    be32(z + o, b << 16 | a);
    o += 4;
    free(raw);

    FILE *f = fopen(path, "wb");
    if (!f) {
        free(z);
        return -1;
    }
    static const uint8_t signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)width);
    be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8;  /* bits */
    ihdr[9] = 2;  /* RGB */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    int bad = fwrite(signature, 1, 8, f) != 8 || chunk(f, "IHDR", ihdr, 13) || chunk(f, "IDAT", z, (uint32_t)o) ||
              chunk(f, "IEND", NULL, 0);
    free(z);
    return fclose(f) || bad ? -1 : 0;
}

int jim_png_read(const char *path, int *width, int *height, uint8_t **rgb)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)size);
    if (!file || fread(file, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(file);
        return -1;
    }
    fclose(f);
    int result = -2;
    uint8_t *z = NULL, *raw = NULL;
    size_t z_n = 0;
    if (size < 8 + 25 || memcmp(file + 1, "PNG", 3) != 0) {
        goto done;
    }
    for (long at = 8; at + 12 <= size;) {
        const uint32_t n = get32(file + at);
        const uint8_t *type = file + at + 4, *data = file + at + 8;
        if (at + 12 + (long)n > size) {
            goto done;
        }
        if (!memcmp(type, "IHDR", 4)) {
            *width = (int)get32(data);
            *height = (int)get32(data + 4);
            if (data[8] != 8 || data[9] != 2 || data[12] != 0) {
                goto done;
            }
        } else if (!memcmp(type, "IDAT", 4)) {
            uint8_t *grown = realloc(z, z_n + n);
            if (!grown) {
                goto done;
            }
            z = grown;
            memcpy(z + z_n, data, n);
            z_n += n;
        }
        at += 12 + (long)n;
    }
    const size_t row = (size_t)*width * 3 + 1, raw_n = row * (size_t)*height;
    raw = malloc(raw_n);
    if (!z || !raw || z_n < 2) {
        goto done;
    }
    size_t zi = 2, ri = 0;
    for (int last = 0; !last;) {
        if (zi + 5 > z_n || (z[zi] & 6) != 0) {
            goto done; /* not a stored block: compressed PNGs are not read here */
        }
        last = z[zi] & 1;
        const size_t n = (size_t)z[zi + 1] | (size_t)z[zi + 2] << 8;
        zi += 5;
        if (zi + n > z_n || ri + n > raw_n) {
            goto done;
        }
        memcpy(raw + ri, z + zi, n);
        zi += n;
        ri += n;
    }
    if (ri != raw_n) {
        goto done;
    }
    *rgb = malloc((size_t)*width * *height * 3);
    for (int y = 0; y < *height; y++) {
        if (raw[y * row] != 0) {
            free(*rgb);
            goto done;
        }
        memcpy(*rgb + (size_t)y * *width * 3, raw + y * row + 1, (size_t)*width * 3);
    }
    result = 0;
done:
    free(file);
    free(z);
    free(raw);
    return result;
}
