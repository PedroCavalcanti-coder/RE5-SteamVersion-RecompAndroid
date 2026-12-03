/*
 * xinput1_3.c - XInput 1.3 sobre SDL_GameController (Fase 4, etapa 4.4).
 *
 * Os quatro "usuários" do XInput são os controles que o SDL reconhece como
 * gamepad, na ordem em que aparecem. Um índice vazio procura controle novo no
 * máximo uma vez por segundo (o jogo sonda os quatro a cada quadro). Sem
 * janela (RE5_HEADLESS) o SDL não é iniciado e não há controle: o mesmo que um
 * PC sem nenhum ligado.
 *
 * O controle de toque do Android (re5/touch.h) é somado ao usuário 0: com ele
 * ligado, o usuário 0 existe mesmo sem controle físico.
 *
 * XInputGetState/SetState/GetCapabilities: stdcall, devolvem códigos do Win32
 * (ERROR_SUCCESS, ERROR_DEVICE_NOT_CONNECTED, ERROR_BAD_ARGUMENTS).
 */
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "re5/runtime.h"
#include "re5/touch.h"
#include "re5/xinput.h"

#define XI_ERROR_SUCCESS              0u
#define XI_ERROR_BAD_ARGUMENTS        160u
#define XI_ERROR_DEVICE_NOT_CONNECTED 1167u
#define XI_USERS 4

typedef struct {
    SDL_GameController *gc;
    SDL_Joystick       *js;
    SDL_JoystickID      id;
    uint32_t            packet;
    uint8_t             last[12];   /* último estado do controle físico */
    uint8_t             sent[12];   /* último estado entregue ao jogo (físico + toque) */
} pad;

static pad g_pads[XI_USERS];
static int g_ready;     /* 1 = SDL iniciado; -1 = sem SDL (sem janela ou falhou) */
static uint32_t g_last_scan;

static int sdl_ready(void)
{
    if (g_ready) return g_ready > 0;
    g_ready = -1;
    if (getenv("RE5_HEADLESS")) return 0;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   /* como o XInput: lê sem foco */
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");          /* não trata acelerômetro do celular como joystick */
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        RE5_WARN("xinput", "SDL_InitSubSystem falhou (%s): nenhum controle", SDL_GetError());
        return 0;
    }
    g_ready = 1;
    return 1;
}

static int slot_of(SDL_JoystickID id)
{
    for (int i = 0; i < XI_USERS; i++)
        if ((g_pads[i].gc || g_pads[i].js) && g_pads[i].id == id) return i;
    return -1;
}

static int is_gamepad_candidate(int j)
{
    const char *name = SDL_JoystickNameForIndex(j);
    if (!name) return 0;
    if (strstr(name, "Accelerometer") || strstr(name, "accelerometer") ||
        strstr(name, "Sensor") || strstr(name, "sensor")) {
        return 0;
    }
    if (SDL_IsGameController(j)) return 1;

    /* Para joysticks genéricos: exige botões e eixos suficientes para um gamepad */
    SDL_Joystick *js = SDL_JoystickOpen(j);
    if (!js) return 0;
    int nbuttons = SDL_JoystickNumButtons(js);
    int naxes = SDL_JoystickNumAxes(js);
    SDL_JoystickClose(js);

    if (nbuttons >= 4 && naxes >= 2) return 1;
    return 0;
}

