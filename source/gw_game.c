/* gw_game.c -- plays the part of the game's Java: the activity (Gangstar)
 * and its GLSurfaceView (GameGLSurfaceView) with its renderer (GameRenderer).
 *
 * What the Java does, in order (read out of the APK's classes.dex), and what
 * this file does for it:
 *
 *   GameRenderer.onSurfaceCreated   nativeGetJNIEnv(); GLMediaPlayer.init():
 *                                   nativeInit(0), the sound counts;
 *                                   Gangstar.nativeInit(0);
 *                                   GameRenderer.nativeInit(1, display
 *                                   width, height)
 *   GameRenderer.onSurfaceChanged   nativeResize(width, height)
 *   GameRenderer.onDrawFrame        nativeRender(), then a sleep until 50 ms
 *                                   have passed since the frame began
 *   GameGLSurfaceView.onTouchEvent  nativeOnTouch(pointer id, action, x, y):
 *                                   1 down, 0 up, 2 move; x and y in the
 *                                   display's pixels
 *   Gangstar.onKeyDown/Up           nativeOnKeyDown / Up(Android key code)
 *   GameGLSurfaceView.onPause/Resume  nativePause() / nativeResume()
 *
 * The intro movie is asked for by the library through GLMediaPlayer.loadMovie
 * and played between two frames (gw_video.c).
 *
 * On Android the UI thread (input) and the GL thread (frames) run side by side;
 * here one thread does both, in the order a frame sees them: input, then the
 * frame, then the present. The library is never called from two threads at
 * once. MIT.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "gw.h"
#include "config.h"
#include "dcr_boost.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "gl_layer.h"
#include "jni.h"
#include "rt_applet.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"
#include "watchdog.h"

#define ENV g_jni_env

/* The shared EGL layer (gl_mesa.c / gl_null.c), as plain C: both define
 * these with the same register-level signatures. */
typedef int32_t fEGLint;
void *b_eglGetDisplay(void *native);
unsigned b_eglInitialize(void *d, fEGLint *maj, fEGLint *min);
unsigned b_eglChooseConfig(void *d, const fEGLint *attrs, void **cfgs, fEGLint cap, fEGLint *num);
void *b_eglCreateWindowSurface(void *d, void *cfg, void *win, const fEGLint *attrs);
void *b_eglCreateContext(void *d, void *cfg, void *share, const fEGLint *attrs);
unsigned b_eglMakeCurrent(void *d, void *draw, void *read, void *ctx);
unsigned b_eglSwapInterval(void *d, fEGLint interval);
unsigned b_eglSwapBuffers(void *d, void *s);
unsigned b_eglDestroySurface(void *d, void *s);
unsigned b_eglDestroyContext(void *d, void *c);
unsigned b_eglTerminate(void *d);
fEGLint b_eglGetError(void);

#define EGL_NONE 0x3038
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_DEPTH_SIZE 0x3025
#define EGL_STENCIL_SIZE 0x3026
#define EGL_SURFACE_TYPE 0x3033
#define EGL_WINDOW_BIT 0x0004
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES_BIT 0x0001
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0

/* Android key codes the library acts on (appOnKeyUp) */
#define AK_BACK 4
#define AK_MENU 82

static int g_w, g_h; /* the window and the game's display: [graphics] render_size */
static void *g_dpy, *g_surf, *g_ctx;
static int g_engine_up;
static void *g_cls_renderer, *g_cls_game, *g_cls_media, *g_cls_view; /* every native is static */

/* For the watchdog: frames presented, and whether frames are expected. */
uint64_t dcr_boot_frames(void) { return dcr_gl_frames(); }

/* The runtime logs the translation of the paths this answers 1 for, and the
 * first opens (dcr_path.c, bionic_io.c): the game's own files, once asked for. */
int dcr_path_traced(const char *p) {
  if (!p)
    return 0;
  if (strstr(p, ".apk"))
    return 1;
  return dcr_config()->log_files && (strstr(p, "gameloft") || strstr(p, "Gameloft"));
}

/* ----------------------------------------------------------- touch */
/* The game is played by touch (its HUD is a set of screen zones). Real
 * fingers and the pad's virtual ones share these slots, in the game's
 * 800 x 480; a finger's slot is its id for the library. */
#define MAX_FINGERS 5
static struct {
  int on, virt;
  int echo; /* a move to the same place is still to be sent (see touch_echo) */
  u32 id;
  int x, y;
} g_finger[MAX_FINGERS];
static int g_touch_ready;

static void touch_init(void) {
  hidInitializeTouchScreen();
  g_touch_ready = 1;
}

static void send_touch(int slot, int action, int x, int y) {
  if (dcr_config()->log_input && action != 2)
    debugPrintf("[input] touch %s %d,%d (slot %d)\n", action == 1 ? "down" : "up", x, y, slot);
  /* nativeOnTouch(pointer id, action, x, y): each finger is its own id, so
   * the stick, a pedal and a button can be held at once */
  g_n.Touch(ENV, g_cls_view, slot, action, x, y);
}

/* The pad's fingers (buttons.txt, the cursor, the sticks) are placed in one
 * 800 x 480 picture (the phone this build was made for) whatever the game's
 * size: scaled to it here. */
#define REF_W 800
#define REF_H 480
static int ref_x(int x) { return (int)((int64_t)x * g_w / REF_W); }
static int ref_y(int y) { return (int)((int64_t)y * g_h / REF_H); }

/* a pad-made finger: a slot from the pool, held until it is let go */
static int vt_down(int x, int y) {
  x = ref_x(x), y = ref_y(y);
  for (int k = 0; k < MAX_FINGERS; k++)
    if (!g_finger[k].on) {
      g_finger[k].on = 1, g_finger[k].virt = 1, g_finger[k].echo = 1, g_finger[k].id = 0xffff0000u + (u32)k;
      g_finger[k].x = x, g_finger[k].y = y;
      send_touch(k, 1, x, y);
      return k;
    }
  return -1;
}

static void vt_move(int slot, int x, int y) {
  x = ref_x(x), y = ref_y(y);
  if (slot < 0 || (g_finger[slot].x == x && g_finger[slot].y == y))
    return;
  g_finger[slot].x = x, g_finger[slot].y = y;
  send_touch(slot, 2, x, y);
}

static void vt_up(int slot) {
  if (slot < 0 || !g_finger[slot].on)
    return;
  send_touch(slot, 0, g_finger[slot].x, g_finger[slot].y);
  g_finger[slot].on = 0, g_finger[slot].virt = 0;
}

