/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 FelipeGarzonCam
 *
 * g923_leds - Plugin de telemetria SCS (ATS / ETS2) para los LEDs de RPM del
 * Logitech G923 (version Xbox/PC, USB 046d:c26e).
 *
 * El G923 no acepta el comando clasico de LEDs del G27 (F8 12 mascara).
 * Sus LEDs se controlan por HID++ 2.0, funcion 0x807A ("rev strip"):
 *   - fn2  : leer estado de la barra (0 = apagada)
 *   - fn3  : parametro 2 enciende la barra
 *   - fn6  : nivel -> parametros [min16, max16, valor16] (big endian);
 *            con min=1 y max=N el valor es el numero exacto de LEDs;
 *            un valor por debajo de min (0) apaga la barra entera.
 *            (con min=0 el valor 0 deja encendido el primer LED)
 * Los 10 LEDs van en 5 pares simetricos (niveles 0..5, de los extremos al centro); no hay LEDs sueltos.
 *
 * Uso: la barra esta apagada en reposo y solo se enciende para avisos
 * (freno de mano, combustible, balizas, crucero) y animaciones del motor.
 *
 * Compilar: build.bat (MinGW-w64).
 */
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <ctype.h>

#define PLUGIN_VERSION "1.2.0"

/* ------------------------------------------------------------------------- */
/* SCS SDK: declaraciones minimas compatibles con scssdk 1.x (x64).          */
/* Offsets verificados contra el plugin anterior: log @0x18,                  */
/* register_for_event @0x20, register_for_channel @0x30, atributos de 64 B.   */
/* ------------------------------------------------------------------------- */
typedef uint8_t  scs_u8_t;
typedef int32_t  scs_s32_t;
typedef uint32_t scs_u32_t;
typedef uint64_t scs_u64_t;
typedef const char *scs_string_t;
typedef void *scs_context_t;
typedef scs_s32_t scs_result_t;
typedef scs_u32_t scs_event_t;
typedef scs_u32_t scs_value_type_t;
typedef scs_u32_t scs_log_type_t;

#define SCS_RESULT_ok            0
#define SCS_RESULT_unsupported  (-1)
#define SCS_RESULT_generic_error (-7)
#define SCS_U32_NIL ((scs_u32_t)-1)

#define SCS_EVENT_paused        3
#define SCS_EVENT_started       4
#define SCS_EVENT_configuration 5

#define SCS_VT_bool  1
#define SCS_VT_float 5

#define SCS_LOG_message 0
#define SCS_LOG_warning 1
#define SCS_LOG_error   2

typedef struct {
    scs_value_type_t type;
    scs_u32_t _padding;
    union {
        scs_u8_t b;
        scs_s32_t s32;
        scs_u32_t u32;
        scs_u64_t u64;
        float f;
        double d;
        scs_string_t s;
        scs_u8_t raw[40];
    } v;
} scs_value_t;

typedef struct {
    scs_string_t name;
    scs_u32_t index;
    scs_u32_t _padding;
    scs_value_t value;
} scs_named_value_t;

typedef struct {
    scs_string_t id;
    const scs_named_value_t *attributes;
} scs_telemetry_configuration_t;

typedef void (*scs_log_t)(scs_log_type_t type, scs_string_t message);
typedef void (*scs_event_cb_t)(scs_event_t event, const void *event_info, scs_context_t ctx);
typedef void (*scs_channel_cb_t)(scs_string_t name, scs_u32_t index, const scs_value_t *value, scs_context_t ctx);
typedef scs_result_t (*scs_reg_event_t)(scs_event_t event, scs_event_cb_t cb, scs_context_t ctx);
typedef scs_result_t (*scs_unreg_event_t)(scs_event_t event);
typedef scs_result_t (*scs_reg_channel_t)(scs_string_t name, scs_u32_t index, scs_value_type_t type,
                                          scs_u32_t flags, scs_channel_cb_t cb, scs_context_t ctx);
typedef scs_result_t (*scs_unreg_channel_t)(scs_string_t name, scs_u32_t index, scs_value_type_t type);

typedef struct {
    scs_string_t game_name;
    scs_string_t game_id;
    scs_u32_t game_version;
    scs_u32_t _padding;
    scs_log_t log;
    scs_reg_event_t register_for_event;
    scs_unreg_event_t unregister_from_event;
    scs_reg_channel_t register_for_channel;
    scs_unreg_channel_t unregister_from_channel;
} scs_telemetry_init_params_t;

_Static_assert(sizeof(scs_value_t) == 48, "scs_value_t");
_Static_assert(sizeof(scs_named_value_t) == 64, "scs_named_value_t");
_Static_assert(offsetof(scs_telemetry_init_params_t, log) == 0x18, "log");
_Static_assert(offsetof(scs_telemetry_init_params_t, register_for_event) == 0x20, "reg_event");
_Static_assert(offsetof(scs_telemetry_init_params_t, register_for_channel) == 0x30, "reg_channel");

