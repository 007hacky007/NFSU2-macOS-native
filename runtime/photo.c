/* photo.c -- photo mode: the world stands still, the HUD goes, and the camera
 * comes loose from the car to take a picture.  Off unless NFSU2_PHOTO=1 (the
 * launcher's "Photo mode" switch); off, F12 does nothing, as in the original.
 *
 * F12 opens it while the player drives offline (a race or an outrun: the
 * race status racing, the HUD the top package, the player's own drive
 * camera), not in a race over the network, whose world cannot stand.  Anywhere
 * else (menus, the pause menu, a network race) F12 only saves a screenshot.
 * In photo mode F12 or Space saves one, Esc closes it, and anything over the
 * HUD (a message on the phone) closes it too.  The pictures are PNGs in
 * Application Support/NFSU2/Screenshots (photo_mac.m).
 *
 * Two cameras: orbit (the first) turns about a point at the car, which moves
 * up to ORBIT_PAN_M from it; free flies up to FREE_M from the car.  Both zoom
 * (the field of view) and tilt.  The keys are read here, on the guest thread,
 * from the same DirectInput table the game reads (metal.m), and the game gets
 * none of them while photo mode is on, nor the ones still held after it ends
 * until they are let go (photo_filter_keys); the controller likewise
 * (photo_filter_pad).  The mouse and the app menu's Photo Mode items come from
 * the Mac side (photo_mac.m, photo_input).
 *
 *   WASD move, E / Q up / down, arrows turn, Shift faster, [ / ] field of
 *   view, Z / C tilt, Tab orbit / free, R reset; mouse: drag turns, right drag
 *   pans, the wheel moves closer.  Controller: left stick moves, right stick
 *   turns, RB / LB up / down, the triggers closer / further, LS faster, d-pad
 *   up / down field of view, left / right tilt, A saves, B or Start closes,
 *   X orbit / free, Y reset.
 *
 * The game (SPEED2.EXE v1.2 EU, NA in parentheses where it differs):
 *  - [0x890084] is the developers' world freeze, which nothing in the game
 *    sets: World::IsPaused (0x5EA330, NA 0x5EA320) says paused, so the main
 *    loop (0x5811D0, NA 0x5811C0) takes its paused branch (a world step of 0
 *    from 0x601A70(0), NA 0x601A60, no World::DoTimestep: the cars, the smoke
 *    and the race clock [0x865188] (NA 0x86518C) stand) while the cameras keep
 *    running on real time ([0x865194], NA 0x865198; 0x44EBB0 puts the drive
 *    camera on it for this flag).
 *  - Player 0x5F1FE0 (NA 0x5F1FD0; thiscall: type, 0) makes the player's
 *    camera mover (Player +0x238, its type at +0xC: 1 the drive cameras).
 *    Type 2 is the developers' DebugWorldCameraMover (constructor 0x455B10,
 *    update 0x44D420): every update it looks from [0x7EC4D0] (the eye) at
 *    [0x8286A0], after its keys' moves (+0x2C .. +0x3F), a car it follows
 *    ([0x7EB5F4], -1 none) and a pending move ([0x8286B0]).  Here the eye and
 *    the point are written every frame before its update (the main-loop hook),
 *    the rest zeroed; the field of view and the tilt go in where the view is
 *    made (overrides.c sub_005c7ed0).  Player 0x5FA830 (NA 0x5FA820; 0) gives
 *    the player's own camera back.
 *  - The front end draws the HUD, the names over cars and any screen in
 *    0x5378D0 (NA 0x5378C0, from the frame's render 0x5CBF50, NA 0x5CBF40):
 *    skipped while photo mode is on.
 *  - The sound manager ([0x82B884]) plays at the volumes its 0x469050
 *    (thiscall: volumes*) points it to, the Audio options' (0x83AA28: +0
 *    master, +4 speech, +8 menu music, +0xC game music, +0x10 effects, +0x14
 *    engine, +0x18 tires).  The world standing still keeps every sound going,
 *    the engine at its revs, so while photo mode is on it points to a copy of
 *    them without effects, engine and tires: the music plays on, and the
 *    player's options are never touched.
 *  - The hook: GameLoop's second debug no-op call (0x581485, NA 0x581475),
 *    every frame, menus included.
 *
 * Ported from th0mk's nfsu2-web runtime/photo.c (MIT). */