/* A finger that went down in an earlier frame gets one move to where it
 * already is: gameswf buttons only take a release after a move (a phone's
 * finger always wobbles a little; a pad's finger does not). The move goes out
 * the frame after the down, so the down is seen alone first. */
static void touch_echo(void) {
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on && g_finger[k].echo) {
      g_finger[k].echo = 0;
      send_touch(k, 2, g_finger[k].x, g_finger[k].y);
    }
}

/* HidTouchScreenState -> nativeOnTouch per finger: the 1280x720 touch screen
 * mapped onto the game's display. */
static void touch_poll(void) {
  if (!g_touch_ready || !dcr_config()->touch)
    return;
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  if (!hidGetTouchScreenStates(&st, 1))
    return;
  int seen[MAX_FINGERS] = {0};
  for (s32 i = 0; i < st.count; i++) {
    const int x = (int)((int64_t)st.touches[i].x * g_w / 1280);
    const int y = (int)((int64_t)st.touches[i].y * g_h / 720);
    int slot = -1, free_slot = -1;
    for (int k = 0; k < MAX_FINGERS; k++) {
      if (g_finger[k].on && !g_finger[k].virt && g_finger[k].id == st.touches[i].finger_id)
        slot = k;
      else if (!g_finger[k].on && free_slot < 0)
        free_slot = k;
    }
    if (slot < 0) {
      if (free_slot < 0)
        continue;
      slot = free_slot;
      g_finger[slot].on = 1, g_finger[slot].virt = 0, g_finger[slot].echo = 1, g_finger[slot].id = st.touches[i].finger_id;
      g_finger[slot].x = x, g_finger[slot].y = y;
      send_touch(slot, 1, x, y);
    } else if (g_finger[slot].x != x || g_finger[slot].y != y) {
      g_finger[slot].x = x, g_finger[slot].y = y;
      send_touch(slot, 2, x, y);
    }
    seen[slot] = 1;
  }
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on && !g_finger[k].virt && !seen[k]) {
      send_touch(k, 0, g_finger[k].x, g_finger[k].y);
      g_finger[k].on = 0;
    }
}

/* ----------------------------------------------------------- buttons.txt */
/* The pad's buttons as fingers on the game's HUD, in the game's 800 x 480, or
 * as Android keys. The HUD is not the same on foot and in a car, so each
 * button has a place for each (the game says which HUD is up: hud_hooks()).
 * A place may be a drag: the finger goes down at x,y and moves to x2,y2 the
 * next frame (the car's throttle is a slider).
 * <game folder>/buttons.txt can change each one: "NAME x y [x2 y2]" on foot,
 * "CAR NAME x y [x2 y2]" in a car, "NAME key N" (Android key code N, both),
 * "JOY x y r" / "CAR JOY x y r" (the left stick: a finger put down at x,y
 * and moved up to r pixels; in a car along x only: the steering slider); a
 * negative x turns one off. Written on the first start, commented out.
 *
 * Read off the HUD on hardware (Switch, 800 x 480, default control set):
 *   on foot  v-stick 107,347; crosshair (fire / punch) 717,347; car icon
 *            (shows near a car) 717,253; weapon icon 699,71
 *   in a car steering slider 147,374 (+-90); throttle slider 741, knob
 *            372 (up = gas); car icon (leave) 634,275; crosshair 634,384 */
static const struct {
  const char *name;
  u64 button;
  int key;    /* the default Android key, 0: none (a place, or nothing) */
} k_btn_names[] = {
    {"A", HidNpadButton_A, 0},       /* taps with the cursor */
    {"B", HidNpadButton_B, 0},       /* fire / punch */
    {"X", HidNpadButton_X, 0},
    {"Y", HidNpadButton_Y, 0},       /* enter / leave a car */
    {"L", HidNpadButton_L, 0},
    {"R", HidNpadButton_R, 0},       /* weapon */
    {"ZL", HidNpadButton_ZL, 0},     /* in a car: brake / reverse */
    {"ZR", HidNpadButton_ZR, 0},     /* in a car: gas */
    {"UP", HidNpadButton_Up, 0},
    {"DOWN", HidNpadButton_Down, 0},
    {"LEFT", HidNpadButton_Left, 0},
    {"RIGHT", HidNpadButton_Right, 0},
    {"MINUS", HidNpadButton_Minus, AK_BACK}, /* the phone's Back key: the pause menu */
    {"PLUS", HidNpadButton_Plus, AK_MENU},   /* the phone's Menu key */
};
#define NBTN ((int)(sizeof k_btn_names / sizeof k_btn_names[0]))
#define BTN_A 0
#define BTN_ZR 7
typedef struct {
  int x, y;   /* x < 0: none */
  int x2, y2; /* drag to; x2 < 0: a tap */
} BtnPlace;
/* [0] on foot, [1] in a car; the order of k_btn_names */
static const BtnPlace k_btn_default[2][14] = {
    {{-1, 0, -1, 0}, {717, 347, -1, 0}, {-1, 0, -1, 0}, {717, 253, -1, 0}, {-1, 0, -1, 0},
     {699, 71, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0},
     {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}},
    {{-1, 0, -1, 0}, {634, 384, -1, 0}, {-1, 0, -1, 0}, {634, 275, -1, 0}, {-1, 0, -1, 0},
     {699, 71, -1, 0}, {741, 372, 741, 425}, {741, 372, 741, 222}, {-1, 0, -1, 0},
     {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}, {-1, 0, -1, 0}},
};
static struct {
  int on, key;
  BtnPlace at[2];
  int slot;  /* finger + 1 while held, 0 = none */
  int mode;  /* the HUD it went down on */
  int drag;  /* the move to x2,y2 is still to come */
} g_btn[NBTN];
/* the movement stick (bottom left): the v-stick on foot, the steering
 * slider in a car (x only) */
static int g_joy_on[2] = {1, 1}, g_joy_x[2] = {107, 147}, g_joy_y[2] = {347, 374},
           g_joy_r[2] = {55, 90}, g_joy_slot = -1, g_joy_mode;
/* which HUD is up: 0 on foot, 1 in a car (hud_hooks) */
static volatile int g_driving;

