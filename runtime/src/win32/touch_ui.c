/*
 * touch_ui.c - lógica e geometria do toque nativo (ver re5/touch_ui.h).
 *
 * Porte da TouchControlsView do app Android para C: multitoque por dedo, analógico flutuante,
 * câmera por arrasto, interruptores (Correr/Mirar/Faca), arma, recarga, inventário, menus por
 * toque direto ou por botões, esconder com controle físico. O que sai daqui:
 *   - o estado do "controle de toque" (re5_touch_set_pad -> XInput usuário 0);
 *   - o clique/cursor do mouse nos menus (re5_touch_pointer -> user32);
 *   - os triângulos dos controles (re5_tui_build), desenhados por touch_ui_draw.c.
 *
 * Arquivo de layout (RE5_TOUCH_CFG ou <game_root>/touch_layout.cfg), escrito pelo app:
 *   enabled=1  opacity=0.85  scale=1.0  look_sens=1.0  invert_y=0  vibration=1
 *   menu_buttons=0  hide_with_pad=1          (opções)
 *   <id>=x,y,s     (fração da tela do centro e escala; id = dpad, stick, fire, partner,
 *                   inventory, map, action, knife, aim, reload, run, switch, pause,
 *                   menu_back, menu_ok)
 *
 * Todas as funções públicas travam o mesmo mutex: o evento chega na thread que bombeia a
 * fila do user32 e o tick/desenho roda na thread de render.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "re5/log.h"
#include "re5/touch.h"
#include "re5/touch_ui.h"
#include "re5/vfs.h"
#include "lan_font.h"

#define REF_DP        411.0f     /* altura da tela de referência, em dp */
#define STICK_DEAD    0.10f
#define FIRE_AIM_MS   150u
#define RELOAD_MS     350u
#define MAX_F         10
#define PI_F          3.14159265f

enum { ACT_HOLD, ACT_RUN, ACT_AIM, ACT_KNIFE, ACT_FIRE, ACT_RELOAD, ACT_INV, ACT_DPAD, ACT_STICK };
enum { SHOW_ALWAYS, SHOW_GAMEPLAY, SHOW_MENU, SHOW_MENU_BUTTONS };
enum { R_NONE, R_CTL, R_STICK, R_LOOK, R_PENDING, R_DRAG };

typedef struct {
    const char *id, *label;
    int act, show;
    uint32_t bits;
    float dx, dy, dsz;   /* centro padrão (fração) e diâmetro padrão (dp) */
} def_t;

static const def_t k_def[RE5_TUI_COUNT] = {
    [RE5_TUI_DPAD]      = {"dpad", "", ACT_DPAD, SHOW_ALWAYS, 0, 0.085f, 0.33f, 104},
    [RE5_TUI_STICK]     = {"stick", "", ACT_STICK, SHOW_ALWAYS, 0, 0.125f, 0.74f, 132},
    [RE5_TUI_FIRE]      = {"fire", "TIRO", ACT_FIRE, SHOW_GAMEPLAY, 0, 0.285f, 0.58f, 86},
    [RE5_TUI_PARTNER]   = {"partner", "PAR", ACT_HOLD, SHOW_GAMEPLAY, RE5_TOUCH_B, 0.795f, 0.24f, 58},
    [RE5_TUI_INVENTORY] = {"inventory", "INV", ACT_INV, SHOW_GAMEPLAY, RE5_TOUCH_Y, 0.86f, 0.24f, 58},
    [RE5_TUI_MAP]       = {"map", "MAPA", ACT_HOLD, SHOW_GAMEPLAY, RE5_TOUCH_RB, 0.925f, 0.24f, 58},
    [RE5_TUI_ACTION]    = {"action", "A\xC7\xC3O", ACT_HOLD, SHOW_GAMEPLAY, RE5_TOUCH_X, 0.845f, 0.42f, 66},
    [RE5_TUI_KNIFE]     = {"knife", "FACA", ACT_KNIFE, SHOW_GAMEPLAY, 0, 0.935f, 0.45f, 62},
    [RE5_TUI_AIM]       = {"aim", "MIRA", ACT_AIM, SHOW_GAMEPLAY, 0, 0.757f, 0.52f, 76},
    [RE5_TUI_RELOAD]    = {"reload", "RECAR", ACT_RELOAD, SHOW_GAMEPLAY, 0, 0.865f, 0.665f, 72},
    [RE5_TUI_RUN]       = {"run", "CORRE", ACT_RUN, SHOW_GAMEPLAY, 0, 0.74f, 0.76f, 68},
    [RE5_TUI_SWITCH]    = {"switch", "TROCA", ACT_HOLD, SHOW_ALWAYS, RE5_TOUCH_BACK, 0.378f, 0.935f, 48},
    [RE5_TUI_PAUSE]     = {"pause", "II", ACT_HOLD, SHOW_ALWAYS, RE5_TOUCH_START, 0.49f, 0.935f, 48},
    [RE5_TUI_MENU_BACK] = {"menu_back", "VOLTAR", ACT_HOLD, SHOW_MENU, RE5_TOUCH_B, 0.60f, 0.70f, 64},
    [RE5_TUI_MENU_OK]   = {"menu_ok", "OK", ACT_HOLD, SHOW_MENU_BUTTONS, RE5_TOUCH_A, 0.64f, 0.45f, 72},
};

