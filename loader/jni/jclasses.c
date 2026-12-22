/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Behaviour of the Java classes libunity and the game's C# code use.
 *
 * Store policy: billing always answers "not supported" and every purchase
 * request fails; restore does nothing. Nothing here may grant an item.
 */
#include "jni/jcore.h"
#include "java.h"
#include "config.h"
#include "so_loader.h"
#include "reimpl/pthr.h"
#include "utils/kvstore.h"
#include "utils/logger.h"

#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>

#define FILES_DIR "/data/data/" ANDROID_PACKAGE "/files"
#define CACHE_DIR_J "/data/data/" ANDROID_PACKAGE "/cache"
#define OBB_VERSION 14

#define H(n) static jvalue n(JNIEnv *env, jobj *self, const jvalue *a, const jmeth *m)
#define UNUSED (void) env; (void) self; (void) a; (void) m
static inline jvalue rI(int v) { jvalue r = { .j = 0 }; r.i = v; return r; }
static inline jvalue rJ(jlong v) { jvalue r; r.j = v; return r; }
static inline jvalue rF(float v) { jvalue r = { .j = 0 }; r.f = v; return r; }
static inline jvalue rL(jobj *v) { jvalue r = { .j = 0 }; r.l = v; return r; }
#define rS(s) rL(jnew_str(s))
#define r0() rI(0)

static jobj *file_obj(const char *path) {
    jobj *f = jnew("java/io/File");
    f->ref = jnew_str(path);
    return f;
}

/* ------------------------------------------------------------ java.lang */

H(ignore) { UNUSED; return r0(); }
H(ret_true) { UNUSED; return rI(1); }
H(ret_self) { UNUSED; return rL(jref(self)); }

static void dotted(const jcls *c, char *out, size_t n) {
    snprintf(out, n, "%s", c->name);
    for (char *p = out; *p; p++) if (*p == '/') *p = '.';
}
H(obj_getClass) { UNUSED; return rL((jobj *) self->cls); }
H(obj_hashCode) { UNUSED;
    if (self->kind == K_STR) { int h = 0; for (const char *p = jstr(self); *p; p++) h = h * 31 + (unsigned char) *p; return rI(h); }
    if (self->kind == K_BOX) return rI(self->v.i);
    return rI((int) ((uintptr_t) self >> 3));
}
H(obj_equals) { UNUSED;
    jobj *o = a[0].l;
    if (self == o) return rI(1);
    if (!o || o->kind != self->kind) return rI(0);
    if (self->kind == K_STR) return rI(!strcmp(jstr(self), jstr(o)));
    if (self->kind == K_BOX) return rI(self->type == o->type && self->v.j == o->v.j);
    return rI(0);
}
H(obj_toString) { UNUSED;
    char b[256];
    if (self->kind == K_STR) return rL(jref(self));
    if (self->kind == K_CLASS) { dotted((jcls *) self, b, sizeof(b)); return rS(b); }
    if (self->ref && self->ref->kind == K_STR) return rL(jref(self->ref));
    if (self->kind == K_BOX) {
        switch (self->type) {
            case 'Z': return rS(self->v.z ? "true" : "false");
            case 'F': snprintf(b, sizeof(b), "%g", self->v.f); break;
            case 'D': snprintf(b, sizeof(b), "%g", self->v.d); break;
            case 'J': snprintf(b, sizeof(b), "%lld", (long long) self->v.j); break;
            default:  snprintf(b, sizeof(b), "%d", (int) self->v.i); break;
        }
        return rS(b);
    }
    dotted(self->cls, b, sizeof(b));
    return rS(b);
}
H(cls_getName) { UNUSED; char b[256]; dotted((jcls *) self, b, sizeof(b)); return rS(b); }
H(cls_forName) { UNUSED;
    jcls *c = jclass_get(jstr(a[0].l));
    if (!c) { l_warn("jni: Class.forName(%s): not found", jstr(a[0].l)); jthrow("java/lang/ClassNotFoundException", jstr(a[0].l)); }
    return rL((jobj *) c);
}
H(cls_isArray) { UNUSED; return rI(((jcls *) self)->name[0] == '['); }
H(cls_loader) { UNUSED; return rL(jnew("java/lang/ClassLoader")); }
H(box_init) { UNUSED;
    self->kind = K_BOX;
    self->type = m->nargs ? m->args[0] : 'I';
    if (m->nargs) self->v = a[0];
    return r0();
}
static double box_num(const jobj *o) { return o->type == 'F' ? o->v.f : o->type == 'D' ? o->v.d : o->type == 'J' ? (double) o->v.j : (double) o->v.i; }
H(box_int)  { UNUSED; return rI(self->type == 'Z' ? self->v.z : self->type == 'C' ? self->v.c : (int) box_num(self)); }
H(box_long) { UNUSED; return rJ(self->type == 'J' ? self->v.j : (jlong) box_num(self)); }
H(box_float) { UNUSED; return rF((float) box_num(self)); }
H(box_double) { UNUSED; jvalue r; r.d = box_num(self); return r; }
H(str_init) { UNUSED;
    jobj *s = m->nargs ? a[0].l : NULL;
    if (!s) return r0();
    free(self->data);
    if (s->kind == K_ARR) {                    /* new String(byte[], charset) */
        self->data = calloc(1, s->len + 1);
        memcpy(self->data, s->data, s->len);
    } else {
        self->data = strdup(jstr(s));
    }
    self->len = (int) strlen(self->data);
    return r0();
}
H(str_getBytes) { UNUSED;
    jobj *b = jnew_arr('B', self->len);
    memcpy(b->data, self->data, self->len);
    return rL(b);
}
H(str_length) { UNUSED; return rI(self->len); }
H(exc_init) { UNUSED; if (m->nargs && m->args[0] == 'L') self->ref = jref(a[0].l); return r0(); }
H(exc_msg) { UNUSED; return rL(jref(self->ref)); }
H(sys_getProperty) { UNUSED; l_debug("System.getProperty(%s)", jstr(a[0].l)); return r0(); }
H(sys_millis) { UNUSED;
    SceRtcTick t;
    sceRtcGetCurrentTickUtc(&t);
    return rJ((jlong) ((t.tick - 62135596800000000ULL) / 1000));
}
H(sys_load) { UNUSED; l_info("System.loadLibrary(%s) ignored", jstr(a[0].l)); return rI(0); }

/* ----------------------------------------------------- java.util, java.io */

H(list_get) { UNUSED;
    if (a[0].i < 0 || a[0].i >= self->len) { jthrow("java/lang/ArrayIndexOutOfBoundsException", ""); return r0(); }
    return rL(jref(((jobj **) self->data)[a[0].i]));
}
H(coll_size) { UNUSED; return rI(self->len); }
H(list_add) { UNUSED; jlist_add(self, a[0].l); return rI(1); }
H(map_put) { UNUSED; jmap_put(self, a[0].l, a[1].l); return r0(); }
H(map_get) { UNUSED; return rL(jref(jmap_get(self, jstr(a[0].l)))); }
H(map_contains) { UNUSED; return rI(jmap_get(self, jstr(a[0].l)) != NULL); }
H(map_entrySet) { UNUSED;
    jobj *s = jnew("java/util/ArrayList");
    for (int i = 0; i < self->len; i++) {
        jobj *e = jnew("java/util/Map$Entry");
        e->ref = jref(self);
        e->i[0] = i;
        jlist_add(s, e);
        junref(e);
    }
    return rL(s);
}
H(entry_getKey) { UNUSED; return rL(jref(((jobj **) self->ref->data)[self->i[0] * 2])); }
H(entry_getValue) { UNUSED; return rL(jref(((jobj **) self->ref->data)[self->i[0] * 2 + 1])); }
H(coll_iterator) { UNUSED; jobj *i = jnew("java/util/Iterator"); i->ref = jref(self); return rL(i); }
H(iter_hasNext) { UNUSED; return rI(self->ref && self->i[0] < self->ref->len); }
H(iter_next) { UNUSED; return rL(jref(((jobj **) self->ref->data)[self->i[0]++])); }