static const char k_buttons_help[] =
    "# gangstarwch_nx: the controller's buttons as fingers on the game's touch controls.\n"
    "# One line per button: NAME x y, in the game's 800 x 480 picture (0,0 top left),\n"
    "# on foot; CAR NAME x y in a car. NAME x y x2 y2 is a drag: the finger goes down\n"
    "# at x,y and moves to x2,y2 (the car's throttle slider). NAME key N sends the\n"
    "# Android key code N instead (4 Back, 82 Menu).\n"
    "# NAME is A B X Y L R ZL ZR UP DOWN LEFT RIGHT MINUS PLUS; JOY x y r is the left\n"
    "# stick (a finger put down at x,y and pushed up to r pixels; CAR JOY along x\n"
    "# only). Remove the '#' to use a line; a negative x turns one off. Read when\n"
    "# the game starts. A taps with the cursor (right stick). The defaults:\n"
    "#JOY 107 347 55\n"
    "#B 717 347\n"
    "#Y 717 253\n"
    "#R 699 71\n"
    "#CAR JOY 147 374 90\n"
    "#CAR B 634 384\n"
    "#CAR Y 634 275\n"
    "#CAR R 699 71\n"
    "#CAR ZL 741 372 741 425\n"
    "#CAR ZR 741 372 741 222\n"
    "#MINUS key 4\n"
    "#PLUS key 82\n";

static void btn_update_on(int i) {
  g_btn[i].on = g_btn[i].key > 0 || g_btn[i].at[0].x >= 0 || g_btn[i].at[1].x >= 0;
}

static void buttons_load(void) {
  for (int i = 0; i < NBTN; i++) {
    g_btn[i].key = k_btn_names[i].key;
    g_btn[i].at[0] = k_btn_default[0][i], g_btn[i].at[1] = k_btn_default[1][i];
    btn_update_on(i);
  }
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/buttons.txt", dcr_game_root());
  FILE *f = fopen(path, "r");
  if (!f) {
    f = fopen(path, "w");
    if (f) {
      fputs(k_buttons_help, f);
      fclose(f);
    }
    return;
  }
  char line[160];
  int n = 0;
  while (fgets(line, sizeof line, f)) {
    char name[16], second[16];
    int x, y, x2 = -1, y2 = 0, code;
    char *p = line;
    while (isspace((unsigned char)*p))
      p++;
    if (*p == '#' || !*p)
      continue;
    for (char *c = p; *c; c++)
      *c = (char)toupper((unsigned char)*c);
    int m = 0;
    if (!strncmp(p, "CAR", 3) && isspace((unsigned char)p[3])) {
      m = 1;
      p += 4;
      while (isspace((unsigned char)*p))
        p++;
    }
    if (sscanf(p, "%15s %15s %d", name, second, &code) == 3 && !strcmp(second, "KEY")) {
      for (int i = 0; i < NBTN; i++)
        if (!strcmp(name, k_btn_names[i].name)) {
          g_btn[i].key = code > 0 ? code : 0;
          g_btn[i].at[0].x = g_btn[i].at[1].x = -1;
          btn_update_on(i);
          n++;
        }
      continue;
    }
    const int got = sscanf(p, "%15s %d %d %d %d", name, &x, &y, &x2, &y2);
    if (got < 3)
      continue;
    if (!strcmp(name, "JOY")) {
      g_joy_on[m] = x >= 0, g_joy_x[m] = x, g_joy_y[m] = y;
      g_joy_r[m] = got >= 4 && x2 > 0 ? x2 : (m ? 90 : 55);
      n++;
      continue;
    }
    for (int i = 0; i < NBTN; i++)
      if (!strcmp(name, k_btn_names[i].name)) {
        g_btn[i].key = 0;
        g_btn[i].at[m].x = x, g_btn[i].at[m].y = y;
        g_btn[i].at[m].x2 = got >= 5 ? x2 : -1, g_btn[i].at[m].y2 = y2;
        btn_update_on(i);
        n++;
      }
  }
  fclose(f);
  debugPrintf("[input] buttons.txt: %d line(s) over the defaults\n", n);
}

/* ------------------------------------------------------- which HUD is up */
/* CHudManager shows CWalkingHud on foot and CDrivingHud in a car: their
 * show() is virtual, so the vtable slot is pointed at a wrapper that notes
 * which one and calls the game's. */
typedef void (*HudShowFn)(void *self);
static HudShowFn g_walk_show, g_drive_show;

static void walk_show(void *self) {
  if (g_driving && dcr_config()->log_input)
    debugPrintf("[input] HUD: on foot\n");
  g_driving = 0;
  g_walk_show(self);
}

static void drive_show(void *self) {
  if (!g_driving && dcr_config()->log_input)
    debugPrintf("[input] HUD: in a car\n");
  g_driving = 1;
  g_drive_show(self);
}

static int hud_hook_one(const char *vtable, const char *fn, HudShowFn mine, HudShowFn *orig) {
  const uintptr_t v = gw_engine_sym(vtable), f = gw_engine_sym(fn);
  if (!v || !f)
    return 0;
  uint32_t *slot = (uint32_t *)v;
  for (int k = 0; k < 48; k++)
    if (slot[k] == (uint32_t)f) {
      *orig = (HudShowFn)f;
      if (!gw_engine_write_word(&slot[k], (uint32_t)(uintptr_t)mine))
        return 0;
      return 1;
    }
  return 0;
}

static void hud_hooks(void) {
  const int a = hud_hook_one("_ZTV11CWalkingHud", "_ZN11CWalkingHud4showEv", walk_show, &g_walk_show);
  const int b = hud_hook_one("_ZTV11CDrivingHud", "_ZN11CDrivingHud4showEv", drive_show, &g_drive_show);
  debugPrintf("[input] HUD watch: on foot %s, car %s\n", a ? "ok" : "MISSING", b ? "ok" : "MISSING");
}

/* ----------------------------------------------------------------- pad */
static PadState g_pads[RT_PAD_SLOTS]; /* players 1-8, then the attached Joy-Cons */
static int g_pad_ready, g_pad_present;
static float g_stick[2][2];
static u64 g_buttons;
static float g_ptr_x, g_ptr_y; /* the cursor, in the game's 800 x 480 */
static u64 g_ptr_seen;
static int g_ptr_slot = -1, g_ptr_init;
#define PTR_SPEED 480.0f /* game pixels a second at full stick */

/* The right stick has two jobs: the cursor (menus, the map, dialogs) and the
 * camera (gameplay: on a phone, a finger dragged on an empty part of the
 * screen turns it). R3 switches between them; Minus (the map / pause menu)
 * brings the cursor, and pushing the left stick (walking, driving) brings the
 * camera back. The game starts in cursor mode (its menus first). */