#include "cpu.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

void dispatch_indirect(CPU *c, uint32_t addr);
long metal_frames(void);
void metal_fill_keyboard(unsigned char *dst, unsigned n);   /* metal.m: the keys (through photo_filter_keys) */
void gamepad_fill(unsigned char *dst);                      /* gamepad.m: DIJOYSTATE2 (through photo_filter_pad) */
void photo_capture_request(void);                           /* photo_mac.m: save the next frame */

#define HOOK_SITE      GA(0x00581485u)   /* GameLoop, before its second debug no-op call */
#define G_FLOW         GA(0x008654a4u)   /* 6: in the world */
#define G_RACE         GA(0x00890118u)   /* the race status: +0 4 racing, 6 paused */
#define G_NET_ONLINE   GA(0x0089cf69u)   /* byte: an online session */
#define G_NET_CLIENT   GA(0x008669f4u)   /* > 0 in a network race */
#define G_NET_HOST     GA(0x00866a14u)
#define G_PLAYER1      GA(0x008900acu)   /* Player*: +4 its car, +0x9A4 its HUD, +0x238 its camera mover */
#define G_FENG         GA(0x008384c4u)   /* +8 the package manager: +0xE4 the top package, +0xC its name */
#define G_VIEW1        GA(0x00832e50u)   /* eView 1: +0x40 its camera (+0x40 position, +0x50 forward, +0xC4 the field of view) */
#define G_FREEZE       GA(0x00890084u)
#define G_CLOCK        GA(0x00865188u)   /* the race clock (WorldTimer, 1/4000 s) */
#define G_EYE          GA(0x007ec4d0u)
#define G_LOOK         GA(0x008286a0u)
#define G_FOLLOW       GA(0x007eb5f4u)
#define G_NUDGE        GA(0x008286b0u)
#define G_SOUND        GA(0x0082b884u)
#define G_VOLUMES      GA(0x0083aa28u)
#define FN_SET_MOVER   GA(0x005f1fe0u)
#define FN_OWN_CAMERA  GA(0x005fa830u)
#define FN_NEW         GA(0x00575630u)   /* cdecl (size): operator new */
#define FN_VOLUMES     GA(0x00469050u)
#define VOL_BYTES      0x40u
#define PL_CAR         4u
#define PL_HUD         0x9a4u
#define PL_MOVER       0x238u
#define MV_TYPE        0xcu
#define MV_KEYS        0x2cu         /* its keys' moves, 20 bytes */
#define CAM_POS        0x40u
#define CAM_FWD        0x50u
#define CAM_FOV        0xc4u
#define MOVER_DRIVE    1u
#define MOVER_DEBUG    2u

#define CENTRE_Z       0.5f          /* the point the orbit starts at: above the car's position, m */
#define ORBIT_PAN_M    10.f          /* how far that point moves from it, sideways */
#define ORBIT_UP_M     6.f           /* and up */
#define DIST_MIN       1.2f
#define DIST_MAX       12.f          /* (nothing keeps the camera out of walls: further, a street's houses are in the way) */
#define FREE_M         20.f          /* the free camera from the car's centre */
#define EYE_MIN_Z      -0.3f         /* the eye above the car's position, at least */
#define MOVE_MPS       5.f
#define TURN_DPS       100.f
#define FOV_MIN        15.f
#define FOV_MAX        110.f
#define ROLL_MAX       45.f
#define RATE_DPS       30.f          /* the zoom and tilt keys */
#define DEG            0.017453292f
#define PI             3.14159265f

/* DirectInput key codes */
enum { K_ESC = 0x01, K_Q = 0x10, K_W = 0x11, K_E = 0x12, K_R = 0x13, K_LBR = 0x1a, K_RBR = 0x1b, K_A = 0x1e,
       K_S = 0x1f, K_D = 0x20, K_LSHIFT = 0x2a, K_Z = 0x2c, K_C = 0x2e, K_RSHIFT = 0x36, K_SPACE = 0x39,
       K_TAB = 0x0f, K_F12 = 0x58, K_UP = 0xc8, K_LEFT = 0xcb, K_RIGHT = 0xcd, K_DOWN = 0xd0 };
