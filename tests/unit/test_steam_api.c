/*
 * Steamworks offline: funções planas (cdecl), métodos de interface por vtable
 * (thiscall, this em ecx), CSteamID devolvido por ponteiro oculto, callbacks
 * entregues em SteamAPI_RunCallbacks pelo slot que o MSVC usa para Run(void*),
 * estatísticas e a "nuvem" do ISteamRemoteStorage em disco, conquistas gravadas em
 * SteamCloud/21690/conquistas.txt e a lista de nomes lida da tabela do jogo (0x010CA1B8).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(_WIN32)
#include <direct.h>
#endif

#include "check.h"
#include "re5/runtime.h"

const re5_func_entry re5_lifted_table[1];
const uint32_t re5_lifted_count = 0;

static re5_thread *T;
static uint32_t g_scratch, g_off;

static uint32_t gbuf(uint32_t n)
{
    uint32_t va = g_scratch + g_off;
    memset(re5_g2h(va), 0, n);
    g_off = (g_off + n + 15u) & ~15u;
    return va;
}

static uint32_t gstr(const char *s)
{
    uint32_t va = gbuf((uint32_t)strlen(s) + 1);
    memcpy(re5_g2h(va), s, strlen(s) + 1);
    return va;
}

static uint32_t flat(const char *name, int n, const uint32_t *args)
{
    uint32_t esp0 = T->cpu.esp;
    uint32_t r = re5_guest_call(T, re5_import_bind("steam_api.dll", name, 0), n, args);
    CHECK_EQ_U32(T->cpu.esp, esp0);   /* re5_guest_call restaura; cdecl não mexe */
    return r;
}

/* Método virtual: this em ecx, a vtable do objeto, o slot. */
static uint32_t vcall(uint32_t obj, uint32_t slot, int n, const uint32_t *args)
{
    T->cpu.ecx = obj;
    return re5_guest_call(T, rd32(rd32(obj) + 4 * slot), n, args);
}

static uint32_t g_run_calls, g_run_param;
static void cb_run(CPU *c)
{
    g_run_calls++;
    g_run_param = re5_arg(c, 0);
}
static void cb_run_result(CPU *c) { (void)c; CHECK(0 && "Run(void*, bool, SteamAPICall_t) não devia ser chamado"); }
static void cb_size(CPU *c) { c->eax = 24; }

