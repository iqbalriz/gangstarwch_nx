/* gw_gl.c -- the GL calls this port looks at on their way to the driver.
 *
 * Gangstar is told the window's real size, so its glViewport and glScissor
 * are right as they are. Its data is the Adreno build's: every texture is a
 * DDS file (named .tga) holding AMD ATC, which no Switch driver takes. The
 * engine (CCommonGLTexture's loadATCTexture) uploads them compressed when the
 * driver lists GL_AMD_compressed_ATC_texture; here they are decoded (the ATC
 * and S3TC decoder comes from the Gangstar Miami port; a PVRTC path from the
 * Sandstorm port stays for a compressed PVR upload should one come):
 *
 *   glGetString             GL_AMD_compressed_ATC_texture and
 *                           GL_IMG_texture_compression_pvrtc added to the
 *                           extensions; each string logged once
 *   glCompressedTexImage2D  ATC / S3TC / PVRTC levels decoded to RGBA8 and
 *                           uploaded with glTexImage2D (the mip chain ended
 *                           at the last level given); other formats go to the
 *                           driver
 *   glTexImage2D            counted, and the first of each format logged
 *   glLightfv               light colours clamped to 0..1, as the phones did
 *
 * The runtime calls port_gl_wrap for every gl function the engine looks up;
 * whatever is not changed here goes to gw_gltrace.c ([debug] gl_trace). MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "gw.h"
#include "dcr_config.h"
#include "gl_layer.h"
#include "util.h"

#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_EXTENSIONS 0x1F03
#define GL_BGRA_EXT 0x80E1
#define GL_COMPRESSED_RGB_S3TC_DXT1 0x83F0
#define GL_COMPRESSED_RGBA_S3TC_DXT1 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5 0x83F3
#define GL_ATC_RGB_AMD 0x8C92
#define GL_ATC_RGBA_EXPLICIT_ALPHA_AMD 0x8C93
#define GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD 0x87EE

typedef void (*TI2DFn)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef const unsigned char *(*GetStringFn)(unsigned);

typedef void (*CTI2DFn)(unsigned, int, unsigned, int, int, int, int, const void *);

static TI2DFn real_ti2d;
static CTI2DFn real_cti2d;
static GetStringFn real_getstring;
static unsigned long g_pvrtc_count;

int gw_pvrtc_decode(const uint8_t *src, size_t src_len, int w, int h, int two_bpp, uint8_t *dst);
static unsigned long g_tex_count;
static uint64_t g_tex_bytes;

/* ------------------------------------------------------------ colour blocks */
static void rgb565(uint16_t c, uint8_t *o) {
  const unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  o[0] = (uint8_t)((r << 3) | (r >> 2));
  o[1] = (uint8_t)((g << 2) | (g >> 4));
  o[2] = (uint8_t)((b << 3) | (b >> 2));
  o[3] = 255;
}

/* S3TC's colour half (8 bytes) -> 16 RGBA texels; dxt1: the three-colour
 * mode with transparent black when c0 <= c1 */
static void s3tc_color(const uint8_t *b, uint8_t out[16][4], int dxt1) {
  const uint16_t c0 = (uint16_t)(b[0] | (b[1] << 8)), c1 = (uint16_t)(b[2] | (b[3] << 8));
  uint8_t pal[4][4];
  rgb565(c0, pal[0]);
  rgb565(c1, pal[1]);
  if (!dxt1 || c0 > c1) {
    for (int k = 0; k < 3; k++) {
      pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
      pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
    }
    pal[2][3] = pal[3][3] = 255;
  } else {
    for (int k = 0; k < 3; k++)
      pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
    pal[2][3] = 255;
    pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
  }
  const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
  for (int i = 0; i < 16; i++)
    memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}