/* ------------------------------------------------------------------------- */
/* Configuracion                                                             */
/* ------------------------------------------------------------------------- */
#define MAX_FRAMES 32

typedef struct {
    int button;
    int fuel_alert; float fuel_alert_dur, fuel_alert_cooldown;
    int park_alert;
    int blinkers;
    int cruise_fb;
    int anims; int anim_ms;
    int a_ign[MAX_FRAMES], n_ign;
    int a_start[MAX_FRAMES], n_start;
    int a_stop[MAX_FRAMES], n_stop;
    int keepalive_ms;
    int min_gap_ms;
    int log_on, log_level, log_max_kb;
} Config;

static Config C;
static char g_dir[MAX_PATH];

static int parse_list(const char *v, int *out, int max)
{
    int n = 0;
    while (*v && n < max) {
        while (*v && !isdigit((unsigned char)*v) && *v != '-') v++;
        if (!*v) break;
        char *end;
        long x = strtol(v, &end, 0);
        if (end == v) break;
        out[n++] = (int)x;
        v = end;
    }
    return n;
}

static void cfg_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    c->button = -1;
    c->fuel_alert = 1; c->fuel_alert_dur = 3; c->fuel_alert_cooldown = 45;
    c->park_alert = 1;
    c->blinkers = 1;
    c->cruise_fb = 1;
    c->anims = 1; c->anim_ms = 150;
    c->n_ign = parse_list("1,2,3,4,5,0", c->a_ign, MAX_FRAMES);
    c->n_start = parse_list("1,2,3,4,5,4,3,2,1,0", c->a_start, MAX_FRAMES);
    c->n_stop = parse_list("5,4,3,2,1,0", c->a_stop, MAX_FRAMES);
    c->keepalive_ms = 0;
    c->min_gap_ms = 150;
    c->log_on = 1; c->log_level = 1; c->log_max_kb = 512;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static void cfg_load(Config *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *sc = strpbrk(line, ";#");
        if (sc) *sc = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(line), *v = trim(eq + 1);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        float fv = (float)atof(v);
        int iv = (int)strtol(v, NULL, 0);
#define KEY(name) else if (!strcmp(k, name))
        if (0) {}
        KEY("boton_leds") c->button = iv;
        KEY("aviso_combustible") c->fuel_alert = iv;
        KEY("aviso_combustible_duracion_s") c->fuel_alert_dur = fv;
        KEY("aviso_combustible_pausa_s") c->fuel_alert_cooldown = fv;
        KEY("aviso_freno_mano") c->park_alert = iv;
        KEY("direccionales") c->blinkers = iv;
        KEY("aviso_crucero") c->cruise_fb = iv;
        KEY("animaciones") c->anims = iv;
        KEY("anim_frame_ms") c->anim_ms = iv;
        KEY("anim_contacto") c->n_ign = parse_list(v, c->a_ign, MAX_FRAMES);
        KEY("anim_arranque") c->n_start = parse_list(v, c->a_start, MAX_FRAMES);
        KEY("anim_apagado") c->n_stop = parse_list(v, c->a_stop, MAX_FRAMES);
        KEY("reenvio_ms") c->keepalive_ms = iv;
        KEY("intervalo_min_ms") c->min_gap_ms = iv;
        KEY("log") c->log_on = iv;
        KEY("log_nivel") c->log_level = !_stricmp(v, "debug") ? 2 : !_stricmp(v, "error") ? 0 : 1;
        KEY("log_max_kb") c->log_max_kb = iv;
#undef KEY
    }
    fclose(f);
    if (c->anim_ms < 20) c->anim_ms = 20;
    if (c->min_gap_ms < 50) c->min_gap_ms = 50;
}

/* ------------------------------------------------------------------------- */
/* Log                                                                       */
/* ------------------------------------------------------------------------- */
#define L_ERR 0
#define L_INF 1
#define L_DBG 2
static FILE *g_log;
static CRITICAL_SECTION g_logcs;
static scs_log_t g_game_log;

static void lg(int lvl, const char *fmt, ...)
{
    if (!g_log || lvl > C.log_level) return;
    static const char *tag[] = { "ERROR", "INFO ", "DEBUG" };
    SYSTEMTIME st;
    GetLocalTime(&st);
    EnterCriticalSection(&g_logcs);
    fprintf(g_log, "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] ", st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, tag[lvl]);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logcs);
}

