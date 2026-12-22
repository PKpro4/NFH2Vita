/*
 * Neighbours from Hell: Season 2 — PS Vita loader. Input.
 * Front touch becomes Android MotionEvents. Circle / Start act as the Android
 * back button. The left stick moves a pointer (drawn by input_draw_pointer)
 * that Cross presses. The D-pad and the right stick scroll the view.
 */
#include "input.h"
#include "config.h"
#include "utils/logger.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/processmgr.h>
#include <vitaGL.h>

#define MAX_TOUCH 5
#define PAD_ID    (MAX_TOUCH - 1)
#define DEADZONE  30
#define POINTER_US 4000000   /* the pointer hides after 4 s without use */
enum { A_DOWN = 0, A_UP = 1, A_MOVE = 2, A_PDOWN = 5, A_PUP = 6 };
#define KEYCODE_BACK 4

typedef struct { int used, sce; float x, y; } slot;
static slot g_slots[MAX_TOUCH];
static jobj *g_player;
static uint32_t g_buttons;
static SceUInt64 g_pointer_until;
static float g_cx = SCREEN_W / 2.0f, g_cy = SCREEN_H / 2.0f;

typedef jboolean (*fn_inject)(JNIEnv *, jobject, jobject);
static fn_inject g_inject;

static void inject(jobj *e) {
    if (g_inject)
        g_inject(JENV, g_player, e);
    junref(e);
}

static void send_touch(int action, int changed) {
    int ids[MAX_TOUCH], n = 0, index = 0;
    float x[MAX_TOUCH], y[MAX_TOUCH];
    for (int i = 0; i < MAX_TOUCH; i++) {
        if (!g_slots[i].used) continue;
        if (i == changed) index = n;
        ids[n] = i; x[n] = g_slots[i].x; y[n] = g_slots[i].y;
        n++;
    }
    if (!n) return;
    if (action == A_DOWN && n > 1) action = A_PDOWN | (index << 8);
    if (action == A_UP && n > 1) action = A_PUP | (index << 8);
    inject(java_motion_event(action, n, ids, x, y));
}

void input_init(jobj *player) {
    g_player = player;
    g_inject = (fn_inject) java_native_unity("nativeInjectEvent");
    if (!g_inject)
        l_error("input: nativeInjectEvent not registered");
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
}

static void press(int i, float x, float y) {
    g_slots[i].used = 1; g_slots[i].x = x; g_slots[i].y = y;
    send_touch(A_DOWN, i);
}
static void release(int i) {
    send_touch(A_UP, i);
    g_slots[i].used = 0;
}

#ifdef NFH2_VITA3K
/* Emulator tests: ux0:data/nfh2/cmd.txt holds "SERIAL X Y FRAMES [X2 Y2]" (tap or
 * drag) or "SERIAL back"; each new serial number runs once. */
static int g_pad_lx, g_pad_ly, g_pad_left;
static unsigned g_pad_buttons;
static void script_poll(void) {
    static int last, left, total, frame;
    static float x0, y0, x1, y1;
    if (left > 0) {
        float t = 1.0f - (float) --left / (float) total;
        g_slots[PAD_ID].x = x0 + (x1 - x0) * t;
        g_slots[PAD_ID].y = y0 + (y1 - y0) * t;
        if (left == 0) release(PAD_ID);
        else if (x0 != x1 || y0 != y1) send_touch(A_MOVE, -1);
        return;
    }
    if (++frame % 10) return;
    FILE *f = fopen(DATA_PATH "cmd.txt", "r");
    if (!f) return;
    char b[96] = "", w[16] = "";
    fgets(b, sizeof(b), f);
    fclose(f);
    int id = 0;
    if (sscanf(b, "%d %15s", &id, w) != 2 || id == last) return;
    if (!strcmp(w, "pad")) { /* SERIAL pad LX LY FRAMES BUTTONS */
        last = id;
        l_info("input: script %s", b);
        sscanf(b, "%d %*s %d %d %d %x", &id, &g_pad_lx, &g_pad_ly, &g_pad_left, &g_pad_buttons);
        return;
    }
    int first = last == 0 && id > 1; /* left over from an earlier run */
    last = id;
    if (first) return;
    l_info("input: script %s", b);
    if (!strcmp(w, "back")) {
        inject(java_key_event(0, KEYCODE_BACK));
        inject(java_key_event(1, KEYCODE_BACK));
        return;
    }
    int n = sscanf(b, "%d %f %f %d %f %f", &id, &x0, &y0, &total, &x1, &y1);
    if (n < 4) return;
    if (n < 6) { x1 = x0; y1 = y0; }
    left = total = total < 2 ? 2 : total;
    press(PAD_ID, x0, y0);
}
#else
#define script_poll() ((void) 0)
#endif

/* The Android game scrolls its view only by finger, so the D-pad and right stick
 * play a repeated swipe. It always moves before it lifts: the game ignores the
 * click then. Returns 1 when the finger moved. */
static int g_swipe; /* 0 none, 1 pressed, 2 moved */
static int swipe_poll(int dx, int dy) {
    static int lx, ly;
    slot *s = &g_slots[PAD_ID];
    if (!g_swipe) {
        if ((!dx && !dy) || s->used) return 0;
        lx = dx; ly = dy;
        g_swipe = 1;
        press(PAD_ID, SCREEN_W / 2 + dx * 300, 210 + dy * 130);
        return 0;
    }
    int edge = s->x < 120 || s->x > SCREEN_W - 120 || s->y < 60 || s->y > 360;
    if (g_swipe == 2 && (dx != lx || dy != ly || edge)) {
        g_swipe = 0;
        release(PAD_ID);
        return 0;
    }
    s->x -= lx * 12;
    s->y -= ly * 12;
    g_swipe = 2;
    return 1;
}

