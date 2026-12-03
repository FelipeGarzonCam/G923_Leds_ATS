/* SPDX-License-Identifier: MIT - Copyright (c) 2026 FelipeGarzonCam
 * Simula el juego: carga g923_leds.dll, le pasa telemetria falsa y la descarga.
 * Uso: test_host.exe ruta\g923_leds.dll [segundos_extra]
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t type, pad; union { uint8_t b; float f; uint8_t raw[40]; } v; } val_t;
typedef struct { const char *name; uint32_t index, pad; val_t value; } named_t;
typedef struct { const char *id; const named_t *attributes; } config_t;
typedef void (*ev_cb)(uint32_t, const void *, void *);
typedef void (*ch_cb)(const char *, uint32_t, const val_t *, void *);
typedef struct {
    const char *game_name, *game_id; uint32_t game_version, pad; void (*log)(uint32_t, const char *);
    int32_t (*reg_ev)(uint32_t, ev_cb, void *); int32_t (*unreg_ev)(uint32_t);
    int32_t (*reg_ch)(const char *, uint32_t, uint32_t, uint32_t, ch_cb, void *);
    int32_t (*unreg_ch)(const char *, uint32_t, uint32_t);
} params_t;

static struct { const char *name; uint32_t type; ch_cb cb; void *ctx; } chans[64];
static int nchans;
static ev_cb evs[8]; static void *evctx[8];

static void game_log(uint32_t t, const char *m) { printf("[game log %u] %s\n", t, m); }
static int32_t reg_ev(uint32_t e, ev_cb cb, void *ctx) { if (e < 8) { evs[e] = cb; evctx[e] = ctx; } return 0; }
static int32_t unreg_ev(uint32_t e) { (void)e; return 0; }
static int32_t reg_ch(const char *n, uint32_t idx, uint32_t type, uint32_t flags, ch_cb cb, void *ctx)
{
    if (idx != 0xFFFFFFFFu || flags != 0) printf("!! canal %s idx=%u flags=%u\n", n, idx, flags);
    chans[nchans].name = n; chans[nchans].type = type; chans[nchans].cb = cb; chans[nchans].ctx = ctx; nchans++;
    return 0;
}
static int32_t unreg_ch(const char *n, uint32_t i, uint32_t t) { (void)n; (void)i; (void)t; return 0; }

static void setf(const char *n, float f)
{
    for (int i = 0; i < nchans; i++) if (!strcmp(chans[i].name, n)) {
        val_t v = { 0 }; v.type = 5; v.v.f = f; chans[i].cb(n, 0xFFFFFFFFu, &v, chans[i].ctx);
    }
}
static void setb(const char *n, int b)
{
    for (int i = 0; i < nchans; i++) if (!strcmp(chans[i].name, n)) {
        val_t v = { 0 }; v.type = 1; v.v.b = (uint8_t)b; chans[i].cb(n, 0xFFFFFFFFu, &v, chans[i].ctx);
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("uso: test_host dll\n"); return 1; }
    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { printf("LoadLibrary fallo %lu\n", GetLastError()); return 1; }
    int32_t (*init)(uint32_t, const void *) = (void *)GetProcAddress(m, "scs_telemetry_init");
    void (*shut)(void) = (void *)GetProcAddress(m, "scs_telemetry_shutdown");
    if (!init || !shut) { printf("exports no encontrados\n"); return 1; }

    params_t p = { "American Truck Simulator", "ats", 0x00010000, 0, game_log, reg_ev, unreg_ev, reg_ch, unreg_ch };
    int32_t r = init(0x00010001, &p);
    printf("init -> %d, canales=%d\n", r, nchans);
    if (r) return 1;

    named_t attrs[5] = { 0 };
    attrs[0].name = "rpm.limit"; attrs[0].index = 0xFFFFFFFFu; attrs[0].value.type = 5; attrs[0].value.v.f = 2100;
    attrs[1].name = "fuel.capacity"; attrs[1].index = 0xFFFFFFFFu; attrs[1].value.type = 5; attrs[1].value.v.f = 984;
    attrs[2].name = "brake.air.pressure.warning"; attrs[2].index = 0xFFFFFFFFu; attrs[2].value.type = 5; attrs[2].value.v.f = 65;
    attrs[3].name = "brake.air.pressure.emergency"; attrs[3].index = 0xFFFFFFFFu; attrs[3].value.type = 5; attrs[3].value.v.f = 35;
    config_t cfg = { "truck", attrs };
    evs[5](5, &cfg, evctx[5]);
    evs[4](4, NULL, evctx[4]);                                   /* started */

    Sleep(2000);
    printf("contacto\n"); setb("truck.electric.enabled", 1);
    Sleep(1200);
    printf("arranque\n"); setb("truck.engine.enabled", 1);
    Sleep(2500);
    printf("balizas (tecla F) 5 s\n"); setb("truck.hazard.warning", 1);
    for (int i = 0; i < 7; i++) {
        setb("truck.light.lblinker", 1); setb("truck.light.rblinker", 1); Sleep(370);
        setb("truck.light.lblinker", 0); setb("truck.light.rblinker", 0); Sleep(370);
    }
    setb("truck.hazard.warning", 0);
    Sleep(2000);
    printf("acelerar con freno de mano 3 s\n"); setb("truck.brake.parking", 1); setf("truck.effective.throttle", 0.6f);
    Sleep(3000);
    setf("truck.effective.throttle", 0); setb("truck.brake.parking", 0);
    Sleep(2000);
    printf("combustible bajo\n"); setb("truck.fuel.warning", 1);
    Sleep(4500);
    printf("control de crucero\n"); setf("truck.cruise_control", 22.0f);
    Sleep(2000);
    printf("apagado\n"); setb("truck.engine.enabled", 0);
    Sleep(1500);
    int extra = argc > 2 ? atoi(argv[2]) : 0;
    if (extra > 0) { printf("esperando %d s (botones)...\n", extra); Sleep(extra * 1000); }
    printf("shutdown\n");
    shut();
    FreeLibrary(m);
    printf("ok\n");
    return 0;
}