static void scan(void)
{
    uint32_t now = SDL_GetTicks();
    if (g_last_scan && now - g_last_scan < 1000u) return;
    g_last_scan = now;
    for (int i = 0; i < XI_USERS; i++) {
        if (g_pads[i].gc && !SDL_GameControllerGetAttached(g_pads[i].gc)) {
            RE5_INFO("xinput", "controle %d desligado", i);
            SDL_GameControllerClose(g_pads[i].gc);
            memset(&g_pads[i], 0, sizeof g_pads[i]);
        } else if (g_pads[i].js && !SDL_JoystickGetAttached(g_pads[i].js)) {
            RE5_INFO("xinput", "joystick %d desligado", i);
            SDL_JoystickClose(g_pads[i].js);
            memset(&g_pads[i], 0, sizeof g_pads[i]);
        }
    }
    for (int j = 0; j < SDL_NumJoysticks(); j++) {
        if (!is_gamepad_candidate(j)) continue;

        SDL_JoystickID jid = SDL_JoystickGetDeviceInstanceID(j);
        if (slot_of(jid) >= 0) continue;
        int i = 0;
        while (i < XI_USERS && (g_pads[i].gc || g_pads[i].js)) i++;
        if (i == XI_USERS) break;

        /* Se o controle não foi reconhecido de fábrica, adiciona mapeamento padrão Android */
        if (!SDL_IsGameController(j)) {
            char guid_str[64];
            SDL_JoystickGUID guid = SDL_JoystickGetDeviceGUID(j);
            SDL_JoystickGetGUIDString(guid, guid_str, sizeof(guid_str));
            const char *name = SDL_JoystickNameForIndex(j);
            char mapping[512];
            snprintf(mapping, sizeof(mapping),
                "%s,%s,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,platform:Android,",
                guid_str, name ? name : "Gamepad");
            SDL_GameControllerAddMapping(mapping);
        }

        SDL_GameController *gc = SDL_GameControllerOpen(j);
        if (gc) {
            g_pads[i].gc = gc;
            g_pads[i].js = SDL_GameControllerGetJoystick(gc);
            g_pads[i].id = SDL_JoystickInstanceID(g_pads[i].js);
            RE5_INFO("xinput", "controle %d (GameController): %s", i, SDL_GameControllerName(gc));
        } else {
            SDL_Joystick *js = SDL_JoystickOpen(j);
            if (js) {
                g_pads[i].gc = NULL;
                g_pads[i].js = js;
                g_pads[i].id = SDL_JoystickInstanceID(js);
                RE5_INFO("xinput", "controle %d (Joystick fallback): %s", i, SDL_JoystickName(js));
            }
        }
    }
}

/* Controle do usuário `i`, ou NULL. */
static pad *pad_of(uint32_t i)
{
    if (!sdl_ready()) return NULL;
    /* O jogo sonda os quatro usuários a cada quadro, com o lock do HLE na mão (a thread de render
     * espera por ele), e cada SDL_GameControllerUpdate varre os dispositivos de entrada. Uma vez
     * a cada 4 ms basta: no mesmo quadro as quatro sondas leem o mesmo estado, e 4 ms de atraso
     * é menos que um quadro (RE5_PROFILE, 2026-11-04: XInputGetState 1,8% da thread principal). */
    static uint32_t last_update;
    static int updated;
    uint32_t now = SDL_GetTicks();
    if (!updated || now - last_update >= 4u) {
        SDL_GameControllerUpdate();
        last_update = now;
        updated = 1;
    }
    if ((!g_pads[i].gc && !g_pads[i].js) ||
        (g_pads[i].gc && !SDL_GameControllerGetAttached(g_pads[i].gc)) ||
        (g_pads[i].js && !SDL_JoystickGetAttached(g_pads[i].js))) {
        scan();
    }
    if (g_pads[i].gc && SDL_GameControllerGetAttached(g_pads[i].gc)) return &g_pads[i];
    if (g_pads[i].js && SDL_JoystickGetAttached(g_pads[i].js)) return &g_pads[i];
    return NULL;
}

static void wr16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static int16_t flip(int16_t v) { return v == INT16_MIN ? INT16_MAX : (int16_t)-v; }

/* Zona morta e limiar dos gatilhos da documentação do XInput (XINPUT_GAMEPAD_*_DEADZONE,
 * XINPUT_GAMEPAD_TRIGGER_THRESHOLD). O XInput real devolve o valor cru; aqui o corte é
 * aplicado na ponte para filtrar o drift dos controles genéricos (Android). */
#define XI_LEFT_THUMB_DEADZONE  7849
#define XI_RIGHT_THUMB_DEADZONE 8689
#define XI_TRIGGER_THRESHOLD    30

/* Troca entre o toque e o controle físico no usuário 0 (re5/touch.h). Com o toque
 * ligado o usuário 0 já existe; se o controle físico simplesmente "entrasse" nele,
 * o jogo não veria conexão nenhuma e não avisaria. Então, quando o físico chega ou
 * sai, o usuário 0 fica desligado por XI_SWAP_GAP_MS: o jogo vê o controle sair e
 * entrar, como ao ligar um controle no PC. */
#define XI_SWAP_GAP_MS 500u