/* ATC's colour half (8 bytes). color0 is RGB555 with its top bit choosing the
 * mode, color1 RGB565 (red high, blue low, as S3TC).
 *   mode 0: c0, 5/8 c0 + 3/8 c1, 3/8 c0 + 5/8 c1, c1
 *   mode 1: black, c0 - c1/4, c0, c1 */
static void atc_color(const uint8_t *b, uint8_t out[16][4]) {
  const unsigned c0 = (unsigned)(b[0] | (b[1] << 8)), c1 = (unsigned)(b[2] | (b[3] << 8));
  uint8_t pal[4][4];
  const unsigned r0 = (c0 >> 10) & 31, g0 = (c0 >> 5) & 31, b0 = c0 & 31;
  uint8_t col0[3] = {(uint8_t)((r0 << 3) | (r0 >> 2)), (uint8_t)((g0 << 3) | (g0 >> 2)),
                     (uint8_t)((b0 << 3) | (b0 >> 2))};
  uint8_t col1[4];
  rgb565((uint16_t)c1, col1);
  if (!(c0 & 0x8000)) {
    for (int k = 0; k < 3; k++) {
      pal[0][k] = col0[k];
      pal[1][k] = (uint8_t)((5 * col0[k] + 3 * col1[k]) / 8);
      pal[2][k] = (uint8_t)((3 * col0[k] + 5 * col1[k]) / 8);
      pal[3][k] = col1[k];
    }
  } else {
    for (int k = 0; k < 3; k++) {
      const int d = (int)col0[k] - (int)col1[k] / 4;
      pal[0][k] = 0;
      pal[1][k] = (uint8_t)(d < 0 ? 0 : d);
      pal[2][k] = col0[k];
      pal[3][k] = col1[k];
    }
  }
  pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
  const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
  for (int i = 0; i < 16; i++)
    memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}

/* 4-bit explicit alpha (S3TC DXT3's, ATC explicit's) */
static void alpha_explicit(const uint8_t *b, uint8_t out[16][4]) {
  for (int i = 0; i < 16; i++) {
    const unsigned a = (b[i / 2] >> ((i & 1) * 4)) & 15;
    out[i][3] = (uint8_t)(a * 17);
  }
}

/* interpolated alpha (S3TC DXT5's, ATC interpolated's) */
static void alpha_interp(const uint8_t *b, uint8_t out[16][4]) {
  const unsigned a0 = b[0], a1 = b[1];
  uint8_t pal[8];
  pal[0] = (uint8_t)a0, pal[1] = (uint8_t)a1;
  if (a0 > a1) {
    for (int k = 1; k < 7; k++)
      pal[k + 1] = (uint8_t)(((7 - k) * a0 + k * a1) / 7);
  } else {
    for (int k = 1; k < 5; k++)
      pal[k + 1] = (uint8_t)(((5 - k) * a0 + k * a1) / 5);
    pal[6] = 0, pal[7] = 255;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; k++)
    bits |= (uint64_t)b[2 + k] << (8 * k);
  for (int i = 0; i < 16; i++)
    out[i][3] = pal[(bits >> (3 * i)) & 7];
}

/* the formats decoded here, and their slot in g_decoded (-1: not ours) */
static int fmt_slot(unsigned fmt) {
  switch (fmt) {
  case GL_COMPRESSED_RGB_S3TC_DXT1: return 0;
  case GL_COMPRESSED_RGBA_S3TC_DXT1: return 1;
  case GL_COMPRESSED_RGBA_S3TC_DXT3: return 2;
  case GL_COMPRESSED_RGBA_S3TC_DXT5: return 3;
  case GL_ATC_RGB_AMD: return 4;
  case GL_ATC_RGBA_EXPLICIT_ALPHA_AMD: return 5;
  case GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD: return 6;
  default: return -1;
  }
}
static const char *const k_fmt_name[] = {"DXT1", "DXT1A", "DXT3", "DXT5", "ATC", "ATCA explicit", "ATCA interpolated"};