static int g_cam_mode;
static int g_cam_slot = -1;
static float g_cam_x, g_cam_y;
/* the camera finger's ground: clear of the HUD (the stick, the wheel, the
 * pedals, the car icon, the crosshair) and of the tutorial boxes and the
 * mini-map at the top left. A finger that reaches its edge is lifted and
 * put down at the centre again, so the camera keeps turning. */
#define CAM_X0 420
#define CAM_X1 640
#define CAM_Y0 170
#define CAM_Y1 310
#define CAM_SPEED 420.0f /* game pixels a second at full stick */

static void set_cam_mode(int on, const char *why) {
  if (g_cam_mode == on)
    return;
  g_cam_mode = on;
  if (on && g_ptr_slot >= 0) {
    vt_up(g_ptr_slot);
    g_ptr_slot = -1;
  }
  if (!on && g_cam_slot >= 0) {
    vt_up(g_cam_slot);
    g_cam_slot = -1;
  }
  g_ptr_seen = on ? 0 : armGetSystemTick();
  if (dcr_config()->log_input)
    debugPrintf("[input] right stick: %s (%s)\n", on ? "camera" : "cursor", why);
}

/* the cursor shows in cursor mode, and while a tap is held */
static int pointer_visible(void) { return !g_cam_mode || g_ptr_slot >= 0; }

static void pointer_move(float dt) {
  if (!g_ptr_init) {
    g_ptr_init = 1;
    g_ptr_x = REF_W / 2.0f, g_ptr_y = REF_H / 2.0f;
  }
  float sx = g_stick[1][0], sy = -g_stick[1][1]; /* the pad's y is up */
  if (!g_joy_on[g_driving] && fabsf(sx) < 0.2f && fabsf(sy) < 0.2f)
    sx = g_stick[0][0], sy = -g_stick[0][1];
  if (sqrtf(sx * sx + sy * sy) > 0.2f) {
    g_ptr_x += sx * PTR_SPEED * dt;
    g_ptr_y += sy * PTR_SPEED * dt;
    if (g_ptr_x < 0) g_ptr_x = 0;
    if (g_ptr_y < 0) g_ptr_y = 0;
    if (g_ptr_x > REF_W - 1) g_ptr_x = REF_W - 1;
    if (g_ptr_y > REF_H - 1) g_ptr_y = REF_H - 1;
    g_ptr_seen = armGetSystemTick();
  }
}

/* camera mode: a finger dragged by the right stick */
static void camera_move(float dt) {
  const float sx = g_stick[1][0], sy = -g_stick[1][1];
  const int pushed = sqrtf(sx * sx + sy * sy) > 0.2f;
  if (!pushed) {
    if (g_cam_slot >= 0) {
      vt_up(g_cam_slot);
      g_cam_slot = -1;
    }
    return;
  }
  if (g_cam_slot < 0) {
    g_cam_x = (CAM_X0 + CAM_X1) / 2.0f, g_cam_y = (CAM_Y0 + CAM_Y1) / 2.0f;
    g_cam_slot = vt_down((int)g_cam_x, (int)g_cam_y);
    return;
  }
  g_cam_x += sx * CAM_SPEED * dt;
  g_cam_y += sy * CAM_SPEED * dt;
  if (g_cam_x < CAM_X0 || g_cam_x > CAM_X1 || g_cam_y < CAM_Y0 || g_cam_y > CAM_Y1) {
    vt_up(g_cam_slot); /* down again at the centre next frame */
    g_cam_slot = -1;
    return;
  }
  vt_move(g_cam_slot, (int)g_cam_x, (int)g_cam_y);
}

/* In cursor mode A taps with the cursor (ZR too when it has no HUD place). */
static void pointer_click(int visible) {
  const u64 now = armGetSystemTick();
  const int a = (g_buttons & HidNpadButton_A) && !g_cam_mode && !g_btn[BTN_A].on;
  const int zr = (g_buttons & HidNpadButton_ZR) && visible && !g_btn[BTN_ZR].on;
  const int click = (a || zr) && !g_btn[BTN_A].slot && !g_btn[BTN_ZR].slot;
  const int px = (int)g_ptr_x, py = (int)g_ptr_y;
  if (click && g_ptr_slot < 0) {
    g_ptr_seen = now;
    g_ptr_slot = vt_down(px, py);
  } else if (!click && g_ptr_slot >= 0) {
    g_ptr_seen = now;
    vt_up(g_ptr_slot);
    g_ptr_slot = -1;
  } else if (g_ptr_slot >= 0) {
    g_ptr_seen = now;
    vt_move(g_ptr_slot, px, py);
  }
}

/* Gangstar.onKeyDown / onKeyUp: nativeOnKeyDown / Up(Android key code) */
static void key_event(int code, int down) {
  if (dcr_config()->log_input)
    debugPrintf("[input] key %d %s\n", code, down ? "down" : "up");
  if (down && g_n.KeyDown)
    g_n.KeyDown(ENV, g_cls_game, code);
  else if (!down && g_n.KeyUp)
    g_n.KeyUp(ENV, g_cls_game, code);
}

