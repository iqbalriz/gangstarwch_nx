/* gw_audio.c -- the game's GLMediaPlayer, played through audout.
 *
 * Gameloft's Java makes one android.media.MediaPlayer per sound and one per
 * music, from the file the library names (loadSound / loadMusic(id, path));
 * sounds and musics are two id ranges. playSound / playMusic(id, loop) start
 * one from its beginning (looping or not), pause / resume / stop act on it,
 * isMediaPlaying(id) / isMusicPlaying(id) tell whether it still plays (the
 * library polls that), setSoundVolume(id, v) sets one sound's volume and
 * setMusicVolume(v) every music's. Answered here (gw_java.c routes the calls):
 * a voice decodes its ogg as it plays (stb_vorbis, a short chunk at a time),
 * and the runtime's mixer pump (rt_audout.c) sums the playing voices,
 * resampled to the device's 48 kHz. "Loaded" is only the name: a file is
 * opened when it plays. MIT (stb_vorbis: public domain / MIT, Sean Barrett).
 */
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.h"

#include "gw.h"
#include "config.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "rt_audout.h"
#include "util.h"

#define MAX_VOICES 24
#define MAX_IDS 4096
#define CHUNK 2048 /* frames decoded at a time */


typedef struct {
  int used;
  int kind, id, inst;
  stb_vorbis *vb;
  int ch, rate, loop, paused;
  float gain;
  double pos, step; /* in source frames, relative to buf[0]; source frames per output frame */
  int n;            /* frames in buf */
  uint32_t age;
  int16_t buf[(CHUNK + 1) * 2];
} Voice;

static Voice g_voices[MAX_VOICES];
static char *g_name[2][MAX_IDS]; /* loadSound / loadMusic's path */
static float g_vol[2][MAX_IDS];   /* setSoundVolume(id) / setMusicVolume */
static Mutex g_lock;
static uint32_t g_started;
static unsigned g_out_rate = 48000;
static float g_master = 1.0f;
static int g_ready;

#define LOG(...)                       \
  do {                                 \
    if (dcr_config()->log_sound)       \
      debugPrintf("[audio] " __VA_ARGS__); \
  } while (0)

static int id_ok(int kind, int id) { return (kind == GW_SND || kind == GW_MUS) && id >= 0 && id < MAX_IDS && g_name[kind][id]; }

static void voice_free(Voice *v) {
  if (v->vb)
    stb_vorbis_close(v->vb);
  v->vb = NULL;
  v->used = 0;
}

/* the next chunk of the ogg, the last frame kept in front for the interpolation */
static int refill(Voice *v) {
  const int ch = v->ch;
  int base = 0;
  if (v->n > 0) {
    memcpy(v->buf, v->buf + (size_t)(v->n - 1) * ch, sizeof(int16_t) * ch);
    base = 1;
  }
  int got = stb_vorbis_get_samples_short_interleaved(v->vb, ch, v->buf + base * ch, CHUNK * ch);
  if (got == 0 && v->loop && stb_vorbis_seek_start(v->vb))
    got = stb_vorbis_get_samples_short_interleaved(v->vb, ch, v->buf + base * ch, CHUNK * ch);
  if (got == 0)
    return 0;
  if (base)
    v->pos -= (double)(v->n - 1);
  else
    v->pos = 0;
  v->n = base + got;
  return 1;
}

