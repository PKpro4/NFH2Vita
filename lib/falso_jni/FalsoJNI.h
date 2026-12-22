/*
 * FalsoJNI.h
 *
 * Fake Java Native Interface, providing JavaVM and JNIEnv objects.
 *
 * Copyright (C) 2022 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#ifndef FALSOJNI_H
#define FALSOJNI_H

#define FALSOJNI_DEBUG_NO    4
#define FALSOJNI_DEBUG_ERROR 3
#define FALSOJNI_DEBUG_WARN  2
#define FALSOJNI_DEBUG_INFO  1
#define FALSOJNI_DEBUG_ALL   0

#ifndef FALSOJNI_DEBUGLEVEL
#define FALSOJNI_DEBUGLEVEL FALSOJNI_DEBUG_WARN
#endif

#include "jni.h"

#ifdef FALSOJNI_IMPLEMENTATION_SAMPLE
#include "FalsoJNI_ImplSample.h"
#endif

extern JavaVM jvm;
extern JNIEnv jni;

void jni_init();

/* Native-method registry filled by RegisterNatives() so the loader can invoke
 * callbacks the game registers with the Java side (ads, billing, video...). */
void fjni_register_native(const char *clazz, const char *name, const char *sig, void *fn);
void *fjni_find_native(const char *clazz, const char *name);
void *fjni_find_native_any(const char *name);

#endif // FALSOJNI_H