static int g_phys0 = -1;        /* controle físico no usuário 0 na última leitura (-1: nenhuma) */
static uint32_t g_gap_until;

int re5_xinput_slot0_gap(int phys, int touch, uint32_t now)
{
    if (g_phys0 >= 0 && phys != g_phys0 && touch) {
        g_gap_until = now + XI_SWAP_GAP_MS;
        RE5_INFO("xinput", "controle físico %s: usuário 0 desligado por %u ms (o jogo vê a troca)",
                 phys ? "conectado" : "desconectado", XI_SWAP_GAP_MS);
    }
    if (phys && g_phys0 != 1) re5_input_note(RE5_INPUT_PAD);
    else if (!phys && g_phys0 == 1 && touch) re5_input_note(RE5_INPUT_TOUCH);   /* tirou o controle: volta o toque */
    g_phys0 = phys;
    return (int32_t)(g_gap_until - now) > 0;
}

static int16_t apply_deadzone(int16_t val, int16_t deadzone)
{
    if (val > -deadzone && val < deadzone) return 0;
    return val;
}

void re5_xinput_gamepad(const int16_t axis[6], uint32_t buttons, uint8_t out[12])
{
    /* XINPUT_GAMEPAD_*: o SDL usa a mesma disposição do controle do Xbox. */
    static const struct { int sdl; uint16_t xi; } k_buttons[] = {
        {SDL_CONTROLLER_BUTTON_DPAD_UP, 0x0001}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0x0002},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0x0004}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0x0008},
        {SDL_CONTROLLER_BUTTON_START, 0x0010}, {SDL_CONTROLLER_BUTTON_BACK, 0x0020},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x0040}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x0080},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x0100}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x0200},
        {SDL_CONTROLLER_BUTTON_A, 0x1000}, {SDL_CONTROLLER_BUTTON_B, 0x2000},
        {SDL_CONTROLLER_BUTTON_X, 0x4000}, {SDL_CONTROLLER_BUTTON_Y, 0x8000},
    };
    uint16_t b = 0;
    for (size_t i = 0; i < sizeof k_buttons / sizeof k_buttons[0]; i++)
        if (buttons & (1u << k_buttons[i].sdl)) b |= k_buttons[i].xi;
    wr16le(out, b);
    for (int t = 0; t < 2; t++) {   /* gatilhos: 0..32767 -> 0..255 */
        int32_t v = axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT + t];
        uint8_t tv = (uint8_t)(v <= 0 ? 0 : v * 255 / 32767);
        out[2 + t] = tv < XI_TRIGGER_THRESHOLD ? 0 : tv;
    }
    int16_t lx = apply_deadzone(axis[SDL_CONTROLLER_AXIS_LEFTX], XI_LEFT_THUMB_DEADZONE);
    int16_t ly = apply_deadzone(flip(axis[SDL_CONTROLLER_AXIS_LEFTY]), XI_LEFT_THUMB_DEADZONE);
    int16_t rx = apply_deadzone(axis[SDL_CONTROLLER_AXIS_RIGHTX], XI_RIGHT_THUMB_DEADZONE);
    int16_t ry = apply_deadzone(flip(axis[SDL_CONTROLLER_AXIS_RIGHTY]), XI_RIGHT_THUMB_DEADZONE);

    wr16le(out + 4, (uint16_t)lx);
    wr16le(out + 6, (uint16_t)ly);
    wr16le(out + 8, (uint16_t)rx);
    wr16le(out + 10, (uint16_t)ry);
}