static void log_open(void)
{
    if (!C.log_on) return;
    char path[MAX_PATH], bak[MAX_PATH];
    snprintf(path, sizeof path, "%sg923_leds.log", g_dir);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa) &&
        fa.nFileSizeLow > (DWORD)C.log_max_kb * 1024u) {
        snprintf(bak, sizeof bak, "%s.1", path);
        DeleteFileA(bak);
        MoveFileA(path, bak);
    }
    g_log = fopen(path, "a");
    if (g_log) fputs("=== g923_leds log abierto ===\n", g_log);
}

/* ------------------------------------------------------------------------- */
/* HID                                                                       */
/* ------------------------------------------------------------------------- */
typedef int (*hid_enum_cb)(const char *path, const HIDP_CAPS *caps, USHORT vid, USHORT pid, void *ud);

static void hid_enum(hid_enum_cb cb, void *ud)
{
    GUID g;
    HidD_GetHidGuid(&g);
    HDEVINFO di = SetupDiGetClassDevsA(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (di == INVALID_HANDLE_VALUE) return;
    int stop = 0;
    for (DWORD i = 0; !stop; i++) {
        SP_DEVICE_INTERFACE_DATA d;
        d.cbSize = sizeof d;
        if (!SetupDiEnumDeviceInterfaces(di, NULL, &g, i, &d)) break;
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailA(di, &d, NULL, 0, &need, NULL);
        if (!need) continue;
        PSP_DEVICE_INTERFACE_DETAIL_DATA_A det = (PSP_DEVICE_INTERFACE_DETAIL_DATA_A)malloc(need);
        if (!det) break;
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);
        if (SetupDiGetDeviceInterfaceDetailA(di, &d, det, need, NULL, NULL)) {
            char low[512];
            snprintf(low, sizeof low, "%s", det->DevicePath);
            for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
            if (strstr(low, "vid_046d")) {
                HANDLE h = CreateFileA(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                       OPEN_EXISTING, 0, NULL);
                if (h != INVALID_HANDLE_VALUE) {
                    HIDD_ATTRIBUTES a;
                    a.Size = sizeof a;
                    PHIDP_PREPARSED_DATA pp;
                    if (HidD_GetAttributes(h, &a) && HidD_GetPreparsedData(h, &pp)) {
                        HIDP_CAPS caps;
                        HidP_GetCaps(pp, &caps);
                        HidD_FreePreparsedData(pp);
                        CloseHandle(h);
                        h = INVALID_HANDLE_VALUE;
                        stop = cb(det->DevicePath, &caps, a.VendorID, a.ProductID, ud);
                    }
                    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
                }
            }
        }
        free(det);
    }
    SetupDiDestroyDeviceInfoList(di);
}

/* ------------------------------------------------------------------------- */
/* Volante: HID++ 2.0, funcion 0x807A                                        */
/* ------------------------------------------------------------------------- */
#define HPP_SWID 0x0D
#define HPP_IOERR (-1)
#define HPP_TIMEOUT (-2)

typedef struct {
    HANDLE h, evw, evr;
    int ok;
    int feat;
    int leds;
    int init_state;
    int last_level;
    ULONGLONG last_send;
    volatile USHORT pid;
    int timeouts;
    unsigned long sent;
} Wheel;

static Wheel W;

static int hpp_io(Wheel *w, int feat, int func, const uint8_t *p, int np, uint8_t *rep, DWORD timeout)
{
    uint8_t out[64] = { 0 };
    out[0] = 0x12; out[1] = 0xFF; out[2] = (uint8_t)feat; out[3] = (uint8_t)((func << 4) | HPP_SWID);
    if (np > 60) np = 60;
    if (np) memcpy(out + 4, p, np);

    DWORD n;
    OVERLAPPED ow = { 0 };
    ow.hEvent = w->evw;
    ResetEvent(w->evw);
    if (!WriteFile(w->h, out, 64, NULL, &ow)) {
        if (GetLastError() != ERROR_IO_PENDING) return HPP_IOERR;
        if (WaitForSingleObject(w->evw, 500) != WAIT_OBJECT_0) {
            CancelIoEx(w->h, &ow);
            GetOverlappedResult(w->h, &ow, &n, TRUE);
            return HPP_IOERR;
        }
    }
    if (!GetOverlappedResult(w->h, &ow, &n, FALSE)) return HPP_IOERR;

    ULONGLONG end = GetTickCount64() + timeout;
    for (;;) {
        ULONGLONG now = GetTickCount64();
        if (now >= end) return HPP_TIMEOUT;
        uint8_t in[64];
        OVERLAPPED orr = { 0 };
        orr.hEvent = w->evr;
        ResetEvent(w->evr);
        if (!ReadFile(w->h, in, 64, NULL, &orr)) {
            if (GetLastError() != ERROR_IO_PENDING) return HPP_IOERR;
            if (WaitForSingleObject(w->evr, (DWORD)(end - now)) != WAIT_OBJECT_0) {
                CancelIoEx(w->h, &orr);
                GetOverlappedResult(w->h, &orr, &n, TRUE);
                return HPP_TIMEOUT;
            }
        }
        if (!GetOverlappedResult(w->h, &orr, &n, FALSE)) return HPP_IOERR;
        if (n < 7 || in[1] != 0xFF) continue;
        if (in[2] == 0xFF && in[3] == feat && (in[4] & 0x0F) == HPP_SWID && (in[4] >> 4) == func)
            return in[5] ? in[5] : 0xFF;                       /* error HID++ */
        if (in[2] == feat && (in[3] & 0x0F) == HPP_SWID && (in[3] >> 4) == func) {
            if (rep) memcpy(rep, in, 64);
            return 0;
        }
    }
}

