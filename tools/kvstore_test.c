/*
 * Host unit test for loader/utils/kvstore.c
 *
 * Build:
 *   cc -Wall -Wextra -I loader tools/kvstore_test.c loader/utils/kvstore.c -o /tmp/kvstore_test
 * Run:
 *   /tmp/kvstore_test
 */
#include "utils/kvstore.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int main(void) {
    const char *path = "/tmp/nfh2_kvstore_test.dat";
    const char *tmp = "/tmp/nfh2_kvstore_test.dat.tmp";
    remove(path);
    remove(tmp);

    /* defaults on a missing file */
    kv_load(path);
    CHECK(kv_get_bool("missing", 1) == 1);
    CHECK(kv_get_int("missing", 42) == 42);
    CHECK(fabsf(kv_get_float("missing", 1.5f) - 1.5f) < 1e-6f);
    CHECK(fabs(kv_get_double("missing", 2.25) - 2.25) < 1e-9);
    CHECK(strcmp(kv_get_string("missing", "def"), "def") == 0);

    /* set values and persist */
    kv_set_bool("b_true", 1);
    kv_set_int("i_neg", -12345);
    kv_set_float("f_pi", 3.14f);
    kv_set_double("d_e", 2.718281828);
    kv_set_string("s_key", "hello savegame");
    kv_set_string("s_empty", "");
    CHECK(kv_save() == 0);
    CHECK(file_exists(path));
    CHECK(!file_exists(tmp));

    /* reload from disk into a clean in-memory state */
    kv_load(path);
    CHECK(kv_get_bool("b_true", 0) == 1);
    CHECK(kv_get_int("i_neg", 0) == -12345);
    CHECK(fabsf(kv_get_float("f_pi", 0.0f) - 3.14f) < 1e-5f);
    CHECK(fabs(kv_get_double("d_e", 0.0) - 2.718281828) < 1e-9);
    CHECK(strcmp(kv_get_string("s_key", ""), "hello savegame") == 0);
    CHECK(strcmp(kv_get_string("s_empty", "x"), "") == 0);
    CHECK(strcmp(kv_get_string("s_absent", "fallback"), "fallback") == 0);

    /* overwrite + delete + persist */
    kv_set_int("i_neg", 777);
    kv_set_string("s_key", "updated");
    kv_delete("b_true");
    kv_delete("does_not_exist");
    CHECK(kv_save() == 0);
    kv_load(path);
    CHECK(kv_get_int("i_neg", 0) == 777);
    CHECK(strcmp(kv_get_string("s_key", ""), "updated") == 0);
    CHECK(kv_get_bool("b_true", 0) == 0);

    /* save with no changes is a no-op and keeps the file intact */
    CHECK(kv_save() == 0);
    kv_load(path);
    CHECK(kv_get_int("i_neg", 0) == 777);

    /* truncated file: loads the intact prefix, ignores the broken tail */
    FILE *f = fopen(path, "rb");
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t) sz);
    CHECK(fread(buf, 1, (size_t) sz, f) == (size_t) sz);
    fclose(f);
    FILE *g = fopen(path, "wb");
    fwrite(buf, 1, (size_t) sz / 2, g);
    fclose(g);
    kv_load(path);
    CHECK(kv_get_int("i_neg", 0) == 777); /* first record still intact */
    /* saving after a truncated load must produce a valid file again */
    kv_set_int("i_after", 9);
    CHECK(kv_save() == 0);
    kv_load(path);
    CHECK(kv_get_int("i_after", 0) == 9);

    /* garbage file: nothing loads, no crash */
    g = fopen(path, "wb");
    fwrite("not a kv file at all", 1, 21, g);
    fclose(g);
    kv_load(path);
    CHECK(kv_get_int("i_after", 5) == 5);

    free(buf);

    /* crash-window recovery: main missing, .tmp complete -> load and adopt it */
    kv_set_int("i_crash", 4242);
    CHECK(kv_save() == 0);
    CHECK(rename(path, tmp) == 0); /* simulate remove(path) before the final rename */
    CHECK(!file_exists(path));
    kv_load(path);
    CHECK(!file_exists(tmp));
    CHECK(file_exists(path));
    kv_load(path);
    CHECK(kv_get_int("i_crash", 0) == 4242);

    /* crash-window with a malformed .tmp is not adopted */
    g = fopen(tmp, "wb");
    fwrite("not a kv file at all", 1, 21, g);
    fclose(g);
    remove(path);
    kv_load(path);
    CHECK(kv_get_int("i_crash", 0) == 0);
    CHECK(!file_exists(path));

    remove(path);
    remove(tmp);

    if (fails == 0)
        printf("kvstore_test: all checks passed\n");
    else
        printf("kvstore_test: %d failure(s)\n", fails);
    return fails ? 1 : 0;
}
