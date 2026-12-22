/*
 * Neighbours from Hell: Season 2 — PS Vita loader. JNI environment core.
 */
#include "jni/jcore.h"
#include "utils/logger.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/kernel/threadmgr.h>

static SceKernelLwMutexWork g_lock;
static jcls *g_classes;
static jmeth *g_methods;
static jfld *g_fields;
typedef struct native { char *cls, *name; void *fn; struct native *next; } native;
static native *g_natives;

#define LOCK()   sceKernelLockLwMutex(&g_lock, 1, NULL)
#define UNLOCK() sceKernelUnlockLwMutex(&g_lock, 1)

/* ---------------------------------------------------- per-thread state */

typedef struct {
    jobj **refs;
    int n, cap;
    int marks[64];
    int depth;
    jobj *exc;
} jthread;
static __thread jthread *t_state;

static jthread *th(void) {
    if (!t_state)
        t_state = calloc(1, sizeof(jthread));
    return t_state;
}

/* ------------------------------------------------------------- objects */

static int valid(const void *p) {
    if (!p) return 0;
    if (((const jobj *) p)->magic == JOBJ_MAGIC) return 1;
    l_error("jni: %p is not a live object (magic 0x%08x, caller %p)", p,
            (unsigned) ((const jobj *) p)->magic, __builtin_return_address(0));
    return 0;
}

static jobj *alloc_obj(jcls *c, jkind k) {
    jobj *o = calloc(1, sizeof(*o));
    if (!o) { l_fatal("jni: out of memory"); abort(); }
    o->magic = JOBJ_MAGIC;
    o->cls = c;
    o->refs = 1;
    o->kind = (uint8_t) k;
    return o;
}

/* Freed objects wait here a while, so a stale use is reported, not a crash. */
#define QUARANTINE 512
static jobj *g_q[QUARANTINE];
static unsigned g_qi;

static void destroy(jobj *o) {
    o->magic = 0xdeadbeef;
    if (o->kind == K_LIST || o->kind == K_MAP || (o->kind == K_ARR && o->type == 'L'))
        for (int i = 0; i < o->len * (o->kind == K_MAP ? 2 : 1); i++)
            junref(((jobj **) o->data)[i]);
    junref(o->ref);
    if (o->kind != K_BUF && o->kind != K_METHOD && o->kind != K_FIELD)
        free(o->data);
    o->data = NULL;
    LOCK();
    jobj *old = g_q[g_qi];
    g_q[g_qi] = o;
    g_qi = (g_qi + 1) % QUARANTINE;
    UNLOCK();
    free(old);
}

jobj *jref(jobj *o) {
    if (o && valid(o) && o->kind != K_CLASS)
        __sync_add_and_fetch(&o->refs, 1);
    return o;
}
void junref(jobj *o) {
    if (o && valid(o) && o->kind != K_CLASS && __sync_sub_and_fetch(&o->refs, 1) == 0)
        destroy(o);
}
jobj *jlocal(jobj *o) {
    jthread *t = th();
    if (!o || o->kind == K_CLASS || !t->depth)
        return o;
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 64;
        t->refs = realloc(t->refs, t->cap * sizeof(jobj *));
    }
    t->refs[t->n++] = o;
    return o;
}

static const jcls_def *class_def(const char *name) {
    for (const jcls_def *d = g_class_defs; d->name; d++)
        if (!strcmp(d->name, name)) return d;
    return NULL;
}
jcls *jclass_get(const char *in) {
    char name[256];
    snprintf(name, sizeof(name), "%s", in);
    for (char *p = name; *p; p++) if (*p == '.') *p = '/';
    size_t n = strlen(name);
    if (n > 2 && name[0] == 'L' && name[n - 1] == ';') {
        name[n - 1] = 0;
        memmove(name, name + 1, n - 1);
    }
    LOCK();
    jcls *c = g_classes;
    while (c && strcmp(c->name, name)) c = c->next;
    if (!c) {
        const jcls_def *d = class_def(name);
        if (d || name[0] == '[') {
            const char *super = d ? d->super : "java/lang/Object";
            c = calloc(1, sizeof(*c));
            c->o.magic = JOBJ_MAGIC;
            c->o.kind = K_CLASS;
            c->o.refs = 1;
            c->name = strdup(name);
            c->super = super ? jclass_get(super) : NULL;
            c->next = g_classes;
            g_classes = c;
            c->o.cls = !strcmp(name, "java/lang/Class") ? c : jclass_get("java/lang/Class");
        }
    }
    UNLOCK();
    return c;
}
static int class_is(const jcls *c, const jcls *want) {
    for (; c; c = c->super) if (c == want) return 1;
    return 0;
}
int jinstance_of(const jobj *o, const char *cls) {
    return o && valid(o) && class_is(o->cls, jclass_get(cls));
}