static void wheel_close(void)
{
    if (W.h && W.h != INVALID_HANDLE_VALUE) CloseHandle(W.h);
    W.h = NULL;
    W.ok = 0;
}

static int wheel_enable_display(void)
{
    uint8_t p = 2;
    int r = hpp_io(&W, W.feat, 3, &p, 1, NULL, 300);
    lg(r ? L_ERR : L_DBG, "Encender barra de LEDs (fn3=2): %s (%d)", r ? "fallo" : "ok", r);
    return r;
}

static int wheel_try_cb(const char *path, const HIDP_CAPS *c, USHORT vid, USHORT pid, void *ud)
{
    (void)ud;
    if (vid != 0x046D || c->UsagePage != 0xFF43 || c->Usage != 0x0604 || c->OutputReportByteLength != 64)
        return 0;
    W.h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (W.h == INVALID_HANDLE_VALUE) { W.h = NULL; return 0; }

    uint8_t rep[64];
    uint8_t q[2] = { 0x80, 0x7A };
    int r = hpp_io(&W, 0x00, 0, q, 2, rep, 400);           /* Root.getFeature(0x807A) */
    if (r != 0 || rep[4] == 0) {
        lg(L_DBG, "046d:%04x sin funcion 0x807A (r=%d)", pid, r);
        wheel_close();
        return 0;
    }
    W.feat = rep[4];
    W.leds = 5;
    if (hpp_io(&W, W.feat, 0, NULL, 0, rep, 300) == 0 && rep[5] >= 1 && rep[5] <= 16) W.leds = rep[5];
    W.init_state = -1;
    if (hpp_io(&W, W.feat, 2, NULL, 0, rep, 300) == 0) W.init_state = rep[4];
    W.pid = pid;
    W.ok = 1;
    W.last_level = -1;
    W.last_send = 0;
    W.timeouts = 0;
    lg(L_INF, "Volante encontrado: 046d:%04x  funcion 0x807A en indice %d, %d LEDs, estado inicial %d",
       pid, W.feat, W.leds, W.init_state);
    lg(L_DBG, "Ruta HID: %s", path);
    if (W.init_state == 0) wheel_enable_display();
    return 1;
}

static int wheel_open(void)
{
    wheel_close();
    if (!W.evw) W.evw = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!W.evr) W.evr = CreateEventA(NULL, TRUE, FALSE, NULL);
    hid_enum(wheel_try_cb, NULL);
    return W.ok;
}

static void wheel_set(int level, int force)
{
    if (!W.ok) return;
    if (level < 0) level = 0;
    if (level > W.leds) level = W.leds;
    ULONGLONG now = GetTickCount64();
    if (!force) {
        /* Cada mensaje HID++ comparte canal con el force feedback del G923:
         * solo se escribe cuando cambia el nivel, y nunca mas rapido que intervalo_min_ms. */
        if (level == W.last_level && (C.keepalive_ms <= 0 || now - W.last_send < (ULONGLONG)C.keepalive_ms))
            return;
        if (now - W.last_send < (ULONGLONG)C.min_gap_ms)
            return;
    }
    W.sent++;
    uint8_t p[6] = { 0, 1, (uint8_t)(W.leds >> 8), (uint8_t)W.leds, 0, (uint8_t)level };
    int r = hpp_io(&W, W.feat, 6, p, 6, NULL, 150);
    if (r == 5) {                                    /* barra apagada: encender y repetir */
        lg(L_INF, "El volante rechazo el nivel (barra apagada); se vuelve a encender");
        wheel_enable_display();
        r = hpp_io(&W, W.feat, 6, p, 6, NULL, 150);
    }
    if (r == HPP_IOERR) {
        lg(L_ERR, "Error de escritura al volante (desconectado?) err=%lu", GetLastError());
        wheel_close();
        return;
    }
    if (r == HPP_TIMEOUT) {
        if (++W.timeouts <= 5) lg(L_DBG, "Sin respuesta del volante al nivel %d", level);
    } else if (r > 0) {
        lg(L_ERR, "El volante devolvio error HID++ %d al nivel %d", r, level);
    } else {
        W.timeouts = 0;
    }
    if (level != W.last_level) lg(L_DBG, "LEDs -> %d", level);
    W.last_level = level;
    W.last_send = now;
}