static void system_locale(const char **lang, const char **country) {
    static const struct { int id; const char *l, *c; } t[] = {
        { SCE_SYSTEM_PARAM_LANG_JAPANESE, "ja", "JP" }, { SCE_SYSTEM_PARAM_LANG_ENGLISH_US, "en", "US" },
        { SCE_SYSTEM_PARAM_LANG_FRENCH, "fr", "FR" }, { SCE_SYSTEM_PARAM_LANG_SPANISH, "es", "ES" },
        { SCE_SYSTEM_PARAM_LANG_GERMAN, "de", "DE" }, { SCE_SYSTEM_PARAM_LANG_ITALIAN, "it", "IT" },
        { SCE_SYSTEM_PARAM_LANG_DUTCH, "nl", "NL" }, { SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT, "pt", "PT" },
        { SCE_SYSTEM_PARAM_LANG_RUSSIAN, "ru", "RU" }, { SCE_SYSTEM_PARAM_LANG_KOREAN, "ko", "KR" },
        { SCE_SYSTEM_PARAM_LANG_CHINESE_T, "zh", "TW" }, { SCE_SYSTEM_PARAM_LANG_CHINESE_S, "zh", "CN" },
        { SCE_SYSTEM_PARAM_LANG_FINNISH, "fi", "FI" }, { SCE_SYSTEM_PARAM_LANG_SWEDISH, "sv", "SE" },
        { SCE_SYSTEM_PARAM_LANG_DANISH, "da", "DK" }, { SCE_SYSTEM_PARAM_LANG_NORWEGIAN, "no", "NO" },
        { SCE_SYSTEM_PARAM_LANG_POLISH, "pl", "PL" }, { SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR, "pt", "BR" },
        { SCE_SYSTEM_PARAM_LANG_ENGLISH_GB, "en", "GB" }, { SCE_SYSTEM_PARAM_LANG_TURKISH, "tr", "TR" },
    };
    static int id = -1;
    if (id < 0) {
        id = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &id);
    }
    *lang = "en"; *country = "US";
    for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (t[i].id == id) { *lang = t[i].l; *country = t[i].c; }
}
H(locale_default) { UNUSED; return rL(jnew("java/util/Locale")); }
H(locale_language) { UNUSED; const char *l, *c; system_locale(&l, &c); return rS(l); }
H(locale_country) { UNUSED; const char *l, *c; system_locale(&l, &c); return rS(c); }
H(locale_string) { UNUSED; const char *l, *c; char b[8]; system_locale(&l, &c); snprintf(b, sizeof(b), "%s_%s", l, c); return rS(b); }

H(file_init) { UNUSED; self->ref = jref(a[0].l); return r0(); }
H(file_exists) { UNUSED;
    char b[512];
    extern const char *paths_rewrite(const char *in, char *out, size_t n);
    struct stat st;
    return rI(stat(paths_rewrite(jstr(self->ref), b, sizeof(b)), &st) == 0);
}

/* -------------------------------------------------------------- android */

/* PlayerPrefs stores its keys and strings through these. */
H(uri_encode) { UNUSED;
    static const char hex[] = "0123456789ABCDEF";
    const char *s = jstr(a[0].l);
    if (!a[0].l) return r0();
    char *b = malloc(strlen(s) * 3 + 1), *w = b;
    for (; *s; s++) {
        unsigned char c = (unsigned char) *s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("_-!.~'()*", c))
            *w++ = (char) c;
        else { *w++ = '%'; *w++ = hex[c >> 4]; *w++ = hex[c & 15]; }
    }
    *w = 0;
    jobj *r = jnew_str(b);
    free(b);
    return rL(r);
}
H(uri_decode) { UNUSED;
    const char *s = jstr(a[0].l);
    if (!a[0].l) return r0();
    char *b = malloc(strlen(s) + 1), *w = b;
    while (*s) {
        unsigned v;
        if (*s == '%' && s[1] && s[2] && sscanf(s + 1, "%2x", &v) == 1) { *w++ = (char) v; s += 3; }
        else *w++ = *s++;
    }
    *w = 0;
    jobj *r = jnew_str(b);
    free(b);
    return rL(r);
}

H(ctx_packageName) { UNUSED; return rS(ANDROID_PACKAGE); }
H(ctx_packageManager) { UNUSED; return rL(jnew("android/content/pm/PackageManager")); }
H(ctx_filesDir) { UNUSED; return rL(file_obj(FILES_DIR)); }
H(ctx_cacheDir) { UNUSED; return rL(file_obj(CACHE_DIR_J)); }
H(ctx_codePath) { UNUSED; return rS(ANDROID_APK_PATH); }
H(ctx_resolver) { UNUSED; return rL(jnew("android/content/ContentResolver")); }
H(ctx_appInfo) { UNUSED; return rL(jnew("android/content/pm/ApplicationInfo")); }
H(ctx_intent) { UNUSED; return rL(jnew("android/content/Intent")); }
H(ctx_window) { UNUSED; return rL(jnew("android/view/Window")); }
H(ctx_startActivity) { UNUSED; l_info("startActivity ignored"); return r0(); }
H(ctx_service) { UNUSED;
    const char *n = jstr(a[0].l);
    static const struct { const char *n, *c; } t[] = {
        { "window", "android/view/WindowManager" }, { "audio", "android/media/AudioManager" },
        { "vibrator", "android/os/Vibrator" }, { "connectivity", "android/net/ConnectivityManager" },
    };
    for (unsigned i = 0; i < 4; i++) if (!strcmp(n, t[i].n)) return rL(jnew(t[i].c));
    l_info("getSystemService(%s): null", n);
    return r0();
}
H(pm_packageInfo) { UNUSED;
    if (!jstr_eq(a[0].l, ANDROID_PACKAGE)) { jthrow("android/content/pm/PackageManager$NameNotFoundException", jstr(a[0].l)); return r0(); }
    return rL(jnew("android/content/pm/PackageInfo"));
}
H(pm_feature) { UNUSED;
    const char *f = jstr(a[0].l);
    int r = !strncmp(f, "android.hardware.touchscreen", 28);
    l_info("hasSystemFeature(%s): %d", f, r);
    return rI(r);
}
H(wm_display) { UNUSED; return rL(jnew("android/view/Display")); }
H(disp_width) { UNUSED; return rI(SCREEN_W); }
H(disp_height) { UNUSED; return rI(SCREEN_H); }
H(disp_refresh) { UNUSED; return rF(60.0f); }
H(act_wm) { UNUSED; return rL(jnew("android/view/WindowManager")); }
H(act_orientation) { UNUSED; return rI(0 /* landscape */); }
H(env_state) { UNUSED; return rS("mounted"); }
H(env_dir) { UNUSED; return rL(file_obj("/sdcard")); }
H(secure_getString) { UNUSED;
    if (jstr_eq(a[1].l, "android_id")) return rS("0000000000000000");
    return r0();
}
H(secure_getInt) { UNUSED; return m->nargs > 2 ? rI(a[2].i) : r0(); }
H(inputdev_ids) { UNUSED; jobj *r = jnew_arr('I', 1); ((int *) r->data)[0] = 0; return rL(r); }
H(inputdev_get) { UNUSED; return rL(jnew("android/view/InputDevice")); }
H(inputdev_name) { UNUSED; return rS("vita_touch"); }
H(inputdev_sources) { UNUSED; return rI(0x1002 /* touchscreen */); }
H(inputdev_ranges) { UNUSED; return rL(jnew("java/util/ArrayList")); }

