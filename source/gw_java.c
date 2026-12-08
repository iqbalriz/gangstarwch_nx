/* gw_java.c -- the Java side of Gangstar: West Coast Hustle, as the library
 * sees it.
 *
 * Gameloft's Java (Gangstar, GameRenderer, GLMediaPlayer, the installer and
 * its licence screens) does not run here: gw_game.c does what the activity
 * and the renderer did. What the LIBRARY calls back through JNI is small, all
 * of it static methods:
 *
 *   Gangstar       the phone's language, the full version state, the launch
 *                  counter, the browser, the pause notice
 *   GLMediaPlayer  the sound (a SoundPool and one MediaPlayer per "big"
 *                  sound) and the intro movie
 *
 * The answers are those of the full game on a phone with no network. Anything
 * else the library asks for is logged once as unhandled (jni_core.c): that
 * list is the to-do list. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "gw.h"
#include "config.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "jni.h"
#include "rt_applet.h"
#include "util.h"

#define H(fn) static jvalue fn(JObj *self, const jvalue *a, const JMethod *m)

static int g_quit;

int gw_quit_requested(void) { return g_quit; }

/* Gangstar.detectPhoneLang(): eng 0, fra 1, deu 2, spa 3, ita 4, jpn 5
 * (anything else 0); gw_language_codes[] is in that order. */
int gw_language(void) {
  const int i = dcr_config()->language;
  return i >= 0 && i < 6 ? i : 0;
}

H(h_lang) { return jv_i(gw_language()); }

/* Gangstar.Exit(): System.exit -- the game's own quit. System.exit does
 * not return, and the game counts on that: back in its update it ran objects
 * it had already freed (hardware: a jump to 0x18 from Application::_Update).
 * So the port closes here and now. */
H(h_exit) {
  debugPrintf("[java] Exit(): closing the game\n");
  g_quit = 1;
  gw_game_quit_now();
  return jv_none();
}

/* getVersionMode(): the SharedPreferences' "playMode", which unlockDemo()
 * sets to 1 (the bought game; 0 is the demo): always 1 here */
H(h_version_mode) { return jv_i(1); }

/* getNumLaunch(): "lastNumOfLaunchs", counted up at each start (the Java's
 * encreaseNumLaunch()); kept in <game folder>/launches.txt. */
static int g_launches = -1;

static void launches_path(char *out, size_t cap) { snprintf(out, cap, "%s/launches.txt", dcr_game_root()); }

static int launches_get(void) {
  if (g_launches < 0) {
    char p[DCR_PATH_MAX];
    launches_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    g_launches = 0;
    if (f) {
      if (fscanf(f, "%d", &g_launches) != 1 || g_launches < 0)
        g_launches = 0;
      fclose(f);
    }
  }
  return g_launches;
}

static void launches_set(int n) {
  g_launches = n;
  char p[DCR_PATH_MAX];
  launches_path(p, sizeof p);
  FILE *f = fopen(p, "w");
  if (f) {
    fprintf(f, "%d\n", n);
    fclose(f);
  }
}

H(h_num_launch) { return jv_i(launches_get()); }

/* ------------------------------------------------------------ GLMediaPlayer */
/* Every sound id is a file: raw_NNN.ogg in the data folder (loadSoundBig
 * builds "raw_" + the id with three digits; the SoundPool loads the same
 * files). */
static int snd_key(const jvalue *a) {
  const int inst = a[1].i;
  return a[0].i * GW_INST + (inst >= 0 && inst < GW_INST ? inst : 0);
}

static void snd_name(int kind, int key, int id) {
  if (gw_audio_loaded(kind, key))
    return;
  char path[96];
  snprintf(path, sizeof path, GW_DATA_DIR "/raw_%03d.ogg", id);
  gw_audio_register(kind, key, path);
}

static const char *arg_str(const jvalue *a, int i) { return a[i].l ? jni_utf(a[i].l) : NULL; }

/* the SoundPool: (id, instance[, ...]) */
H(h_snd_load) { snd_name(GW_SND, snd_key(a), a[0].i); return jv_none(); }
/* isSoundLoaded(id, instance): -1 while it is not, 1 once it is (here: a
 * name is known; the file opens when it plays) */