/* ------------------------------------------------------------------------- */
/* Estado compartido (callbacks del juego -> hilo de LEDs)                   */
/* ------------------------------------------------------------------------- */
typedef struct {
    float throttle, cruise;
    int fuel_warn;
    int lamp_l, lamp_r, sw_l, sw_r, hazard;
    int parking, engine, electric;
    int have_truck, paused;
    int presses;        /* pulsaciones del boton de LEDs */
} Shared;

static Shared S;
static CRITICAL_SECTION g_cs;
static HANDLE g_stop, g_thr_leds, g_thr_btn;
static int g_inited;

enum {
    CH_FUELW, CH_LAMPL, CH_LAMPR, CH_SWL, CH_SWR, CH_HAZARD,
    CH_PARK, CH_ENGINE, CH_ELEC, CH_THR, CH_CRUISE
};

static const struct { const char *name; scs_value_type_t type; int optional; } CHANNELS[] = {
    { "truck.fuel.warning", SCS_VT_bool, 0 },
    { "truck.light.lblinker", SCS_VT_bool, 0 },
    { "truck.light.rblinker", SCS_VT_bool, 0 },
    { "truck.lblinker", SCS_VT_bool, 0 },
    { "truck.rblinker", SCS_VT_bool, 0 },
    { "truck.hazard.warning", SCS_VT_bool, 1 },      /* tecla F; no existe en juegos antiguos */
    { "truck.brake.parking", SCS_VT_bool, 0 },
    { "truck.engine.enabled", SCS_VT_bool, 0 },
    { "truck.electric.enabled", SCS_VT_bool, 0 },
    { "truck.effective.throttle", SCS_VT_float, 0 },
    { "truck.cruise_control", SCS_VT_float, 0 },
};

static void on_channel(scs_string_t name, scs_u32_t index, const scs_value_t *v, scs_context_t ctx)
{
    (void)name; (void)index;
    if (!v) return;
    int id = (int)(intptr_t)ctx;
    float f = v->type == SCS_VT_float ? v->v.f : 0.0f;
    int b = v->type == SCS_VT_bool ? (v->v.b != 0) : 0;
    EnterCriticalSection(&g_cs);
    switch (id) {
    case CH_FUELW: S.fuel_warn = b; break;
    case CH_LAMPL: S.lamp_l = b; break;
    case CH_LAMPR: S.lamp_r = b; break;
    case CH_SWL: S.sw_l = b; break;
    case CH_SWR: S.sw_r = b; break;
    case CH_HAZARD: S.hazard = b; break;
    case CH_PARK: S.parking = b; break;
    case CH_ENGINE: S.engine = b; break;
    case CH_ELEC: S.electric = b; break;
    case CH_THR: S.throttle = f; break;
    case CH_CRUISE: S.cruise = f; break;
    }
    LeaveCriticalSection(&g_cs);
}

static void on_event(scs_event_t ev, const void *info, scs_context_t ctx)
{
    (void)ctx;
    if (ev == SCS_EVENT_paused || ev == SCS_EVENT_started) {
        EnterCriticalSection(&g_cs);
        S.paused = (ev == SCS_EVENT_paused);
        LeaveCriticalSection(&g_cs);
        lg(L_DBG, ev == SCS_EVENT_paused ? "Juego en pausa" : "Juego reanudado");
        return;
    }
    if (ev != SCS_EVENT_configuration || !info) return;
    const scs_telemetry_configuration_t *cfg = (const scs_telemetry_configuration_t *)info;
    if (!cfg->id || strcmp(cfg->id, "truck") != 0) return;
    const char *truck = NULL;
    int any = 0;
    for (const scs_named_value_t *a = cfg->attributes; a && a->name; a++) {
        any = 1;
        if (!strcmp(a->name, "name") && a->value.type == 12 /* string */) truck = a->value.v.s;
    }
    if (!any) return;
    EnterCriticalSection(&g_cs);
    S.have_truck = 1;
    LeaveCriticalSection(&g_cs);
    lg(L_INF, "Camion cargado: %s", truck ? truck : "?");
}

/* ------------------------------------------------------------------------- */
/* Boton de LEDs (lee la coleccion de joystick del volante)                  */
/* ------------------------------------------------------------------------- */
typedef struct { char path[512]; } JoyFind;

static int joy_cb(const char *path, const HIDP_CAPS *c, USHORT vid, USHORT pid, void *ud)
{
    JoyFind *jf = (JoyFind *)ud;
    if (vid != 0x046D || c->UsagePage != 0x01 || (c->Usage != 0x04 && c->Usage != 0x05)) return 0;
    USHORT want = W.pid;
    if (want && pid != want) return 0;
    snprintf(jf->path, sizeof jf->path, "%s", path);
    return 1;
}