static void pad_poll(void) {
  if (!g_pad_ready)
    return;
  /* Every controller plays: their buttons together, each stick from the
   * controller pushing it furthest. The Joy-Cons are not always player 1
   * (another controller, or a remote tool's virtual one, may hold that slot). */
  u64 buttons = 0;
  float sticks[4] = {0, 0, 0, 0};
  g_pad_present = 0;
  for (int s = 0; s < RT_PAD_SLOTS; s++) {
    padUpdate(&g_pads[s]);
    if (!padIsConnected(&g_pads[s]))
      continue;
    g_pad_present = 1;
    float st[4] = {0, 0, 0, 0};
    buttons |= rt_pad_read(&g_pads[s], st);
    for (int k = 0; k < 4; k += 2)
      if (st[k] * st[k] + st[k + 1] * st[k + 1] > sticks[k] * sticks[k] + sticks[k + 1] * sticks[k + 1])
        sticks[k] = st[k], sticks[k + 1] = st[k + 1];
  }
  g_stick[0][0] = sticks[0], g_stick[0][1] = sticks[1];
  g_stick[1][0] = sticks[2], g_stick[1][1] = sticks[3];
  const u64 pressed = buttons & ~g_buttons, released = g_buttons & ~buttons;
  g_buttons = buttons;

  /* the right stick's job: R3 switches; Minus brings the cursor, the left
   * stick the camera */
  if (pressed & HidNpadButton_StickR)
    set_cam_mode(!g_cam_mode, "R3");
  else if (pressed & HidNpadButton_Minus)
    set_cam_mode(0, "Minus");
  else if (g_joy_on[g_driving] && sqrtf(g_stick[0][0] * g_stick[0][0] + g_stick[0][1] * g_stick[0][1]) > 0.5f)
    set_cam_mode(1, "left stick");
  {
    static u64 last;
    const u64 now = armGetSystemTick();
    const float dt = last ? (float)armTicksToNs(now - last) / 1e9f : 0.0f;
    last = now;
    if (g_cam_mode)
      camera_move(dt);
    else
      pointer_move(dt);
  }
  const int cursor = pointer_visible();

  /* the buttons: an Android key on press and release, or a finger held on
   * the HUD's button while the pad's is held (A and ZR not while the cursor
   * is up: they tap with it then) */
  const int mode = g_driving;
  for (int i = 0; i < NBTN; i++) {
    if (!g_btn[i].on)
      continue;
    if (g_btn[i].key > 0) {
      if (pressed & k_btn_names[i].button)
        key_event(g_btn[i].key, 1);
      else if (released & k_btn_names[i].button)
        key_event(g_btn[i].key, 0);
      continue;
    }
    const int mine = i == BTN_A && cursor && !g_btn[i].slot; /* A taps with the cursor */
    const int down = !mine && !!(buttons & k_btn_names[i].button);
    const BtnPlace *at = &g_btn[i].at[g_btn[i].slot ? g_btn[i].mode : mode];
    if (down && g_btn[i].slot == 0) {
      if (at->x < 0)
        continue;
      const int sl = vt_down(at->x, at->y);
      g_btn[i].slot = sl < 0 ? 0 : sl + 1;
      g_btn[i].mode = mode;
      g_btn[i].drag = at->x2 >= 0;
    } else if (down && g_btn[i].slot > 0 && g_btn[i].drag) {
      /* a drag: the down was seen alone last frame, now the move */
      g_btn[i].drag = 0;
      vt_move(g_btn[i].slot - 1, at->x2, at->y2);
    } else if (!down && g_btn[i].slot > 0) {
      vt_up(g_btn[i].slot - 1);
      g_btn[i].slot = 0;
    }
  }

  /* the left stick: a finger on the movement stick, moved from its centre;
   * in a car on the steering slider, along x only */
  if (g_joy_slot >= 0 && g_joy_mode != mode) { /* the HUD changed under it */
    vt_up(g_joy_slot);
    g_joy_slot = -1;
  }
  if (g_joy_on[mode]) {
    const int jx = g_joy_x[mode], jy = g_joy_y[mode], jr = g_joy_r[mode];
    const float lx = g_stick[0][0], ly = mode ? 0.0f : -g_stick[0][1];
    const int pushed = mode ? fabsf(lx) > 0.15f : sqrtf(lx * lx + ly * ly) > 0.25f;
    const int tx = jx + (int)(lx * (float)jr), ty = jy + (int)(ly * (float)jr);
    if (pushed && g_joy_slot < 0) {
      /* the down alone this frame: with the move in the same frame the game
       * sometimes took the pushed point as the stick's centre (no walking) */
      g_joy_slot = vt_down(jx, jy);
      g_joy_mode = mode;
    } else if (pushed && g_joy_slot >= 0) {
      static int last_tx, last_ty;
      if (dcr_config()->log_input && (abs(tx - last_tx) > 8 || abs(ty - last_ty) > 8)) {
        last_tx = tx, last_ty = ty;
        debugPrintf("[input] left stick %.2f,%.2f -> finger at %d,%d\n", lx, ly, tx, ty);
      }
      /* AnalogStick::processTouch takes no first move that leaves the
       * down point on both axes (more than 1 pixel each) until the stick is
       * active: a diagonal push from the centre was ignored (hardware). So
       * the first move goes along the longer axis only, the rest straight. */
      int fx = tx, fy = ty;
      if (g_finger[g_joy_slot].x == ref_x(jx) && g_finger[g_joy_slot].y == ref_y(jy)) {
        if (abs(tx - jx) >= abs(ty - jy))
          fy = jy;
        else
          fx = jx;
      }
      vt_move(g_joy_slot, fx, fy);
    } else if (!pushed && g_joy_slot >= 0) {
      vt_up(g_joy_slot);
      g_joy_slot = -1;
    }
  }

  pointer_click(cursor);
}

static void release_all_fingers(void) {
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on) {
      send_touch(k, 0, g_finger[k].x, g_finger[k].y);
      g_finger[k].on = 0, g_finger[k].virt = 0;
    }
  for (int i = 0; i < NBTN; i++)
    g_btn[i].slot = 0, g_btn[i].drag = 0;
  g_joy_slot = g_ptr_slot = g_cam_slot = -1;
}

/* the cursor: an arrow over the engine's frame, drawn with OpenGL ES 1 calls
 * that leave the engine's state as they found it */
static struct {
  void (*GetIntegerv)(unsigned, int *);
  void (*GetFloatv)(unsigned, float *);
  unsigned char (*IsEnabled)(unsigned);
  void (*Enable)(unsigned);
  void (*Disable)(unsigned);
  void (*EnableClientState)(unsigned);
  void (*DisableClientState)(unsigned);
  void (*ClientActiveTexture)(unsigned);
  void (*MatrixMode)(unsigned);
  void (*PushMatrix)(void);
  void (*PopMatrix)(void);
  void (*LoadMatrixf)(const float *);
  void (*LoadIdentity)(void);
  void (*Color4f)(float, float, float, float);
  void (*BlendFunc)(unsigned, unsigned);
  void (*BindBuffer)(unsigned, unsigned);
  void (*VertexPointer)(int, unsigned, int, const void *);
  void (*DrawArrays)(unsigned, int, int);
  void (*Viewport)(int, int, int, int);
  int ok;
} g_gl;

static void pointer_gl_init(void) {
  if (g_gl.ok)
    return;
#define L(n) g_gl.n = (void *)dcr_gl_lookup("gl" #n)
  L(GetIntegerv); L(GetFloatv); L(IsEnabled); L(Enable); L(Disable); L(EnableClientState);
  L(DisableClientState); L(ClientActiveTexture); L(MatrixMode); L(PushMatrix); L(PopMatrix);
  L(LoadMatrixf); L(LoadIdentity); L(Color4f); L(BlendFunc); L(BindBuffer); L(VertexPointer); L(DrawArrays);
#undef L
  g_gl.Viewport = (void *)dcr_gl_lookup("glViewport");
  const int have = g_gl.GetIntegerv && g_gl.GetFloatv && g_gl.IsEnabled && g_gl.Enable && g_gl.Disable &&
            g_gl.EnableClientState && g_gl.DisableClientState && g_gl.ClientActiveTexture && g_gl.MatrixMode &&
            g_gl.PushMatrix && g_gl.PopMatrix && g_gl.LoadMatrixf && g_gl.LoadIdentity && g_gl.Color4f &&
            g_gl.BlendFunc && g_gl.BindBuffer && g_gl.VertexPointer && g_gl.DrawArrays && g_gl.Viewport;
  g_gl.ok = have ? 1 : -1;
  if (!have)
    debugPrintf("[game] the pointer cursor cannot be drawn: a GL function is missing\n");
}