typedef struct {
    float x, y, scale;
    int   finger;       /* índice em g.f, ou -1 */
    int   latched;
    uint32_t dpad;
} ctl_t;

typedef struct {
    int     used, role, ctl, look, left;
    int64_t id;
    float   x0, y0, x, y;
} finger_t;

static struct {
    SDL_mutex *mu;
    /* opções */
    int   enabled, invert_y, vibration, menu_buttons, hide_with_pad;
    float opacity, scale, look_sens;
    /* contexto */
    float aspect;
    int   gameplay, hidden;
    /* estado */
    ctl_t    c[RE5_TUI_COUNT];
    finger_t f[MAX_F];
    int      inv_mode;
    int      stick_slot, look_slot;
    float    sbx, sby, skx, sky, lx, ly;     /* analógico flutuante: base, botão, saída */
    float    look_ax, look_ay, rx, ry;       /* câmera: arrasto acumulado e saída */
    uint32_t look_ms;
    int      fire_on, reload_on, reload_aim;
    uint32_t fire_ms, reload_ms;
    /* último enviado ao runtime */
    int      sent_valid;
    uint32_t sent_b;
    float    sent_ax[4], sent_lt, sent_rt;
} g;

static void lock(void)
{
    if (!g.mu) g.mu = SDL_CreateMutex();
    SDL_LockMutex(g.mu);
}

static void unlock(void) { SDL_UnlockMutex(g.mu); }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static float dp(float v) { return v / REF_DP; }   /* dp -> alturas de tela */

/* ---------------------------------------------------------------- vibração */