/* DIJOYSTATE2 (gamepad.m): lX lY lZ (LT +, RT -) lRx lRy, POV at +0x20, buttons at +0x30 */
enum { B_A = 0, B_B = 1, B_X = 2, B_Y = 3, B_LB = 4, B_RB = 5, B_START = 7, B_LS = 8 };
#define PAD_BYTES 272

/* ---- the Mac side's commands (main thread) ---------------------------------------- */
enum { PH_OPEN = 1, PH_DRAG = 5, PH_PAN = 6, PH_DOLLY = 7, PH_MODE = 10, PH_RESET = 11 };
static struct { atomic_int open, dx, dy, px, py, dolly, mode, reset; } I = { .mode = -1 };
static atomic_int g_state;                   /* 1 photo mode can open now, 2 it is on, 4 the free camera */
static atomic_int g_fov10, g_roll10;         /* for the help panel */

void photo_input(int cmd, int a, int b){
    switch (cmd){
    case PH_OPEN:  atomic_store(&I.open, a ? 1 : 2); break;
    case PH_DRAG:  atomic_fetch_add(&I.dx, a); atomic_fetch_add(&I.dy, b); break;   /* 1/10000 of the view's height */
    case PH_PAN:   atomic_fetch_add(&I.px, a); atomic_fetch_add(&I.py, b); break;
    case PH_DOLLY: atomic_fetch_add(&I.dolly, a); break;                          /* 1/1000 of a wheel notch */
    case PH_MODE:  atomic_store(&I.mode, a); break;                               /* 0 orbit, 1 free, 2 the other */
    case PH_RESET: atomic_store(&I.reset, 1); break;
    default: break;
    }
}
int photo_status(float *fov, float *roll){
    if (fov) *fov = (float)atomic_load(&g_fov10) / 10.f;
    if (roll) *roll = (float)atomic_load(&g_roll10) / 10.f;
    return atomic_load(&g_state);
}
int photo_enabled(void){
    static int on = -1;
    if (on < 0){ const char *e = getenv("NFSU2_PHOTO"); on = e && *e && *e != '0'; }
    return on;
}

static struct {
    int on, free;
    long n, on_at;
    double t;
    uint32_t freeze_was, quiet, clock_at;
    float yaw, pitch, dist, off[3], eye[3];      /* the view's direction; orbit: from its point; free: from the car's centre */
    float yaw0, pitch0, dist0, off0[3], fov0, fov, roll;
    float se[3], sl[3];                          /* the eye and the point looked at, smoothed, world */
    unsigned char key[256], was[256], held[256]; /* the keys as they are, as the last frame saw them, kept from the game */
    unsigned char pad[PAD_BYTES];
    int pad_armed, pad_held;                     /* the controller steers once at rest; kept from the game until at rest */
    uint32_t pad_was;
} P;

