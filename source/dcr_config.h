/* dcr_config.h -- the user's settings, from <game folder>/config.ini (dcr_config.c). */
#ifndef DCR_USER_CONFIG_H
#define DCR_USER_CONFIG_H

typedef struct {
  int language;      /* [game] language: index into gw_language_codes[] */
  int intro_video;   /* [game] movies: play the intro */
  int frame_ms;      /* [game] frame_ms: the shortest frame (the Java's 50 ms limiter) */
  int volume;        /* [sound] volume, 0..100 */
  int render_size;   /* [graphics] render_size: index into gw_render_sizes[] */
  int touch;         /* [controls] touch_screen */
  int res_w, res_h;  /* [display] resolution */
  int boost;         /* [performance] boost_cpu_when_loading */
  int gl_selftest;   /* [debug] gl_selftest */
  int boot_log;      /* [debug] boot_log_on_screen */
  int log_jni;       /* [debug] log_java_calls */
  int log_input;     /* [debug] log_input */
  int log_sound;     /* [debug] log_sound */
  int log_files;     /* [debug] log_file_access */
  int gl_trace;      /* [debug] gl_trace */
} DcrConfig;

/* The options' language codes, in their order; gw_language() turns one into
 * the game's own number (what Gangstar.detectPhoneLang() returns). */
extern const char *const gw_language_codes[];

/* [graphics] render_size's sizes, in its order: the size the game is told
 * its display is (it draws and takes touches at that size). */
extern const int gw_render_sizes[][2];

/* Read config.ini (writing it with the defaults, or adding missing options,
 * first). Early in main(); the defaults hold until then. */
void dcr_config_load(void);
const DcrConfig *dcr_config(void);

#endif