jobj *jnew(const char *cls) {
    jcls *c = jclass_get(cls);
    if (!c) { l_error("jni: jnew(%s): unknown class", cls); return NULL; }
    jkind k = K_OBJ;
    if (class_is(c, jclass_get("java/util/Map"))) k = K_MAP;
    else if (class_is(c, jclass_get("java/util/List"))) k = K_LIST;
    else if (!strcmp(c->name, "java/lang/String")) k = K_STR;
    jobj *o = alloc_obj(c, k);
    if (k == K_STR) o->data = strdup("");
    return o;
}
jobj *jnew_str(const char *s) {
    if (!s) return NULL;
    jobj *o = alloc_obj(jclass_get("java/lang/String"), K_STR);
    o->data = strdup(s);
    o->len = (int) strlen(s);
    return o;
}
static const char *box_class(char t) {
    switch (t) {
        case 'Z': return "java/lang/Boolean";
        case 'B': return "java/lang/Byte";
        case 'C': return "java/lang/Character";
        case 'S': return "java/lang/Short";
        case 'J': return "java/lang/Long";
        case 'F': return "java/lang/Float";
        case 'D': return "java/lang/Double";
        default:  return "java/lang/Integer";
    }
}
jobj *jnew_box(char t, jvalue v) {
    jobj *o = alloc_obj(jclass_get(box_class(t)), K_BOX);
    o->type = t;
    o->v = v;
    return o;
}
jobj *jnew_int(int v) { jvalue j = { .j = 0 }; j.i = v; return jnew_box('I', j); }

static int esize(char t) {
    switch (t) {
        case 'Z': case 'B': return 1;
        case 'C': case 'S': return 2;
        case 'J': case 'D': return 8;
        default: return 4;
    }
}
jobj *jnew_arr(char t, int len) {
    char n[4] = { '[', t, 0, 0 };
    jobj *o = alloc_obj(jclass_get(t == 'L' ? "[Ljava/lang/Object;" : n), K_ARR);
    o->type = t;
    o->len = len < 0 ? 0 : len;
    o->data = calloc(o->len + 1, esize(t));
    return o;
}
jobj *jnew_method(jmeth *m) {
    jobj *o = alloc_obj(jclass_get("java/lang/reflect/Method"), K_METHOD);
    o->data = m;
    return o;
}
jobj *jnew_field(jfld *f) {
    jobj *o = alloc_obj(jclass_get("java/lang/reflect/Field"), K_FIELD);
    o->data = f;
    return o;
}
static void grow(jobj *o, int slots) {
    if (slots > o->cap) {
        o->cap = slots * 2 + 8;
        o->data = realloc(o->data, o->cap * sizeof(jobj *));
    }
}
void jlist_add(jobj *l, jobj *item) {
    grow(l, l->len + 1);
    ((jobj **) l->data)[l->len++] = jref(item);
}
void jmap_put(jobj *m, jobj *k, jobj *v) {
    jobj **e = m->data;
    for (int i = 0; i < m->len; i++)
        if (!strcmp(jstr(e[i * 2]), jstr(k))) {
            jref(v);
            junref(e[i * 2 + 1]);
            e[i * 2 + 1] = v;
            return;
        }
    grow(m, (m->len + 1) * 2);
    e = m->data;
    e[m->len * 2] = jref(k);
    e[m->len * 2 + 1] = jref(v);
    m->len++;
}
jobj *jmap_get(jobj *m, const char *key) {
    jobj **e = m->data;
    for (int i = 0; i < m->len; i++)
        if (!strcmp(jstr(e[i * 2]), key)) return e[i * 2 + 1];
    return NULL;
}
const char *jstr(const void *p) {
    const jobj *o = p;
    return (o && valid(o) && o->kind == K_STR && o->data) ? o->data : "";
}
int jstr_eq(const void *o, const char *s) { return !strcmp(jstr(o), s); }

/* ------------------------------------------------- exceptions, methods */

void jthrow(const char *cls, const char *msg) {
    jobj *e = jnew(cls);
    if (!e) return;
    e->ref = jnew_str(msg);
    junref(th()->exc);
    th()->exc = e;
}

static int parse_sig(jmeth *m) {
    const char *p = m->sig;
    if (*p++ != '(') return -1;
    while (*p && *p != ')') {
        char t = *p;
        while (*p == '[') { t = 'L'; p++; }
        if (*p == 'L') { t = 'L'; while (*p && *p != ';') p++; }
        if (*p) p++;
        if (m->nargs >= (int) sizeof(m->args) - 1) return -1;
        m->args[m->nargs++] = t;
    }
    if (*p != ')') { m->ret = 'V'; return 0; }  /* C# may omit the return type */
    p++;
    m->ret = *p == '[' ? 'L' : (*p ? *p : 'V');
    return 0;
}