static void btn_event(int b, int down)
{
    if (down && C.button < 0)
        lg(L_INF, "Boton pulsado: %d  (pon boton_leds=%d en g923_leds.ini para usarlo)", b, b);
    else
        lg(L_DBG, "Boton %d %s", b, down ? "pulsado" : "soltado");
    if (b != C.button || !down) return;
    EnterCriticalSection(&g_cs);
    S.presses++;
    LeaveCriticalSection(&g_cs);
}

static DWORD WINAPI btn_thread(LPVOID arg)
{
    (void)arg;
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    int warned = 0;
    while (WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0) {
        JoyFind jf = { { 0 } };
        hid_enum(joy_cb, &jf);
        HANDLE h = jf.path[0] ? CreateFileA(jf.path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL) : INVALID_HANDLE_VALUE;
        PHIDP_PREPARSED_DATA pp = NULL;
        HIDP_CAPS caps;
        if (h == INVALID_HANDLE_VALUE || !HidD_GetPreparsedData(h, &pp)) {
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            if (!warned++) lg(L_DBG, "Botones: volante no disponible todavia");
            if (WaitForSingleObject(g_stop, 3000) == WAIT_OBJECT_0) break;
            continue;
        }
        HidP_GetCaps(pp, &caps);
        lg(L_INF, "Botones: leyendo el volante directamente (boton_leds=%d)", C.button);
        warned = 0;
        uint8_t prev[16] = { 0 };
        uint8_t buf[512];
        ULONG len = caps.InputReportByteLength;
        if (len > sizeof buf) len = sizeof buf;
        for (;;) {
            OVERLAPPED ov = { 0 };
            ov.hEvent = ev;
            ResetEvent(ev);
            DWORD n = 0;
            if (!ReadFile(h, buf, len, NULL, &ov) && GetLastError() != ERROR_IO_PENDING) break;
            HANDLE hs[2] = { ev, g_stop };
            DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                GetOverlappedResult(h, &ov, &n, TRUE);
                break;
            }
            if (!GetOverlappedResult(h, &ov, &n, FALSE)) break;
            USAGE us[128];
            ULONG nu = 128;
            uint8_t cur[16] = { 0 };
            if (HidP_GetUsages(HidP_Input, 0x09, 0, us, &nu, pp, (PCHAR)buf, n) == HIDP_STATUS_SUCCESS) {
                for (ULONG i = 0; i < nu; i++) {
                    int b = (int)us[i] - 1;                 /* mismo numero que DirectInput */
                    if (b >= 0 && b < 128) cur[b >> 3] |= (uint8_t)(1u << (b & 7));
                }
            }
            for (int b = 0; b < 128; b++) {
                int was = (prev[b >> 3] >> (b & 7)) & 1, is = (cur[b >> 3] >> (b & 7)) & 1;
                if (was != is) btn_event(b, is);
            }
            memcpy(prev, cur, sizeof prev);
        }
        HidD_FreePreparsedData(pp);
        CloseHandle(h);
        if (WaitForSingleObject(g_stop, 1000) == WAIT_OBJECT_0) break;
    }
    CloseHandle(ev);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Logica de LEDs: solo avisos. En reposo la barra esta apagada.             */
/* ------------------------------------------------------------------------- */
typedef struct { const int *f; int n; int ms; ULONGLONG t0; int active; } Anim;

typedef struct {
    int dark;
    Anim fb;            /* respuesta al boton: prioridad maxima */
    Anim anim;          /* contacto / arranque / apagado / crucero */
    Anim queued;
    int prev_elec, prev_eng, prev_fuelw, prev_cruise, prev_hazard;
    ULONGLONG armed_at;
    ULONGLONG fuel_alert_until, fuel_alert_next;
    ULONGLONG both_lamps_at, lamp_seen_at;
    int presses_seen;
} Render;

static Render R;
static const int FB_OFF[] = { 5, 4, 3, 2, 1, 0 };
static const int FB_ON[] = { 1, 2, 3, 4, 5, 0 };
static const int CRUISE_ANIM[] = { 5, 0, 5, 0 };

static void anim_start(Anim *a, const int *f, int n, int ms, ULONGLONG now)
{
    a->f = f; a->n = n; a->ms = ms; a->t0 = now; a->active = n > 0;
}

static int anim_level(Anim *a, ULONGLONG now)
{
    if (!a->active) return -1;
    ULONGLONG i = (now - a->t0) / (ULONGLONG)a->ms;
    if (i >= (ULONGLONG)a->n) { a->active = 0; return -1; }
    return a->f[i];
}

