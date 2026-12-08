/* gw.h -- the Gangstar: West Coast Hustle side of the port: the pieces
 * that stand in for the game's Java (the activity, its GLSurfaceView renderer,
 * the sound player), talking to each other. MIT. */
#ifndef GW_H
#define GW_H
#include <stddef.h>
#include <stdint.h>

#include "jni.h"

/* ------------------------------------------------------------ the library */
/* The natives libsanangeles.so exports: (env, class, args...), all static
 * methods. NULL when the library lacks one. Signatures from the APK's
 * classes.dex; argument meanings from the Java that calls them. gw_loader.c
 * fills this in. */
typedef struct {
  /* GameRenderer */
  void (*RendererGetEnv)(void *env, void *cls); /* keeps the JNIEnv: first of all */
  /* nativeInit(1, display width, display height) */
  void (*RendererInit)(void *env, void *cls, jint one, jint w, jint h);
  void (*RendererResize)(void *env, void *cls, jint w, jint h);
  void (*RendererRender)(void *env, void *cls);
  void (*RendererDone)(void *env, void *cls);
  /* GameGLSurfaceView: nativeOnTouch(pointer id, action 1 down / 0 up /
   * 2 move, x, y), x and y in the display's pixels */
  void (*Touch)(void *env, void *cls, jint id, jint action, jint x, jint y);
  void (*ViewPause)(void *env, void *cls);
  void (*ViewResume)(void *env, void *cls);
  /* Gangstar (the activity) */
  void (*GameInit)(void *env, void *cls, jint zero);
  void (*KeyDown)(void *env, void *cls, jint code);
  void (*KeyUp)(void *env, void *cls, jint code);
  jint (*CanInterrupt)(void *env, void *cls);
  void (*Accelerometer)(void *env, void *cls, float x, float y, float z);
  /* GLMediaPlayer */
  void (*MediaInit)(void *env, void *cls, jint zero);
  jint (*MediaTotalSounds)(void *env, void *cls);
  jint (*MediaTotalSame)(void *env, void *cls);
  void (*MediaSetStopOnMusic)(void *env, void *cls, jint on);
} HxNatives;

extern HxNatives g_n;

int gw_load_engine(void);        /* load, relocate, resolve, map the module; 0 on success */
void gw_run_constructors(void);
/* an export of libsanangeles.so, or 0 */
uintptr_t gw_engine_sym(const char *name);
int gw_engine_write_word(uint32_t *addr, uint32_t value);
void gw_shims_install(void);

/* ---------------------------------------------------------- the Java side */
void gw_java_init(void);
int gw_quit_requested(void);
int gw_language(void); /* the game's number for [game] language */
void gw_java_movie_shown(void); /* a movie just ended: its repeated requests are ignored */
int gw_java_take_skipped_movie(void); /* 1 once after a movie asked for and not played */

/* ------------------------------------------------------------- the game */
int gw_game_run(void);
void gw_game_quit_now(void) __attribute__((noreturn));

/* ------------------------------------------------------------- sound */
/* gw_audio.c: GLMediaPlayer, through audout. The Java plays a sound id from
 * /sdcard/gameloft/games/gangstar/raw_NNN.ogg either through its SoundPool
 * (loadSound / playSound(id, instance, volume): several instances of a sound
 * at once) or through one MediaPlayer per id (the "Big" calls: music, long
 * sounds). Here both are voices keyed by (kind, key): GW_SND keys are
 * id * GW_INST + instance, GW_MUS keys the id. */
enum { GW_SND = 0, GW_MUS = 1 };
#define GW_INST 8
int gw_audio_init(void);
void gw_audio_shutdown(void);
void gw_audio_pause(int paused);          /* HOME: everything holds */
void gw_audio_register(int kind, int id, const char *path);
void gw_audio_unregister(int kind, int id);
int gw_audio_loaded(int kind, int id);
void gw_audio_play(int kind, int id, int loop);
void gw_audio_stop(int kind, int id);
void gw_audio_pause_id(int kind, int id, int paused);
int gw_audio_playing(int kind, int id);   /* started, not over, not paused */
int gw_audio_paused(int kind, int id);
void gw_audio_stop_all(int kind);
void gw_audio_set_volume(int kind, int id, float volume); /* id < 0: every one */
int gw_audio_duration_ms(int kind, int id);

/* ------------------------------------------------------------- the movies */
/* gw_video.c: the intro (MP4), played by FFmpeg
 * between the engine's frames */
void gw_video_request(const char *name);
int gw_video_pending(void);
int gw_video_begin(void);  /* 1: playing */
int gw_video_active(void);
void gw_video_skip(void);
void gw_video_draw(void);  /* one frame's picture, before the swap */
void gw_video_end(void);
void gw_video_mix(int16_t *out, int frames, int out_rate, float gain); /* from the mixer */

/* ------------------------------------------------------------- the data */
/* gw_res.c: a file of the APK (res/raw/...) or of the game's .pak archives,
 * whole, in a malloc'ed buffer; NULL if there is none */
uint8_t *gw_apk_read(const char *entry, size_t *len);
/* a movie the game names (".../data/video/x.mp4") as a file on the SD card:
 * itself if it is there, else taken out of the .pak that holds it into
 * <game folder>/cache/; 0 when found */
int gw_movie_file(const char *name, char *out, size_t cap);

/* ------------------------------------------------------------- GL */
void gw_gltrace_report(void);           /* gw_gltrace.c */
uintptr_t gw_gltrace_wrap(const char *name, uintptr_t real);
void gw_gl_set_window(int w, int h);    /* gw_gl.c */
void gw_gl_report(void);


#endif /* GW_H */