static jhandler find_handler(jcls *c, const char *name, int nargs) {
    for (; c; c = c->super)
        for (const jmeth_def *d = g_method_defs; d->name; d++)
            if ((d->nargs < 0 || d->nargs == nargs) && !strcmp(d->name, name) && !strcmp(d->cls, c->name))
                return d->fn;
    return NULL;
}

jmeth *jmethod_get(jcls *c, const char *name, const char *sig, int is_static) {
    if (!c || !name || !sig) return NULL;
    /* Some callers pass "class/<init>" as the name. */
    const char *slash = strrchr(name, '/');
    if (slash) name = slash + 1;
    LOCK();
    jmeth *m = g_methods;
    while (m && !(m->cls == c && m->is_static == is_static && !strcmp(m->name, name) && !strcmp(m->sig, sig)))
        m = m->next;
    if (!m) {
        m = calloc(1, sizeof(*m));
        m->cls = c;
        m->name = strdup(name);
        m->sig = strdup(sig);
        m->is_static = is_static;
        if (parse_sig(m) < 0)
            l_error("jni: cannot parse signature %s.%s%s", c->name, name, sig);
        m->fn = find_handler(c, name, m->nargs);
        m->next = g_methods;
        g_methods = m;
    }
    UNLOCK();
    return m;
}

jfld *jfield_get(jcls *c, const char *name, const char *sig, int is_static) {
    if (!c || !name || !sig) return NULL;
    LOCK();
    jfld *f = g_fields;
    while (f && !(f->cls == c && !strcmp(f->name, name))) f = f->next;
    if (!f) {
        f = calloc(1, sizeof(*f));
        f->cls = c;
        f->name = strdup(name);
        f->sig = strdup(sig);
        f->is_static = is_static;
        const jfld_def *hit = NULL;
        for (jcls *k = c; k && !hit; k = k->super)
            for (const jfld_def *d = g_field_defs; d->name; d++)
                if (!strcmp(d->name, name) && !strcmp(d->cls, k->name)) { hit = d; break; }
        if (hit) switch (hit->type) {
            case 'S': f->v.l = jnew_str(hit->s); break;
            case 'L': f->v.l = jnew(hit->s); break;
            case 'F': f->v.f = hit->i / 1000.0f; break;
            default:  f->v.i = hit->i; break;
        } else {
            l_warn("jni: field %s.%s %s has no value, using 0", c->name, name, sig);
        }
        f->next = g_fields;
        g_fields = f;
    }
    UNLOCK();
    return f;
}

static jvalue call(JNIEnv *env, jobj *self, jmeth *m, const jvalue *a) {
    jvalue r = { .j = 0 };
    if (!m) { l_error("jni: call through a NULL method id (caller %p)", __builtin_return_address(0)); return r; }
    if (self && !valid(self)) return r;
    /* Virtual dispatch: the method id may name an interface or superclass. */
    jhandler fn = m->fn;
    if (self && self->kind != K_CLASS && self->cls != m->cls) {
        jhandler v = find_handler(self->cls, m->name, m->nargs);
        if (v) fn = v;
    }
    if (!fn) {
        if (!m->warned++)
            l_warn("jni: %s.%s%s not implemented, returning 0", self && self->kind != K_CLASS ? self->cls->name : m->cls->name, m->name, m->sig);
        return r;
    }
#ifdef NFH2_JNI_TRACE
    l_debug("jni: call %s.%s%s", m->cls->name, m->name, m->sig);
#endif
    r = fn(env, self, a, m);
    if (m->ret == 'L') r.l = jlocal(r.l);
    return r;
}

static void collect(const jmeth *m, jvalue *out, va_list ap) {
    for (int i = 0; m && i < m->nargs; i++) {
        out[i].j = 0;
        switch (m->args[i]) {
            case 'J': out[i].j = va_arg(ap, jlong); break;
            case 'D': out[i].d = va_arg(ap, double); break;
            case 'F': out[i].f = (float) va_arg(ap, double); break;
            case 'L': out[i].l = va_arg(ap, void *); break;
            default:  out[i].i = va_arg(ap, int); break;
        }
    }
}

/* ----------------------------------------------------------- the table */