static void x_GetState(CPU *c)
{
    uint32_t user = re5_arg(c, 0), out = re5_arg(c, 1);
    if (user >= XI_USERS || !out) {
        c->eax = XI_ERROR_BAD_ARGUMENTS;
        return;
    }
    int16_t tasX = 0, tasY = 0;
    if (re5_det_get_tas_input(user, &tasX, &tasY)) {
        pad *p = &g_pads[user];
        p->packet++;
        wr32(out, p->packet);
        uint8_t *g = re5_g2h(out + 4);
        memset(g, 0, 12);
        wr16le(g + 4, (uint16_t)tasX);
        wr16le(g + 6, (uint16_t)tasY);
        c->eax = XI_ERROR_SUCCESS;
        return;
    }
    pad *p = pad_of(user);
    uint8_t touch[12];
    int has_touch = user == 0 && re5_touch_pad(touch);   /* controle de toque: usuário 0 (re5/touch.h) */
    if (user == 0 && re5_xinput_slot0_gap(p != NULL, has_touch, SDL_GetTicks())) {
        c->eax = XI_ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    if (!p && !has_touch) {
        c->eax = XI_ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    uint8_t g[12] = {0};
    if (p) {
        int16_t axis[6] = {0};
        uint32_t buttons = 0;
        if (p->gc) {
            for (int a = 0; a < 6; a++) axis[a] = SDL_GameControllerGetAxis(p->gc, (SDL_GameControllerAxis)a);
            for (int k = 0; k < SDL_CONTROLLER_BUTTON_MAX && k < 32; k++)
                if (SDL_GameControllerGetButton(p->gc, (SDL_GameControllerButton)k)) buttons |= 1u << k;
        } else if (p->js) {
            int naxes = SDL_JoystickNumAxes(p->js);
            for (int a = 0; a < 6 && a < naxes; a++) axis[a] = SDL_JoystickGetAxis(p->js, a);
            int nbuttons = SDL_JoystickNumButtons(p->js);
            for (int b = 0; b < nbuttons && b < 32; b++) {
                if (SDL_JoystickGetButton(p->js, b)) buttons |= (1u << b);
            }
            if (SDL_JoystickNumHats(p->js) > 0) {
                Uint8 hat = SDL_JoystickGetHat(p->js, 0);
                if (hat & SDL_HAT_UP)    buttons |= (1u << SDL_CONTROLLER_BUTTON_DPAD_UP);
                if (hat & SDL_HAT_DOWN)  buttons |= (1u << SDL_CONTROLLER_BUTTON_DPAD_DOWN);
                if (hat & SDL_HAT_LEFT)  buttons |= (1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT);
                if (hat & SDL_HAT_RIGHT) buttons |= (1u << SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
            }
        }
        re5_xinput_gamepad(axis, buttons, g);
        static const uint8_t k_rest[12];
        if (memcmp(g, p->last, sizeof g) != 0 && memcmp(g, k_rest, sizeof g) != 0)
            re5_input_note(RE5_INPUT_PAD);   /* mexeu no controle físico: o app esconde os botões da tela */
        memcpy(p->last, g, sizeof g);
    }
    if (has_touch) re5_touch_merge(g, touch);
    pad *st = &g_pads[user];   /* dwPacketNumber muda quando o estado (somado) muda */
    if (memcmp(g, st->sent, sizeof g) != 0) {
        memcpy(st->sent, g, sizeof g);
        st->packet++;
    }
    wr32(out, st->packet);
    memcpy(re5_g2h(out + 4), g, sizeof g);
    c->eax = XI_ERROR_SUCCESS;
}

/* ---- vibração (launcher > Configurações > Controles > Vibração) ----
 * RE5_RUMBLE=0 desliga; RE5_RUMBLE_POWER=<1..100> é a potência máxima (% do que o jogo pede);
 * RE5_RUMBLE_PHONE=1 faz o celular vibrar no lugar do controle quando só há o controle de toque. */
static int g_rb_on = -1, g_rb_power = 100, g_rb_phone;

static void rumble_cfg(void)
{
    if (g_rb_on >= 0) return;
    const char *e = getenv("RE5_RUMBLE");
    g_rb_on = !(e && *e == '0');
    e = getenv("RE5_RUMBLE_POWER");
    if (e && *e) { g_rb_power = atoi(e); if (g_rb_power < 0) g_rb_power = 0; if (g_rb_power > 100) g_rb_power = 100; }
    e = getenv("RE5_RUMBLE_PHONE");
    g_rb_phone = e && *e && *e != '0';
}

static uint16_t rumble_scale(uint32_t v)
{
    return g_rb_on ? (uint16_t)(v * (uint32_t)g_rb_power / 100u) : 0;
}

#if defined(__ANDROID__)
#include <jni.h>
/* GameActivity.vibratePhone(amplitude 0..255, ms): 0 cancela. */
static void phone_vibrate(int amp, int ms)
{
    static jmethodID mid;
    static int tried;
    JNIEnv *env = SDL_AndroidGetJNIEnv();
    jobject act = env ? SDL_AndroidGetActivity() : NULL;
    if (!act) return;
    if (!tried) {
        tried = 1;
        jclass k = (*env)->GetObjectClass(env, act);
        mid = k ? (*env)->GetMethodID(env, k, "vibratePhone", "(II)V") : NULL;
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        if (k) (*env)->DeleteLocalRef(env, k);
    }
    if (mid) {
        (*env)->CallVoidMethod(env, act, mid, (jint)amp, (jint)ms);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, act);
}

/* O jogo renova o pedido a cada quadro: só fala com o Java quando muda ou a cada 200 ms. */
static void phone_rumble(uint16_t lo, uint16_t hi)
{
    static int last_amp;
    static uint32_t last_ms;
    uint32_t big = lo > hi ? lo : hi;
    int amp = (int)(big * 255u / 65535u);
    uint32_t now = SDL_GetTicks();
    if (amp == last_amp && (amp == 0 || now - last_ms < 200u)) return;
    last_amp = amp;
    last_ms = now;
    phone_vibrate(amp, amp ? 250 : 0);
}
#else
static void phone_rumble(uint16_t lo, uint16_t hi) { (void)lo; (void)hi; }
#endif

static void x_SetState(CPU *c)
{
    uint32_t user = re5_arg(c, 0), vib = re5_arg(c, 1);
    if (user >= XI_USERS || !vib) {
        c->eax = XI_ERROR_BAD_ARGUMENTS;
        return;
    }
    pad *p = pad_of(user);
    uint8_t touch[12];
    rumble_cfg();
    if (!p) {   /* só o controle de toque: sem controle físico, o celular vibra se o jogador deixou ligado */
        c->eax = user == 0 && re5_touch_pad(touch) ? XI_ERROR_SUCCESS : XI_ERROR_DEVICE_NOT_CONNECTED;
        if (c->eax == XI_ERROR_SUCCESS && g_rb_on && g_rb_phone)
            phone_rumble(rumble_scale(rd16(vib)), rumble_scale(rd16(vib + 2)));
        return;
    }
    /* XINPUT_VIBRATION: wLeftMotorSpeed, wRightMotorSpeed. O XInput mantém até
     * mudar; o SDL pede duração: o jogo renova a vibração enquanto ela dura. */
    if (p->gc) {
        SDL_GameControllerRumble(p->gc, rumble_scale(rd16(vib)), rumble_scale(rd16(vib + 2)), 5000);
    } else if (p->js) {
        SDL_JoystickRumble(p->js, rumble_scale(rd16(vib)), rumble_scale(rd16(vib + 2)), 5000);
    }
    c->eax = XI_ERROR_SUCCESS;
}

static void x_GetCapabilities(CPU *c)
{
    uint32_t user = re5_arg(c, 0), out = re5_arg(c, 2);
    if (user >= XI_USERS || !out) {
        c->eax = XI_ERROR_BAD_ARGUMENTS;
        return;
    }
    uint8_t touch[12];
    int in_gap = user == 0 && (int32_t)(g_gap_until - SDL_GetTicks()) > 0;
    if (in_gap || (!re5_det_is_enabled() && !pad_of(user) && !(user == 0 && re5_touch_pad(touch)))) {
        c->eax = XI_ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    /* XINPUT_CAPABILITIES: Type, SubType, Flags, Gamepad (o que existe), Vibration. */
    memset(re5_g2h(out), 0, 20);
    wr8(out, 1);          /* XINPUT_DEVTYPE_GAMEPAD */
    wr8(out + 1, 1);      /* XINPUT_DEVSUBTYPE_GAMEPAD */
    wr16(out + 4, 0xF3FF);
    wr8(out + 6, 0xFF);
    wr8(out + 7, 0xFF);
    for (uint32_t i = 0; i < 4; i++) wr16(out + 8 + 2 * i, 0xFFC0);
    wr16(out + 16, 0xFFFF);
    wr16(out + 18, 0xFFFF);
    c->eax = XI_ERROR_SUCCESS;
}

static const re5_import_def k_defs[] = {
    {"XInputGetCapabilities", x_GetCapabilities, 12, 0},
    {"XInputGetState",        x_GetState,         8, 0},
    {"XInputSetState",        x_SetState,         8, 0},
    {0},
};

const re5_import_module re5_mod_xinput1_3 = {"xinput1_3.dll", k_defs};
