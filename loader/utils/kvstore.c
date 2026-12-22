/*
 * Neighbours from Hell: Season 2 - PS Vita so-loader port.
 * Persistent key/value store backing Unity SharedPreferences (PlayerPrefs) get/put.
 */
#include "utils/kvstore.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KV_MAX_ENTRIES 4096
#define KV_MAX_KEY     256
#define KV_MAX_VALUE   65536

struct kv_entry {
    char *key;
    char kind;      /* 'B','I','F','D','S' */
    double num;
    char *str;
};

static struct kv_entry *kv_entries;
static size_t kv_count;
static size_t kv_cap;
static char kv_path[1024];
static int kv_dirty;

static int kv_put_raw(const char *key, char kind, double num, const char *str) {
    if (!key || !key[0] || strlen(key) >= KV_MAX_KEY)
        return -1;
    if (kind == 'S' && str && strlen(str) >= KV_MAX_VALUE)
        return -1;
    for (size_t i = 0; i < kv_count; i++) {
        if (strcmp(kv_entries[i].key, key) == 0) {
            struct kv_entry *e = &kv_entries[i];
            free(e->str);
            e->str = NULL;
            if (kind == 'S') {
                e->str = strdup(str ? str : "");
                if (!e->str)
                    return -1;
            }
            e->kind = kind;
            e->num = num;
            kv_dirty = 1;
            return 0;
        }
    }
    if (kv_count >= KV_MAX_ENTRIES)
        return -1;
    if (kv_count == kv_cap) {
        size_t ncap = kv_cap ? kv_cap * 2 : 32;
        struct kv_entry *n = realloc(kv_entries, ncap * sizeof(*n));
        if (!n)
            return -1;
        kv_entries = n;
        kv_cap = ncap;
    }
    struct kv_entry *e = &kv_entries[kv_count];
    e->key = strdup(key);
    if (!e->key)
        return -1;
    e->kind = kind;
    e->num = num;
    e->str = kind == 'S' ? strdup(str ? str : "") : NULL;
    if (kind == 'S' && !e->str) {
        free(e->key);
        return -1;
    }
    kv_count++;
    kv_dirty = 1;
    return 0;
}

static struct kv_entry *kv_find(const char *key) {
    if (!key)
        return NULL;
    for (size_t i = 0; i < kv_count; i++)
        if (strcmp(kv_entries[i].key, key) == 0)
            return &kv_entries[i];
    return NULL;
}

void kv_set_path(const char *path) {
    if (!path) {
        kv_path[0] = '\0';
        return;
    }
    snprintf(kv_path, sizeof(kv_path), "%s", path);
}

static uint32_t rd_u32(const unsigned char *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void wr_u32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char) (v & 0xff);
    p[1] = (unsigned char) ((v >> 8) & 0xff);
    p[2] = (unsigned char) ((v >> 16) & 0xff);
    p[3] = (unsigned char) ((v >> 24) & 0xff);
}

static void kv_clear(void) {
    for (size_t i = 0; i < kv_count; i++) {
        free(kv_entries[i].key);
        free(kv_entries[i].str);
    }
    free(kv_entries);
    kv_entries = NULL;
    kv_count = 0;
    kv_cap = 0;
    kv_dirty = 0;
}

/* Parses an open store into the in-memory table. Returns 1 only if the
 * header is valid and the file ends exactly on a record boundary with no
 * malformed record; 0 otherwise (the intact prefix may still be loaded). */
static int kv_parse(FILE *f) {
    char magic[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "NFH2KV1\n", 8) != 0)
        return 0;
    int complete = 1;
    for (;;) {
        unsigned char hdr[9];
        size_t got = fread(hdr, 1, 9, f);
        if (got == 0)
            break;
        if (got != 9) {
            complete = 0;
            break;
        }
        char kind = (char) hdr[0];
        uint32_t klen = rd_u32(hdr + 1);
        uint32_t vlen = rd_u32(hdr + 5);
        if ((kind != 'B' && kind != 'I' && kind != 'F' && kind != 'D' && kind != 'S') ||
            klen == 0 || klen >= KV_MAX_KEY || vlen >= KV_MAX_VALUE) {
            complete = 0;
            break;
        }
        char *key = malloc(klen + 1);
        if (!key) {
            complete = 0;
            break;
        }
        if (fread(key, 1, klen, f) != klen) {
            complete = 0;
            free(key);
            break;
        }
        key[klen] = '\0';
        unsigned char *val = malloc(vlen + 1);
        if (!val) {
            complete = 0;
            free(key);
            break;
        }
        if (fread(val, 1, vlen, f) != vlen) {
            complete = 0;
            free(val);
            free(key);
            break;
        }
        val[vlen] = '\0';
        int ok = 0;
        if (kind == 'B' || kind == 'I') {
            int32_t iv = 0;
            if (vlen == 4) {
                unsigned char *b = val;
                iv = (int32_t) rd_u32(b);
            } else if (vlen == 1) {
                iv = (int32_t) val[0];
            } else {
                ok = -1;
                complete = 0;
            }
            if (ok == 0)
                kv_put_raw(key, 'I', (double) iv, NULL);
        } else if (kind == 'F') {
            float fv = 0.0f;
            if (vlen == 4)
                memcpy(&fv, val, 4);
            kv_put_raw(key, 'F', (double) fv, NULL);
        } else if (kind == 'D') {
            double dv = 0.0;
            if (vlen == 8)
                memcpy(&dv, val, 8);
            kv_put_raw(key, 'D', dv, NULL);
        } else if (kind == 'S') {
            kv_put_raw(key, 'S', 0.0, (const char *) val);
        }
        free(val);
        free(key);
    }
    return complete;
}