static jint f_GetVersion(JNIEnv *e) { (void) e; return 0x00010006; }
static jclass f_FindClass(JNIEnv *e, const char *n) {
    (void) e;
    jcls *c = jclass_get(n);
    if (!c) {
        l_warn("jni: FindClass(%s): not found", n);
        jthrow("java/lang/ClassNotFoundException", n);
    }
    return (jclass) c;
}
static jmethodID f_FromReflectedMethod(JNIEnv *e, jobject m) { (void) e; return valid(m) ? ((jobj *) m)->data : NULL; }
static jfieldID f_FromReflectedField(JNIEnv *e, jobject f) { (void) e; return valid(f) ? ((jobj *) f)->data : NULL; }
static jobject f_ToReflectedMethod(JNIEnv *e, jclass c, jmethodID m, jboolean s) { (void) e; (void) c; (void) s; return jlocal(jnew_method((jmeth *) m)); }
static jobject f_ToReflectedField(JNIEnv *e, jclass c, jfieldID f, jboolean s) { (void) e; (void) c; (void) s; return jlocal(jnew_field((jfld *) f)); }
static jclass f_GetSuperclass(JNIEnv *e, jclass c) { (void) e; return (jclass) ((jcls *) c)->super; }
static jboolean f_IsAssignableFrom(JNIEnv *e, jclass a, jclass b) { (void) e; return class_is((jcls *) a, (jcls *) b); }
static jint f_Throw(JNIEnv *e, jthrowable t) { (void) e; junref(th()->exc); th()->exc = jref(t); return 0; }
static jint f_ThrowNew(JNIEnv *e, jclass c, const char *msg) {
    (void) e;
    l_warn("jni: ThrowNew(%s, %s)", ((jcls *) c)->name, msg ? msg : "");
    jthrow(((jcls *) c)->name, msg ? msg : "");
    return 0;
}
static jthrowable f_ExceptionOccurred(JNIEnv *e) { (void) e; return th()->exc ? jlocal(jref(th()->exc)) : NULL; }
static void f_ExceptionDescribe(JNIEnv *e) {
    (void) e;
    jobj *x = th()->exc;
    if (x) l_warn("jni: pending %s: %s", x->cls->name, jstr(x->ref));
}
static void f_ExceptionClear(JNIEnv *e) { (void) e; jobj *x = th()->exc; th()->exc = NULL; junref(x); }
static jboolean f_ExceptionCheck(JNIEnv *e) { (void) e; return th()->exc != NULL; }
static void f_FatalError(JNIEnv *e, const char *m) { (void) e; l_fatal("jni: FatalError: %s", m); abort(); }
static jint f_PushLocalFrame(JNIEnv *e, jint cap) {
    (void) e; (void) cap;
    jthread *t = th();
    if (t->depth < 64) t->marks[t->depth] = t->n;
    else l_error("jni: local frames nested too deeply");
    t->depth++;
    return 0;
}
static jobject f_PopLocalFrame(JNIEnv *e, jobject r) {
    (void) e;
    jthread *t = th();
    if (!t->depth) { l_error("jni: PopLocalFrame without a frame"); return r; }
    jref(r);
    int mark = --t->depth < 64 ? t->marks[t->depth] : t->n;
    while (t->n > mark) junref(t->refs[--t->n]);
    return r ? jlocal(r) : NULL;
}
static jobject f_NewGlobalRef(JNIEnv *e, jobject o) { (void) e; return jref(o); }
static void f_DeleteGlobalRef(JNIEnv *e, jobject o) { (void) e; junref(o); }
static jobject f_NewLocalRef(JNIEnv *e, jobject o) { (void) e; return o ? jlocal(jref(o)) : NULL; }
static void f_DeleteLocalRef(JNIEnv *e, jobject o) {
    (void) e;
    if (!o || !valid(o) || ((jobj *) o)->kind == K_CLASS) return;
    jthread *t = th();
    for (int i = t->n - 1; i >= 0; i--)
        if (t->refs[i] == o) {
            memmove(&t->refs[i], &t->refs[i + 1], (t->n - i - 1) * sizeof(jobj *));
            t->n--;
            for (int d = 0; d < t->depth && d < 64; d++) if (t->marks[d] > i) t->marks[d]--;
            break;
        }
    junref(o);
}
static jboolean f_IsSameObject(JNIEnv *e, jobject a, jobject b) { (void) e; return a == b; }
static jint f_EnsureLocalCapacity(JNIEnv *e, jint n) { (void) e; (void) n; return 0; }
static jclass f_GetObjectClass(JNIEnv *e, jobject o) { (void) e; return valid(o) ? (jclass) ((jobj *) o)->cls : NULL; }
static jboolean f_IsInstanceOf(JNIEnv *e, jobject o, jclass c) { (void) e; return !o || (valid(o) && class_is(((jobj *) o)->cls, (jcls *) c)); }

static jmethodID f_GetMethodID(JNIEnv *e, jclass c, const char *n, const char *s) { (void) e; return (jmethodID) jmethod_get((jcls *) c, n, s, 0); }
static jmethodID f_GetStaticMethodID(JNIEnv *e, jclass c, const char *n, const char *s) { (void) e; return (jmethodID) jmethod_get((jcls *) c, n, s, 1); }
static jfieldID f_GetFieldID(JNIEnv *e, jclass c, const char *n, const char *s) { (void) e; return (jfieldID) jfield_get((jcls *) c, n, s, 0); }
static jfieldID f_GetStaticFieldID(JNIEnv *e, jclass c, const char *n, const char *s) { (void) e; return (jfieldID) jfield_get((jcls *) c, n, s, 1); }