static int ok(uint32_t a, uint32_t n){ return a && mem_is_committed(a) && mem_is_committed(a + n); }
static uint32_t rd32(uint32_t a){ return ok(a, 3) ? MR32(a) : 0u; }
static void rd3(uint32_t a, float *v){ for (int i = 0; i < 3; i++) v[i] = MRF32(a + 4u * (uint32_t)i); }
static void wr3(uint32_t a, const float *v){ for (int i = 0; i < 3; i++) MRF32(a + 4u * (uint32_t)i) = v[i]; }
static void cstr(uint32_t a, char *o, int n){
    int i = 0;
    for (; a && i + 1 < n && ok(a + (uint32_t)i, 0) && MR8(a + (uint32_t)i); i++) o[i] = (char)MR8(a + (uint32_t)i);
    o[i] = 0;
}
static float clampf(float v, float lo, float hi){ return v < lo ? lo : v > hi ? hi : v; }
static double now_s(void){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

/* ---- the game's input, kept from it ---------------------------------------------- */
/* metal_fill_keyboard: the keys as the game will see them.  The ones photo mode
 * reads are copied first; while it is on the game sees none, after it each one
 * held stays up for the game until it is let go.  F12 is photo mode's. */
void photo_filter_keys(unsigned char *k, unsigned n){
    if (!photo_enabled() || n < 256) return;
    memcpy(P.key, k, 256);
    for (unsigned i = 0; i < 256; i++){
        if (P.on && k[i]) P.held[i] = 1;
        if (P.held[i]){ if (k[i]) k[i] = 0; else P.held[i] = 0; }
    }
    k[K_F12] = 0;
}
static int pad_rest(const unsigned char *s){
    const int32_t *a = (const int32_t *)s;
    for (int i = 0; i < 6; i++) if (abs(a[i]) > 800) return 0;
    if (*(const uint32_t *)(s + 0x20) != 0xffffffffu) return 0;
    for (int i = 0; i < 16; i++) if (s[0x30 + i]) return 0;
    return 1;
}
static void pad_neutral(unsigned char *s){
    memset(s, 0, PAD_BYTES);
    for (int i = 0; i < 4; i++) ((uint32_t *)(s + 0x20))[i] = 0xffffffffu;
}
/* gamepad_fill: the controller as the game will see it, the same way */
void photo_filter_pad(unsigned char *s){
    if (!photo_enabled()) return;
    memcpy(P.pad, s, PAD_BYTES);
    if (P.on) P.pad_held = 1;
    else if (P.pad_held && pad_rest(s)) P.pad_held = 0;
    if (P.pad_held) pad_neutral(s);
}

/* a guest function with ecx and stack arguments, the CPU as it was after */
static uint32_t gcall(CPU *c, uint32_t fn, uint32_t ecx, int n, const uint32_t *arg){
    CPU save = *c;
    c->esp = (c->esp - 256u) & ~15u;
    for (int i = n - 1; i >= 0; i--) PUSH32(arg[i]);
    c->ecx = ecx;
    PUSH32(HOOK_SITE);
    dispatch_indirect(c, fn);
    uint32_t r = c->eax;
    *c = save;
    return r;
}

/* the sound at the volumes at v (the options' own, or the quiet copy) */
static void volumes(CPU *c, uint32_t v){
    uint32_t snd = rd32(G_SOUND);
    if (snd && v) gcall(c, FN_VOLUMES, snd, 1, &v);
}
static void hush(CPU *c){
    if (!P.quiet){ uint32_t n = VOL_BYTES; P.quiet = gcall(c, FN_NEW, 0, 1, &n); }
    if (!ok(P.quiet, VOL_BYTES - 1u)){ P.quiet = 0; return; }
    memcpy(g_mem + P.quiet, g_mem + G_VOLUMES, VOL_BYTES);
    for (uint32_t o = 0x10u; o <= 0x18u; o += 4u) MRF32(P.quiet + o) = 0.f;
    volumes(c, P.quiet);
}

static uint32_t player(void){ uint32_t p = rd32(G_PLAYER1); return ok(p, PL_HUD + 4u) ? p : 0; }
static uint32_t car_of(uint32_t pl){ uint32_t c = pl ? rd32(pl + PL_CAR) : 0; return ok(c, 0x70) ? c : 0; }
static uint32_t mover_type(uint32_t pl){ uint32_t m = pl ? rd32(pl + PL_MOVER) : 0; return ok(m, MV_KEYS + 20u) ? MR32(m + MV_TYPE) : 0; }
static uint32_t view1_camera(void){ uint32_t cam = rd32(G_VIEW1 + 0x40u); return ok(cam, CAM_FOV + 2u) ? cam : 0; }
static int network_race(void){
    return MR8(G_NET_ONLINE) || (int32_t)MR32(G_NET_CLIENT) > 0 || (int32_t)MR32(G_NET_HOST) > 0;
}
/* the HUD is the top package: no screen over it */
static int hud_on_top(uint32_t pl){
    uint32_t hud = rd32(pl + PL_HUD), fe = rd32(G_FENG), mg = fe ? rd32(fe + 8u) : 0, top = mg ? rd32(mg + 0xe4u) : 0;
    char a[40], b[40];
    cstr(top ? rd32(top + 0xcu) : 0, a, sizeof a); cstr(hud ? rd32(hud + 0x10u) : 0, b, sizeof b);
    return a[0] && !strcasecmp(a, b);
}
/* why photo mode cannot be on now (0: it can); on: it is, with our camera */
static const char *not_now(int on){
    uint32_t pl = player(), r = rd32(G_RACE);
    if (MR32(G_FLOW) != 6u || !pl || !car_of(pl)) return "not in the world";
    if (network_race()) return "a race over the network";
    if (!ok(r, 3) || MR32(r) != 4u) return "not driving";
    if (!hud_on_top(pl)) return "a screen over the HUD";
    if (mover_type(pl) != (on ? MOVER_DEBUG : MOVER_DRIVE)) return on ? "the game changed the camera" : "not the drive camera";
    return 0;
}
static void centre(uint32_t car, float *v){ rd3(car + 0x60u, v); v[2] += CENTRE_Z; }
static void dir(float yaw, float pitch, float *d){ d[0] = cosf(pitch) * cosf(yaw); d[1] = cosf(pitch) * sinf(yaw); d[2] = sinf(pitch); }

/* the orbit about point p, its view as the eye e has it */
static void orbit_from(const float *p, const float *e){
    float v[3] = { p[0] - e[0], p[1] - e[1], p[2] - e[2] }, l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l < 0.01f){ v[0] = 1; v[1] = 0; v[2] = 0; l = 1; }
    P.yaw = atan2f(v[1], v[0]);
    P.pitch = clampf(asinf(clampf(v[2] / l, -1.f, 1.f)), -85.f * DEG, 20.f * DEG);
    P.dist = clampf(l, DIST_MIN, DIST_MAX);
}
/* the point an orbit turns about, as the drive camera looks from e along f: as far ahead as the car is */
static void aim_point(const float *cc, const float *e, const float *f, float *p){
    float v[3] = { cc[0] - e[0], cc[1] - e[1], cc[2] - e[2] }, along = v[0] * f[0] + v[1] * f[1] + v[2] * f[2];
    along = clampf(along, DIST_MIN, DIST_MAX);
    for (int i = 0; i < 3; i++) p[i] = e[i] + f[i] * along;
    float o[3] = { p[0] - cc[0], p[1] - cc[1], p[2] - cc[2] }, h = sqrtf(o[0] * o[0] + o[1] * o[1]);
    if (h > ORBIT_PAN_M){ o[0] *= ORBIT_PAN_M / h; o[1] *= ORBIT_PAN_M / h; }
    o[2] = clampf(o[2], -CENTRE_Z, ORBIT_UP_M);
    for (int i = 0; i < 3; i++) p[i] = cc[i] + o[i];
}
static void clear_input(void){
    atomic_store(&I.dx, 0); atomic_store(&I.dy, 0); atomic_store(&I.px, 0); atomic_store(&I.py, 0);
    atomic_store(&I.dolly, 0); atomic_store(&I.mode, -1); atomic_store(&I.reset, 0);
}