static void play(const int *f, int n, int ms, ULONGLONG now)
{
    if (R.anim.active) { R.queued.f = f; R.queued.n = n; R.queued.ms = ms; R.queued.active = 1; }
    else anim_start(&R.anim, f, n, ms, now);
}

static int blink(ULONGLONG now, double hz) { return ((ULONGLONG)(now * hz * 2.0 / 1000.0) & 1) == 0; }

static int render(const Shared *s, ULONGLONG now, int n)
{
    if (!R.anim.active && R.queued.active) {
        anim_start(&R.anim, R.queued.f, R.queued.n, R.queued.ms, now);
        R.queued.active = 0;
    }

    /* balizas: canal del juego, o las dos luces encendidas a la vez (respaldo) */
    if (s->lamp_l || s->lamp_r) R.lamp_seen_at = now;
    if (s->lamp_l && s->lamp_r) R.both_lamps_at = now;
    int hazard = s->hazard || (R.both_lamps_at && now - R.both_lamps_at < 1500);

    /* flancos (solo tras 1,5 s con camion cargado, para no animar al cargar partida) */
    if (s->have_truck && !R.armed_at) R.armed_at = now + 1500;
    int armed = R.armed_at && now >= R.armed_at;
    if (armed && R.prev_elec >= 0) {
        if (C.anims && s->electric && !R.prev_elec) play(C.a_ign, C.n_ign, C.anim_ms, now);
        if (C.anims && s->engine && !R.prev_eng) play(C.a_start, C.n_start, C.anim_ms, now);
        if (C.anims && !s->engine && R.prev_eng) { R.queued.active = 0; anim_start(&R.anim, C.a_stop, C.n_stop, C.anim_ms, now); }
        if (C.fuel_alert && s->fuel_warn && !R.prev_fuelw && now >= R.fuel_alert_next) {
            R.fuel_alert_until = now + (ULONGLONG)(C.fuel_alert_dur * 1000);
            R.fuel_alert_next = now + (ULONGLONG)(C.fuel_alert_cooldown * 1000);
            lg(L_INF, "Aviso: combustible bajo");
        }
        int cruise_on = s->cruise > 0.1f;
        if (C.cruise_fb && cruise_on && !R.prev_cruise)
            play(CRUISE_ANIM, (int)(sizeof CRUISE_ANIM / sizeof *CRUISE_ANIM), 200, now);
        if (hazard != R.prev_hazard) lg(L_INF, hazard ? "Balizas encendidas" : "Balizas apagadas");
    }
    if (s->have_truck) {
        R.prev_elec = s->electric; R.prev_eng = s->engine;
        R.prev_fuelw = s->fuel_warn; R.prev_cruise = s->cruise > 0.1f;
        R.prev_hazard = hazard;
    }

    int lvl;
    if ((lvl = anim_level(&R.fb, now)) >= 0) return lvl;
    if (!s->have_truck || s->paused || R.dark) return 0;
    if ((lvl = anim_level(&R.anim, now)) >= 0) return lvl;
    if (C.park_alert && s->parking && s->engine && s->throttle > 0.2f)
        return blink(now, 2.0) ? n : 0;                           /* acelerando con freno de mano */
    if (now < R.fuel_alert_until) {
        ULONGLONG t = (now + 1500 - (R.fuel_alert_until % 1500)) % 1500;  /* doble destello */
        return (t < 250 || (t >= 500 && t < 750)) ? n : 0;
    }
    if (C.blinkers >= 1 && hazard) {
        if (now - R.lamp_seen_at < 1500) return (s->lamp_l || s->lamp_r) ? n : 0;  /* al ritmo del tablero */
        return blink(now, 1.4) ? n : 0;
    }
    if (C.blinkers >= 2 && (s->sw_l || s->sw_r))
        return (s->lamp_l || s->lamp_r) ? 1 : 0;
    return 0;
}

static void handle_button(const Shared *snap, ULONGLONG now)
{
    int presses = snap->presses - R.presses_seen;
    R.presses_seen = snap->presses;
    for (int i = 0; i < presses; i++) {
        R.dark = !R.dark;
        if (R.dark) anim_start(&R.fb, FB_OFF, 6, 150, now);
        else anim_start(&R.fb, FB_ON, 6, 150, now);
        lg(L_INF, R.dark ? "LEDs apagados con el boton" : "LEDs encendidos con el boton");
    }
}