/* SharedPreferences: one key/value file, keys are "<file>/<key>". */
static pthread_mutex_t g_kv = PTHREAD_MUTEX_INITIALIZER;
static const char *pkey(const jobj *self, const jvalue *a, char *b, size_t n) {
    snprintf(b, n, "%s/%s", jstr(self->ref), jstr(a[0].l));
    return b;
}
H(ctx_prefs) { UNUSED;
    jobj *p = jnew("android/content/SharedPreferences");
    p->ref = jref(a[0].l);
    l_debug("getSharedPreferences(%s)", jstr(a[0].l));
    return rL(p);
}
H(prefs_edit) { UNUSED; jobj *e = jnew("android/content/SharedPreferences$Editor"); e->ref = jref(self->ref); return rL(e); }
#define KV(expr) char k[256]; pkey(self, a, k, sizeof(k)); pthread_mutex_lock(&g_kv); expr; pthread_mutex_unlock(&g_kv)
H(prefs_contains) { UNUSED; const char *s; int i1, i2;
    KV(s = kv_get_string(k, NULL); i1 = kv_get_int(k, 1); i2 = kv_get_int(k, 2));
    return rI(s != NULL || i1 == i2); }
H(prefs_getInt) { UNUSED; int v; KV(v = kv_get_int(k, a[1].i)); return rI(v); }
H(prefs_getFloat) { UNUSED; float v; KV(v = kv_get_float(k, a[1].f)); return rF(v); }
H(prefs_getString) { UNUSED; jobj *v; KV(v = jnew_str(kv_get_string(k, NULL)));
    return rL(v ? v : jref(a[1].l)); }
H(prefs_getAll) { UNUSED; return rL(jnew("java/util/HashMap")); }
H(edit_putInt) { UNUSED; KV(kv_set_int(k, a[1].i)); return rL(jref(self)); }
H(edit_putFloat) { UNUSED; KV(kv_set_float(k, a[1].f)); return rL(jref(self)); }
H(edit_putString) { UNUSED; KV(kv_set_string(k, jstr(a[1].l))); return rL(jref(self)); }
H(edit_remove) { UNUSED; KV(kv_delete(k)); return rL(jref(self)); }
H(edit_clear) { UNUSED; l_warn("SharedPreferences.Editor.clear(%s) not supported", jstr(self->ref)); return rL(jref(self)); }
H(edit_commit) { UNUSED;
    pthread_mutex_lock(&g_kv);
    int r = kv_save();
    pthread_mutex_unlock(&g_kv);
    if (r) l_error("saving %s failed", SAVE_FILE);
    return rI(r == 0);
}

/* MotionEvent: i[0] action, i[1] pointer count, data = touch_point[]. */
typedef struct { int id; float x, y; } touch_point;
#define TP(n) (((touch_point *) self->data)[(n) < self->i[1] ? (n) : 0])
H(me_action) { UNUSED; return rI(self->i[0]); }
H(me_count) { UNUSED; return rI(self->i[1]); }
H(me_id) { UNUSED; return rI(TP(a[0].i).id); }
H(me_x) { UNUSED; return rF(TP(m->nargs ? a[0].i : 0).x); }
H(me_y) { UNUSED; return rF(TP(m->nargs ? a[0].i : 0).y); }
H(me_one) { UNUSED; return rF(1.0f); }
H(me_time) { UNUSED; return rJ(self->v.j); }
H(me_source) { UNUSED; return rI(0x1002); }
H(me_tool) { UNUSED; return rI(1 /* finger */); }
H(me_axis) { UNUSED; int p = m->nargs > 1 ? a[1].i : 0; return rF(a[0].i == 0 ? TP(p).x : a[0].i == 1 ? TP(p).y : a[0].i == 2 ? 1.0f : 0.0f); }
H(me_obtain) { UNUSED; return rL(jref(a[0].l)); }      /* events are immutable */
H(ke_code) { UNUSED; return rI(self->i[1]); }
H(ke_source) { UNUSED; return rI(0x101); }

jobj *java_motion_event(int action, int n, const int *ids, const float *x, const float *y) {
    jobj *e = jnew("android/view/MotionEvent");
    touch_point *t = calloc(n, sizeof(*t));
    for (int i = 0; i < n; i++) { t[i].id = ids[i]; t[i].x = x[i]; t[i].y = y[i]; }
    e->data = t;
    e->i[0] = action;
    e->i[1] = n;
    e->v.j = sceKernelGetProcessTimeWide() / 1000;
    return e;
}
jobj *java_key_event(int action, int code) {
    jobj *e = jnew("android/view/KeyEvent");
    e->i[0] = action;
    e->i[1] = code;
    e->v.j = sceKernelGetProcessTimeWide() / 1000;
    return e;
}

/* ---------------------------------------------------------- UnityPlayer */

H(up_kill) { UNUSED; l_info("UnityPlayer.kill()"); java_request_exit(); return r0(); }
H(up_splash) { UNUSED; return rI(1); }

H(rh_method) { UNUSED;
    jmeth *t = jmethod_get((jcls *) a[0].l, jstr(a[1].l), jstr(a[2].l), a[3].z);
    if (t && !t->fn) l_warn("jni: C# wants %s.%s%s, not implemented", t->cls->name, t->name, t->sig);
    return rL(t ? jnew_method(t) : NULL);
}
H(rh_ctor) { UNUSED; jmeth *t = jmethod_get((jcls *) a[0].l, "<init>", jstr(a[1].l), 0); return rL(t ? jnew_method(t) : NULL); }
H(rh_field) { UNUSED; jfld *t = jfield_get((jcls *) a[0].l, jstr(a[1].l), jstr(a[2].l), a[3].z); return rL(t ? jnew_field(t) : NULL); }
H(rh_proxy) { UNUSED;
    jobj *p = jnew("nfh2/Proxy");
    p->i[0] = a[0].i;
    l_info("jni: C# proxy %d created", a[0].i);
    return rL(p);
}
H(jb_proxy) { UNUSED;
    jobj *p = jnew("nfh2/BridgeProxy");
    p->v.j = a[0].j;
    return rL(p);
}

/* ------------------------------------------------------ com.hg.framework */