static void enter(CPU *c){
    uint32_t pl = player(), car = car_of(pl), cam = view1_camera();
    float cc[3], ce[3], cf[3], p[3];
    centre(car, cc);
    if (cam){ rd3(cam + CAM_POS, ce); rd3(cam + CAM_FWD, cf); }
    else { ce[0] = cc[0] - 5.f; ce[1] = cc[1]; ce[2] = cc[2] + 1.5f; cf[0] = 1.f; cf[1] = 0; cf[2] = -0.2f; }
    float fl = sqrtf(cf[0] * cf[0] + cf[1] * cf[1] + cf[2] * cf[2]);
    if (!(fl > 0.5f && fl < 2.f)){ cf[0] = cc[0] - ce[0]; cf[1] = cc[1] - ce[1]; cf[2] = cc[2] - ce[2]; fl = sqrtf(cf[0] * cf[0] + cf[1] * cf[1] + cf[2] * cf[2]) + 1e-6f; }
    for (int i = 0; i < 3; i++) cf[i] /= fl;
    P.fov0 = cam ? clampf((float)MR16(cam + CAM_FOV) * 360.f / 65536.f, FOV_MIN, FOV_MAX) : 71.5f;
    P.freeze_was = MR32(G_FREEZE);
    MR32(G_FREEZE) = 1u;
    uint32_t arg[2] = { MOVER_DEBUG, 0u };
    gcall(c, FN_SET_MOVER, pl, 2, arg);
    if (mover_type(pl) != MOVER_DEBUG){
        MR32(G_FREEZE) = P.freeze_was;
        fprintf(stderr, "[photo] f=%ld no free camera (mover type %u): not opened\n", metal_frames(), mover_type(pl));
        return;
    }
    MR32(G_FOLLOW) = 0xffffffffu;
    aim_point(cc, ce, cf, p);                       /* the first frame as the drive camera had it */
    for (int i = 0; i < 3; i++) P.off[i] = P.off0[i] = p[i] - cc[i];
    orbit_from(p, ce);
    P.yaw0 = P.yaw; P.pitch0 = P.pitch; P.dist0 = P.dist;
    P.fov = P.fov0; P.roll = 0; P.free = 0;
    memcpy(P.se, ce, sizeof P.se); memcpy(P.sl, p, sizeof P.sl);
    clear_input();
    hush(c);
    P.on = 1; P.n++; P.on_at = metal_frames(); P.clock_at = MR32(G_CLOCK);
    P.pad_armed = 0;
    fprintf(stderr, "[photo] f=%ld on: the world stands (race clock %.3f s), car at %.1f %.1f %.1f, the orbit at %.1f m, field of view %.1f\n",
            metal_frames(), MR32(G_CLOCK) / 4000.0, cc[0], cc[1], cc[2], P.dist, P.fov);
}
static void leave(CPU *c, const char *why){
    uint32_t pl = player(), car = car_of(pl);
    float cc[3] = {0};
    if (car) centre(car, cc);
    if (MR32(G_FLOW) == 6u && pl && mover_type(pl) == MOVER_DEBUG){ uint32_t z = 0; gcall(c, FN_OWN_CAMERA, pl, 1, &z); }
    MR32(G_FREEZE) = P.freeze_was;
    volumes(c, G_VOLUMES);
    P.on = 0;
    fprintf(stderr, "[photo] f=%ld off (%s) after %ld frames: race clock %.3f s (moved %.3f s), car at %.1f %.1f %.1f\n",
            metal_frames(), why, metal_frames() - P.on_at, MR32(G_CLOCK) / 4000.0,
            (double)(int32_t)(MR32(G_CLOCK) - P.clock_at) / 4000.0, cc[0], cc[1], cc[2]);
}