/* the whole image, w x h texels (any size: partial edge blocks are clipped) */
static uint8_t *decode(unsigned fmt, int w, int h, const uint8_t *src, size_t size) {
  const int bw = (w + 3) / 4, bh = (h + 3) / 4;
  const size_t bsz = fmt == GL_COMPRESSED_RGB_S3TC_DXT1 || fmt == GL_COMPRESSED_RGBA_S3TC_DXT1 || fmt == GL_ATC_RGB_AMD
                         ? 8 : 16;
  if ((size_t)bw * (size_t)bh * bsz > size)
    return NULL;
  uint8_t *out = malloc((size_t)w * (size_t)h * 4);
  if (!out)
    return NULL;
  uint8_t tex[16][4];
  for (int by = 0; by < bh; by++)
    for (int bx = 0; bx < bw; bx++) {
      const uint8_t *b = src + ((size_t)by * bw + bx) * bsz;
      switch (fmt) {
      case GL_COMPRESSED_RGB_S3TC_DXT1:
        s3tc_color(b, tex, 1);
        for (int i = 0; i < 16; i++)
          tex[i][3] = 255;
        break;
      case GL_COMPRESSED_RGBA_S3TC_DXT1: s3tc_color(b, tex, 1); break;
      case GL_COMPRESSED_RGBA_S3TC_DXT3:
        s3tc_color(b + 8, tex, 0);
        alpha_explicit(b, tex);
        break;
      case GL_COMPRESSED_RGBA_S3TC_DXT5:
        s3tc_color(b + 8, tex, 0);
        alpha_interp(b, tex);
        break;
      case GL_ATC_RGB_AMD: atc_color(b, tex); break;
      case GL_ATC_RGBA_EXPLICIT_ALPHA_AMD:
        atc_color(b + 8, tex);
        alpha_explicit(b, tex);
        break;
      default: /* GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD */
        atc_color(b + 8, tex);
        alpha_interp(b, tex);
        break;
      }
      for (int y = 0; y < 4; y++) {
        const int py = by * 4 + y;
        if (py >= h)
          break;
        for (int x = 0; x < 4; x++) {
          const int px = bx * 4 + x;
          if (px >= w)
            break;
          memcpy(out + ((size_t)py * w + px) * 4, tex[y * 4 + x], 4);
        }
      }
    }
  return out;
}

static unsigned long g_decoded[8], g_failed;
typedef void (*TexParameteriFn)(unsigned, unsigned, int);
static TexParameteriFn real_texparameteri;
#define GL_TEXTURE_MAX_LEVEL_APPLE 0x813D

void gw_gl_set_window(int w, int h) {
  (void)w;
  (void)h;
}

#define GL_EXTENSIONS 0x1F03
static const unsigned char *w_getstring(unsigned name) {
  const unsigned char *s = real_getstring(name);
  if (name == GL_EXTENSIONS && s) {
    /* the driver's list and PVRTC, with a space at the end (Irrlicht's
     * parser drops a last name with none) */
    static char *ext;
    if (!ext) {
      const size_t n = strlen((const char *)s);
      ext = malloc(n + 48 + 32);
      if (ext)
        snprintf(ext, n + 48 + 32, "%s%sGL_AMD_compressed_ATC_texture GL_IMG_texture_compression_pvrtc ",
                 (const char *)s, n && s[n - 1] != ' ' ? " " : "");
    }
    if (ext)
      s = (const unsigned char *)ext;
  }
  static unsigned told;
  if (name >= 0x1F00 && name <= 0x1F03 && !(told & (1u << (name - 0x1F00)))) {
    told |= 1u << (name - 0x1F00);
    static const char *const k_what[] = {"vendor", "renderer", "version", "extensions"};
    debugPrintf("[gl] %s: %s\n", k_what[name - 0x1F00], s ? (const char *)s : "(null)");
  }
  return s;
}