static void pointer_draw(void) {
  if (!g_pad_present || !pointer_visible())
    return;
  pointer_gl_init();
  if (g_gl.ok != 1)
    return;
  static const unsigned caps[] = {0x0DE1 /*TEXTURE_2D*/, 0x0B71 /*DEPTH_TEST*/, 0x0B90 /*STENCIL_TEST*/,
                                  0x0B44 /*CULL_FACE*/,  0x0BE2 /*BLEND*/,      0x0C11 /*SCISSOR_TEST*/,
                                  0x0B50 /*LIGHTING*/,   0x0B60 /*FOG*/,        0x0BC0 /*ALPHA_TEST*/};
  static const unsigned arrays[] = {0x8074 /*VERTEX*/, 0x8075 /*NORMAL*/, 0x8076 /*COLOR*/, 0x8078 /*TEXCOORD*/};
  unsigned char cap_on[sizeof caps / sizeof caps[0]], arr_on[sizeof arrays / sizeof arrays[0]];
  int matrix_mode = 0, client_tex = 0x84C0, blend_src = 1, blend_dst = 0, array_buf = 0, vp[4] = {0, 0, 0, 0};
  float color[4] = {1, 1, 1, 1};
  g_gl.GetIntegerv(0x0BA0 /*MATRIX_MODE*/, &matrix_mode);
  g_gl.GetIntegerv(0x84E1 /*CLIENT_ACTIVE_TEXTURE*/, &client_tex);
  g_gl.GetIntegerv(0x0BE1 /*BLEND_SRC*/, &blend_src);
  g_gl.GetIntegerv(0x0BE0 /*BLEND_DST*/, &blend_dst);
  g_gl.GetIntegerv(0x8894 /*ARRAY_BUFFER_BINDING*/, &array_buf);
  g_gl.GetIntegerv(0x0BA2 /*VIEWPORT*/, vp);
  g_gl.GetFloatv(0x0B00 /*CURRENT_COLOR*/, color);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    cap_on[i] = g_gl.IsEnabled(caps[i]);
  g_gl.ClientActiveTexture(0x84C0);
  for (unsigned i = 0; i < sizeof arrays / sizeof arrays[0]; i++)
    arr_on[i] = g_gl.IsEnabled(arrays[i]);

  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    g_gl.Disable(caps[i]);
  g_gl.Viewport(0, 0, g_w, g_h);
  g_gl.Enable(0x0BE2 /*BLEND*/);
  g_gl.BlendFunc(0x0302 /*SRC_ALPHA*/, 0x0303 /*ONE_MINUS_SRC_ALPHA*/);
  g_gl.DisableClientState(0x8075);
  g_gl.DisableClientState(0x8076);
  g_gl.DisableClientState(0x8078);
  g_gl.EnableClientState(0x8074);
  g_gl.BindBuffer(0x8892 /*ARRAY_BUFFER*/, 0);
  const float W = (float)REF_W, H = (float)REF_H;
  const float proj[16] = {2.0f / W, 0, 0, 0, 0, -2.0f / H, 0, 0, 0, 0, -1, 0, -1, 1, 0, 1};
  g_gl.MatrixMode(0x1701 /*PROJECTION*/);
  g_gl.PushMatrix();
  g_gl.LoadMatrixf(proj);
  g_gl.MatrixMode(0x1700 /*MODELVIEW*/);
  g_gl.PushMatrix();
  g_gl.LoadIdentity();
  const float s = H / 720.0f * 1.3f * (g_ptr_slot >= 0 ? 0.85f : 1.0f);
  const float x = g_ptr_x, y = g_ptr_y;
  const float fade = 1.0f;
  const float out[6] = {x, y, x, y + 32 * s, x + 22 * s, y + 23 * s};
  const float in[6] = {x + 2.5f * s, y + 6.5f * s, x + 2.5f * s, y + 25 * s, x + 17 * s, y + 21 * s};
  g_gl.Color4f(0.0f, 0.0f, 0.0f, 0.9f * fade);
  g_gl.VertexPointer(2, 0x1406 /*FLOAT*/, 0, out);
  g_gl.DrawArrays(0x0004 /*TRIANGLES*/, 0, 3);
  g_gl.Color4f(1.0f, 1.0f, 1.0f, 0.95f * fade);
  g_gl.VertexPointer(2, 0x1406, 0, in);
  g_gl.DrawArrays(0x0004, 0, 3);

  g_gl.PopMatrix();
  g_gl.MatrixMode(0x1701);
  g_gl.PopMatrix();
  g_gl.MatrixMode((unsigned)matrix_mode);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    cap_on[i] ? g_gl.Enable(caps[i]) : g_gl.Disable(caps[i]);
  for (unsigned i = 0; i < sizeof arrays / sizeof arrays[0]; i++)
    arr_on[i] ? g_gl.EnableClientState(arrays[i]) : g_gl.DisableClientState(arrays[i]);
  g_gl.ClientActiveTexture((unsigned)client_tex);
  g_gl.BlendFunc((unsigned)blend_src, (unsigned)blend_dst);
  g_gl.BindBuffer(0x8892, (unsigned)array_buf);
  g_gl.Color4f(color[0], color[1], color[2], color[3]);
  /* the viewport as it was */
  if (vp[2] > 0 && vp[3] > 0)
    g_gl.Viewport(vp[0], vp[1], vp[2], vp[3]);
}

/* --------------------------------------------------------- lifecycle */
/* The runtime's applet lifecycle (rt_applet.c) calls these from the frame
 * loop's rt_applet_poll(): what the activity's onWindowFocusChanged did. */
void port_focus_lost(void) {
  gw_audio_pause(1); /* a movie's sound too */
  if (!g_engine_up)
    return;
  if (g_n.ViewPause)
    g_n.ViewPause(ENV, g_cls_view);
  release_all_fingers();
}

void port_focus_gained(void) {
  gw_audio_pause(0);
  if (g_engine_up && g_n.ViewResume)
    g_n.ViewResume(ENV, g_cls_view);
}