void input_poll(void) {
    script_poll();
    SceTouchData t;
    memset(&t, 0, sizeof(t));
    int moved = 0;
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) >= 0) {
        for (int i = 0; i < PAD_ID; i++) {
            if (!g_slots[i].used) continue;
            int still = 0;
            for (unsigned r = 0; r < t.reportNum; r++) still |= t.report[r].id == g_slots[i].sce;
            if (!still) release(i);
        }
        for (unsigned r = 0; r < t.reportNum; r++) {
            float x = t.report[r].x * (SCREEN_W / 1920.0f), y = t.report[r].y * (SCREEN_H / 1088.0f);
            int i = 0;
            while (i < PAD_ID && !(g_slots[i].used && g_slots[i].sce == t.report[r].id)) i++;
            if (i < PAD_ID) {
                if (g_slots[i].x != x || g_slots[i].y != y) { g_slots[i].x = x; g_slots[i].y = y; moved = 1; }
                continue;
            }
            for (i = 0; i < PAD_ID && g_slots[i].used; i++) ;
            if (i < PAD_ID) { g_slots[i].sce = t.report[r].id; press(i, x, y); }
        }
    }

    SceCtrlData c;
    memset(&c, 0, sizeof(c));
    c.lx = c.ly = c.rx = c.ry = 128;
    if (sceCtrlPeekBufferPositive(0, &c, 1) >= 0) {
#ifdef NFH2_VITA3K
        if (g_pad_left > 0) { g_pad_left--; c.lx = g_pad_lx; c.ly = g_pad_ly; c.buttons |= g_pad_buttons; }
#endif
        if (c.rx > 200) c.buttons |= SCE_CTRL_RIGHT;
        if (c.rx < 56)  c.buttons |= SCE_CTRL_LEFT;
        if (c.ry > 200) c.buttons |= SCE_CTRL_DOWN;
        if (c.ry < 56)  c.buttons |= SCE_CTRL_UP;
        float dx = c.lx - 128, dy = c.ly - 128;
        if (fabsf(dx) > DEADZONE || fabsf(dy) > DEADZONE) {
            g_cx = fminf(fmaxf(g_cx + dx * 0.08f, 0), SCREEN_W - 1);
            g_cy = fminf(fmaxf(g_cy + dy * 0.08f, 0), SCREEN_H - 1);
            g_pointer_until = sceKernelGetProcessTimeWide() + POINTER_US;
            if (g_slots[PAD_ID].used && !g_swipe) { g_slots[PAD_ID].x = g_cx; g_slots[PAD_ID].y = g_cy; moved = 1; }
        }
        uint32_t down = c.buttons & ~g_buttons, up = g_buttons & ~c.buttons;
        const uint32_t back = SCE_CTRL_CIRCLE | SCE_CTRL_START;
        g_buttons = c.buttons;
        if (swipe_poll(((c.buttons & SCE_CTRL_RIGHT) != 0) - ((c.buttons & SCE_CTRL_LEFT) != 0),
                       ((c.buttons & SCE_CTRL_DOWN) != 0) - ((c.buttons & SCE_CTRL_UP) != 0)))
            moved = 1;
        if ((down & SCE_CTRL_CROSS) && !g_slots[PAD_ID].used) {
            g_pointer_until = sceKernelGetProcessTimeWide() + POINTER_US;
            press(PAD_ID, g_cx, g_cy);
        }
        if ((up & SCE_CTRL_CROSS) && g_slots[PAD_ID].used && !g_swipe) release(PAD_ID);
        if (down & back) inject(java_key_event(0, KEYCODE_BACK));
        if (up & back) inject(java_key_event(1, KEYCODE_BACK));
    }
    if (moved) send_touch(A_MOVE, -1);
}

/* Called right before each buffer swap: a white cross with a black border made
 * of scissored clears, so no shader or vertex state of Unity's is touched. */
void input_draw_pointer(void) {
    if (sceKernelGetProcessTimeWide() > g_pointer_until) return;
    GLint box[4], fbo = 0;
    GLfloat cc[4];
    GLboolean mask[4], on = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    if (fbo) return;
    glGetIntegerv(GL_SCISSOR_BOX, box);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    glEnable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    int x = (int) g_cx, y = SCREEN_H - 1 - (int) g_cy;
    for (int pass = 0; pass < 2; pass++) {
        int l = pass ? 10 : 12, t = pass ? 1 : 3;
        glClearColor(pass, pass, pass, 1.0f);
        const int r[2][4] = { { x - l, y - t, 2 * l, 2 * t }, { x - t, y - l, 2 * t, 2 * l } };
        for (int i = 0; i < 2; i++) {
            int x0 = r[i][0] < 0 ? 0 : r[i][0], y0 = r[i][1] < 0 ? 0 : r[i][1];
            int w = r[i][0] + r[i][2] - x0, h = r[i][1] + r[i][3] - y0;
            if (w <= 0 || h <= 0) continue;
            glScissor(x0, y0, w, h);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    glClearColor(cc[0], cc[1], cc[2], cc[3]);
    glColorMask(mask[0], mask[1], mask[2], mask[3]);
    glScissor(box[0], box[1], box[2], box[3]);
    if (!on) glDisable(GL_SCISSOR_TEST);
}
