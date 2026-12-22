/*
 * Neighbours from Hell: Season 2 - PS Vita so-loader port.
 * Persistent key/value store backing Unity SharedPreferences (PlayerPrefs) get/put.
 *
 * File format (little-endian):
 *   "NFH2KV1\n" then repeated records until EOF:
 *     u8 kind ('B','I','F','D','S'), u32 keylen, u32 vallen, key, value
 *
 * Saves are written to "<path>.tmp", flushed, then renamed over the target.
 */
#ifndef NFH2_KVSTORE_H
#define NFH2_KVSTORE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void kv_set_path(const char *path);
void kv_load(const char *path);
int kv_save(void);

int kv_get_bool(const char *key, int def);
int kv_get_int(const char *key, int def);
float kv_get_float(const char *key, float def);
double kv_get_double(const char *key, double def);
const char *kv_get_string(const char *key, const char *def);

void kv_set_bool(const char *key, int v);
void kv_set_int(const char *key, int v);
void kv_set_float(const char *key, float v);
void kv_set_double(const char *key, double v);
void kv_set_string(const char *key, const char *v);
void kv_delete(const char *key);

#ifdef __cplusplus
}
#endif

#endif /* NFH2_KVSTORE_H */
