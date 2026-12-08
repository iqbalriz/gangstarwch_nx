/* dcr_config.c -- Gangstar: West Coast Hustle's settings: config.ini's options, on
 * the runtime's INI engine (runtime/source/rt_cfg.c).
 *
 * Written whole on the first start, the options a newer build adds appended at
 * the end. Booleans take true/false, yes/no, on/off, 1/0. Read once at
 * start-up: changes apply the next time the game starts. MIT.
 */
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

const char *const gw_language_codes[] = {"en", "fr", "de", "es", "it", "ja"};

const int gw_render_sizes[][2] = {{800, 480}, {854, 480}, {1024, 600}, {1280, 720}};

static DcrConfig g_cfg = {
    .language = 0,
    .intro_video = 1,
    .frame_ms = 0,
    .volume = 100,
    .render_size = 0,
    .touch = 1,
    .res_w = 1280,
    .res_h = 720,
    .boost = 1,
};

const DcrConfig *dcr_config(void) { return &g_cfg; }

static const CfgOpt k_opts[] = {
    {"game", "language", "en",
     "The language the game is told the phone has: en, fr, de, es, it or ja.",
     CFG_CHOICE, "en,fr,de,es,it,ja", &g_cfg.language},
    {"game", "movies", "true",
     "Play the game's intro movie at the start. Any button or a touch skips it.\n"
     "# Off: the game goes straight on.",
     CFG_BOOL, NULL, &g_cfg.intro_video},
    {"game", "frame_ms", "0",
     "The shortest a frame may take, in ms. 0: every screen refresh (60 frames a\n"
     "# second). The game moves by the time that passed, so its speed is the same\n"
     "# at any frame rate (checked on hardware). Its Android Java waited until\n"
     "# 50 ms had passed after each frame began: 50 gives those 20 frames a second.",
     CFG_INT, NULL, &g_cfg.frame_ms, 0, 100},
    {"sound", "volume", "100", "Sound volume, 0 to 100 (the console's volume applies too).",
     CFG_INT, NULL, &g_cfg.volume, 0, 100},
    {"graphics", "render_size", "800x480",
     "The display size the game is given: it draws its 3D, menus and HUD for it,\n"
     "# and the Switch scales the picture to the screen. 800x480 is the phone this\n"
     "# build was made for; 854x480, 1024x600 and 1280x720 are other phones' sizes\n"
     "# (sharper or filling the screen, but the menus may not fit them).",
     CFG_CHOICE, "800x480,854x480,1024x600,1280x720", &g_cfg.render_size},
    {"controls", "touch_screen", "true",
     "The touch screen plays the game (handheld mode).", CFG_BOOL, NULL, &g_cfg.touch},
    CFG_ROW_RESOLUTION("auto",
                       "Output resolution: 720, 1080 or auto (1080 if docked when the game\n"
                       "# starts). The game's picture (render_size) is scaled to it."),
    CFG_ROW_BOOST("CPU at 1785 MHz while the game starts (until its first picture).", &g_cfg.boost),
    CFG_ROW_GL_SELFTEST(&g_cfg.gl_selftest),
    CFG_ROW_BOOT_LOG("Show the start-up log on screen at every launch. Off: the log appears only\n"
                     "# while something is being set up (first launch, a new APK or NRO).",
                     &g_cfg.boot_log),
    CFG_ROW_LOG_JNI("Write every Java method the game calls to debug.log (for bug reports).", &g_cfg.log_jni),
    {"debug", "log_input", "false",
     "Write the game's touches and keys to debug.log (for bug reports).",
     CFG_BOOL, NULL, &g_cfg.log_input},
    {"debug", "log_sound", "false",
     "Write every sound the game loads and plays to debug.log (for bug reports).",
     CFG_BOOL, NULL, &g_cfg.log_sound},
    {"debug", "log_file_access", "false",
     "Write the game's file openings to debug.log, with the SD card path they became\n"
     "# (for bug reports; makes the log long).",
     CFG_BOOL, NULL, &g_cfg.log_files},
    {"debug", "gl_trace", "false",
     "Check every OpenGL call for errors and write the failing ones (their name and\n"
     "# arguments) to debug.log (for bug reports; it slows the game a little).",
     CFG_BOOL, NULL, &g_cfg.gl_trace},
    /* [config] version = 1: the engine's row, last (CfgTable.version) */
};

static void apply(void) {
  const RtConfig *rt = rt_config(); /* the resolution: rt_cfg.c sets the window to it */
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;
  const int docked = appletGetOperationMode() == AppletOperationMode_Console;
  debugPrintf("[config] %dx%d (%s, %s); language %s, render size %s, touch %s, CPU boost %s\n", g_cfg.res_w,
              g_cfg.res_h, rt_config_get("display", "resolution"), docked ? "docked" : "handheld",
              gw_language_codes[g_cfg.language], rt_config_get("graphics", "render_size"),
              g_cfg.touch ? "on" : "off", g_cfg.boost ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