static jobject f_AllocObject(JNIEnv *e, jclass c) { (void) e; return jlocal(jnew(((jcls *) c)->name)); }
static jobject f_NewObjectA(JNIEnv *e, jclass c, jmethodID id, const jvalue *a) {
    jmeth *m = (jmeth *) id;
    jobj *o = jnew(((jcls *) c)->name);
    if (o && m && m->fn) m->fn(e, o, a, m);
    return jlocal(o);
}
static jobject f_NewObjectV(JNIEnv *e, jclass c, jmethodID id, va_list ap) {
    jvalue a[24];
    collect((jmeth *) id, a, ap);
    return f_NewObjectA(e, c, id, a);
}
static jobject f_NewObject(JNIEnv *e, jclass c, jmethodID id, ...) {
    va_list ap; va_start(ap, id);
    jobject r = f_NewObjectV(e, c, id, ap);
    va_end(ap);
    return r;
}

#define CALLS(N, T, F) \
static T f_Call##N##MethodA(JNIEnv *e, jobject o, jmethodID m, const jvalue *a) { return (T) call(e, o, (jmeth *) m, a) F; } \
static T f_Call##N##MethodV(JNIEnv *e, jobject o, jmethodID m, va_list ap) { jvalue a[24]; collect((jmeth *) m, a, ap); return (T) call(e, o, (jmeth *) m, a) F; } \
static T f_Call##N##Method(JNIEnv *e, jobject o, jmethodID m, ...) { va_list ap; va_start(ap, m); jvalue a[24]; collect((jmeth *) m, a, ap); va_end(ap); return (T) call(e, o, (jmeth *) m, a) F; } \
static T f_CallNonvirtual##N##MethodA(JNIEnv *e, jobject o, jclass c, jmethodID m, const jvalue *a) { (void) c; return (T) call(e, o, (jmeth *) m, a) F; } \
static T f_CallNonvirtual##N##MethodV(JNIEnv *e, jobject o, jclass c, jmethodID m, va_list ap) { (void) c; jvalue a[24]; collect((jmeth *) m, a, ap); return (T) call(e, o, (jmeth *) m, a) F; } \
static T f_CallNonvirtual##N##Method(JNIEnv *e, jobject o, jclass c, jmethodID m, ...) { (void) c; va_list ap; va_start(ap, m); jvalue a[24]; collect((jmeth *) m, a, ap); va_end(ap); return (T) call(e, o, (jmeth *) m, a) F; }
#define VOIDF ; (void) 0
CALLS(Object, jobject, .l)
CALLS(Boolean, jboolean, .z)
CALLS(Byte, jbyte, .b)
CALLS(Char, jchar, .c)
CALLS(Short, jshort, .s)
CALLS(Int, jint, .i)
CALLS(Long, jlong, .j)
CALLS(Float, jfloat, .f)
CALLS(Double, jdouble, .d)
static void f_CallVoidMethodA(JNIEnv *e, jobject o, jmethodID m, const jvalue *a) { call(e, o, (jmeth *) m, a); }
static void f_CallVoidMethodV(JNIEnv *e, jobject o, jmethodID m, va_list ap) { jvalue a[24]; collect((jmeth *) m, a, ap); call(e, o, (jmeth *) m, a); }
static void f_CallVoidMethod(JNIEnv *e, jobject o, jmethodID m, ...) { va_list ap; va_start(ap, m); f_CallVoidMethodV(e, o, m, ap); va_end(ap); }
static void f_CallNonvirtualVoidMethodA(JNIEnv *e, jobject o, jclass c, jmethodID m, const jvalue *a) { (void) c; call(e, o, (jmeth *) m, a); }
static void f_CallNonvirtualVoidMethodV(JNIEnv *e, jobject o, jclass c, jmethodID m, va_list ap) { (void) c; f_CallVoidMethodV(e, o, m, ap); }
static void f_CallNonvirtualVoidMethod(JNIEnv *e, jobject o, jclass c, jmethodID m, ...) { (void) c; va_list ap; va_start(ap, m); f_CallVoidMethodV(e, o, m, ap); va_end(ap); }

/* Fields: static ones and defaults live in the field record. Instances of
 * the few classes read by field (DisplayMetrics, PackageInfo...) are unique. */
#define FIELDS(N, T, M) \
static T f_Get##N##Field(JNIEnv *e, jobject o, jfieldID f) { (void) e; (void) o; return f ? ((jfld *) f)->v.M : 0; } \
static void f_Set##N##Field(JNIEnv *e, jobject o, jfieldID f, T v) { (void) e; (void) o; if (f) ((jfld *) f)->v.M = v; }
FIELDS(Boolean, jboolean, z)
FIELDS(Byte, jbyte, b)
FIELDS(Char, jchar, c)
FIELDS(Short, jshort, s)
FIELDS(Int, jint, i)
FIELDS(Long, jlong, j)
FIELDS(Float, jfloat, f)
FIELDS(Double, jdouble, d)
static jobject f_GetObjectField(JNIEnv *e, jobject o, jfieldID f) { (void) e; (void) o; jobj *v = f ? ((jfld *) f)->v.l : NULL; return v ? jlocal(jref(v)) : NULL; }
static void f_SetObjectField(JNIEnv *e, jobject o, jfieldID f, jobject v) {
    (void) e; (void) o;
    if (!f) return;
    jobj *old = ((jfld *) f)->v.l;
    ((jfld *) f)->v.l = jref(v);
    junref(old);
}