static int down(int k){ return P.key[k] != 0; }
static int pressed(int k){ return P.key[k] && !P.was[k]; }
static float axis(int i){ return (float)((const int32_t *)P.pad)[i] / 10000.f; }

/* the camera, one frame: the keys, the controller and the mouse, then where it looks from and at */
static void steer(uint32_t car, float dt){
    const unsigned char *btn = P.pad + 0x30;
    uint32_t pov = *(const uint32_t *)(P.pad + 0x20);
    int pad = P.pad_armed;
    int pu = pad && (pov == 0 || pov == 4500 || pov == 31500), pd = pad && pov >= 13500 && pov <= 22500;
    int pl = pad && pov >= 22500 && pov <= 31500, pr = pad && pov >= 4500 && pov <= 13500;
    float fast = down(K_LSHIFT) || down(K_RSHIFT) || (pad && btn[B_LS]) ? 3.f : 1.f;
    float mx = (float)(down(K_D) - down(K_A)) + (pad ? axis(0) : 0.f);
    float my = (float)(down(K_W) - down(K_S)) - (pad ? axis(1) : 0.f);
    float mz = (float)(down(K_E) - down(K_Q) + (pad && btn[B_RB]) - (pad && btn[B_LB]));
    float dolly = (pad ? -axis(2) : 0.f) * 3.f * dt + (float)atomic_exchange(&I.dolly, 0) / 1000.f;
    float ty = (float)(down(K_LEFT) - down(K_RIGHT)) - (pad ? axis(3) : 0.f);
    float tp = (float)(down(K_UP) - down(K_DOWN)) - (pad ? axis(4) : 0.f);
    float ddx = (float)atomic_exchange(&I.dx, 0) / 10000.f, ddy = (float)atomic_exchange(&I.dy, 0) / 10000.f;
    float pdx = (float)atomic_exchange(&I.px, 0) / 10000.f, pdy = (float)atomic_exchange(&I.py, 0) / 10000.f;
    int md = atomic_exchange(&I.mode, -1);
    if (pressed(K_TAB) || (pad && (P.pad_was & (1u << B_X)) == 0 && btn[B_X])) md = 2;
    float cc[3], d[3];
    centre(car, cc);
    if (atomic_exchange(&I.reset, 0) || pressed(K_R) || (pad && (P.pad_was & (1u << B_Y)) == 0 && btn[B_Y])){
        P.free = 0; memcpy(P.off, P.off0, sizeof P.off);
        P.yaw = P.yaw0; P.pitch = P.pitch0; P.dist = P.dist0; P.fov = P.fov0; P.roll = 0;
    }
    if (md >= 0 && (md == 2 ? 1 : md) != P.free){
        dir(P.yaw, P.pitch, d);
        if (!P.free){                                   /* free from where the orbit looks from */
            for (int i = 0; i < 3; i++) P.eye[i] = P.se[i] - cc[i];
        } else {                                        /* an orbit about the point as far ahead as the car */
            float e[3], v[3];
            for (int i = 0; i < 3; i++){ e[i] = cc[i] + P.eye[i]; v[i] = cc[i] - e[i]; }
            float l = clampf(sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), DIST_MIN, DIST_MAX), p[3];
            for (int i = 0; i < 3; i++) p[i] = e[i] + d[i] * l;
            for (int i = 0; i < 3; i++) P.off[i] = p[i] - cc[i];
            P.dist = l;
        }
        P.free = !P.free;
    }
    /* turning: the keys and the stick at TURN_DPS, a drag across the view's height about 140 degrees */
    P.yaw += ty * TURN_DPS * DEG * fast * dt - ddx * 2.4f;
    P.pitch += tp * TURN_DPS * DEG * fast * dt - ddy * 2.4f;
    P.pitch = P.free ? clampf(P.pitch, -85.f * DEG, 85.f * DEG) : clampf(P.pitch, -85.f * DEG, 20.f * DEG);
    if (P.yaw > PI) P.yaw -= 2.f * PI; else if (P.yaw < -PI) P.yaw += 2.f * PI;
    dir(P.yaw, P.pitch, d);
    float f[3] = { cosf(P.yaw), sinf(P.yaw), 0 }, r[3] = { sinf(P.yaw), -cosf(P.yaw), 0 };
    float step = MOVE_MPS * fast * dt;
    if (!P.free){
        float k = P.dist * 0.5f;                         /* a right drag: the point under the mouse */
        for (int i = 0; i < 3; i++) P.off[i] += (r[i] * mx + f[i] * my) * step - r[i] * pdx * k;
        P.off[2] += mz * step + pdy * k;
        float h = sqrtf(P.off[0] * P.off[0] + P.off[1] * P.off[1]);
        if (h > ORBIT_PAN_M){ P.off[0] *= ORBIT_PAN_M / h; P.off[1] *= ORBIT_PAN_M / h; }
        P.off[2] = clampf(P.off[2], -CENTRE_Z, ORBIT_UP_M);
        P.dist = clampf(P.dist * expf(-dolly * 0.12f), DIST_MIN, DIST_MAX);
    } else {
        for (int i = 0; i < 3; i++) P.eye[i] += (d[i] * my + r[i] * mx) * step + d[i] * dolly * 0.5f - r[i] * pdx * 5.f;
        P.eye[2] += mz * step + pdy * 5.f;
        float l = sqrtf(P.eye[0] * P.eye[0] + P.eye[1] * P.eye[1] + P.eye[2] * P.eye[2]);
        if (l > FREE_M) for (int i = 0; i < 3; i++) P.eye[i] *= FREE_M / l;
    }
    float zr = (float)(down(K_RBR) - down(K_LBR) + pd - pu), rr = (float)(down(K_C) - down(K_Z) + pr - pl);
    P.fov = clampf(P.fov + zr * RATE_DPS * dt, FOV_MIN, FOV_MAX);
    P.roll = clampf(P.roll + rr * RATE_DPS * dt, -ROLL_MAX, ROLL_MAX);
    /* where from and at: the eye kept over the car's ground, then smoothed (a jerky drag or a key reads as a glide) */
    float e[3], l[3];
    if (!P.free){
        for (int i = 0; i < 3; i++){ l[i] = cc[i] + P.off[i]; e[i] = l[i] - d[i] * P.dist; }
    } else {
        for (int i = 0; i < 3; i++){ e[i] = cc[i] + P.eye[i]; l[i] = e[i] + d[i] * 10.f; }
    }
    float zmin = cc[2] - CENTRE_Z + EYE_MIN_Z;
    if (e[2] < zmin){ l[2] += zmin - e[2]; e[2] = zmin; if (P.free) P.eye[2] = zmin - cc[2]; }
    float k = 1.f - expf(-dt * 14.f);
    for (int i = 0; i < 3; i++){ P.se[i] += (e[i] - P.se[i]) * k; P.sl[i] += (l[i] - P.sl[i]) * k; }
}