void kv_load(const char *path) {
    if (path)
        kv_set_path(path);
    kv_clear();
    if (!kv_path[0])
        return;

    FILE *f = fopen(kv_path, "rb");
    if (f) {
        kv_parse(f);
        fclose(f);
        kv_dirty = 0;
        return;
    }

    /* Crash window recovery: kv_save() removes the main file before renaming
     * the .tmp into place. If the main file is missing but the .tmp parses
     * completely, adopt it (and rename it into place). */
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", kv_path);
    FILE *tf = fopen(tmp, "rb");
    if (!tf)
        return;
    int complete = kv_parse(tf);
    fclose(tf);
    if (!complete) {
        kv_clear();
        return;
    }
    if (rename(tmp, kv_path) != 0) {
        /* Left in place; the in-memory copy is still valid. */
    }
    kv_dirty = 0;
}

int kv_save(void) {
    if (!kv_path[0] || !kv_dirty)
        return 0;
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", kv_path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    int ok = 1;
    if (fwrite("NFH2KV1\n", 1, 8, f) != 8)
        ok = 0;
    for (size_t i = 0; ok && i < kv_count; i++) {
        struct kv_entry *e = &kv_entries[i];
        unsigned char hdr[9];
        hdr[0] = (unsigned char) e->kind;
        uint32_t klen = (uint32_t) strlen(e->key);
        wr_u32(hdr + 1, klen);
        if (e->kind == 'S') {
            uint32_t vlen = (uint32_t) strlen(e->str ? e->str : "");
            wr_u32(hdr + 5, vlen);
            if (fwrite(hdr, 1, 9, f) != 9 ||
                fwrite(e->key, 1, klen, f) != klen ||
                (vlen && fwrite(e->str, 1, vlen, f) != vlen))
                ok = 0;
        } else if (e->kind == 'D') {
            wr_u32(hdr + 5, 8);
            double dv = e->num;
            if (fwrite(hdr, 1, 9, f) != 9 ||
                fwrite(e->key, 1, klen, f) != klen ||
                fwrite(&dv, 1, 8, f) != 8)
                ok = 0;
        } else if (e->kind == 'F') {
            wr_u32(hdr + 5, 4);
            float fv = (float) e->num;
            if (fwrite(hdr, 1, 9, f) != 9 ||
                fwrite(e->key, 1, klen, f) != klen ||
                fwrite(&fv, 1, 4, f) != 4)
                ok = 0;
        } else {
            wr_u32(hdr + 5, 4);
            unsigned char b[4];
            int32_t iv = (int32_t) e->num;
            wr_u32(b, (uint32_t) iv);
            if (fwrite(hdr, 1, 9, f) != 9 ||
                fwrite(e->key, 1, klen, f) != klen ||
                fwrite(b, 1, 4, f) != 4)
                ok = 0;
        }
    }
    if (fflush(f) != 0)
        ok = 0;
    fclose(f);
    if (!ok) {
        remove(tmp);
        return -1;
    }
    remove(kv_path);
    if (rename(tmp, kv_path) != 0) {
        remove(tmp);
        return -1;
    }
    kv_dirty = 0;
    return 0;
}

int kv_get_bool(const char *key, int def) {
    struct kv_entry *e = kv_find(key);
    if (!e)
        return def ? 1 : 0;
    return (e->kind == 'S' ? 0 : e->num != 0.0) ? 1 : 0;
}

int kv_get_int(const char *key, int def) {
    struct kv_entry *e = kv_find(key);
    if (!e || e->kind == 'S')
        return def;
    return (int) e->num;
}

float kv_get_float(const char *key, float def) {
    struct kv_entry *e = kv_find(key);
    if (!e || e->kind == 'S')
        return def;
    return (float) e->num;
}

double kv_get_double(const char *key, double def) {
    struct kv_entry *e = kv_find(key);
    if (!e || e->kind == 'S')
        return def;
    return e->num;
}

const char *kv_get_string(const char *key, const char *def) {
    struct kv_entry *e = kv_find(key);
    if (!e || e->kind != 'S')
        return def;
    return e->str ? e->str : "";
}

void kv_set_bool(const char *key, int v) { kv_put_raw(key, 'B', v ? 1.0 : 0.0, NULL); }
void kv_set_int(const char *key, int v) { kv_put_raw(key, 'I', (double) v, NULL); }
void kv_set_float(const char *key, float v) { kv_put_raw(key, 'F', (double) v, NULL); }
void kv_set_double(const char *key, double v) { kv_put_raw(key, 'D', v, NULL); }
void kv_set_string(const char *key, const char *v) { kv_put_raw(key, 'S', 0.0, v ? v : ""); }

void kv_delete(const char *key) {
    for (size_t i = 0; i < kv_count; i++) {
        if (strcmp(kv_entries[i].key, key) == 0) {
            free(kv_entries[i].key);
            free(kv_entries[i].str);
            memmove(&kv_entries[i], &kv_entries[i + 1],
                    (kv_count - i - 1) * sizeof(*kv_entries));
            kv_count--;
            kv_dirty = 1;
            return;
        }
    }
}