H(h_snd_loaded) { return jv_i(gw_audio_loaded(GW_SND, snd_key(a)) ? 1 : -1); }
H(h_snd_unload) { gw_audio_unregister(GW_SND, snd_key(a)); return jv_none(); }
/* playSound(id, instance, volume): from the start, once */
H(h_snd_play) {
  const int key = snd_key(a);
  snd_name(GW_SND, key, a[0].i);
  gw_audio_set_volume(GW_SND, key, a[2].f);
  gw_audio_stop(GW_SND, key);
  gw_audio_play(GW_SND, key, 0);
  return jv_none();
}
H(h_snd_stop) { gw_audio_stop(GW_SND, snd_key(a)); return jv_none(); }
H(h_snd_pause) { gw_audio_pause_id(GW_SND, snd_key(a), 1); return jv_none(); }
H(h_snd_resume) { gw_audio_pause_id(GW_SND, snd_key(a), 0); return jv_none(); }
H(h_snd_volume) { gw_audio_set_volume(GW_SND, snd_key(a), a[2].f); return jv_none(); }
H(h_snd_reset) { gw_audio_stop(GW_SND, snd_key(a)); return jv_none(); }

/* the MediaPlayers: (id[, ...]) */
H(h_big_load) { snd_name(GW_MUS, a[0].i, a[0].i); return jv_none(); }
H(h_big_loaded) { return jv_i(gw_audio_loaded(GW_MUS, a[0].i) ? 1 : 0); }
H(h_big_unload) { gw_audio_unregister(GW_MUS, a[0].i); return jv_none(); }
/* playSoundBig(id, volume, loop): a playing one goes on (the Java starts its
 * player only when it is prepared, paused or over) */
H(h_big_play) {
  snd_name(GW_MUS, a[0].i, a[0].i);
  gw_audio_set_volume(GW_MUS, a[0].i, a[1].f);
  gw_audio_play(GW_MUS, a[0].i, a[2].z);
  return jv_none();
}
H(h_big_stop) { gw_audio_stop(GW_MUS, a[0].i); return jv_none(); }
H(h_big_pause) { gw_audio_pause_id(GW_MUS, a[0].i, 1); return jv_none(); }
H(h_big_resume) { gw_audio_pause_id(GW_MUS, a[0].i, 0); return jv_none(); }
H(h_big_volume) { gw_audio_set_volume(GW_MUS, a[0].i, a[1].f); return jv_none(); }
/* isMediaPlaying(id): the big sound id still plays */
H(h_big_playing) { return jv_i(gw_audio_playing(GW_MUS, a[0].i)); }

H(h_pause_all) {
  gw_audio_pause_id(GW_SND, -1, 1);
  gw_audio_pause_id(GW_MUS, -1, 1);
  return jv_none();
}
H(h_stop_all) {
  gw_audio_stop_all(GW_SND);
  gw_audio_stop_all(GW_MUS);
  return jv_none();
}
H(h_stop_pool) { gw_audio_stop_all(GW_SND); return jv_none(); }
H(h_stop_big) { gw_audio_stop_all(GW_MUS); return jv_none(); }

/* GLMediaPlayer.loadMovie(name[, hide buttons]): MyVideoView plays
 * /sdcard/gameloft/games/gangstar/<name> over the paused game on Android:
 * the intro. IsVideoPlayDone() is 0 from then until it is over. Played by
 * the frame loop before the next frame (gw_video.c). A request for the movie
 * played last, while the requests keep coming (less than 5 s apart), is the
 * same request and is not played again. */
static char g_movie_last[256];
static u64 g_movie_tick;
static int g_movie_skipped;
static int g_movie_done = 1;

/* the frame loop, after a movie was shown: its requests count from here */
void gw_java_movie_shown(void) {
  g_movie_tick = armGetSystemTick();
  g_movie_done = 1;
}

H(h_movie_done) { return jv_z(g_movie_done); }