/* bytes per texel of a glTexImage2D format/type pair (for the report) */
static unsigned texel_bytes(unsigned fmt, unsigned type) {
  if (type == 0x8363 || type == 0x8033 || type == 0x8034) /* 565, 4444, 5551 */
    return 2;
  switch (fmt) {
  case 0x1908: return 4; /* RGBA */
  case 0x1907: return 3; /* RGB */
  case 0x190A: return 2; /* LUMINANCE_ALPHA */
  default: return 1;     /* ALPHA, LUMINANCE */
  }
}

static void w_ti2d(unsigned target, int level, int ifmt, int w, int h, int border, unsigned fmt, unsigned type,
                   const void *data) {
  static unsigned seen[8][2];
  static int nseen;
  int known = 0;
  for (int i = 0; i < nseen; i++)
    if (seen[i][0] == fmt && seen[i][1] == type)
      known = 1;
  if (!known && nseen < 8) {
    seen[nseen][0] = fmt, seen[nseen][1] = type, nseen++;
    debugPrintf("[gl] first texture of format 0x%x type 0x%x (%dx%d, level %d)\n", fmt, type, w, h, level);
  }
  g_tex_count++;
  if (w > 0 && h > 0)
    g_tex_bytes += (uint64_t)w * (uint64_t)h * texel_bytes(fmt, type);
  real_ti2d(target, level, ifmt, w, h, border, fmt, type, data);
}

/* glCompressedTexImage2D: PVRTC (0x8C00 RGB 4 bpp, 0x8C01 RGB 2 bpp, 0x8C02
 * RGBA 4 bpp, 0x8C03 RGBA 2 bpp) decoded here; anything else to the driver */
