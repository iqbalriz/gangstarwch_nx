/* gw_shims.c -- the bionic symbols libsanangeles.so imports that the runtime
 * has no shim for, or needs to be served differently. MIT.
 *
 *   __dso_handle   the module's handle for __cxa_atexit (only its address is
 *                  used: the destructors registered with it never run here)
 *   chdir          relative to the current folder (gw_chdir below)
 */
#include <stdio.h>
#include <string.h>

#include "imports.h"
#include "util.h"

void *b___dso_handle = &b___dso_handle;

const char *dcr_cwd(void); /* bionic_io.c: the game's working folder */
int b_chdir(const char *path);

/* The game chdir()s to its data folder, then to "." (and "") when it loads
 * the city. The runtime's chdir stores its argument as the new folder as it
 * is, so after chdir(".") every model the city opens by its bare name
 * (palm trees, street lights: the "xref" models) resolved against "." and
 * failed, and GS3DStuff::AddXRef crashed on the NULL scene node (hardware,
 * pressing Continue). Here a relative path is joined to the current folder
 * and "." / ".." folded before the runtime stores it. */
static int gw_chdir(const char *path) {
  if (!path)
    return b_chdir(path);
  char next[768], out[768];
  if (path[0] == '/' || strchr(path, ':'))
    snprintf(next, sizeof next, "%s", path);
  else
    snprintf(next, sizeof next, "%s/%s", dcr_cwd(), path);
  const int abs = next[0] == '/';
  size_t o = 0;
  out[0] = 0;
  for (const char *s = next; *s;) {
    while (*s == '/')
      s++;
    const char *e = s;
    while (*e && *e != '/')
      e++;
    const size_t n = (size_t)(e - s);
    if (!n)
      break;
    if (n == 2 && s[0] == '.' && s[1] == '.') {
      while (o > 0 && out[o - 1] != '/')
        o--;
      if (o > 0)
        o--;
      out[o] = 0;
    } else if (!(n == 1 && s[0] == '.') && o + n + 2 < sizeof out) {
      if (o > 0 || abs)
        out[o++] = '/';
      memcpy(out + o, s, n);
      o += n;
      out[o] = 0;
    }
    s = e;
  }
  if (!out[0])
    snprintf(out, sizeof out, "%s", abs ? "/" : ".");
  static int logged;
  if (logged < 8) {
    logged++;
    debugPrintf("[io] chdir(%s) -> %s\n", path, out);
  }
  return b_chdir(out);
}

/* Before the library is resolved: chdir goes to gw_chdir. */
void gw_shims_install(void) {
  for (int i = 0; i < dcr_imports_count; i++)
    if (!strcmp(dcr_imports[i].symbol, "chdir")) {
      dcr_imports[i].func = (uintptr_t)gw_chdir;
      return;
    }
}