/* Strings */
static int u8_next(const unsigned char **p) {
    unsigned c = *(*p)++;
    int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (n) c &= 0x3f >> n;
    while (n-- && (**p & 0xc0) == 0x80) c = (c << 6) | (*(*p)++ & 0x3f);
    return (int) c;
}
static int to_u16(const char *s, jchar *out) {
    int n = 0;
    for (const unsigned char *p = (const unsigned char *) s; *p;) {
        int c = u8_next(&p);
        if (c >= 0x10000) {
            if (out) { out[n] = 0xd800 + ((c - 0x10000) >> 10); out[n + 1] = 0xdc00 + ((c - 0x10000) & 0x3ff); }
            n += 2;
        } else { if (out) out[n] = (jchar) c; n++; }
    }
    return n;
}
static jstring f_NewString(JNIEnv *e, const jchar *s, jsize len) {
    (void) e;
    char *b = malloc(len * 3 + 1), *w = b;
    for (int i = 0; i < len; i++) {
        unsigned c = s[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < len) c = 0x10000 + ((c - 0xd800) << 10) + (s[++i] - 0xdc00);
        if (c < 0x80) *w++ = c;
        else if (c < 0x800) { *w++ = 0xc0 | (c >> 6); *w++ = 0x80 | (c & 0x3f); }
        else if (c < 0x10000) { *w++ = 0xe0 | (c >> 12); *w++ = 0x80 | ((c >> 6) & 0x3f); *w++ = 0x80 | (c & 0x3f); }
        else { *w++ = 0xf0 | (c >> 18); *w++ = 0x80 | ((c >> 12) & 0x3f); *w++ = 0x80 | ((c >> 6) & 0x3f); *w++ = 0x80 | (c & 0x3f); }
    }
    *w = 0;
    jobj *o = jnew_str(b);
    free(b);
    return (jstring) jlocal(o);
}
static jsize f_GetStringLength(JNIEnv *e, jstring s) { (void) e; return to_u16(jstr(s), NULL); }
static const jchar *f_GetStringChars(JNIEnv *e, jstring s, jboolean *copy) {
    (void) e;
    if (copy) *copy = JNI_TRUE;
    int n = to_u16(jstr(s), NULL);
    jchar *b = calloc(n + 1, 2);
    to_u16(jstr(s), b);
    return b;
}
static void f_ReleaseStringChars(JNIEnv *e, jstring s, const jchar *c) { (void) e; (void) s; free((void *) c); }
static void f_GetStringRegion(JNIEnv *e, jstring s, jsize st, jsize n, jchar *out) {
    jchar *b = (jchar *) f_GetStringChars(e, s, NULL);
    memcpy(out, b + st, n * 2);
    free(b);
}
static jstring f_NewStringUTF(JNIEnv *e, const char *s) { (void) e; return (jstring) jlocal(jnew_str(s)); }
static jsize f_GetStringUTFLength(JNIEnv *e, jstring s) { (void) e; return (jsize) strlen(jstr(s)); }
static const char *f_GetStringUTFChars(JNIEnv *e, jstring s, jboolean *copy) {
    (void) e;
    if (copy) *copy = JNI_TRUE;
    return s ? strdup(jstr(s)) : NULL;
}
static void f_ReleaseStringUTFChars(JNIEnv *e, jstring s, char *c) { (void) e; (void) s; free(c); }
static void f_GetStringUTFRegion(JNIEnv *e, jstring s, jsize st, jsize n, char *out) { (void) e; memcpy(out, jstr(s) + st, n); out[n] = 0; }