H(h_movie) {
  char *last = g_movie_last;
  const char *name = arg_str(a, 0);
  const u64 now = armGetSystemTick();
  const int again = name && !strcmp(name, last) && armTicksToNs(now - g_movie_tick) < 5000000000ull;
  g_movie_tick = now;
  if (again)
    return jv_none();
  snprintf(last, sizeof g_movie_last, "%s", name ? name : "");
  g_movie_done = 0;
  char full[256];
  if (name && name[0] != '/') {
    snprintf(full, sizeof full, GW_DATA_DIR "/%s", name);
    name = full;
  }
  debugPrintf("[java] loadMovie(%s)%s\n", name ? name : "?", dcr_config()->intro_video ? "" : ": skipped");
  if (name && dcr_config()->intro_video)
    gw_video_request(name);
  else
    g_movie_skipped = 1;
  return jv_none();
}

/* A movie not played ([game] movies off) still pauses and resumes the game,
 * as MyVideoView's activity does on Android: the game waits on the title's
 * black screen for that resume. The frame loop asks once per movie. */
int gw_java_take_skipped_movie(void) {
  const int s = g_movie_skipped;
  g_movie_skipped = 0;
  return s;
}

#define GAME GW_CLS_GAME
#define REN GW_CLS_RENDERER
#define MP GW_CLS_MEDIA

const JMethodDef jni_method_defs[] = {
    {GAME, "Exit", "()V", h_exit},
    {GAME, "detectPhoneLang", NULL, h_lang},
    {GAME, "getVersionMode", NULL, h_version_mode},
    {GAME, "unlockDemo", NULL, jni_h_void},
    {GAME, "getNumLaunch", NULL, h_num_launch},
    {GAME, "openBrowser", NULL, jni_h_void},
    {GAME, "notifyPaused", NULL, jni_h_void},
    {GAME, "sendAppToBackground", NULL, jni_h_void}, /* the HOME button does that here */
    {MP, "loadSound", NULL, h_snd_load},
    {MP, "isSoundLoaded", NULL, h_snd_loaded},
    {MP, "unloadSound", NULL, h_snd_unload},
    {MP, "playSound", NULL, h_snd_play},
    {MP, "stopSound", NULL, h_snd_stop},
    {MP, "pauseSound", NULL, h_snd_pause},
    {MP, "resumeSound", NULL, h_snd_resume},
    {MP, "setVolume", NULL, h_snd_volume},
    {MP, "setPitch", NULL, jni_h_void},
    {MP, "resetSound", NULL, h_snd_reset},
    {MP, "loadSoundBig", NULL, h_big_load},
    {MP, "isSoundLoadedBig", NULL, h_big_loaded},
    {MP, "unloadSoundBig", NULL, h_big_unload},
    {MP, "playSoundBig", NULL, h_big_play},
    {MP, "stopSoundBig", NULL, h_big_stop},
    {MP, "pauseSoundBig", NULL, h_big_pause},
    {MP, "resumeSoundBig", NULL, h_big_resume},
    {MP, "setVolumeBig", NULL, h_big_volume},
    {MP, "isMediaPlaying", NULL, h_big_playing},
    {MP, "pauseAllSounds", NULL, h_pause_all},
    {MP, "stopAllSounds", NULL, h_stop_all},
    {MP, "unloadAllSounds", NULL, h_stop_all},
    {MP, "stopAllPool", NULL, h_stop_pool},
    {MP, "stopAllBig", NULL, h_stop_big},
    {MP, "destroySoundPool", NULL, jni_h_void},
    {MP, "initSoundPoolArray", NULL, jni_h_void},
    {MP, "loadMovie", NULL, h_movie},
    {MP, "IsVideoPlayDone", NULL, h_movie_done},
    {MP, "ResumeMovie", NULL, jni_h_void},
    {NULL, NULL, NULL, NULL},
};

const JFieldDef jni_field_defs[] = {
    {NULL, NULL, NULL, 0, NULL},
};

const char *const jni_class_supers[][2] = {
    {NULL, NULL},
};

/* The game's own dex has no optional classes the library probes for. */
const char *const jni_missing_classes[] = {
    NULL,
};

void gw_java_init(void) {
  jni_init();
  launches_set(launches_get() + 1); /* onCreate: encreaseNumLaunch() */
  debugPrintf("[java] JNI up\n");
}
