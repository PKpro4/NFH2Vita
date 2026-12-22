/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Small JNI environment: real per-object instances with reference counts,
 * local frames, pending exceptions, class hierarchy and typed method calls.
 * Class behaviour lives in jclasses.c.
 */
#ifndef NFH2_JCORE_H
#define NFH2_JCORE_H

#include <stdint.h>
#include <stddef.h>
#include <falso_jni/jni.h>

#define JOBJ_MAGIC 0x4a4f424au

typedef enum { K_OBJ, K_CLASS, K_STR, K_ARR, K_METHOD, K_FIELD, K_BOX, K_MAP, K_LIST, K_BUF } jkind;

typedef struct jobj {
    uint32_t magic;
    struct jcls *cls;
    volatile int refs;
    uint8_t kind;
    char type;               /* K_ARR: element type; K_BOX: primitive type */
    int len;                 /* K_STR bytes, K_ARR/K_LIST/K_MAP count, K_BUF bytes */
    void *data;              /* K_STR utf8, K_ARR data, K_LIST/K_MAP jobj**, K_BUF addr */
    int cap;
    jvalue v;                /* K_BOX value; K_OBJ private value */
    int i[4];                /* K_OBJ private data */
    struct jobj *ref;        /* K_OBJ owned reference */
} jobj;

typedef struct jcls {
    jobj o;
    const char *name;        /* slash form */
    struct jcls *super;
    struct jcls *next;
} jcls;

struct jmeth;
typedef jvalue (*jhandler)(JNIEnv *env, jobj *self, const jvalue *a, const struct jmeth *m);

typedef struct jmeth {
    jcls *cls;
    char *name, *sig;
    char args[24];           /* one letter per argument, 'L' for references */
    char ret;
    int nargs, is_static, warned;
    jhandler fn;
    struct jmeth *next;
} jmeth;

typedef struct jfld {
    jcls *cls;
    char *name, *sig;
    int is_static;
    jvalue v;                /* objects: owned reference */
    struct jfld *next;
} jfld;

/* Tables provided by jclasses.c, terminated by a NULL name. */
typedef struct { const char *name, *super; } jcls_def;
typedef struct { const char *cls, *name; int nargs; jhandler fn; } jmeth_def;   /* nargs -1: any */
typedef struct { const char *cls, *name; char type; int i; const char *s; } jfld_def; /* type I,S,F(=i/1000),L(=instance of s) */
extern const jcls_def g_class_defs[];
extern const jmeth_def g_method_defs[];
extern const jfld_def g_field_defs[];

extern JNIEnv g_jenv;        /* pass &g_jenv as JNIEnv* */
extern JavaVM g_jvm;
#define JENV (&g_jenv)

void  jcore_init(void);
jcls *jclass_get(const char *name);          /* NULL when unknown */
int   jinstance_of(const jobj *o, const char *cls);
jobj *jnew(const char *cls);                 /* +1 reference, not in a local frame */
jobj *jnew_str(const char *utf8);
jobj *jnew_box(char type, jvalue v);
jobj *jnew_int(int v);
jobj *jnew_arr(char type, int len);
jobj *jnew_method(jmeth *m);
jobj *jnew_field(jfld *f);
void  jlist_add(jobj *list, jobj *item);     /* takes its own reference */
void  jmap_put(jobj *map, jobj *k, jobj *v);
jobj *jmap_get(jobj *map, const char *key);
jobj *jref(jobj *o);
void  junref(jobj *o);
jobj *jlocal(jobj *o);                       /* hand a +1 reference to the caller's frame */
const char *jstr(const void *o);             /* utf8 of a String, "" otherwise */
int   jstr_eq(const void *o, const char *s);
jmeth *jmethod_get(jcls *c, const char *name, const char *sig, int is_static);
jfld *jfield_get(jcls *c, const char *name, const char *sig, int is_static);
void  jthrow(const char *cls, const char *msg);
void *jnative(const char *cls, const char *name);

#endif