static jobj *g_receiver;
typedef struct msg { struct msg *next; int obj, method, n; char *module, *arg[3]; } msg;
static msg *g_mq, **g_mq_tail = &g_mq;
static pthread_mutex_t g_mq_lock = PTHREAD_MUTEX_INITIALIZER;

/* Android posts these from the UI thread; they are delivered between frames. */
static void fire(int obj, int method, const char *module, int n, const char *a0, const char *a1) {
    if (!obj) return;
    msg *q = calloc(1, sizeof(*q));
    q->obj = obj; q->method = method; q->n = n;
    q->module = strdup(module);
    if (n > 0) q->arg[0] = strdup(a0);
    if (n > 1) q->arg[1] = strdup(a1);
    pthread_mutex_lock(&g_mq_lock);
    *g_mq_tail = q;
    g_mq_tail = &q->next;
    pthread_mutex_unlock(&g_mq_lock);
}

/* Web requests: there is no network here, so each one fails the way it does on
 * an offline phone. Reported from the event pump, not from inside start(). */
static int g_www[16];
static volatile int g_nwww;
H(www_init) { UNUSED; self->i[0] = a[0].i; return r0(); }
H(www_start) { UNUSED;
    pthread_mutex_lock(&g_mq_lock);
    if (g_nwww < 16) g_www[g_nwww++] = self->i[0];
    else l_error("www: too many requests at once");
    pthread_mutex_unlock(&g_mq_lock);
    return r0();
}
static void www_pump(void) {
    typedef void (*fn_err)(JNIEnv *, jclass, jint, jstring);
    while (g_nwww) {
        pthread_mutex_lock(&g_mq_lock);
        int id = g_www[0];
        g_nwww--;
        memmove(g_www, g_www + 1, g_nwww * sizeof(int));
        pthread_mutex_unlock(&g_mq_lock);
        fn_err err = (fn_err) jnative("com/unity3d/player/WWW", "errorCallback");
        l_info("www: request %d refused (offline)", id);
        if (!err) { l_error("www: errorCallback is not registered"); continue; }
        jobj *s = jnew_str("java.net.UnknownHostException: offline");
        err(JENV, (jclass) jclass_get("com/unity3d/player/WWW"), id, s);
        junref(s);
    }
}

void java_pump_events(void) {
    www_pump();
    typedef jobject (*fn_invoke)(JNIEnv *, jclass, jint, jstring, jobjectArray);
    if (!g_receiver) return;
    fn_invoke invoke = (fn_invoke) jnative("com/unity3d/player/ReflectionHelper", "nativeProxyInvoke");
    for (;;) {
        pthread_mutex_lock(&g_mq_lock);
        msg *q = g_mq;
        if (q && !(g_mq = q->next)) g_mq_tail = &g_mq;
        pthread_mutex_unlock(&g_mq_lock);
        if (!q) return;
        l_info("framework callback: %s method %d (%s)", q->module, q->method, q->n ? q->arg[0] : "");
        jobj *args = jnew_arr('L', 5), **v = args->data;
        v[0] = jnew_int(q->obj);
        v[1] = jnew_int(q->method);
        v[2] = jnew_str(q->module);
        if (q->n) {
            v[3] = jnew("java/util/ArrayList");
            for (int i = 0; i < q->n; i++) { jobj *s = jnew_str(q->arg[i]); jlist_add(v[3], s); junref(s); }
        }
        jobj *name = jnew_str("onNativeMessageReceived");
        if (invoke) invoke(JENV, (jclass) jclass_get("com/unity3d/player/ReflectionHelper"), g_receiver->i[0], name, args);
        else l_error("nativeProxyInvoke is not registered");
        junref(name);
        junref(args);
        free(q->module); free(q->arg[0]); free(q->arg[1]);
        free(q);
    }
}

H(fw_register) { UNUSED; junref(g_receiver); g_receiver = jref(a[0].l); return r0(); }
static int g_cb_billing, g_cb_expansion, g_cb_more;
H(bill_configure) { UNUSED; g_cb_billing = a[0].i; return r0(); }
H(exp_configure) { UNUSED; g_cb_expansion = a[0].i; return r0(); }
H(more_configure) { UNUSED; g_cb_more = a[0].i; return r0(); }
H(exp_check) { UNUSED; fire(g_cb_expansion, 0, jstr(a[0].l), 1, ANDROID_OBB_PATH, NULL); return r0(); }
H(more_display) { UNUSED; fire(g_cb_more, 0, jstr(a[0].l), 0, NULL, NULL); return r0(); }
H(bill_supported) { UNUSED; fire(g_cb_billing, 3, jstr(a[0].l), 1, "0", NULL); return r0(); }
H(bill_items) { UNUSED; fire(g_cb_billing, 4, jstr(a[0].l), 0, NULL, NULL); return r0(); }
H(bill_purchase) { UNUSED;
    l_info("purchase of %s refused: no store on this device", jstr(a[1].l));
    fire(g_cb_billing, 1, jstr(a[0].l), 2, jstr(a[1].l), "2" /* ERROR_BILLING_NOT_SUPPORTED */);
    return r0();
}
H(bill_restore) { UNUSED; l_info("restore purchases: no store on this device"); return r0(); }

H(fw_dialog) { UNUSED; l_info("system dialog: %s: %s", jstr(a[2].l), jstr(a[3].l)); fire(a[0].i, a[1].i, "", 1, "1", NULL); return r0(); }
H(fw_permission) { UNUSED; fire(a[0].i, a[1].i, "", 2, jstr(a[2].l), "1"); return r0(); }
H(fw_openURL) { UNUSED; l_info("openURL ignored: %s", jstr(a[0].l)); return r0(); }
H(fw_storage) { UNUSED; return rS("/sdcard"); }
H(fw_date) { UNUSED;
    SceDateTime d;
    sceRtcSetTime64_t(&d, a[0].j / 1000);
    char b[32];
    snprintf(b, sizeof(b), "%02d.%02d.%04d", d.day, d.month, d.year);
    return rS(b);
}
H(fw_uuid) { UNUSED; return rS("00000000-0000-4000-8000-000000000000"); }
H(fw_vendor) { UNUSED; return rS("Sony"); }
H(fw_device) { UNUSED; return rS("PS Vita"); }
H(fw_version) { UNUSED; return rS(GAME_VERSION); }
H(fw_density) { UNUSED; return rI(220); }
H(fw_memory) { UNUSED; return rJ(512LL * 1024 * 1024); }
H(fw_sdk) { UNUSED; return rI(16); }

/* ------------------------------------------------------ FMODAudioDevice */

static volatile int g_audio_run;
static pthread_t g_audio_thread;
static int g_audio_started;