/* HOME and sleep freeze the whole process; the runtime's clocks find each
 * freeze: what Android does around it, the focus lost then back. */
void port_process_frozen(unsigned count) {
  debugPrintf("[game] the process was held (HOME menu or sleep; freeze %u)\n", count);
  port_focus_lost();
  port_focus_gained();
}

/* ---------------------------------------------------------------- EGL */
static int choose_config(void *dpy, void **cfg) {
  /* the best first: RGB8 with 24-bit depth and stencil, then less */
  static const struct { int depth, stencil; } tries[] = {{24, 8}, {16, 8}, {24, 0}, {16, 0}, {0, 0}};
  for (unsigned t = 0; t < sizeof tries / sizeof tries[0]; t++) {
    const fEGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8,
                             EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, tries[t].depth,
                             EGL_STENCIL_SIZE, tries[t].stencil, EGL_NONE};
    fEGLint n = 0;
    if (b_eglChooseConfig(dpy, attrs, cfg, 1, &n) && n >= 1) {
      debugPrintf("[game] EGL config: RGB8, depth %d, stencil %d\n", tries[t].depth, tries[t].stencil);
      return 0;
    }
  }
  return -1;
}

/* The game draws with fixed-function OpenGL ES 1 (Irrlicht's OpenGL ES 1 driver):
 * an ES 1 context. */
static void egl_up(void) {
  {
    const int *sz = gw_render_sizes[dcr_config()->render_size];
    dcr_window_set_size(sz[0], sz[1]); /* before the window surface */
  }
  dcr_window_size(&g_w, &g_h);
  gw_gl_set_window(g_w, g_h);
  g_dpy = b_eglGetDisplay(NULL);
  fEGLint maj = 0, min = 0;
  if (!g_dpy || !b_eglInitialize(g_dpy, &maj, &min))
    fatal_error("The graphics driver did not start (eglInitialize 0x%x).", (unsigned)b_eglGetError());
  unsigned (*bind_api)(unsigned) = (unsigned (*)(unsigned))dcr_gl_lookup("eglBindAPI");
  if (bind_api)
    bind_api(EGL_OPENGL_ES_API);
  void *cfg = NULL;
  if (choose_config(g_dpy, &cfg))
    fatal_error("No OpenGL ES 1 window configuration (0x%x).", (unsigned)b_eglGetError());
  const fEGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
  g_ctx = b_eglCreateContext(g_dpy, cfg, NULL, ctx_attrs);
  g_surf = b_eglCreateWindowSurface(g_dpy, cfg, nwindowGetDefault(), NULL);
  if (!g_surf || !g_ctx || !b_eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx))
    fatal_error("Could not create the OpenGL ES 1 context (surface %p, context %p, 0x%x).", g_surf, g_ctx,
                (unsigned)b_eglGetError());
  b_eglSwapInterval(g_dpy, 1);
  debugPrintf("[game] EGL %d.%d: OpenGL ES 1 on the window, %dx%d\n", (int)maj, (int)min, g_w, g_h);
}

static void egl_down(void) {
  if (!g_dpy)
    return;
  b_eglMakeCurrent(g_dpy, NULL, NULL, NULL);
  if (g_ctx)
    b_eglDestroyContext(g_dpy, g_ctx);
  if (g_surf)
    b_eglDestroySurface(g_dpy, g_surf);
  b_eglTerminate(g_dpy);
  g_dpy = g_surf = g_ctx = NULL;
}

/* ---------------------------------------------------------------- report */
static void report(void) {
  static u64 last_tick;
  static unsigned long last_frames;
  const u64 tick = armGetSystemTick();
  const unsigned long frames = (unsigned long)dcr_gl_frames();
  const double fps = last_tick ? (double)(frames - last_frames) * 1e9 / (double)armTicksToNs(tick - last_tick) : 0.0;
  last_tick = tick;
  last_frames = frames;
  char rate[24] = "";
  if (fps > 0.0)
    snprintf(rate, sizeof rate, " (%.1f fps)", fps);
  debugPrintf("[game] %lu frames%s, %d Java objects\n", frames, rate, jni_live_objects());
  dcr_boost_report();
  gw_gl_report();
  gw_gltrace_report();
}

/* ------------------------------------------------------------ the movies */
/* Played by gw_video.c on this thread, nothing of the engine running in
 * between (on Android an activity plays it over the paused game). A button
 * or a new touch skips it; the HOME menu holds it where it is. */
static void play_movie(void) {
  if (gw_java_take_skipped_movie() && g_engine_up) {
    /* not played: the game still sees its activity go away and come back */
    if (g_n.ViewPause)
      g_n.ViewPause(ENV, g_cls_view);
    if (g_n.ViewResume)
      g_n.ViewResume(ENV, g_cls_view);
    gw_java_movie_shown();
    debugPrintf("[game] movie skipped: the game paused and resumed as after one\n");
  }
  if (!gw_video_pending())
    return;
  const int engine = g_engine_up;
  if (engine) {
    if (g_n.ViewPause)
      g_n.ViewPause(ENV, g_cls_view);
    release_all_fingers();
  }
  if (gw_video_begin()) {
    s32 touching = 0;
    HidTouchScreenState st;
    memset(&st, 0, sizeof st);
    if (hidGetTouchScreenStates(&st, 1))
      touching = st.count;
    while (gw_video_active() && !gw_quit_requested() && !rt_exit_requested() && appletMainLoop()) {
      rt_applet_poll();
      if (!rt_focused()) {
        /* HOME / sleep: the movie holds (its clock leaves this time out) */
        svcSleepThread(20000000ll);
        continue;
      } else {
        u64 down = 0;
        for (int s = 0; s < RT_PAD_SLOTS; s++) {
          padUpdate(&g_pads[s]);
          down |= padGetButtonsDown(&g_pads[s]);
        }
        if (down)
          gw_video_skip();
        memset(&st, 0, sizeof st);
        if (hidGetTouchScreenStates(&st, 1)) {
          if (st.count > touching)
            gw_video_skip();
          touching = st.count;
        }
      }
      gw_video_draw();
      b_eglSwapBuffers(g_dpy, g_surf);
    }
    gw_video_end();
    debugPrintf("[game] movie over, the game goes on\n");
    log_flush_ring();
  }
  gw_java_movie_shown();
  /* the buttons that skipped it are not the game's */
  for (int s = 0; s < RT_PAD_SLOTS; s++)
    padUpdate(&g_pads[s]);
  if (engine && g_n.ViewResume)
    g_n.ViewResume(ENV, g_cls_view);
}