/* the camera mover's: the eye and the point, nothing of its own */
static void place(uint32_t pl){
    uint32_t m = rd32(pl + PL_MOVER);
    memset(g_mem + m + MV_KEYS, 0, 20);
    MR32(G_FOLLOW) = 0xffffffffu;
    MR32(G_NUDGE) = 0; MR32(G_NUDGE + 4u) = 0; MR32(G_NUDGE + 8u) = 0;
    wr3(G_EYE, P.se); wr3(G_LOOK, P.sl);
}

static uint32_t pad_buttons(void){
    uint32_t b = 0;
    for (int i = 0; i < 16; i++) if (P.pad[0x30 + i]) b |= 1u << i;
    return b;
}

/* every frame (the main-loop hook) */
static void photo_frame(CPU *c){
    double t = now_s();
    float dt = P.t > 0 ? (float)(t - P.t) : 0.f;
    P.t = t;
    if (dt < 0.f) dt = 0.f; else if (dt > 0.1f) dt = 0.1f;
    { unsigned char k[256], s[PAD_BYTES]; metal_fill_keyboard(k, 256); gamepad_fill(s); }   /* -> P.key, P.pad */
    uint32_t pb = pad_buttons();
    if (P.on && !P.pad_armed && pad_rest(P.pad)) P.pad_armed = 1;   /* not what was held when it opened */
    uint32_t pp = P.pad_armed ? pb & ~P.pad_was : 0;
    int req = atomic_exchange(&I.open, 0);
    if (P.on && (pressed(K_ESC) || (pp & ((1u << B_B) | (1u << B_START))))) req = 2;
    const char *why = not_now(P.on);
    if (P.on && (why || req == 2)) leave(c, req == 2 ? "closed" : why);
    else if (!P.on && !why && req == 1) enter(c);
    else if (pressed(K_F12)){
        if (!P.on && !why) enter(c);
        else {
            if (!P.on) fprintf(stderr, "[photo] f=%ld F12: a screenshot (photo mode not now: %s)\n", metal_frames(), why);
            photo_capture_request();
        }
    }
    else if (P.on && (pressed(K_SPACE) || (pp & (1u << B_A)))) photo_capture_request();
    if (P.on){ uint32_t pl = player(); steer(car_of(pl), dt); place(pl); }
    P.pad_was = pb;
    memcpy(P.was, P.key, sizeof P.was);
    atomic_store(&g_state, (!why && !P.on ? 1 : 0) | (P.on ? 2 : 0) | (P.on && P.free ? 4 : 0));
    atomic_store(&g_fov10, (int)lrintf(P.fov * 10.f));
    atomic_store(&g_roll10, (int)lrintf(P.roll * 10.f));
}

/* Called from guest_hook (debug.c) at GameLoop's hook; it never ends the hook. */
int photo_hook(CPU *c, uint32_t ip){
    if (ip == HOOK_SITE && photo_enabled()) photo_frame(c);
    return 0;
}

/* overrides.c sub_005c7ed0: while photo mode is on, the view's field of view (a binary angle) and tilt (radians) */
int photo_view(uint16_t *fov, float *roll){
    if (!P.on) return 0;
    *fov = (uint16_t)lrintf(P.fov * 65536.f / 360.f);
    *roll = P.roll * DEG;
    return 1;
}

/* The front end's frame (cdecl, no arguments): not while photo mode is on. */
void sub_005378d0_orig(CPU *c);
void sub_005378d0(CPU *c){
    if (!P.on){ sub_005378d0_orig(c); return; }
    POP32(c->eip);
}