static void *audio_main(void *arg) {
    jobj *dev = arg;
    typedef jint (*fn_info)(JNIEnv *, jobject, jint);
    typedef jint (*fn_process)(JNIEnv *, jobject, jobject);
    const char *C = "org/fmod/FMODAudioDevice";
    fn_info info = (fn_info) jnative(C, "fmodGetInfo");
    fn_process process = (fn_process) jnative(C, "fmodProcess");
    if (!info) info = (fn_info) so_symbol(&so_mod_unity, "Java_org_fmod_FMODAudioDevice_fmodGetInfo");
    if (!process) process = (fn_process) so_symbol(&so_mod_unity, "Java_org_fmod_FMODAudioDevice_fmodProcess");
    if (!info || !process) { l_error("audio: FMOD natives missing"); return NULL; }

    int rate = info(JENV, dev, 0), frames = info(JENV, dev, 1), count = info(JENV, dev, 2);
    l_info("audio: %d Hz, %d frames x %d", rate, frames, count);
    if (frames <= 0 || rate <= 0) return NULL;
    /* The BGM port accepts the lower rates; frames must be a multiple of 64. */
    int grain = (frames + 63) & ~63;
    int port = sceAudioOutOpenPort(rate == 48000 ? SCE_AUDIO_OUT_PORT_TYPE_MAIN : SCE_AUDIO_OUT_PORT_TYPE_BGM,
                                   grain, rate, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) { l_error("audio: sceAudioOutOpenPort(%d, %d) 0x%x", grain, rate, port); return NULL; }

    jobj *buf = jnew("java/nio/ByteBuffer");
    buf->kind = K_BUF;
    int bytes = frames * 4, out = grain * 4, fill = 0, cur = 0;
    char *mix = malloc(bytes);
    char *dst[2] = { memalign(64, out), memalign(64, out) };
    buf->data = mix;
    buf->len = bytes;
    while (g_audio_run) {
        if (info(JENV, dev, 3) != 1) { usleep_soloader(10000); continue; }
        process(JENV, dev, buf);
        for (int done = 0; done < bytes;) {
            int n = bytes - done < out - fill ? bytes - done : out - fill;
            memcpy(dst[cur] + fill, mix + done, n);
            done += n;
            fill += n;
            if (fill == out) {
                GC_BLOCK_BEGIN();
                sceAudioOutOutput(port, dst[cur]);
                GC_BLOCK_END();
                cur ^= 1;
                fill = 0;
            }
        }
    }
    sceAudioOutOutput(port, NULL);
    sceAudioOutReleasePort(port);
    junref(buf);
    free(mix); free(dst[0]); free(dst[1]);
    return NULL;
}
H(fmod_stop) { UNUSED;
    if (g_audio_started) {
        g_audio_run = 0;
        pthread_join_soloader(g_audio_thread, NULL);
        g_audio_started = 0;
    }
    return r0();
}
H(fmod_start) { UNUSED;
    fmod_stop(env, self, a, m);
    g_audio_run = 1;
    g_audio_started = pthread_create_soloader(&g_audio_thread, NULL, audio_main, jref(self)) == 0;
    return r0();
}
H(fmod_running) { UNUSED; return rI(g_audio_started); }

/* --------------------------------------------------------------- tables */

#define OBJ "java/lang/Object"
const jcls_def g_class_defs[] = {
    { OBJ, NULL }, { "java/lang/Class", OBJ }, { "java/lang/String", OBJ }, { "java/lang/CharSequence", OBJ },
    { "java/lang/Number", OBJ }, { "java/lang/Integer", "java/lang/Number" }, { "java/lang/Long", "java/lang/Number" },
    { "java/lang/Float", "java/lang/Number" }, { "java/lang/Double", "java/lang/Number" }, { "java/lang/Short", "java/lang/Number" },
    { "java/lang/Byte", "java/lang/Number" }, { "java/lang/Boolean", OBJ }, { "java/lang/Character", OBJ },
    { "java/lang/ClassLoader", OBJ }, { "java/lang/System", OBJ }, { "java/lang/Runnable", OBJ }, { "java/lang/Thread", OBJ },
    { "java/lang/StackTraceElement", OBJ }, { "java/lang/Throwable", OBJ }, { "java/lang/Exception", "java/lang/Throwable" },
    { "java/lang/Error", "java/lang/Throwable" }, { "java/lang/ClassCastException", "java/lang/Exception" },
    { "java/lang/ClassNotFoundException", "java/lang/Exception" }, { "java/lang/NoSuchMethodError", "java/lang/Error" },
    { "java/lang/ArrayIndexOutOfBoundsException", "java/lang/Exception" },
    { "java/lang/reflect/Method", OBJ }, { "java/lang/reflect/Field", OBJ }, { "java/lang/reflect/Constructor", OBJ },
    { "java/nio/ByteBuffer", OBJ }, { "java/io/File", OBJ },
    { "java/util/Map", OBJ }, { "java/util/HashMap", "java/util/Map" }, { "java/util/Map$Entry", OBJ },
    { "java/util/Set", OBJ }, { "java/util/List", OBJ }, { "java/util/ArrayList", "java/util/List" },
    { "java/util/Iterator", OBJ }, { "java/util/Locale", OBJ },
    { "android/Manifest$permission", OBJ }, { "android/content/Context", OBJ }, { "android/app/Activity", "android/content/Context" },
    { "android/app/ApplicationErrorReport", OBJ }, { "android/content/ComponentName", OBJ }, { "android/content/ContentResolver", OBJ },
    { "android/content/Intent", OBJ }, { "android/content/ServiceConnection", OBJ }, { "android/content/SharedPreferences", OBJ },
    { "android/content/SharedPreferences$Editor", OBJ }, { "android/content/pm/PackageItemInfo", OBJ },
    { "android/content/pm/ActivityInfo", "android/content/pm/PackageItemInfo" }, { "android/content/pm/ApplicationInfo", "android/content/pm/PackageItemInfo" },
    { "android/content/pm/PackageInfo", OBJ }, { "android/content/pm/PackageManager", OBJ }, { "android/content/pm/ResolveInfo", OBJ },
    { "android/content/pm/PackageManager$NameNotFoundException", "java/lang/Exception" },
    { "android/hardware/display/DisplayManager", OBJ }, { "android/media/AudioManager", OBJ }, { "android/media/AudioSystem", OBJ },
    { "android/media/MediaRouter", OBJ }, { "android/media/MediaRouter$RouteInfo", OBJ }, { "android/net/ConnectivityManager", OBJ },
    { "android/net/NetworkInfo", OBJ }, { "android/net/Uri", OBJ }, { "android/os/Build", OBJ }, { "android/os/Build$VERSION", OBJ },
    { "android/os/Bundle", OBJ }, { "android/os/Environment", OBJ }, { "android/os/IBinder", OBJ }, { "android/os/Parcel", OBJ },
    { "android/os/Vibrator", OBJ }, { "android/provider/Settings$Secure", OBJ }, { "android/provider/Settings$System", OBJ },
    { "android/telephony/TelephonyManager", OBJ }, { "android/util/DisplayMetrics", OBJ }, { "android/view/Display", OBJ },
    { "android/view/InputDevice", OBJ }, { "android/view/InputDevice$MotionRange", OBJ }, { "android/view/InputEvent", OBJ },
    { "android/view/KeyCharacterMap", OBJ }, { "android/view/KeyEvent", "android/view/InputEvent" },
    { "android/view/MotionEvent", "android/view/InputEvent" }, { "android/view/Surface", OBJ }, { "android/view/Window", OBJ },
    { "android/view/WindowManager", OBJ }, { "android/view/WindowManager$LayoutParams", OBJ }, { "android/webkit/MimeTypeMap", OBJ },
    { "bitter/jnibridge/JNIBridge", OBJ }, { "com/unity3d/player/ReflectionHelper", OBJ }, { "com/unity3d/player/UnityPlayer", OBJ },
    { "com/unity3d/player/NativeLoader", OBJ }, { "com/unity3d/player/WWW", "java/lang/Thread" },
    { "com/unity3d/player/UnityWebRequest", OBJ }, { "org/fmod/FMODAudioDevice", OBJ }, { "nfh2/Proxy", OBJ }, { "nfh2/BridgeProxy", OBJ },
    { "com/unity3d/plugin/downloader/UnityDownloaderService", OBJ }, { "com/unity3d/plugin/downloader/UnityDownloaderActivity", OBJ },
    { "com/hg/android/cocos2dx/Application", "android/app/Activity" }, { "com/hg/framework/FrameworkWrapper", OBJ },
    { "com/unity3d/ads/android/unity3d/UnityAdsUnityEngineWrapper", OBJ },
    { "com/hg/framework/NativeMessageHandler", OBJ }, { "com/hg/framework/INativeMessageReceiver", OBJ },
    { "com/hg/framework/BillingManager", OBJ }, { "com/hg/framework/ExpansionFileManager", OBJ }, { "com/hg/framework/MoreGamesManager", OBJ },
    { NULL, NULL }
};