#if defined(__ANDROID__)
#include <jni.h>
/* Uma chamada JNI por toque: GameActivity.vibrateTick() (sem View). */
static void vibrate(void)
{
    static jmethodID mid;
    static int tried;
    if (!g.vibration) return;
    JNIEnv *env = SDL_AndroidGetJNIEnv();
    jobject act = env ? SDL_AndroidGetActivity() : NULL;
    if (!act) return;
    if (!tried) {
        tried = 1;
        jclass k = (*env)->GetObjectClass(env, act);
        mid = k ? (*env)->GetMethodID(env, k, "vibrateTick", "()V") : NULL;
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        if (k) (*env)->DeleteLocalRef(env, k);
        if (!mid) RE5_WARN("touch_ui", "GameActivity.vibrateTick não encontrado: sem vibração");
    }
    if (mid) {
        (*env)->CallVoidMethod(env, act, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, act);
}
#else
static void vibrate(void) {}
#endif

/* ---------------------------------------------------------------- geometria */

static float size_of(int i) { return dp(k_def[i].dsz) * g.c[i].scale * g.scale; }

/* Centro em alturas de tela, preso à tela. */
static void center_of(int i, float *cx, float *cy)
{
    float r = size_of(i) * 0.5f;
    *cx = clampf(g.c[i].x * g.aspect, r, g.aspect - r);
    *cy = clampf(g.c[i].y, r, 1.0f - r);
}

static int visible(int i)
{
    if (!g.enabled || g.hidden) return 0;
    switch (k_def[i].show) {
    case SHOW_GAMEPLAY: return g.gameplay;
    case SHOW_MENU: return !g.gameplay;
    case SHOW_MENU_BUTTONS: return !g.gameplay && g.menu_buttons;
    default: return 1;
    }
}

static int direct_touch(void) { return g.inv_mode || (!g.gameplay && !g.menu_buttons); }

static void stick_visual_reset(void)
{
    center_of(RE5_TUI_STICK, &g.sbx, &g.sby);
    g.skx = g.sbx;
    g.sky = g.sby;
}

/* ---------------------------------------------------------------- estado */

void re5_tui_reset(void)
{
    lock();
    memset(&g.c, 0, sizeof g.c);
    memset(&g.f, 0, sizeof g.f);
    for (int i = 0; i < RE5_TUI_COUNT; i++) {
        g.c[i].x = k_def[i].dx;
        g.c[i].y = k_def[i].dy;
        g.c[i].scale = 1.0f;
        g.c[i].finger = -1;
    }
    g.enabled = 1;
    g.invert_y = 0;
    g.vibration = 1;
    g.menu_buttons = 0;
    g.hide_with_pad = 1;
    g.opacity = 0.85f;
    g.scale = 1.0f;
    g.look_sens = 1.0f;
    g.aspect = 16.0f / 9.0f;
    g.gameplay = 0;
    g.hidden = 0;
    g.inv_mode = 0;
    g.stick_slot = g.look_slot = -1;
    g.lx = g.ly = g.rx = g.ry = g.look_ax = g.look_ay = 0;
    g.fire_on = g.reload_on = 0;
    g.sent_valid = 0;
    stick_visual_reset();
    unlock();
}

void re5_tui_set_option(const char *key, float v)
{
    lock();
    if (!strcmp(key, "enabled")) g.enabled = v != 0.0f;
    else if (!strcmp(key, "opacity")) g.opacity = clampf(v, 0.2f, 1.0f);
    else if (!strcmp(key, "scale")) g.scale = clampf(v, 0.6f, 1.6f);
    else if (!strcmp(key, "look_sens")) g.look_sens = clampf(v, 0.3f, 4.0f);
    else if (!strcmp(key, "invert_y")) g.invert_y = v != 0.0f;
    else if (!strcmp(key, "vibration")) g.vibration = v != 0.0f;
    else if (!strcmp(key, "menu_buttons")) g.menu_buttons = v != 0.0f;
    else if (!strcmp(key, "hide_with_pad")) g.hide_with_pad = v != 0.0f;
    else RE5_WARN("touch_ui", "opção de toque desconhecida: %s", key);
    stick_visual_reset();
    unlock();
}

int re5_tui_load(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[160];
    int n = 0;
    while (fgets(line, sizeof line, fp)) {
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        *eq = 0;
        const char *key = line, *val = eq + 1;
        int ctl = -1;
        for (int i = 0; i < RE5_TUI_COUNT; i++)
            if (!strcmp(key, k_def[i].id)) ctl = i;
        if (ctl >= 0) {
            float x, y, s;
            if (sscanf(val, "%f,%f,%f", &x, &y, &s) == 3) {
                lock();
                g.c[ctl].x = clampf(x, 0.0f, 1.0f);
                g.c[ctl].y = clampf(y, 0.0f, 1.0f);
                g.c[ctl].scale = clampf(s, 0.5f, 2.0f);
                stick_visual_reset();
                unlock();
                n++;
            }
        } else {
            re5_tui_set_option(key, (float)atof(val));
            n++;
        }
    }
    fclose(fp);
    RE5_INFO("touch_ui", "layout de toque lido de %s (%d entradas)", path, n);
    return 1;
}

void re5_tui_set_aspect(float a)
{
    if (a < 0.5f || a > 4.0f) return;
    lock();
    if (a != g.aspect) {
        g.aspect = a;
        if (g.stick_slot < 0) stick_visual_reset();
    }
    unlock();
}

/* ---------------------------------------------------------------- envio ao runtime */

static void flush(uint32_t ms)
{
    uint32_t b = 0;
    float lt = 0, rt = 0, ax[4] = {0, 0, 0, 0};
    if (g.enabled && !g.hidden) {
        ctl_t *c = g.c;
        for (int i = 0; i < RE5_TUI_COUNT; i++)
            if (k_def[i].act == ACT_HOLD && c[i].finger >= 0) b |= k_def[i].bits;
        if (c[RE5_TUI_INVENTORY].finger >= 0) b |= RE5_TOUCH_Y;
        b |= c[RE5_TUI_DPAD].dpad;
        if (c[RE5_TUI_RUN].latched) b |= RE5_TOUCH_A;
        if (c[RE5_TUI_AIM].latched) lt = 1.0f;
        if (c[RE5_TUI_KNIFE].latched) b |= RE5_TOUCH_LB;
        if (c[RE5_TUI_FIRE].finger >= 0) {
            if (g.fire_on) {   /* tiro rápido: mira e atira depois de FIRE_AIM_MS */
                lt = 1.0f;
                if (ms - g.fire_ms >= FIRE_AIM_MS) rt = 1.0f;
            } else {
                rt = 1.0f;     /* mirando: tiro; faca pronta: facada */
            }
        }
        if (g.reload_on) {     /* recarregar: (mira) + A de 120 a 250 ms; tudo em RELOAD_MS */
            uint32_t t = ms - g.reload_ms;
            if (t < RELOAD_MS) {
                if (g.reload_aim) lt = 1.0f;
                if (t >= 120u && t < 250u) b |= RE5_TOUCH_A;
            } else {
                g.reload_on = 0;
            }
        }
        ax[0] = g.lx;
        ax[1] = g.ly;
        ax[2] = g.rx;
        ax[3] = g.ry;
    }
    if (g.sent_valid && b == g.sent_b && lt == g.sent_lt && rt == g.sent_rt && !memcmp(ax, g.sent_ax, sizeof ax)) return;
    g.sent_valid = 1;
    g.sent_b = b;
    g.sent_lt = lt;
    g.sent_rt = rt;
    memcpy(g.sent_ax, ax, sizeof ax);
    re5_touch_set_pad(b, ax[0], ax[1], ax[2], ax[3], lt, rt);
}

static void pointer(int action, float x, float y)
{
    re5_touch_pointer(action, x / g.aspect, y);
}

/* ---------------------------------------------------------------- dedos */

static int slot_of(int64_t id)
{
    for (int i = 0; i < MAX_F; i++)
        if (g.f[i].used && g.f[i].id == id) return i;
    return -1;
}

static int slot_new(int64_t id)
{
    for (int i = 0; i < MAX_F; i++)
        if (!g.f[i].used) {
            memset(&g.f[i], 0, sizeof g.f[i]);
            g.f[i].used = 1;
            g.f[i].id = id;
            g.f[i].ctl = -1;
            return i;
        }
    return -1;
}

static void slot_free(int s)
{
    if (g.stick_slot == s) g.stick_slot = -1;
    if (g.look_slot == s) g.look_slot = -1;
    g.f[s].used = 0;
}

static int hit(float x, float y)
{
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < RE5_TUI_COUNT; i++) {
        if (i == RE5_TUI_STICK || !visible(i)) continue;
        float cx, cy, r = size_of(i) * 0.5f * 1.12f;   /* folga para o polegar */
        center_of(i, &cx, &cy);
        float d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
        if (d <= r * r && d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static uint32_t dpad_dir(float x, float y)
{
    float cx, cy;
    center_of(RE5_TUI_DPAD, &cx, &cy);
    float dx = x - cx, dy = y - cy, r = size_of(RE5_TUI_DPAD) * 0.5f;
    if (dx * dx + dy * dy < (r * 0.2f) * (r * 0.2f)) return 0;
    uint32_t bits = 0;
    float ax = fabsf(dx), ay = fabsf(dy), mx = ax > ay ? ax : ay;   /* 8 direções */
    if (ax > mx * 0.4f) bits |= dx < 0 ? RE5_TOUCH_DPAD_LEFT : RE5_TOUCH_DPAD_RIGHT;
    if (ay > mx * 0.4f) bits |= dy < 0 ? RE5_TOUCH_DPAD_UP : RE5_TOUCH_DPAD_DOWN;
    return bits;
}

static void latch_set(int i, int on)
{
    if (on) {   /* ligar um desliga os outros: no RE5 não se corre mirando */
        static const int sw[3] = {RE5_TUI_RUN, RE5_TUI_AIM, RE5_TUI_KNIFE};
        for (int k = 0; k < 3; k++)
            if (sw[k] != i) g.c[sw[k]].latched = 0;
    }
    g.c[i].latched = on;
}

static void release_gameplay_latches(void)
{
    g.c[RE5_TUI_RUN].latched = g.c[RE5_TUI_AIM].latched = g.c[RE5_TUI_KNIFE].latched = 0;
    g.fire_on = 0;
}

static void stick_update(float x, float y)
{
    float r = size_of(RE5_TUI_STICK) * 0.5f;
    float dx = x - g.sbx, dy = y - g.sby, dist = sqrtf(dx * dx + dy * dy);
    if (dist > r) {   /* passou da borda: a base acompanha o dedo */
        float over = dist - r;
        g.sbx += dx / dist * over;
        g.sby += dy / dist * over;
        dx = x - g.sbx;
        dy = y - g.sby;
        dist = r;
    }
    g.skx = g.sbx + dx;
    g.sky = g.sby + dy;
    float mag = dist / r;
    if (mag < STICK_DEAD || dist == 0.0f) {
        g.lx = g.ly = 0;
        return;
    }
    float out = fminf(1.0f, (mag - STICK_DEAD) / (1.0f - STICK_DEAD));
    g.lx = dx / dist * out;
    g.ly = -dy / dist * out;   /* XInput: Y para cima positivo */
}

static void stick_start(int s, float x, float y)
{
    float r = size_of(RE5_TUI_STICK) * 0.5f;
    g.stick_slot = s;
    g.f[s].role = R_STICK;
    g.sbx = fmaxf(r * 0.6f, x);
    g.sby = fminf(1.0f - r * 0.6f, fmaxf(r, y));
    g.skx = x;
    g.sky = y;
    stick_update(x, y);
}

static void look_start(int s, float x, float y, uint32_t ms)
{
    g.look_slot = s;
    g.f[s].look = 1;
    g.look_ax = g.look_ay = 0;
    (void)x; (void)y; (void)ms;
}

static int any_role(int role)
{
    for (int i = 0; i < MAX_F; i++)
        if (g.f[i].used && (g.f[i].role == role)) return 1;
    return 0;
}

static void pending_start(int s, float x, float y, int left)
{
    if (any_role(R_PENDING) || any_role(R_DRAG)) return;
    g.f[s].role = R_PENDING;
    g.f[s].x0 = x;
    g.f[s].y0 = y;
    g.f[s].left = left;
}

static void press(int s, int ctl, float x, float y, uint32_t ms)
{
    finger_t *fg = &g.f[s];
    switch (k_def[ctl].act) {
    case ACT_RUN: latch_set(ctl, !g.c[ctl].latched); return;
    case ACT_AIM: latch_set(ctl, !g.c[ctl].latched); return;
    case ACT_KNIFE: latch_set(ctl, !g.c[ctl].latched); return;
    case ACT_RELOAD:
        if (!g.reload_on) {
            g.c[RE5_TUI_RUN].latched = 0;   /* o A do correr seguraria o A do recarregar */
            g.reload_aim = !g.c[RE5_TUI_AIM].latched;
            g.reload_on = 1;
            g.reload_ms = ms;
        }
        return;
    case ACT_FIRE:
        fg->role = R_CTL;
        fg->ctl = ctl;
        g.c[ctl].finger = s;
        if (!g.c[RE5_TUI_AIM].latched && !g.c[RE5_TUI_KNIFE].latched) {   /* tiro rápido */
            g.c[RE5_TUI_RUN].latched = 0;
            g.fire_on = 1;
            g.fire_ms = ms;
        }
        if (g.look_slot < 0) look_start(s, x, y, ms);   /* o mesmo dedo arrastado também mexe a mira */
        return;
    case ACT_INV:
        fg->role = R_CTL;
        fg->ctl = ctl;
        g.c[ctl].finger = s;
        g.inv_mode = !g.inv_mode;
        if (g.inv_mode) release_gameplay_latches();
        return;
    case ACT_DPAD:
        fg->role = R_CTL;
        fg->ctl = ctl;
        g.c[ctl].finger = s;
        g.c[ctl].dpad = dpad_dir(x, y);
        return;
    default:
        fg->role = R_CTL;
        fg->ctl = ctl;
        g.c[ctl].finger = s;
        if (ctl == RE5_TUI_PARTNER || ctl == RE5_TUI_MENU_BACK || ctl == RE5_TUI_PAUSE) g.inv_mode = 0;   /* B/Start fecham o inventário */
    }
}

static void release_all(void)
{
    for (int i = 0; i < RE5_TUI_COUNT; i++) {
        g.c[i].finger = -1;
        g.c[i].dpad = 0;
    }
    release_gameplay_latches();
    g.reload_on = 0;
    for (int i = 0; i < MAX_F; i++) {
        if (g.f[i].used && g.f[i].role == R_DRAG) pointer(RE5_TOUCH_PTR_UP, g.f[i].x, g.f[i].y);
        g.f[i].used = 0;
    }
    g.stick_slot = g.look_slot = -1;
    g.lx = g.ly = g.rx = g.ry = g.look_ax = g.look_ay = 0;
    stick_visual_reset();
}

static void f_down(int64_t id, float x, float y, uint32_t ms)
{
    int s = slot_of(id);
    if (s >= 0) slot_free(s);   /* id repetido sem UP: recomeça */
    s = slot_new(id);
    if (s < 0) return;
    g.f[s].x = g.f[s].x0 = x;
    g.f[s].y = g.f[s].y0 = y;
    re5_input_note(RE5_INPUT_TOUCH);
    g.hidden = 0;   /* voltou para o toque depois do controle físico */
    if (!g.enabled) {
        pending_start(s, x, y, 0);
        return;
    }
    int c = hit(x, y);
    if (c >= 0) {
        vibrate();
        press(s, c, x, y, ms);
        return;
    }
    if (direct_touch()) {
        pending_start(s, x, y, x < g.aspect * 0.45f);
        return;
    }
    if (x < g.aspect * 0.45f) {
        if (g.stick_slot < 0) stick_start(s, x, y);
    } else if (g.gameplay && g.look_slot < 0) {
        look_start(s, x, y, ms);
        g.f[s].role = R_LOOK;
    }
}

static void f_move(int s, float x, float y)
{
    finger_t *fg = &g.f[s];
    fg->x = x;
    fg->y = y;
    if (g.stick_slot == s) stick_update(x, y);
    if (g.look_slot == s) {
        g.look_ax += x - fg->x0;
        g.look_ay += y - fg->y0;
        fg->x0 = x;
        fg->y0 = y;
    }
    if (fg->role == R_CTL && fg->ctl == RE5_TUI_DPAD) g.c[RE5_TUI_DPAD].dpad = dpad_dir(x, y);
    if (fg->role == R_PENDING) {
        float dx = x - fg->x0, dy = y - fg->y0, lim = dp(14);
        if (dx * dx + dy * dy > lim * lim) {
            if (fg->left) {
                stick_start(s, fg->x0, fg->y0);
                stick_update(x, y);
            } else {
                fg->role = R_DRAG;
                pointer(RE5_TOUCH_PTR_DOWN, fg->x0, fg->y0);
                pointer(RE5_TOUCH_PTR_MOVE, x, y);
            }
        }
    } else if (fg->role == R_DRAG) {
        pointer(RE5_TOUCH_PTR_MOVE, x, y);
    }
}

static void f_up(int s, float x, float y)
{
    finger_t *fg = &g.f[s];
    if (fg->role == R_PENDING) {   /* toque parado: clique onde tocou */
        vibrate();
        pointer(RE5_TOUCH_PTR_DOWN, fg->x0, fg->y0);
        pointer(RE5_TOUCH_PTR_UP, fg->x0, fg->y0);
    } else if (fg->role == R_DRAG) {
        pointer(RE5_TOUCH_PTR_UP, x, y);
    } else if (fg->role == R_CTL) {
        int c = fg->ctl;
        g.c[c].finger = -1;
        if (c == RE5_TUI_DPAD) g.c[c].dpad = 0;
        if (c == RE5_TUI_FIRE) g.fire_on = 0;
    }
    if (g.stick_slot == s) {
        g.lx = g.ly = 0;
        stick_visual_reset();
    }
    slot_free(s);
}

void re5_tui_finger(int action, int64_t id, float nx, float ny, uint32_t ms)
{
    lock();
    float x = nx * g.aspect, y = ny;
    int s = slot_of(id);
    switch (action) {
    case RE5_TUI_DOWN: f_down(id, x, y, ms); break;
    case RE5_TUI_MOVE:
        if (s >= 0) f_move(s, x, y);
        break;
    case RE5_TUI_UP:
        if (s >= 0) f_up(s, x, y);
        break;
    default: release_all(); break;
    }
    flush(ms);
    unlock();
}

/* Troca menu <-> jogo: solta o que só existe num dos lados e desliga os interruptores. */
void re5_tui_set_gameplay(int gameplay, uint32_t ms)
{
    lock();
    gameplay = gameplay != 0;
    if (gameplay != g.gameplay) {
        g.gameplay = gameplay;
        for (int i = 0; i < RE5_TUI_COUNT; i++)
            if (k_def[i].show != SHOW_ALWAYS && g.c[i].finger >= 0) {
                g.f[g.c[i].finger].role = R_NONE;
                g.c[i].finger = -1;
            }
        release_gameplay_latches();
        g.reload_on = 0;
        g.inv_mode = 0;
        if (g.look_slot >= 0) g.f[g.look_slot].look = 0;
        g.look_slot = -1;
        g.rx = g.ry = 0;
        flush(ms);
    }
    unlock();
}

void re5_tui_set_source(int src)
{
    lock();
    int hide = g.hide_with_pad && (src == RE5_INPUT_PAD || src == RE5_INPUT_KBM);
    if (hide != g.hidden) {
        g.hidden = hide;
        if (hide) release_all();
    }
    unlock();
}

/* Arrasto -> analógico direito proporcional à velocidade do dedo (dp por ms). */
static float look_curve(float v)
{
    float a = fabsf(v) * g.look_sens;
    if (a < 0.01f) return 0.0f;
    /* 0,25 = logo acima da zona morta do jogo; deflexão total a ~0,45 dp/ms (sensibilidade 1). */
    float out = 0.25f + 0.75f * fminf(1.0f, a / 0.45f);
    return v < 0 ? -out : out;
}

void re5_tui_tick(uint32_t ms)
{
    lock();
    float dt = (float)(ms - g.look_ms);
    if (dt < 1.0f) dt = 1.0f;
    if (dt > 100.0f) dt = 100.0f;
    g.look_ms = ms;
    float tx = 0, ty = 0;
    if (g.look_slot >= 0) {
        float vx = g.look_ax * REF_DP / dt, vy = g.look_ay * REF_DP / dt;   /* dp por ms */
        tx = look_curve(vx);
        ty = -look_curve(vy);
        if (g.invert_y) ty = -ty;
    }
    g.look_ax = g.look_ay = 0;
    float k = 1.0f - powf(0.3f, dt / 16.0f);   /* o mesmo alisamento de 0,7 por 16 ms do app Java */
    g.rx += (tx - g.rx) * k;
    g.ry += (ty - g.ry) * k;
    if (fabsf(g.rx) < 0.01f) g.rx = 0;
    if (fabsf(g.ry) < 0.01f) g.ry = 0;
    flush(ms);
    unlock();
}

void re5_tui_info_get(int i, re5_tui_info *o)
{
    lock();
    float cx, cy;
    center_of(i, &cx, &cy);
    o->visible = visible(i);
    o->x = cx / g.aspect;
    o->y = cy;
    o->size = size_of(i);
    o->down = g.c[i].finger >= 0;
    o->latched = g.c[i].latched;
    unlock();
}

int re5_tui_inventory_mode(void) { return g.inv_mode; }

/* ---------------------------------------------------------------- geometria de desenho */

static re5_lan_vtx *g_out;
static uint32_t g_nv, g_maxv;
static float g_pw, g_ph;   /* back buffer em pixels */

static void vtx(float x, float y, uint32_t color)
{
    if (!g_out) {
        g_nv++;
        return;
    }
    if (g_nv >= g_maxv) return;
    g_out[g_nv++] = (re5_lan_vtx){x - 0.5f, y - 0.5f, 0.0f, 1.0f, color};
}

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c)
{
    vtx(x0, y0, c);
    vtx(x1, y1, c);
    vtx(x2, y2, c);
}

static void quad(float x0, float y0, float x1, float y1, uint32_t c)
{
    tri(x0, y0, x1, y0, x0, y1, c);
    tri(x1, y0, x1, y1, x0, y1, c);
}

static uint32_t with_alpha(uint32_t rgb, float a)
{
    return ((uint32_t)(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f) << 24) | (rgb & 0xFFFFFFu);
}

#define SEG 28

/* Disco com borda macia: 1 px de alfa decrescente para fora (a tela é maior que o back buffer). */
static void disc(float cx, float cy, float r, uint32_t c)
{
    uint32_t c0a = c & 0x00FFFFFFu;
    float ro = r + 1.0f;
    for (int i = 0; i < SEG; i++) {
        float a0 = 2 * PI_F * i / SEG, a1 = 2 * PI_F * (i + 1) / SEG;
        float x0 = cosf(a0), y0 = sinf(a0), x1 = cosf(a1), y1 = sinf(a1);
        tri(cx, cy, cx + x0 * r, cy + y0 * r, cx + x1 * r, cy + y1 * r, c);
        vtx(cx + x0 * r, cy + y0 * r, c);
        vtx(cx + x0 * ro, cy + y0 * ro, c0a);
        vtx(cx + x1 * r, cy + y1 * r, c);
        vtx(cx + x1 * r, cy + y1 * r, c);
        vtx(cx + x0 * ro, cy + y0 * ro, c0a);
        vtx(cx + x1 * ro, cy + y1 * ro, c0a);
    }
}

/* Anel de espessura th (pixels) centrado em r. */
static void ring(float cx, float cy, float r, float th, uint32_t c)
{
    float ri = r - th * 0.5f, ro = r + th * 0.5f;
    for (int i = 0; i < SEG; i++) {
        float a0 = 2 * PI_F * i / SEG, a1 = 2 * PI_F * (i + 1) / SEG;
        float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
        tri(cx + c0 * ri, cy + s0 * ri, cx + c0 * ro, cy + s0 * ro, cx + c1 * ri, cy + s1 * ri, c);
        tri(cx + c1 * ri, cy + s1 * ri, cx + c0 * ro, cy + s0 * ro, cx + c1 * ro, cy + s1 * ro, c);
    }
}

static int next_glyph(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned cp = p[0];
    *s += 1;
    if (cp >= 0x20 && cp < 0x7F) return (int)cp - 0x20;
    if (cp >= 0xA0 && cp <= 0xFF) return (int)cp - 0xA0 + 95;
    return '?' - 0x20;
}

/* Texto (Latin-1) centrado em (cx, cy), cabendo em maxw pixels: runs de pixels acesos da
 * fonte bitmap do menu LAN, um retângulo por trecho de linha. */
static void text_centered(float cx, float cy, float maxw, const char *s, uint32_t c)
{
    int n = (int)strlen(s);
    if (n == 0) return;
    float sc = maxw / (float)(n * LAN_FONT_W);
    float maxh = maxw * 0.55f;
    if (sc * LAN_FONT_H > maxh) sc = maxh / LAN_FONT_H;
    float x = cx - n * LAN_FONT_W * sc * 0.5f, y0 = cy - LAN_FONT_H * sc * 0.5f;
    for (const char *p = s; *p; x += LAN_FONT_W * sc) {
        int gl = next_glyph(&p);
        for (int row = 0; row < LAN_FONT_H; row++) {
            uint8_t bits = lan_font[gl][row];
            for (int col = 0; col < LAN_FONT_W;) {
                if (!(bits & (0x80 >> col))) {
                    col++;
                    continue;
                }
                int c1 = col;
                while (c1 < LAN_FONT_W && (bits & (0x80 >> c1))) c1++;
                quad(x + col * sc, y0 + row * sc, x + c1 * sc, y0 + (row + 1) * sc, c);
                col = c1;
            }
        }
    }
}

static void draw_ctl(int i, float m, float u)   /* u = pixels por altura de tela */
{
    float cx, cy;
    center_of(i, &cx, &cy);
    cx = cx / g.aspect * g_pw;
    cy *= g_ph;
    float r = size_of(i) * 0.5f * u;
    int active = g.c[i].finger >= 0 || g.c[i].latched || (i == RE5_TUI_INVENTORY && g.inv_mode) ||
                 (i == RE5_TUI_FIRE && g.fire_on) || (i == RE5_TUI_RELOAD && g.reload_on);
    float mod = m * (g.gameplay ? 1.0f : 0.85f);
    disc(cx, cy, r * 0.96f, with_alpha(active ? 0xB91C1C : 0x0B0F19, (active ? 0.70f : 0.28f) * mod));
    ring(cx, cy, r - dp(2) * u, dp(2.2f) * u, with_alpha(0xFFFFFF, 0.9f * mod));
    if (i == RE5_TUI_DPAD) {
        float d = r * 0.55f, s = r * 0.26f;
        uint32_t col = with_alpha(0xFFFFFF, 0.8f * mod), on = with_alpha(0xF87171, 0.95f);
        uint32_t b = g.c[i].dpad;
        /* quatro setas (triângulos) */
        tri(cx, cy - d - s, cx - s, cy - d + s, cx + s, cy - d + s, b & RE5_TOUCH_DPAD_UP ? on : col);
        tri(cx, cy + d + s, cx + s, cy + d - s, cx - s, cy + d - s, b & RE5_TOUCH_DPAD_DOWN ? on : col);
        tri(cx - d - s, cy, cx - d + s, cy + s, cx - d + s, cy - s, b & RE5_TOUCH_DPAD_LEFT ? on : col);
        tri(cx + d + s, cy, cx + d - s, cy - s, cx + d - s, cy + s, b & RE5_TOUCH_DPAD_RIGHT ? on : col);
    } else if (i == RE5_TUI_PAUSE) {
        float w = r * 0.16f, h = r * 0.5f;
        uint32_t col = with_alpha(0xFFFFFF, 0.95f * mod);
        quad(cx - w * 2.2f, cy - h, cx - w * 0.6f, cy + h, col);
        quad(cx + w * 0.6f, cy - h, cx + w * 2.2f, cy + h, col);
    } else if (k_def[i].label[0]) {
        text_centered(cx, cy, r * 1.5f, k_def[i].label, with_alpha(0xFFFFFF, fminf(1.0f, mod + 0.15f)));
    }
    if (g.c[i].latched) ring(cx, cy, r + dp(3) * u, dp(3) * u, with_alpha(0xF87171, 0.95f));
}

static void draw_stick(float m, float u)
{
    float r = size_of(RE5_TUI_STICK) * 0.5f * u, kr = r * 0.42f;
    float bx = g.sbx / g.aspect * g_pw, by = g.sby * g_ph, kx = g.skx / g.aspect * g_pw, ky = g.sky * g_ph;
    int on = g.stick_slot >= 0;
    disc(bx, by, r, with_alpha(0x0B0F19, 0.22f * m));
    ring(bx, by, r - dp(1) * u, dp(1.6f) * u, with_alpha(0xFFFFFF, 0.35f * m));
    disc(kx, ky, kr, with_alpha(on ? 0xB91C1C : 0x1E293B, (on ? 0.85f : 0.45f) * m));
    ring(kx, ky, kr, dp(2) * u, with_alpha(0xFFFFFF, 0.9f * m));
}

uint32_t re5_tui_build(float w, float h, re5_lan_vtx *out, uint32_t max)
{
    lock();
    g_out = out;
    g_nv = 0;
    g_maxv = max;
    g_pw = w;
    g_ph = h;
    if (g.enabled && !g.hidden) {
        float u = h;   /* pixels por altura de tela */
        if (g.gameplay || g.menu_buttons || g.inv_mode) draw_stick(g.opacity * (g.gameplay ? 1.0f : 0.6f), u);
        for (int i = 0; i < RE5_TUI_COUNT; i++)
            if (i != RE5_TUI_STICK && visible(i)) draw_ctl(i, g.opacity, u);
    }
    g_out = NULL;
    unlock();
    return g_nv - g_nv % 3;   /* sem out só conta; com out nunca passa de max */
}

/* ---------------------------------------------------------------- SDL */

int re5_touch_ui_enabled(void)
{
    static int v = -1;
    if (v < 0) {
        const char *n = getenv("RE5_TOUCH_NATIVE");
#if defined(__ANDROID__)
        const char *j = getenv("RE5_TOUCH_JAVA"), *no = getenv("RE5_NO_TOUCH");
        v = !((n && n[0] == '0') || (j && j[0] == '1') || (no && no[0] == '1'));
#else
        v = n && n[0] == '1';
#endif
        if (v) {
            const char *p = getenv("RE5_TOUCH_CFG");
            char path[1100];
            re5_tui_reset();
            if (!p || !*p) {
                const char *root = re5_vfs_game_root();
                snprintf(path, sizeof path, "%s/touch_layout.cfg", root ? root : ".");
                p = path;
            }
            if (!re5_tui_load(p)) RE5_INFO("touch_ui", "sem %s: layout e opções padrão", p);
            RE5_INFO("touch_ui", "toque nativo ligado (sem View por cima do jogo)");
        }
    }
    return v;
}

int re5_touch_ui_event(const SDL_Event *e)
{
    if (e->type != SDL_FINGERDOWN && e->type != SDL_FINGERUP && e->type != SDL_FINGERMOTION) return 0;
    if (!re5_touch_ui_enabled()) return 0;
    int action = e->type == SDL_FINGERDOWN ? RE5_TUI_DOWN : e->type == SDL_FINGERUP ? RE5_TUI_UP : RE5_TUI_MOVE;
    re5_tui_finger(action, (int64_t)e->tfinger.fingerId, e->tfinger.x, e->tfinger.y, SDL_GetTicks());
    return 1;
}
