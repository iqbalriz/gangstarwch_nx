/* config.h -- Gangstar: West Coast Hustle's own constants (the runtime's
 * settings are in port_config.h).
 *
 * com.gameloft.android.GAND.GloftGANG 3.5.0, armeabi: libsanangeles.so is the
 * whole game (Irrlicht + gameswf, OpenGL ES 1, ARMv5TE, soft-float, one
 * thread). Its Java is a GLSurfaceView activity; what the library asks of it
 * is small -- the sound (GLMediaPlayer: a SoundPool for short sounds, one
 * MediaPlayer per "big" sound), the intro movie and a few activity methods --
 * and is done here. MIT.
 */
#ifndef GW_CONFIG_H
#define GW_CONFIG_H

#include "rt_settings.h"

#define GW_LIB "libsanangeles.so"
#define GW_PACKAGE PORT_PACKAGE

/* The Java classes whose natives the library exports */
#define GW_PKG "com/gameloft/android/GAND/GloftGANG/"
#define GW_CLS_GAME     GW_PKG "Gangstar"
#define GW_CLS_RENDERER GW_PKG "GameRenderer"
#define GW_CLS_VIEW     GW_PKG "GameGLSurfaceView"
#define GW_CLS_MEDIA    GW_PKG "GLMediaPlayer"

/* The game takes the display's size (GameRenderer.nativeInit(1, w, h)) and
 * touches in the same pixels. The size is [graphics] render_size; these are
 * the largest it can be. */
#define GW_MAX_W 1280
#define GW_MAX_H 720

/* Where the player's files are, as the game names them (the library and the
 * Java both use "/sdcard/gameloft/games/gangstar/"; dcr_path.c maps it) */
#define GW_DATA_DIR "/sdcard/gameloft/games/gangstar"

#endif /* GW_CONFIG_H */