#define THR "java/lang/Throwable"
#define CTX "android/content/Context"
#define ACT "android/app/Activity"
#define PRF "android/content/SharedPreferences"
#define EDT "android/content/SharedPreferences$Editor"
#define DSP "android/view/Display"
#define ME "android/view/MotionEvent"
#define KE "android/view/KeyEvent"
#define IE "android/view/InputEvent"
#define UA "com/unity3d/ads/android/unity3d/UnityAdsUnityEngineWrapper"
#define UP "com/unity3d/player/UnityPlayer"
#define RH "com/unity3d/player/ReflectionHelper"
#define FW "com/hg/framework/FrameworkWrapper"
#define BM "com/hg/framework/BillingManager"
#define XM "com/hg/framework/ExpansionFileManager"
#define MG "com/hg/framework/MoreGamesManager"
#define FM "org/fmod/FMODAudioDevice"
#define BOXES(B) { B, "<init>", 1, box_init }, { B, "intValue", 0, box_int }, { B, "longValue", 0, box_long }, \
    { B, "floatValue", 0, box_float }, { B, "doubleValue", 0, box_double }
const jmeth_def g_method_defs[] = {
    { OBJ, "<init>", 0, ignore }, { OBJ, "getClass", 0, obj_getClass }, { OBJ, "hashCode", 0, obj_hashCode },
    { OBJ, "equals", 1, obj_equals }, { OBJ, "toString", 0, obj_toString },
    { "java/lang/Class", "getName", 0, cls_getName }, { "java/lang/Class", "isArray", 0, cls_isArray }, { "java/lang/Class", "forName", -1, cls_forName },
    { "java/lang/Class", "getClassLoader", 0, cls_loader }, { "java/lang/ClassLoader", "loadClass", -1, cls_forName },
    BOXES("java/lang/Integer"), BOXES("java/lang/Long"), BOXES("java/lang/Float"), BOXES("java/lang/Double"),
    BOXES("java/lang/Short"), BOXES("java/lang/Byte"), BOXES("java/lang/Number"),
    { "java/lang/Short", "shortValue", 0, box_int }, { "java/lang/Byte", "byteValue", 0, box_int },
    { "java/lang/Boolean", "<init>", 1, box_init }, { "java/lang/Boolean", "booleanValue", 0, box_int },
    { "java/lang/Character", "<init>", 1, box_init }, { "java/lang/Character", "charValue", 0, box_int },
    { "java/lang/String", "<init>", -1, str_init }, { "java/lang/String", "getBytes", -1, str_getBytes },
    { "java/lang/String", "length", 0, str_length },
    { THR, "<init>", -1, exc_init }, { THR, "getMessage", 0, exc_msg }, { THR, "setStackTrace", 1, ignore }, { THR, "printStackTrace", -1, ignore },
    { "java/lang/System", "getProperty", -1, sys_getProperty }, { "java/lang/System", "currentTimeMillis", 0, sys_millis },
    { "java/lang/System", "load", 1, sys_load }, { "java/lang/System", "loadLibrary", 1, sys_load },
    { "java/util/List", "get", 1, list_get }, { "java/util/List", "size", 0, coll_size }, { "java/util/List", "add", 1, list_add },
    { "java/util/List", "iterator", 0, coll_iterator },
    { "java/util/Map", "put", 2, map_put }, { "java/util/Map", "get", 1, map_get }, { "java/util/Map", "size", 0, coll_size },
    { "java/util/Map", "containsKey", 1, map_contains }, { "java/util/Map", "entrySet", 0, map_entrySet },
    { "java/util/Map$Entry", "getKey", 0, entry_getKey }, { "java/util/Map$Entry", "getValue", 0, entry_getValue },
    { "java/util/Iterator", "hasNext", 0, iter_hasNext }, { "java/util/Iterator", "next", 0, iter_next },
    { "java/util/Locale", "getDefault", 0, locale_default }, { "java/util/Locale", "getLanguage", 0, locale_language },
    { "java/util/Locale", "getCountry", 0, locale_country }, { "java/util/Locale", "toString", 0, locale_string },
    { "com/unity3d/player/WWW", "<init>", 4, www_init }, { "com/unity3d/player/WWW", "start", 0, www_start }, { "com/unity3d/player/WWW", "join", 0, ignore },
    { "java/io/File", "<init>", 1, file_init }, { "java/io/File", "getPath", 0, obj_toString },
    { "java/io/File", "getAbsolutePath", 0, obj_toString }, { "java/io/File", "exists", 0, file_exists },
    { "java/io/File", "mkdirs", 0, ret_true },
    { CTX, "getPackageName", 0, ctx_packageName }, { CTX, "getPackageManager", 0, ctx_packageManager },
    { CTX, "getApplicationContext", 0, ret_self }, { CTX, "getFilesDir", 0, ctx_filesDir }, { CTX, "getExternalFilesDir", 1, ctx_filesDir },
    { CTX, "getCacheDir", 0, ctx_cacheDir }, { CTX, "getExternalCacheDir", 0, ctx_cacheDir }, { CTX, "getPackageCodePath", 0, ctx_codePath },
    { CTX, "getContentResolver", 0, ctx_resolver }, { CTX, "getApplicationInfo", 0, ctx_appInfo }, { CTX, "getSystemService", 1, ctx_service },
    { CTX, "getSharedPreferences", 2, ctx_prefs }, { CTX, "startActivity", 1, ctx_startActivity }, { CTX, "getClassLoader", 0, cls_loader },
    { CTX, "checkCallingOrSelfPermission", 1, ignore },
    { ACT, "getIntent", 0, ctx_intent }, { ACT, "getWindow", 0, ctx_window }, { ACT, "getWindowManager", 0, act_wm },
    { ACT, "getRequestedOrientation", 0, act_orientation }, { ACT, "setRequestedOrientation", 1, ignore }, { ACT, "isFinishing", 0, ignore },
    { ACT, "runOnUiThread", 1, ignore }, { ACT, "getPreferences", 1, ctx_prefs },
    { "android/view/Window", "setFlags", 2, ignore }, { "android/view/Window", "addFlags", 1, ignore }, { "android/view/Window", "clearFlags", 1, ignore },
    { "android/content/Intent", "getExtras", 0, ignore }, { "android/content/Intent", "addFlags", 1, ret_self }, { "android/content/Intent", "putExtra", 2, ret_self },
    { "android/content/pm/PackageManager", "getPackageInfo", 2, pm_packageInfo }, { "android/content/pm/PackageManager", "getApplicationInfo", 2, ctx_appInfo },
    { "android/content/pm/PackageManager", "getInstallerPackageName", 1, ignore }, { "android/content/pm/PackageManager", "hasSystemFeature", 1, pm_feature },
    { "android/content/pm/PackageManager", "getLaunchIntentForPackage", 1, ignore }, { "android/content/pm/PackageManager", "resolveActivity", 2, ignore },
    { "android/app/ApplicationErrorReport", "getErrorReportReceiver", 3, ignore },
    { "android/view/WindowManager", "getDefaultDisplay", 0, wm_display },
    { DSP, "getWidth", 0, disp_width }, { DSP, "getHeight", 0, disp_height }, { DSP, "getRawWidth", 0, disp_width }, { DSP, "getRawHeight", 0, disp_height },
    { DSP, "getRotation", 0, ignore }, { DSP, "getMetrics", 1, ignore }, { DSP, "getRealMetrics", 1, ignore }, { DSP, "getRefreshRate", 0, disp_refresh }, { DSP, "getDisplayId", 0, ignore },
    { "android/os/Environment", "getExternalStorageState", 0, env_state }, { "android/os/Environment", "getExternalStorageDirectory", 0, env_dir },
    { "android/provider/Settings$Secure", "getString", 2, secure_getString }, { "android/provider/Settings$Secure", "getInt", -1, secure_getInt },
    { "android/provider/Settings$System", "getInt", -1, secure_getInt },
    { "android/net/Uri", "encode", 1, uri_encode }, { "android/net/Uri", "decode", 1, uri_decode },
    { "android/os/Vibrator", "hasVibrator", 0, ignore }, { "android/os/Vibrator", "vibrate", 1, ignore },
    { "android/net/ConnectivityManager", "getActiveNetworkInfo", 0, ignore },
    { "android/view/InputDevice", "getDeviceIds", 0, inputdev_ids }, { "android/view/InputDevice", "getDevice", 1, inputdev_get },
    { "android/view/InputDevice", "getName", 0, inputdev_name }, { "android/view/InputDevice", "getDescriptor", 0, inputdev_name },
    { "android/view/InputDevice", "getSources", 0, inputdev_sources }, { "android/view/InputDevice", "getMotionRanges", 0, inputdev_ranges },
    { "android/view/InputDevice", "getMotionRange", -1, ignore },
    { PRF, "edit", 0, prefs_edit }, { PRF, "contains", 1, prefs_contains }, { PRF, "getInt", 2, prefs_getInt }, { PRF, "getFloat", 2, prefs_getFloat },
    { PRF, "getString", 2, prefs_getString }, { PRF, "getAll", 0, prefs_getAll },
    { EDT, "putInt", 2, edit_putInt }, { EDT, "putFloat", 2, edit_putFloat }, { EDT, "putString", 2, edit_putString }, { EDT, "remove", 1, edit_remove },
    { EDT, "clear", 0, edit_clear }, { EDT, "commit", 0, edit_commit }, { EDT, "apply", 0, edit_commit },
    { IE, "getAction", 0, me_action }, { IE, "getEventTime", 0, me_time }, { IE, "getDownTime", 0, me_time }, { IE, "getDeviceId", 0, ignore },
    { IE, "getMetaState", 0, ignore },
    { ME, "getActionMasked", 0, me_action }, { ME, "getPointerCount", 0, me_count }, { ME, "getPointerId", 1, me_id }, { ME, "getX", -1, me_x }, { ME, "getY", -1, me_y },
    { ME, "getRawX", 0, me_x }, { ME, "getRawY", 0, me_y }, { ME, "getPressure", -1, me_one }, { ME, "getSize", -1, me_one }, { ME, "getSource", 0, me_source },
    { ME, "getToolType", 1, me_tool }, { ME, "getHistorySize", 0, ignore }, { ME, "getButtonState", 0, ignore }, { ME, "getAxisValue", -1, me_axis },
    { ME, "obtain", 1, me_obtain }, { ME, "recycle", 0, ignore },
    { KE, "getKeyCode", 0, ke_code }, { KE, "getSource", 0, ke_source }, { KE, "getRepeatCount", 0, ignore }, { KE, "getUnicodeChar", -1, ignore },
    { KE, "getCharacters", 0, ignore }, { KE, "getFlags", 0, ignore }, { KE, "getScanCode", 0, ignore },
    { UP, "executeGLThreadJobs", 0, ignore }, { UP, "getSplashMode", 0, up_splash }, { UP, "disableLogger", 0, ignore },
    { UP, "loadLibrary", 1, ignore }, { UP, "installPresentationDisplay", 1, ignore }, { UP, "kill", 0, up_kill }, { UP, "getNumCameras", 0, ignore },
    { UP, "isFinishing", 0, ignore }, { UP, "setFullscreen", 1, ignore }, { UP, "showSoftInput", -1, ignore }, { UP, "hideSoftInput", 0, ignore },
    { UP, "setSoftInputStr", 1, ignore }, { UP, "startActivityIndicator", 0, ignore }, { UP, "stopActivityIndicator", 0, ignore },
    { UP, "Location_IsServiceEnabledByUser", 0, ignore }, { UP, "triggerResizeCall", 0, ignore },
    { RH, "getMethodID", 4, rh_method }, { RH, "getConstructorID", 2, rh_ctor }, { RH, "getFieldID", 4, rh_field }, { RH, "newProxyInstance", 2, rh_proxy },
    { "bitter/jnibridge/JNIBridge", "newInterfaceProxy", 2, jb_proxy }, { "bitter/jnibridge/JNIBridge", "disableInterfaceProxy", 1, ignore },
    { FM, "start", 0, fmod_start }, { FM, "stop", 0, fmod_stop }, { FM, "close", 0, fmod_stop }, { FM, "isRunning", 0, fmod_running },
    { "com/hg/framework/NativeMessageHandler", "registerMessageReceiver", 1, fw_register },
    /* ads: never initialised, never ready, nothing is ever shown or rewarded */
    { UA, "init", -1, ignore }, { UA, "show", -1, ignore }, { UA, "canShowAds", -1, ignore },
    { UA, "setLogLevel", -1, ignore }, { UA, "setCampaignDataURL", -1, ignore },
    { "com/hg/android/cocos2dx/Application", "onForwardKeyEvent", 1, ignore },
    { FW, "startup", 0, ignore }, { FW, "checkNewsItems", 4, ignore }, { FW, "checkPermission", 1, ret_true }, { FW, "displaySystemDialog", 6, fw_dialog },
    { FW, "displayToast", 2, ignore }, { FW, "formatTimestampToLocalizedDate", 1, fw_date }, { FW, "formatTimestampToLocalizedDateLong", 1, fw_date },
    { FW, "getCurrentLocale", 0, locale_string }, { FW, "getDeviceName", 0, fw_device }, { FW, "getDisplayDensity", 0, fw_density },
    { FW, "getExternalStorageDirectory", 0, fw_storage }, { FW, "getMemorySize", 0, fw_memory }, { FW, "getPackageName", 0, ctx_packageName },
    { FW, "getRandomUUID", 0, fw_uuid }, { FW, "getUniqueInstallationID", 0, fw_uuid }, { FW, "getSDKVersion", 0, fw_sdk }, { FW, "getVendorName", 0, fw_vendor },
    { FW, "getVersionNumber", 0, fw_version }, { FW, "httpGetRequest", 3, ignore }, { FW, "isVibraSupported", 0, ignore }, { FW, "openRateMe", 1, fw_openURL },
    { FW, "openURL", 1, fw_openURL }, { FW, "requestPermission", 4, fw_permission }, { FW, "removeAllNotifications", 0, ignore }, { FW, "setKeepScreenOn", 1, ignore },
    { FW, "share", 5, ignore }, { FW, "showNewsPage", 4, ignore }, { FW, "scheduleNotification", 7, ignore }, { FW, "updateDeviceGallery", 1, ignore }, { FW, "vibrate", 1, ignore },
    { XM, "configure", 1, exp_configure }, { XM, "create", 3, ret_true }, { XM, "init", 1, ignore }, { XM, "dispose", 1, ignore }, { XM, "checkForExpansionFiles", 1, exp_check },
    { MG, "configure", 1, more_configure }, { MG, "create", 3, ret_true }, { MG, "init", 1, ignore }, { MG, "dispose", 1, ignore }, { MG, "displayMoreGames", 1, more_display },
    { BM, "configure", 1, bill_configure }, { BM, "create", 3, ret_true }, { BM, "init", 1, ignore }, { BM, "dispose", 1, ignore },
    { BM, "requestInAppPurchaseSupported", 1, bill_supported }, { BM, "requestItemInformation", 1, bill_items }, { BM, "requestPurchase", 2, bill_purchase },
    { BM, "requestRestorePurchases", 1, bill_restore }, { BM, "consumePurchase", 2, ignore },
    { NULL, NULL, 0, NULL }
};