/* ------------------------------------------------------------ frame pace */
/* On Android GameRenderer.onDrawFrame sleeps after nativeRender until 50 ms
 * have passed since it started: the game ran at 20 frames a second at most.
 * Application::Update moves the game by the milliseconds its timer says
 * passed (gettimeofday), so the port runs at every refresh by default
 * ([game] frame_ms 0, same speed: checked on hardware). With frame_ms set,
 * each frame starts at the next mark of that many ms: the swap
 * still waits for the screen's refresh. After a long frame (loading) the
 * marks start again from now instead of hurrying to catch up. */
static void frame_pace(void) {
  const int ms = dcr_config()->frame_ms;
  if (ms <= 0)
    return;
  static u64 deadline_ns;
  const u64 step = (u64)ms * 1000000ull;
  u64 now = armTicksToNs(armGetSystemTick());
  if (!deadline_ns || now > deadline_ns + 2 * step)
    deadline_ns = now; /* first frame, or after a long one */
  if (now < deadline_ns) {
    svcSleepThread((s64)(deadline_ns - now));
    now = deadline_ns;
  }
  deadline_ns += step;
}

/* ----------------------------------------------------------------- run */
int gw_game_run(void) {
  egl_up();
  gw_java_init();

  /* a pad, handheld Joy-Cons included, and the touch screen */
  rt_pad_setup(8, 1);
  for (int s = 0; s < RT_PAD_SLOTS; s++)
    rt_pad_slot(&g_pads[s], s);
  g_pad_ready = 1;
  touch_init();
  buttons_load();
  hud_hooks();

  {
    char real[DCR_PATH_MAX], probe[DCR_PATH_MAX + 32];
    snprintf(probe, sizeof probe, "%s/Res.array", dcr_translate_path(GW_DATA_DIR, real, sizeof real));
    struct stat sb;
    if (stat(probe, &sb) != 0)
      debugPrintf("[game] WARNING: no game data at %s -- copy the \"gameloft\" folder to %s\n", real, dcr_game_root());
    else
      debugPrintf("[game] game data: %s\n", real);
  }

  gw_audio_init();

  /* the classes the natives belong to: the static natives get them as "this",
   * the instance ones one object of their class */
  g_cls_renderer = jni_class(GW_CLS_RENDERER)->obj;
  g_cls_game = jni_class(GW_CLS_GAME)->obj;
  g_cls_media = jni_class(GW_CLS_MEDIA)->obj;
  g_cls_view = jni_class(GW_CLS_VIEW)->obj;

  /* ---- GameRenderer.onSurfaceCreated ---- */
  /* nativeGetJNIEnv() keeps the env for every later call back into the Java */
  g_n.RendererGetEnv(ENV, g_cls_renderer);
  /* GLMediaPlayer.init(): nativeInit(0), then the sound counts */
  if (g_n.MediaInit) {
    g_n.MediaInit(ENV, g_cls_media, 0);
    const jint sounds = g_n.MediaTotalSounds ? g_n.MediaTotalSounds(ENV, g_cls_media) : 0;
    const jint same = g_n.MediaTotalSame ? g_n.MediaTotalSame(ENV, g_cls_media) : 0;
    debugPrintf("[game] GLMediaPlayer: %d sounds, %d of the same instance\n", (int)sounds, (int)same);
  }
  debugPrintf("[game] Gangstar.nativeInit(0)\n");
  g_n.GameInit(ENV, g_cls_game, 0);
  debugPrintf("[game] GameRenderer.nativeInit(1, %d, %d)\n", g_w, g_h);
  g_n.RendererInit(ENV, g_cls_renderer, 1, g_w, g_h);
  /* ---- GameRenderer.onSurfaceChanged ---- */
  if (g_n.RendererResize)
    g_n.RendererResize(ENV, g_cls_renderer, g_w, g_h);
  /* ---- the view's onResume ---- */
  if (g_n.ViewResume)
    g_n.ViewResume(ENV, g_cls_view);
  g_engine_up = 1;
  debugPrintf("[game] the engine is up (window %dx%d)\n", g_w, g_h);
  log_flush_ring();

  dcr_watchdog_start();

  u64 last_report = armGetSystemTick();
  int first = 1;
  unsigned long quiet_at = 0;
  while (!gw_quit_requested() && !rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll(); /* focus, freezes: port_focus_lost/gained, port_process_frozen */
    if (!rt_focused()) {
      svcSleepThread(50000000ll);
      continue;
    }
    play_movie(); /* GLMediaPlayer.loadMovie, if the last frame asked for one */
    frame_pace(); /* GameRenderer.onDrawFrame's Thread.sleep(50 - the frame's time) */
    touch_echo(); /* before this frame's input: the downs of the last frame */
    pad_poll();
    touch_poll();
    g_n.RendererRender(ENV, g_cls_renderer); /* onDrawFrame */
    pointer_draw();
    b_eglSwapBuffers(g_dpy, g_surf);

    const unsigned long frames = (unsigned long)dcr_gl_frames();
    if (first) {
      first = 0;
      dcr_boost_launch_end();
      debugPrintf("[game] first frame presented\n");
      quiet_at = frames + 180;
    }
    /* From ~3 s after the first picture the log goes to a RAM ring (util.c),
     * written out every 10 s and by the watchdog. */
    if (quiet_at && frames >= quiet_at) {
      quiet_at = 0;
      log_set_quiet(1);
    }
    const u64 now = armGetSystemTick();
    if (armTicksToNs(now - last_report) >= 10000000000ull) {
      last_report = now;
      report();
      log_flush_ring();
    }
  }

  /* ---- onPause, onDestroy ---- */
  debugPrintf("[game] leaving (%s)\n", gw_quit_requested() ? "the game quit" : "closed from the system");
  log_set_quiet(0);
  rt_applet_stop();
  if (g_n.RendererDone)
    g_n.RendererDone(ENV, g_cls_renderer);
  gw_audio_shutdown();
  egl_down();
  debugPrintf("[game] closed\n");
  log_flush_ring();
  return 0;
}

/* Gangstar.Exit() (gw_java.c): System.exit, from inside nativeRender. The
 * engine is not asked to finish (it is mid-frame); the port's own parts are. */
void gw_game_quit_now(void) {
  debugPrintf("[game] leaving (the game quit)\n");
  log_set_quiet(0);
  rt_applet_stop();
  gw_audio_shutdown();
  egl_down();
  debugPrintf("[game] closed\n");
  log_flush_ring();
  exit(0);
}