static void w_cti2d(unsigned target, int level, unsigned ifmt, int w, int h, int border, int size,
                    const void *data) {
  const int slot = fmt_slot(ifmt);
  if (slot >= 0 && w > 0 && h > 0) {
    if (!real_ti2d)
      real_ti2d = (TI2DFn)dcr_gl_lookup("glTexImage2D");
    if (!real_texparameteri)
      real_texparameteri = (TexParameteriFn)dcr_gl_lookup("glTexParameteri");
    uint8_t *rgba = data ? decode(ifmt, w, h, data, (size_t)(size > 0 ? size : 0)) : NULL;
    if (rgba || !data) {
      w_ti2d(target, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
      free(rgba);
      /* The engine's compressed mip chains stop where the 4x4 blocks do:
       * Adreno's driver drew such a texture, Mesa takes it as incomplete and
       * draws the object untextured (white). The chain is ended at the last
       * level given (GL_APPLE_texture_max_level); a later level moves it on. */
      if (real_texparameteri)
        real_texparameteri(target, GL_TEXTURE_MAX_LEVEL_APPLE, level);
      if (!g_decoded[slot]++)
        debugPrintf("[gl] first %s texture (0x%x, %dx%d, level %d): decoded to RGBA\n", k_fmt_name[slot], ifmt, w, h,
                    level);
      return;
    }
    if (g_failed++ < 10)
      debugPrintf("[gl] %s texture %dx%d (%d bytes) could not be decoded\n", k_fmt_name[slot], w, h, size);
  }
  if (ifmt < 0x8C00 || ifmt > 0x8C03) {
    if (real_cti2d)
      real_cti2d(target, level, ifmt, w, h, border, size, data);
    return;
  }
  if (!real_ti2d)
    real_ti2d = (TI2DFn)dcr_gl_lookup("glTexImage2D");
  /* 2 or 4 bpp by the data's size: the engine names this game's 2 bpp
   * textures with the 4 bpp formats */
  int two = ifmt == 0x8C01 || ifmt == 0x8C03;
  {
    const int nb2 = (w / 8 > 2 ? w / 8 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    const int nb4 = (w / 4 > 2 ? w / 4 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    if (size == nb2 && size != nb4)
      two = 1;
    else if (size == nb4 && size != nb2)
      two = 0;
    if (g_pvrtc_count < 12)
      debugPrintf("[gl] PVRTC %dx%d level %d format 0x%x, %d bytes (2 bpp %d, 4 bpp %d): as %d bpp\n", w, h, level,
                  ifmt, size, nb2, nb4, two ? 2 : 4);
  }
  uint8_t *rgba = w > 0 && h > 0 ? malloc((size_t)w * h * 4) : NULL;
  if (!rgba || !data || gw_pvrtc_decode(data, size > 0 ? (size_t)size : 0, w, h, two, rgba) != 0) {
    debugPrintf("[gl] PVRTC %dx%d level %d (format 0x%x, %d bytes): not decoded\n", w, h, level, ifmt, size);
    free(rgba);
    return;
  }
  g_pvrtc_count++;
  w_ti2d(target, level, 0x1908 /*RGBA*/, w, h, 0, 0x1908, 0x1401 /*UNSIGNED_BYTE*/, rgba);
  free(rgba);
}

/* [debug] gl_trace: the fixed-function state the engine sets, each distinct
 * call logged once (the first 96): what its models are drawn with */
static int g_state_logged;
static unsigned g_active_unit = 0x84C0; /* glActiveTexture */
static int state_new(const char *fn, unsigned a, unsigned b, const float *v, int n) {
  static struct { const char *fn; unsigned a, b; float v[4]; } seen[200];
  if (!dcr_config()->gl_trace || g_state_logged >= 200)
    return 0;
  for (int i = 0; i < g_state_logged; i++)
    if (seen[i].fn == fn && seen[i].a == a && seen[i].b == b &&
        (n == 0 || !memcmp(seen[i].v, v, sizeof(float) * (size_t)n)))
      return 0;
  seen[g_state_logged].fn = fn, seen[g_state_logged].a = a, seen[g_state_logged].b = b;
  memset(seen[g_state_logged].v, 0, sizeof seen[g_state_logged].v);
  if (n)
    memcpy(seen[g_state_logged].v, v, sizeof(float) * (size_t)n);
  g_state_logged++;
  return 1;
}

typedef void (*EnvfFn)(unsigned, unsigned, float);
typedef void (*EnviFn)(unsigned, unsigned, int);
typedef void (*EnvfvFn)(unsigned, unsigned, const float *);
typedef void (*LmfvFn)(unsigned, const float *);
typedef void (*C4fFn)(float, float, float, float);
typedef void (*C4ubFn)(unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*C4xFn)(int, int, int, int);
static EnvfFn r_envf;
static EnviFn r_envi, r_envx;
static EnvfvFn r_envfv, r_matfv;
static LmfvFn r_lmfv;
static C4fFn r_c4f;
static C4ubFn r_c4ub;
static C4xFn r_c4x;

static void w_envf(unsigned t, unsigned pn, float v) {
  if (state_new("glTexEnvf", pn, (unsigned)(int)v, &v, 1))
    debugPrintf("[gl] glTexEnvf(0x%x, 0x%x, %g)\n", t, pn, (double)v);
  r_envf(t, pn, v);
}
static void w_envi(unsigned t, unsigned pn, int v) {
  if (state_new("glTexEnvi", pn, (unsigned)v ^ g_active_unit << 20, NULL, 0))
    debugPrintf("[gl] glTexEnvi(0x%x, 0x%x, 0x%x) (unit 0x%x)\n", t, pn, v, g_active_unit);
  r_envi(t, pn, v);
}
static void w_envx(unsigned t, unsigned pn, int v) {
  if (state_new("glTexEnvx", pn, (unsigned)v, NULL, 0))
    debugPrintf("[gl] glTexEnvx(0x%x, 0x%x, 0x%x)\n", t, pn, v);
  r_envx(t, pn, v);
}
static void w_envfv(unsigned t, unsigned pn, const float *v) {
  if (v && state_new("glTexEnvfv", pn, 0, v, 4))
    debugPrintf("[gl] glTexEnvfv(0x%x, 0x%x, %g %g %g %g)\n", t, pn, (double)v[0], (double)v[1], (double)v[2],
                (double)v[3]);
  r_envfv(t, pn, v);
}
static void w_matfv(unsigned f, unsigned pn, const float *v) {
  if (v && state_new("glMaterialfv", pn, 0, v, 4))
    debugPrintf("[gl] glMaterialfv(0x%x, 0x%x, %g %g %g %g)\n", f, pn, (double)v[0], (double)v[1], (double)v[2],
                (double)v[3]);
  r_matfv(f, pn, v);
}
static void w_lmfv(unsigned pn, const float *v) {
  if (v && state_new("glLightModelfv", pn, 0, v, 4))
    debugPrintf("[gl] glLightModelfv(0x%x, %g %g %g %g)\n", pn, (double)v[0], (double)v[1], (double)v[2],
                (double)v[3]);
  r_lmfv(pn, v);
}
static void w_c4f(float r, float g, float b, float a) {
  const float v[4] = {r, g, b, a};
  if (state_new("glColor4f", 0, 0, v, 4))
    debugPrintf("[gl] glColor4f(%g %g %g %g)\n", (double)r, (double)g, (double)b, (double)a);
  r_c4f(r, g, b, a);
}
static void w_c4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
  if (state_new("glColor4ub", (unsigned)r << 24 | (unsigned)g << 16 | (unsigned)b << 8 | a, 0, NULL, 0))
    debugPrintf("[gl] glColor4ub(%u %u %u %u)\n", r, g, b, a);
  r_c4ub(r, g, b, a);
}
static void w_c4x(int r, int g, int b, int a) {
  const float v[4] = {(float)r, (float)g, (float)b, (float)a};
  if (state_new("glColor4x", 0, 0, v, 4))
    debugPrintf("[gl] glColor4x(0x%x 0x%x 0x%x 0x%x)\n", r, g, b, a);
  r_c4x(r, g, b, a);
}

typedef void (*LightfvFn)(unsigned, unsigned, const float *);
typedef void (*LightfFn)(unsigned, unsigned, float);
typedef void (*CapFn)(unsigned);
typedef void (*NormPtrFn)(unsigned, int, const void *);
typedef void (*Scale3Fn)(float, float, float);
static LightfvFn r_lightfv;
static LightfFn r_lightf, r_matf;
static CapFn r_enable, r_disable, r_active;
static NormPtrFn r_normptr;
static Scale3Fn r_scalef;


/* glLightfv: the engine gives its lights colours far above 1 (diffuse and
 * specular 50, 45.5, 41: a colour times an intensity); the phones' drivers
 * clamped light colours to 0..1, Mesa does not, and every lit model (the
 * characters, the weapons) came out white. The colours are clamped here. */
static void w_lightfv(unsigned l, unsigned pn, const float *v) {
  if (v && state_new("glLightfv", l << 16 | pn, 0, v, 4))
    debugPrintf("[gl] glLightfv(0x%x, 0x%x, %g %g %g %g)\n", l, pn, (double)v[0], (double)v[1], (double)v[2],
                (double)v[3]);
  if (v && pn >= 0x1200 && pn <= 0x1202) { /* AMBIENT, DIFFUSE, SPECULAR */
    float c[4];
    for (int i = 0; i < 4; i++)
      c[i] = v[i] < 0.0f ? 0.0f : v[i] > 1.0f ? 1.0f : v[i];
    r_lightfv(l, pn, c);
    return;
  }
  r_lightfv(l, pn, v);
}
static void w_lightf(unsigned l, unsigned pn, float v) {
  if (state_new("glLightf", l << 16 | pn, 0, &v, 1))
    debugPrintf("[gl] glLightf(0x%x, 0x%x, %g)\n", l, pn, (double)v);
  r_lightf(l, pn, v);
}
static void w_matf(unsigned f, unsigned pn, float v) {
  if (state_new("glMaterialf", pn, 0, &v, 1))
    debugPrintf("[gl] glMaterialf(0x%x, 0x%x, %g)\n", f, pn, (double)v);
  r_matf(f, pn, v);
}
static void w_enable(unsigned c) {
  if (state_new("glEnable", c, g_active_unit, NULL, 0))
    debugPrintf("[gl] glEnable(0x%x) (unit 0x%x)\n", c, g_active_unit);
  r_enable(c);
}
static void w_disable(unsigned c) {
  if (state_new("glDisable", c, g_active_unit, NULL, 0))
    debugPrintf("[gl] glDisable(0x%x) (unit 0x%x)\n", c, g_active_unit);
  r_disable(c);
}
static void w_active(unsigned u) {
  g_active_unit = u;
  r_active(u);
}
static void w_normptr(unsigned type, int stride, const void *p) {
  if (state_new("glNormalPointer", type, (unsigned)stride, NULL, 0))
    debugPrintf("[gl] glNormalPointer(type 0x%x, stride %d)\n", type, stride);
  r_normptr(type, stride, p);
}
static void w_scalef(float x, float y, float z) {
  const float v[3] = {x, y, z};
  if (state_new("glScalef", 0, 0, v, 3))
    debugPrintf("[gl] glScalef(%g %g %g)\n", (double)x, (double)y, (double)z);
  r_scalef(x, y, z);
}

/* CALLBACK (gl_layer.h): a gl* function the engine looked up. */
uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (!name || !real)
    return 0;
  if (!strcmp(name, "glGetString")) {
    real_getstring = (GetStringFn)real;
    return (uintptr_t)w_getstring;
  }
  if (!strcmp(name, "glLightfv")) {
    r_lightfv = (LightfvFn)real;
    return (uintptr_t)w_lightfv;
  }
  if (dcr_config()->gl_trace) {
#define WR(n, r, w)                \
  if (!strcmp(name, n)) {          \
    r = (void *)real;              \
    return (uintptr_t)w;           \
  }
    WR("glTexEnvf", r_envf, w_envf)
    WR("glTexEnvi", r_envi, w_envi)
    WR("glTexEnvx", r_envx, w_envx)
    WR("glTexEnvfv", r_envfv, w_envfv)
    WR("glMaterialfv", r_matfv, w_matfv)
    WR("glLightModelfv", r_lmfv, w_lmfv)
    WR("glColor4f", r_c4f, w_c4f)
    WR("glColor4ub", r_c4ub, w_c4ub)
    WR("glColor4x", r_c4x, w_c4x)
    WR("glLightf", r_lightf, w_lightf)
    WR("glMaterialf", r_matf, w_matf)
    WR("glEnable", r_enable, w_enable)
    WR("glDisable", r_disable, w_disable)
    WR("glActiveTexture", r_active, w_active)
    WR("glNormalPointer", r_normptr, w_normptr)
    WR("glScalef", r_scalef, w_scalef)
#undef WR
  }
  if (!strcmp(name, "glCompressedTexImage2D")) {
    real_cti2d = (CTI2DFn)real;
    return (uintptr_t)w_cti2d;
  }
  if (!strcmp(name, "glTexImage2D")) {
    real_ti2d = (TI2DFn)real;
    return (uintptr_t)w_ti2d;
  }
  return gw_gltrace_wrap(name, real);
}

void gw_gl_report(void) {
  debugPrintf("[gl] textures uploaded: %lu (%llu KB of texels, mip levels included), %lu ATC, %lu ATCA, %lu PVRTC\n",
              g_tex_count, (unsigned long long)(g_tex_bytes >> 10), g_decoded[4], g_decoded[5] + g_decoded[6],
              g_pvrtc_count);
}