/* Arrays */
static jsize f_GetArrayLength(JNIEnv *e, jarray a) { (void) e; return valid(a) ? ((jobj *) a)->len : 0; }
static jobjectArray f_NewObjectArray(JNIEnv *e, jsize n, jclass c, jobject init) {
    (void) e; (void) c;
    jobj *a = jnew_arr('L', n);
    for (int i = 0; init && i < n; i++) ((jobj **) a->data)[i] = jref(init);
    return (jobjectArray) jlocal(a);
}
static jobject f_GetObjectArrayElement(JNIEnv *e, jobjectArray a, jsize i) {
    (void) e;
    jobj *o = (jobj *) a;
    if (!valid(o) || i < 0 || i >= o->len) { jthrow("java/lang/ArrayIndexOutOfBoundsException", ""); return NULL; }
    jobj *v = ((jobj **) o->data)[i];
    return v ? jlocal(jref(v)) : NULL;
}
static void f_SetObjectArrayElement(JNIEnv *e, jobjectArray a, jsize i, jobject v) {
    (void) e;
    jobj *o = (jobj *) a;
    if (!valid(o) || i < 0 || i >= o->len) return;
    jobj *old = ((jobj **) o->data)[i];
    ((jobj **) o->data)[i] = jref(v);
    junref(old);
}
#define ARRAYS(N, T, C) \
static T##Array f_New##N##Array(JNIEnv *e, jsize n) { (void) e; return (T##Array) jlocal(jnew_arr(C, n)); } \
static T *f_Get##N##ArrayElements(JNIEnv *e, T##Array a, jboolean *c) { (void) e; if (c) *c = 0; return valid(a) ? ((jobj *) a)->data : NULL; } \
static void f_Release##N##ArrayElements(JNIEnv *e, T##Array a, T *p, jint m) { (void) e; (void) a; (void) p; (void) m; } \
static void f_Get##N##ArrayRegion(JNIEnv *e, T##Array a, jsize s, jsize n, T *b) { (void) e; if (valid(a) && s >= 0 && n >= 0 && s + n <= ((jobj *) a)->len) memcpy(b, (T *) ((jobj *) a)->data + s, n * sizeof(T)); } \
static void f_Set##N##ArrayRegion(JNIEnv *e, T##Array a, jsize s, jsize n, const T *b) { (void) e; if (valid(a) && s >= 0 && n >= 0 && s + n <= ((jobj *) a)->len) memcpy((T *) ((jobj *) a)->data + s, b, n * sizeof(T)); }
ARRAYS(Boolean, jboolean, 'Z')
ARRAYS(Byte, jbyte, 'B')
ARRAYS(Char, jchar, 'C')
ARRAYS(Short, jshort, 'S')
ARRAYS(Int, jint, 'I')
ARRAYS(Long, jlong, 'J')
ARRAYS(Float, jfloat, 'F')
ARRAYS(Double, jdouble, 'D')
static void *f_GetPrimitiveArrayCritical(JNIEnv *e, jarray a, jboolean *c) { (void) e; if (c) *c = 0; return valid(a) ? ((jobj *) a)->data : NULL; }
static void f_ReleasePrimitiveArrayCritical(JNIEnv *e, jarray a, void *p, jint m) { (void) e; (void) a; (void) p; (void) m; }

static jint f_RegisterNatives(JNIEnv *e, jclass c, const JNINativeMethod *m, jint n) {
    (void) e;
    if (!c) {
        l_error("jni: RegisterNatives on a missing class (%s)", n > 0 ? m[0].name : "");
        return -1;
    }
    LOCK();
    for (int i = 0; i < n; i++) {
        native *r = malloc(sizeof(*r));
        r->cls = strdup(((jcls *) c)->name);
        r->name = strdup(m[i].name);
        r->fn = m[i].fnPtr;
        r->next = g_natives;
        g_natives = r;
        l_debug("jni: native %s.%s%s = %p", r->cls, r->name, m[i].signature, r->fn);
    }
    UNLOCK();
    return 0;
}
void *jnative(const char *cls, const char *name) {
    for (native *r = g_natives; r; r = r->next)
        if (!strcmp(r->name, name) && !strcmp(r->cls, cls)) return r->fn;
    return NULL;
}
static jint f_UnregisterNatives(JNIEnv *e, jclass c) { (void) e; (void) c; return 0; }
static jint f_MonitorEnter(JNIEnv *e, jobject o) { (void) e; (void) o; return 0; }
static jint f_MonitorExit(JNIEnv *e, jobject o) { (void) e; (void) o; return 0; }
static jint f_GetJavaVM(JNIEnv *e, JavaVM **vm) { (void) e; *vm = &g_jvm; return 0; }
static jobject f_NewDirectByteBuffer(JNIEnv *e, void *p, jlong n) {
    (void) e;
    jobj *o = alloc_obj(jclass_get("java/nio/ByteBuffer"), K_BUF);
    o->data = p;
    o->len = (int) n;
    return jlocal(o);
}
static void *f_GetDirectBufferAddress(JNIEnv *e, jobject b) { (void) e; return valid(b) ? ((jobj *) b)->data : NULL; }
static jlong f_GetDirectBufferCapacity(JNIEnv *e, jobject b) { (void) e; return valid(b) ? ((jobj *) b)->len : -1; }
static jobjectRefType f_GetObjectRefType(JNIEnv *e, jobject o) { (void) e; return valid(o) ? JNILocalRefType : JNIInvalidRefType; }
static jclass f_DefineClass(JNIEnv *e, const char *n, jobject l, const jbyte *b, jsize s) { (void) e; (void) l; (void) b; (void) s; l_error("jni: DefineClass(%s)", n); return NULL; }