const jfld_def g_field_defs[] = {
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_PORTRAIT", 'I', 1, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_REVERSE_PORTRAIT", 'I', 9, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_LANDSCAPE", 'I', 0, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_REVERSE_LANDSCAPE", 'I', 8, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_FULL_SENSOR", 'I', 10, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_SENSOR_PORTRAIT", 'I', 7, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_SENSOR_LANDSCAPE", 'I', 6, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_SENSOR", 'I', 4, NULL },
    { "android/content/pm/ActivityInfo", "SCREEN_ORIENTATION_UNSPECIFIED", 'I', -1, NULL },
    { "android/content/pm/PackageManager", "PERMISSION_GRANTED", 'I', 0, NULL }, { "android/content/pm/PackageManager", "GET_META_DATA", 'I', 128, NULL },
    { KE, "KEYCODE_VOLUME_UP", 'I', 24, NULL }, { KE, "KEYCODE_VOLUME_DOWN", 'I', 25, NULL },
    { KE, "KEYCODE_ZOOM_IN", 'I', 168, NULL }, { KE, "KEYCODE_ZOOM_OUT", 'I', 169, NULL },
    { "android/content/Context", "BIND_AUTO_CREATE", 'I', 1, NULL },
    { "android/Manifest$permission", "READ_PHONE_STATE", 'S', 0, "android.permission.READ_PHONE_STATE" },
    { UP, "currentActivity", 'L', 0, "com/hg/android/cocos2dx/Application" },
    { "android/os/Build$VERSION", "SDK_INT", 'I', 16, NULL }, { "android/os/Build$VERSION", "RELEASE", 'S', 0, "4.1.2" },
    { "android/os/Build$VERSION", "SDK", 'S', 0, "16" }, { "android/os/Build$VERSION", "INCREMENTAL", 'S', 0, "1" },
    { "android/os/Build", "MODEL", 'S', 0, "PS Vita" }, { "android/os/Build", "MANUFACTURER", 'S', 0, "Sony" },
    { "android/os/Build", "BRAND", 'S', 0, "Sony" }, { "android/os/Build", "PRODUCT", 'S', 0, "PSVita" }, { "android/os/Build", "DEVICE", 'S', 0, "psvita" },
    { "android/os/Build", "ID", 'S', 0, "VITA" }, { "android/os/Build", "CPU_ABI", 'S', 0, "armeabi-v7a" }, { "android/os/Build", "HARDWARE", 'S', 0, "psvita" },
    { "android/os/Build", "FINGERPRINT", 'S', 0, "Sony/PSVita/psvita:4.1.2/VITA/1:user/release-keys" }, { "android/os/Build", "TYPE", 'S', 0, "user" }, { "android/os/Build", "TAGS", 'S', 0, "release-keys" },
    { "android/content/pm/PackageInfo", "versionCode", 'I', OBB_VERSION, NULL }, { "android/content/pm/PackageInfo", "versionName", 'S', 0, GAME_VERSION },
    { "android/content/pm/PackageInfo", "packageName", 'S', 0, ANDROID_PACKAGE }, { "android/content/pm/PackageItemInfo", "packageName", 'S', 0, ANDROID_PACKAGE },
    { "android/content/pm/ApplicationInfo", "sourceDir", 'S', 0, ANDROID_APK_PATH }, { "android/content/pm/ApplicationInfo", "nativeLibraryDir", 'S', 0, DATA_DIR },
    { "android/content/pm/ApplicationInfo", "flags", 'I', 0, NULL }, { "android/content/pm/PackageItemInfo", "metaData", 'I', 0, NULL },
    { CTX, "WINDOW_SERVICE", 'S', 0, "window" }, { CTX, "AUDIO_SERVICE", 'S', 0, "audio" }, { CTX, "VIBRATOR_SERVICE", 'S', 0, "vibrator" },
    { CTX, "CONNECTIVITY_SERVICE", 'S', 0, "connectivity" }, { CTX, "TELEPHONY_SERVICE", 'S', 0, "phone" }, { CTX, "MODE_PRIVATE", 'I', 0, NULL },
    { "android/provider/Settings$Secure", "ANDROID_ID", 'S', 0, "android_id" }, { "android/os/Environment", "MEDIA_MOUNTED", 'S', 0, "mounted" },
    { "android/util/DisplayMetrics", "widthPixels", 'I', SCREEN_W, NULL }, { "android/util/DisplayMetrics", "heightPixels", 'I', SCREEN_H, NULL },
    { "android/util/DisplayMetrics", "densityDpi", 'I', 220, NULL }, { "android/util/DisplayMetrics", "density", 'F', 1375, NULL },
    { "android/util/DisplayMetrics", "xdpi", 'F', 220000, NULL }, { "android/util/DisplayMetrics", "ydpi", 'F', 220000, NULL },
    { "android/view/WindowManager$LayoutParams", "FLAG_KEEP_SCREEN_ON", 'I', 128, NULL }, { "android/view/WindowManager$LayoutParams", "FLAG_FULLSCREEN", 'I', 1024, NULL },
    { NULL, NULL, 0, 0, NULL }
};