static DWORD WINAPI leds_thread(LPVOID arg)
{
    (void)arg;
    ULONGLONG next_try = 0;
    int warned = 0;
    while (WaitForSingleObject(g_stop, 20) == WAIT_TIMEOUT) {
        ULONGLONG now = GetTickCount64();
        if (!W.ok && now >= next_try) {
            if (wheel_open()) warned = 0;
            else if (!warned++) lg(L_ERR, "No se encontro un volante Logitech con LEDs HID++ (0x807A). Reintentando...");
            next_try = now + 3000;
        }
        Shared snap;
        EnterCriticalSection(&g_cs);
        snap = S;
        LeaveCriticalSection(&g_cs);
        handle_button(&snap, now);
        int n = W.ok ? W.leds : 5;
        int lvl = render(&snap, now, n);
        wheel_set(lvl, 0);
    }
    /* salida: apagar LEDs y dejar la barra como estaba */
    if (W.ok) {
        wheel_set(0, 1);
        lg(L_INF, "Mensajes de LEDs enviados al volante en esta sesion: %lu", W.sent);
        if (W.init_state == 0) {
            uint8_t p = 0;
            hpp_io(&W, W.feat, 3, &p, 1, NULL, 200);
        }
    }
    wheel_close();
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Entrada del plugin                                                        */
/* ------------------------------------------------------------------------- */
static void find_dir(void)
{
    HMODULE hm = NULL;
    g_dir[0] = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&find_dir, &hm) &&
        GetModuleFileNameA(hm, g_dir, sizeof g_dir)) {
        char *slash = strrchr(g_dir, '\\');
        if (slash) slash[1] = 0; else g_dir[0] = 0;
    }
}

__declspec(dllexport) scs_result_t scs_telemetry_init(const scs_u32_t version, const void *const params_)
{
    if ((version >> 16) != 1 || !params_) return SCS_RESULT_unsupported;
    const scs_telemetry_init_params_t *p = (const scs_telemetry_init_params_t *)params_;

    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_logcs);
    find_dir();
    cfg_defaults(&C);
    char ini[MAX_PATH];
    snprintf(ini, sizeof ini, "%sg923_leds.ini", g_dir);
    cfg_load(&C, ini);
    log_open();
    g_game_log = p->log;

    lg(L_INF, "========================================");
    lg(L_INF, "  g923_leds v%s  (%s, SDK %u.%02u)", PLUGIN_VERSION, p->game_id ? p->game_id : "?",
       version >> 16, version & 0xFFFF);
    lg(L_INF, "========================================");
    lg(L_INF, "Config: boton_leds=%d freno_mano=%d combustible=%d balizas/direccionales=%d crucero=%d animaciones=%d",
       C.button, C.park_alert, C.fuel_alert, C.blinkers, C.cruise_fb, C.anims);

    memset(&S, 0, sizeof S);
    memset(&R, 0, sizeof R);
    R.prev_elec = R.prev_eng = -1;

    for (size_t i = 0; i < sizeof CHANNELS / sizeof *CHANNELS; i++) {
        scs_result_t r = p->register_for_channel(CHANNELS[i].name, SCS_U32_NIL, CHANNELS[i].type, 0,
                                                 on_channel, (scs_context_t)(intptr_t)i);
        if (r != SCS_RESULT_ok)
            lg(CHANNELS[i].optional ? L_INF : L_ERR, "Canal %s no disponible (%d)%s", CHANNELS[i].name, r,
               CHANNELS[i].optional ? "; las balizas se detectan por las luces" : "");
    }
    p->register_for_event(SCS_EVENT_paused, on_event, NULL);
    p->register_for_event(SCS_EVENT_started, on_event, NULL);
    p->register_for_event(SCS_EVENT_configuration, on_event, NULL);
    S.paused = 1;   /* el juego arranca en pausa hasta el primer "started" */

    g_stop = CreateEventA(NULL, TRUE, FALSE, NULL);
    g_thr_leds = CreateThread(NULL, 0, leds_thread, NULL, 0, NULL);
    g_thr_btn = CreateThread(NULL, 0, btn_thread, NULL, 0, NULL);
    g_inited = 1;
    if (g_game_log) g_game_log(SCS_LOG_message, "[g923_leds] " PLUGIN_VERSION " cargado");
    lg(L_INF, "Inicializacion completa");
    return SCS_RESULT_ok;
}

__declspec(dllexport) void scs_telemetry_shutdown(void)
{
    if (!g_inited) return;
    g_inited = 0;
    SetEvent(g_stop);
    HANDLE th[2] = { g_thr_leds, g_thr_btn };
    WaitForMultipleObjects(2, th, TRUE, 3000);
    CloseHandle(g_thr_leds);
    CloseHandle(g_thr_btn);
    CloseHandle(g_stop);
    if (W.evw) { CloseHandle(W.evw); W.evw = NULL; }
    if (W.evr) { CloseHandle(W.evr); W.evr = NULL; }
    lg(L_INF, "Plugin detenido");
    if (g_log) { fputs("=== g923_leds log cerrado ===\n", g_log); fclose(g_log); g_log = NULL; }
    g_game_log = NULL;
    DeleteCriticalSection(&g_cs);
    DeleteCriticalSection(&g_logcs);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(h);
    return TRUE;
}