static jint vm_DestroyJavaVM(JavaVM *vm) { (void) vm; return 0; }
static jint vm_AttachCurrentThread(JavaVM *vm, JNIEnv **e, void *a) { (void) vm; (void) a; *e = JENV; return 0; }
static jint vm_DetachCurrentThread(JavaVM *vm) {
    (void) vm;
    jthread *t = t_state;
    if (t) {
        while (t->n) junref(t->refs[--t->n]);
        junref(t->exc);
        free(t->refs);
        free(t);
        t_state = NULL;
    }
    return 0;
}
static jint vm_GetEnv(JavaVM *vm, void **e, jint v) { (void) vm; (void) v; *e = JENV; return 0; }
static const struct JNIInvokeInterface g_vmtab = {
    .DestroyJavaVM = vm_DestroyJavaVM, .AttachCurrentThread = vm_AttachCurrentThread,
    .DetachCurrentThread = vm_DetachCurrentThread, .GetEnv = vm_GetEnv,
    .AttachCurrentThreadAsDaemon = vm_AttachCurrentThread,
};
JavaVM g_jvm = &g_vmtab;

#define S(n) .n = f_##n
#define S_CALL(N) S(Call##N##Method), S(Call##N##MethodV), S(Call##N##MethodA), \
    S(CallNonvirtual##N##Method), S(CallNonvirtual##N##MethodV), S(CallNonvirtual##N##MethodA), \
    .CallStatic##N##Method = (void *) f_Call##N##Method, .CallStatic##N##MethodV = (void *) f_Call##N##MethodV, \
    .CallStatic##N##MethodA = (void *) f_Call##N##MethodA
#define S_FLD(N) S(Get##N##Field), S(Set##N##Field), \
    .GetStatic##N##Field = (void *) f_Get##N##Field, .SetStatic##N##Field = (void *) f_Set##N##Field
#define S_ARR(N) S(New##N##Array), S(Get##N##ArrayElements), S(Release##N##ArrayElements), \
    S(Get##N##ArrayRegion), S(Set##N##ArrayRegion)
static const struct JNINativeInterface g_tab = {
    S(GetVersion), S(DefineClass), S(FindClass), S(FromReflectedMethod), S(FromReflectedField), S(ToReflectedMethod),
    S(GetSuperclass), S(IsAssignableFrom), S(ToReflectedField), S(Throw), S(ThrowNew), S(ExceptionOccurred),
    S(ExceptionDescribe), S(ExceptionClear), S(FatalError), S(PushLocalFrame), S(PopLocalFrame), S(NewGlobalRef),
    S(DeleteGlobalRef), S(DeleteLocalRef), S(IsSameObject), S(NewLocalRef), S(EnsureLocalCapacity), S(AllocObject),
    S(NewObject), S(NewObjectV), S(NewObjectA), S(GetObjectClass), S(IsInstanceOf), S(GetMethodID),
    S(GetStaticMethodID), S(GetFieldID), S(GetStaticFieldID),
    S_CALL(Object), S_CALL(Boolean), S_CALL(Byte), S_CALL(Char), S_CALL(Short), S_CALL(Int), S_CALL(Long),
    S_CALL(Float), S_CALL(Double), S_CALL(Void),
    S_FLD(Object), S_FLD(Boolean), S_FLD(Byte), S_FLD(Char), S_FLD(Short), S_FLD(Int), S_FLD(Long), S_FLD(Float), S_FLD(Double),
    S(NewString), S(GetStringLength), S(GetStringChars), S(ReleaseStringChars), S(NewStringUTF), S(GetStringUTFLength),
    S(GetStringUTFChars), S(ReleaseStringUTFChars), S(GetArrayLength), S(NewObjectArray), S(GetObjectArrayElement),
    S(SetObjectArrayElement),
    S_ARR(Boolean), S_ARR(Byte), S_ARR(Char), S_ARR(Short), S_ARR(Int), S_ARR(Long), S_ARR(Float), S_ARR(Double),
    S(RegisterNatives), S(UnregisterNatives), S(MonitorEnter), S(MonitorExit), S(GetJavaVM), S(GetStringRegion),
    S(GetStringUTFRegion), S(GetPrimitiveArrayCritical), S(ReleasePrimitiveArrayCritical),
    .GetStringCritical = f_GetStringChars, .ReleaseStringCritical = f_ReleaseStringChars,
    .NewWeakGlobalRef = (void *) f_NewGlobalRef, .DeleteWeakGlobalRef = (void *) f_DeleteGlobalRef,
    S(ExceptionCheck), S(NewDirectByteBuffer), S(GetDirectBufferAddress), S(GetDirectBufferCapacity), S(GetObjectRefType),
};
JNIEnv g_jenv = &g_tab;

void jcore_init(void) {
    sceKernelCreateLwMutex(&g_lock, "nfh2_jni", 2 /* recursive */, 0, NULL);
}