static void mix(int16_t *out, int frames, void *ud) {
  (void)ud;
  static int32_t acc[RT_AUDOUT_FRAMES * 2];
  memset(acc, 0, sizeof(int32_t) * (size_t)frames * 2);
  mutexLock(&g_lock);
  for (int k = 0; k < MAX_VOICES; k++) {
    Voice *v = &g_voices[k];
    if (!v->used || v->paused)
      continue;
    const float g = g_vol[v->kind][v->id] * g_master * 0.8f;
    for (int f = 0; f < frames; f++) {
      while ((int)v->pos + 1 >= v->n) {
        if (!refill(v)) {
          voice_free(v);
          goto next;
        }
      }
      const int i0 = (int)v->pos;
      const float t = (float)(v->pos - (double)i0);
      float l, r;
      if (v->ch == 2) {
        l = v->buf[i0 * 2] + (v->buf[i0 * 2 + 2] - v->buf[i0 * 2]) * t;
        r = v->buf[i0 * 2 + 1] + (v->buf[i0 * 2 + 3] - v->buf[i0 * 2 + 1]) * t;
      } else {
        l = r = v->buf[i0] + (v->buf[i0 + 1] - v->buf[i0]) * t;
      }
      acc[f * 2] += (int32_t)lrintf(l * g);
      acc[f * 2 + 1] += (int32_t)lrintf(r * g);
      v->pos += v->step;
    }
  next:;
  }
  mutexUnlock(&g_lock);
  for (int i = 0; i < frames * 2; i++)
    out[i] = (int16_t)(acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
  gw_video_mix(out, frames, (int)g_out_rate, g_master); /* the logo movie's sound, if it plays */
}

int gw_audio_init(void) {
  mutexInit(&g_lock);
  for (int k = 0; k < 2; k++)
    for (int i = 0; i < MAX_IDS; i++)
      g_vol[k][i] = 1.0f;
  g_master = (float)dcr_config()->volume / 100.0f;
  if (rt_audout_open() != 0)
    return -1;
  g_out_rate = rt_audout_rate();
  if (rt_audout_pump_start(mix, NULL, 0x2A, -2) != 0) {
    debugPrintf("[audio] mixer thread -- no sound\n");
    return -1;
  }
  g_ready = 1;
  debugPrintf("[audio] %d voices, mixed at %u Hz, volume %d%%\n", MAX_VOICES, g_out_rate, dcr_config()->volume);
  return 0;
}

void gw_audio_shutdown(void) {
  if (!g_ready)
    return;
  g_ready = 0;
  rt_audout_pump_stop();
  rt_audout_close();
  mutexLock(&g_lock);
  for (int i = 0; i < MAX_VOICES; i++)
    if (g_voices[i].used)
      voice_free(&g_voices[i]);
  mutexUnlock(&g_lock);
}

void gw_audio_pause(int paused) {
  if (g_ready)
    rt_audout_pause(paused);
}

/* with g_lock held */
static Voice *find(int kind, int id) {
  for (int i = 0; i < MAX_VOICES; i++) {
    Voice *v = &g_voices[i];
    if (v->used && v->kind == kind && v->id == id)
      return v;
  }
  return NULL;
}

/* loadSound / loadMusic(id, path): the full path of an .ogg
 * (/sdcard/gameloft/games/gangstar/raw_000.ogg); a relative one is the data
 * folder's */
void gw_audio_register(int kind, int id, const char *path) {
  if ((kind != GW_SND && kind != GW_MUS) || id < 0 || id >= MAX_IDS || !path)
    return;
  char buf[DCR_PATH_MAX];
  if (path[0] == '/')
    snprintf(buf, sizeof buf, "%s", path);
  else
    snprintf(buf, sizeof buf, "%s/%s", GW_DATA_DIR, path[0] == '.' && path[1] == '/' ? path + 2 : path);
  if (g_name[kind][id] && !strcmp(g_name[kind][id], buf))
    return;
  free(g_name[kind][id]);
  g_name[kind][id] = strdup(buf);
  LOG("%s %d = %s\n", kind == GW_MUS ? "music" : "sound", id, buf);
}

void gw_audio_unregister(int kind, int id) {
  if (!id_ok(kind, id))
    return;
  gw_audio_stop(kind, id);
  free(g_name[kind][id]);
  g_name[kind][id] = NULL;
}

int gw_audio_loaded(int kind, int id) { return id_ok(kind, id); }

static stb_vorbis *open_sound(int kind, int id, int *err) {
  char real[DCR_PATH_MAX];
  return stb_vorbis_open_filename(dcr_translate_path(g_name[kind][id], real, sizeof real), err, NULL);
}

void gw_audio_play(int kind, int id, int loop) {
  if (!g_ready || !id_ok(kind, id))
    return;
  /* The Java starts a player only when it is prepared (not yet played, or
   * over) or paused: a play while it plays does nothing, and a paused one
   * goes on from where it was. The game asks for its music every frame. */
  mutexLock(&g_lock);
  Voice *cur = find(kind, id);
  if (cur) {
    const int was_paused = cur->paused;
    cur->paused = 0;
    cur->loop = loop != 0;
    mutexUnlock(&g_lock);
    if (was_paused)
      LOG("%s %d: resumed\n", kind == GW_MUS ? "music" : "sound", id);
    return;
  }
  mutexUnlock(&g_lock);
  int err = 0;
  stb_vorbis *vb = open_sound(kind, id, &err);
  LOG("%s %d%s: %s\n", kind == GW_MUS ? "music" : "sound", id, loop ? " loop" : "", vb ? "playing" : "cannot open");
  if (!vb)
    return;
  const stb_vorbis_info info = stb_vorbis_get_info(vb);
  if (info.channels < 1 || info.channels > 2) {
    stb_vorbis_close(vb);
    return;
  }
  mutexLock(&g_lock);
  Voice *v = find(kind, id); /* one player per id: a new play restarts it */
  for (int i = 0; i < MAX_VOICES && !v; i++)
    if (!g_voices[i].used)
      v = &g_voices[i];
  if (!v) { /* all busy: the oldest sound goes (a looping one or a music last) */
    for (int i = 0; i < MAX_VOICES; i++) {
      Voice *c = &g_voices[i];
      const int ck = c->loop + c->kind * 2, vk = v ? v->loop + v->kind * 2 : 0;
      if (!v || ck < vk || (ck == vk && (int32_t)(c->age - v->age) < 0))
        v = c;
    }
  }
  voice_free(v);
  v->used = 1;
  v->kind = kind, v->id = id, v->inst = 0;
  v->vb = vb;
  v->ch = info.channels;
  v->rate = (int)info.sample_rate;
  v->loop = loop != 0;
  v->paused = 0;
  v->gain = 1.0f;
  v->pos = 0;
  v->n = 0;
  v->step = (double)v->rate / (double)g_out_rate;
  v->age = ++g_started;
  mutexUnlock(&g_lock);
}

void gw_audio_stop(int kind, int id) {
  if (!g_ready)
    return;
  mutexLock(&g_lock);
  for (Voice *v; (v = find(kind, id));)
    voice_free(v);
  mutexUnlock(&g_lock);
}

void gw_audio_pause_id(int kind, int id, int paused) {
  if (!g_ready)
    return;
  mutexLock(&g_lock);
  for (int i = 0; i < MAX_VOICES; i++) {
    Voice *v = &g_voices[i];
    if (v->used && v->kind == kind && (id < 0 || v->id == id))
      v->paused = paused;
  }
  mutexUnlock(&g_lock);
}

void gw_audio_stop_all(int kind) {
  if (!g_ready)
    return;
  mutexLock(&g_lock);
  for (int i = 0; i < MAX_VOICES; i++)
    if (g_voices[i].used && g_voices[i].kind == kind)
      voice_free(&g_voices[i]);
  mutexUnlock(&g_lock);
}

int gw_audio_playing(int kind, int id) {
  if (!g_ready)
    return 0;
  mutexLock(&g_lock);
  const Voice *v = find(kind, id);
  const int on = v && !v->paused;
  mutexUnlock(&g_lock);
  return on;
}

int gw_audio_paused(int kind, int id) {
  if (!g_ready)
    return 0;
  mutexLock(&g_lock);
  const Voice *v = find(kind, id);
  const int on = v && v->paused;
  mutexUnlock(&g_lock);
  return on;
}

void gw_audio_set_volume(int kind, int id, float volume) {
  if (kind != GW_SND && kind != GW_MUS)
    return;
  volume = volume < 0 ? 0 : volume > 1 ? 1 : volume;
  if (id < 0) {
    for (int i = 0; i < MAX_IDS; i++)
      g_vol[kind][i] = volume;
  } else if (id < MAX_IDS) {
    g_vol[kind][id] = volume;
  }
}

/* getSoundDuration(id): the sound's length in ms (MediaPlayer.getDuration) */
int gw_audio_duration_ms(int kind, int id) {
  if (!id_ok(kind, id))
    return 0;
  int err = 0;
  stb_vorbis *vb = open_sound(kind, id, &err);
  if (!vb)
    return 0;
  const stb_vorbis_info info = stb_vorbis_get_info(vb);
  const unsigned n = stb_vorbis_stream_length_in_samples(vb);
  stb_vorbis_close(vb);
  return info.sample_rate ? (int)((uint64_t)n * 1000u / info.sample_rate) : 0;
}