int main(int argc, char **argv)
{
    CHECK(re5_runtime_init() == 0);
    CHECK(re5_process_init(0x00400000u) == 0);
    T = re5_thread_attach(1u << 20);
    g_scratch = re5_mem_alloc(0x10000u, RE5_PAGE_READWRITE, "teste");

    /* Pasta nova que faz de raiz do VFS (nuvem e conquistas). */
    CHECK(argc > 1);
#if defined(_WIN32)
    _mkdir(argv[1]);
#else
    mkdir(argv[1], 0755);
#endif
    CHECK(re5_vfs_init(argv[1], NULL) == 0);
    char ach_path[1024];
    CHECK(re5_vfs_resolve("C:\\Users\\Player\\SteamCloud\\21690\\conquistas.txt", ach_path, sizeof ach_path) == 0);
    {   /* estado salvo de uma sessão anterior: lido no primeiro acesso às estatísticas */
        char dir[1024];
        snprintf(dir, sizeof dir, "%s", ach_path);
        for (char *p = dir + 1; *p; p++) {
            if (*p != '/' && *p != '\\') continue;
            char k = *p;
            *p = 0;
#if defined(_WIN32)
            if (p[-1] != ':') _mkdir(dir);
#else
            mkdir(dir, 0755);
#endif
            *p = k;
        }
        FILE *f = fopen(ach_path, "w");
        CHECK(f != NULL);
        fputs("# sessão anterior\nA ACH_T02 5f000000\nS DEATHS 7\n", f);
        fclose(f);
    }

    /* Tabela de conquistas como a do executável: 0x47 ponteiros, a entrada 0 é preenchimento. */
    CHECK(re5_mem_map_fixed(0x010CA000u, 0x2000u, RE5_PAGE_READWRITE, "teste-conquistas") == 0);
    {
        uint32_t strs = 0x010CA1B8u + 4 * 0x47;
        for (uint32_t i = 0; i < 0x47; i++) {
            char nm[40];
            if (i == 0) snprintf(nm, sizeof nm, "Nothing. GFWL starts counting at 1");
            else snprintf(nm, sizeof nm, "ACH_T%02u", i);
            memcpy(re5_g2h(strs), nm, strlen(nm) + 1);
            wr32(0x010CA1B8u + 4 * i, strs);
            strs += (uint32_t)strlen(nm) + 1;
        }
    }

    const uint32_t appid = 21690;
    CHECK_EQ_U32(flat("SteamAPI_RestartAppIfNecessary", 1, &appid), 0);
    CHECK_EQ_U32(flat("SteamAPI_Init", 0, NULL) & 0xFF, 1);

    uint32_t user = flat("SteamUser", 0, NULL);
    CHECK(user != 0);
    CHECK_EQ_U32(flat("SteamUser", 0, NULL), user);   /* sempre o mesmo objeto */
    CHECK_EQ_U32(vcall(user, 1, 0, NULL) & 0xFF, 1);  /* BLoggedOn */
    uint32_t sid = gbuf(8);
    CHECK_EQ_U32(vcall(user, 2, 1, &sid), sid);       /* GetSteamID: ponteiro oculto */
    CHECK_EQ_U32(rd32(sid + 4), 0x01100001u);

    /* ISteamUser017 voz e autenticação offline */
    vcall(user, 7, 0, NULL);                           /* StartVoiceRecording */
    vcall(user, 8, 0, NULL);                           /* StopVoiceRecording */
    uint32_t pcbComp = gbuf(4), pcbUncomp = gbuf(4);
    const uint32_t voice_args[3] = {pcbComp, pcbUncomp, 44100};
    CHECK_EQ_U32(vcall(user, 9, 3, voice_args), 2);   /* k_EVoiceResultNotRecording */
    CHECK_EQ_U32(rd32(pcbComp), 0);
    CHECK_EQ_U32(rd32(pcbUncomp), 0);
    CHECK_EQ_U32(vcall(user, 12, 0, NULL), 44100);     /* GetVoiceOptimalSampleRate */
    CHECK_EQ_U32(vcall(user, 18, 0, NULL) & 0xFF, 0);  /* BIsBehindNAT */
    CHECK_EQ_U32(vcall(user, 23, 0, NULL), 0);         /* GetPlayerSteamLevel */

    uint32_t utils = flat("SteamUtils", 0, NULL);
    CHECK_EQ_U32(vcall(utils, 9, 0, NULL), 21690);     /* GetAppID */

    /* CCallback<UserStatsReceived_t>: vtable [0] Run(p, bool, call), [1] Run(p), [2] tamanho. */
    uint32_t vt = gbuf(12), cb = gbuf(16);
    wr32(vt, re5_thunk_new("teste!RunResult", cb_run_result, 16, NULL));
    wr32(vt + 4, re5_thunk_new("teste!Run", cb_run, 4, NULL));
    wr32(vt + 8, re5_thunk_new("teste!Size", cb_size, 0, NULL));
    wr32(cb, vt);
    const uint32_t reg[2] = {cb, 1101};
    flat("SteamAPI_RegisterCallback", 2, reg);
    CHECK_EQ_U32(rd8(cb + 4) & 1, 1);
    CHECK_EQ_U32(rd32(cb + 8), 1101);

    uint32_t stats = flat("SteamUserStats", 0, NULL);
    CHECK_EQ_U32(vcall(stats, 0, 0, NULL) & 0xFF, 1);   /* RequestCurrentStats */
    CHECK_EQ_U32(g_run_calls, 0);                        /* só no RunCallbacks */
    flat("SteamAPI_RunCallbacks", 0, NULL);
    CHECK_EQ_U32(g_run_calls, 1);
    CHECK_EQ_U32(rd32(g_run_param), 21690);              /* m_nGameID */
    CHECK_EQ_U32(rd32(g_run_param + 8), 1);              /* k_EResultOK */
    flat("SteamAPI_RunCallbacks", 0, NULL);
    CHECK_EQ_U32(g_run_calls, 1);

    uint32_t name = gstr("KILLS"), out = gbuf(4);
    const uint32_t set[2] = {name, 42}, get[2] = {name, out};
    CHECK_EQ_U32(vcall(stats, 3, 2, set) & 0xFF, 1);
    CHECK_EQ_U32(vcall(stats, 2, 2, get) & 0xFF, 1);
    CHECK_EQ_U32(rd32(out), 42);

    /* GetAchievementName (#15, fim de capítulo): stdcall de 1 argumento, devolve texto válido */
    const uint32_t ach = 5;
    uint32_t esp_before = T->cpu.esp;
    uint32_t nm = vcall(stats, 15, 1, &ach);
    CHECK_EQ_U32(T->cpu.esp, esp_before);
    CHECK(nm != 0);
    CHECK(strcmp(re5_gstr(nm), "ACH_T06") == 0);       /* índice 5 = 6ª conquista (a entrada 0 da tabela não conta) */

    /* Lista de conquistas: 70 nomes da tabela do jogo, na ordem. */
    CHECK_EQ_U32(vcall(stats, 14, 0, NULL), 70);       /* GetNumAchievements */
    const uint32_t i0 = 0, i69 = 69, i70 = 70;
    CHECK(strcmp(re5_gstr(vcall(stats, 15, 1, &i0)), "ACH_T01") == 0);
    CHECK(strcmp(re5_gstr(vcall(stats, 15, 1, &i69)), "ACH_T70") == 0);
    CHECK_EQ_U32(rd8(vcall(stats, 15, 1, &i70)), 0);   /* fora da faixa: "" */
    CHECK_EQ_U32(T->cpu.esp, esp_before);

    /* Estado salvo na sessão anterior (arquivo lido no RequestCurrentStats). */
    {
        uint32_t a2 = gstr("ACH_T02"), a3 = gstr("ACH_T03"), got = gbuf(4), when = gbuf(4);
        const uint32_t g2[2] = {a2, got}, g3[2] = {a3, got}, gt2[3] = {a2, got, when};
        CHECK_EQ_U32(vcall(stats, 6, 2, g2) & 0xFF, 1);   /* GetAchievement */
        CHECK_EQ_U32(rd8(got), 1);
        CHECK_EQ_U32(vcall(stats, 6, 2, g3) & 0xFF, 1);
        CHECK_EQ_U32(rd8(got), 0);
        CHECK_EQ_U32(vcall(stats, 9, 3, gt2) & 0xFF, 1);  /* GetAchievementAndUnlockTime */
        CHECK_EQ_U32(rd8(got), 1);
        CHECK_EQ_U32(rd32(when), 0x5f000000u);
        const uint32_t gd[2] = {gstr("DEATHS"), out};
        CHECK_EQ_U32(vcall(stats, 1, 2, gd) & 0xFF, 1);   /* GetStat */
        CHECK_EQ_U32(rd32(out), 7);

        /* Desbloqueia como o fim de capítulo: SetAchievement + StoreStats; o arquivo passa a ter tudo. */
        CHECK_EQ_U32(vcall(stats, 7, 1, &a3) & 0xFF, 1);  /* SetAchievement */
        CHECK_EQ_U32(vcall(stats, 6, 2, g3) & 0xFF, 1);
        CHECK_EQ_U32(rd8(got), 1);
        const uint32_t gt3[3] = {a3, got, when};
        vcall(stats, 9, 3, gt3);
        CHECK(rd32(when) != 0);
        CHECK_EQ_U32(vcall(stats, 10, 0, NULL) & 0xFF, 1); /* StoreStats */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        FILE *f = fopen(ach_path, "r");
        CHECK(f != NULL);
        char buf[1024];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        CHECK(strstr(buf, "A ACH_T02 5f000000\n") != NULL);
        CHECK(strstr(buf, "A ACH_T03 ") != NULL);
        CHECK(strstr(buf, "S DEATHS 7\n") != NULL);
        CHECK(strstr(buf, "S KILLS 2a\n") != NULL);   /* SetStat de antes (42) */
        CHECK(strstr(buf, "ACH_T04") == NULL);

        /* ClearAchievement + StoreStats tira do arquivo. */
        CHECK_EQ_U32(vcall(stats, 8, 1, &a2) & 0xFF, 1);
        CHECK_EQ_U32(vcall(stats, 10, 0, NULL) & 0xFF, 1);
        f = fopen(ach_path, "r");
        CHECK(f != NULL);
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        CHECK(strstr(buf, "ACH_T02") == NULL);
        CHECK(strstr(buf, "A ACH_T03 ") != NULL);
        flat("SteamAPI_RunCallbacks", 0, NULL);           /* UserStatsStored_t sem registro */
    }

    /* Rankings locais vazios: cada SteamAPICall_t volta com sucesso e a pilha fica certa (stdcall). */
    {
        const uint32_t find[3] = {gstr("RANK"), 2, 1};
        esp_before = T->cpu.esp;
        uint32_t call = vcall(stats, 22, 3, find);   /* FindOrCreateLeaderboard */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        CHECK(call != 0);
        const uint32_t h[2] = {1, 0};
        CHECK_EQ_U32(vcall(stats, 25, 2, h), 0);     /* GetLeaderboardEntryCount */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        const uint32_t dl[5] = {1, 0, 1, 0, 0};
        CHECK(vcall(stats, 28, 5, dl) != 0);         /* DownloadLeaderboardEntries */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        const uint32_t ge[6] = {1, 0, 0, gbuf(64), gbuf(68), 17};
        CHECK_EQ_U32(vcall(stats, 30, 6, ge) & 0xFF, 0);   /* GetDownloadedLeaderboardEntry */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        const uint32_t up[6] = {1, 0, 1, 1234, gbuf(4), 1};
        CHECK(vcall(stats, 31, 6, up) != 0);         /* UploadLeaderboardScore */
        CHECK_EQ_U32(T->cpu.esp, esp_before);
        flat("SteamAPI_RunCallbacks", 0, NULL);      /* esvazia a fila (callbacks sem registro) */
    }

    flat("SteamAPI_UnregisterCallback", 1, &cb);
    CHECK_EQ_U32(rd8(cb + 4) & 1, 0);
    vcall(stats, 0, 0, NULL);
    flat("SteamAPI_RunCallbacks", 0, NULL);
    CHECK_EQ_U32(g_run_calls, 1);

    {   /* nuvem */
        uint32_t remote = flat("SteamRemoteStorage", 0, NULL);
        uint32_t file = gstr("save0.bin"), data = gstr("abcdef"), back = gbuf(16);
        const uint32_t w[3] = {file, data, 6}, r[3] = {file, back, 16};
        CHECK_EQ_U32(vcall(remote, 10, 1, &file) & 0xFF, 0);   /* FileExists */
        CHECK_EQ_U32(vcall(remote, 0, 3, w) & 0xFF, 1);        /* FileWrite */
        CHECK_EQ_U32(vcall(remote, 10, 1, &file) & 0xFF, 1);
        CHECK_EQ_U32(vcall(remote, 12, 1, &file), 6);          /* GetFileSize */
        CHECK_EQ_U32(vcall(remote, 1, 3, r), 6);               /* FileRead */
        CHECK(memcmp(re5_g2h(back), "abcdef", 6) == 0);
        CHECK_EQ_U32(vcall(remote, 3, 1, &file) & 0xFF, 1);    /* FileDelete */
        CHECK_EQ_U32(vcall(remote, 10, 1, &file) & 0xFF, 0);
    }

    /* ISteamNetworking005 offline: nenhum pacote, nenhuma sessão; a pilha volta certa (thiscall). */
    {
        uint32_t net = flat("SteamNetworking", 0, NULL);
        CHECK(net != 0);
        uint32_t sz = g_scratch + 0x800, st = g_scratch + 0x810;
        wr32(sz, 0xDEADBEEFu);
        uint32_t avail[2] = {sz, 0x389};
        uint32_t esp0 = T->cpu.esp;
        T->cpu.ecx = net;
        push32(&T->cpu, avail[1]);
        push32(&T->cpu, avail[0]);
        push32(&T->cpu, RE5_RETURN_TO_HOST);
        dispatch(&T->cpu, rd32(rd32(net) + 4 * 1));
        CHECK_EQ_U32(T->cpu.esp, esp0);                 /* o método limpou os 8 bytes */
        CHECK_EQ_U32(T->cpu.eax & 0xFF, 0);            /* IsP2PPacketAvailable */
        CHECK_EQ_U32(rd32(sz), 0);
        for (int i = 0; i < 5; i++) wr32(st + 4 * i, 0xFFFFFFFFu);
        uint32_t sess[3] = {1, 0x01100001u, st};
        CHECK_EQ_U32(vcall(net, 6, 3, sess) & 0xFF, 0); /* GetP2PSessionState */
        CHECK_EQ_U32(rd32(st), 0);
        CHECK_EQ_U32(rd32(st + 16), 0);
        uint32_t send[6] = {1, 0x01100001u, g_scratch, 4, 2, 0};
        CHECK_EQ_U32(vcall(net, 0, 6, send) & 0xFF, 0); /* SendP2PPacket */
        CHECK_EQ_U32(vcall(net, 9, 5, send), 0);       /* CreateP2PConnectionSocket: inválido */
    }

    /* ISteamMatchmaking009 */
    {
        uint32_t mm = flat("SteamMatchmaking", 0, NULL);
        CHECK(mm != 0);
        uint32_t lobby_args[2] = {1, 0x01180000u};
        CHECK_EQ_U32(vcall(mm, 32, 2, lobby_args), 2); /* GetLobbyMemberLimit padrão = 2 */
    }
    CHECK_DONE();
}
