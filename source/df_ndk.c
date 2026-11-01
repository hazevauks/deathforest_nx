/* df_ndk.c -- the parts of the Android NDK Unity 6 imports and the runtime has
 * not got (android_ndk.c has the window, loopers, sensors and configuration).
 *
 * THE CHOREOGRAPHER. libunity asks for frame callbacks through the NDK's
 * AChoreographer (on API 29 and up: below that, on 32 bits, it takes the Java
 * one, which needs a looper thread). Here a small thread plays the display: at
 * the refresh rate it runs what has been posted.
 *
 * MEDIA. libmediandk is there for video and for compressed audio clips the game
 * would stream through MediaCodec. This game plays neither: no decoder can be
 * created, which is what a phone without the codec answers. MIT.
 */
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "bionic.h"
#include "bionic_pthread.h"
#include "dcr_time.h"
#include "df.h"
#include "rt_applet.h"
#include "util.h"

int b_pthread_create(b_pthread_t *out, const b_pthread_attr_t *attr, void *(*start)(void *), void *arg);

/* ------------------------------------------------------------ Choreographer */
#define MAX_CALLBACKS 16
typedef struct {
  void (*cb)(long, void *);     /* the 32-bit timestamp form */
  void (*cb64)(int64_t, void *);
  void *data;
} FrameCb;

static FrameCb g_cbs[MAX_CALLBACKS];
static int g_ncbs;
static Mutex g_cb_lock;
static int g_choreographer;

void *b_AChoreographer_getInstance(void) { return &g_choreographer; }

static void post(void (*cb)(long, void *), void (*cb64)(int64_t, void *), void *data) {
  mutexLock(&g_cb_lock);
  if (g_ncbs < MAX_CALLBACKS)
    g_cbs[g_ncbs++] = (FrameCb){cb, cb64, data};
  mutexUnlock(&g_cb_lock);
}

void b_AChoreographer_postFrameCallback(void *c, void (*cb)(long, void *), void *data) { post(cb, NULL, data); }
void b_AChoreographer_postFrameCallback64(void *c, void (*cb)(int64_t, void *), void *data) { post(NULL, cb, data); }

static void *choreographer_thread(void *arg) {
  const s64 frame_ns = 16666667ll;
  for (;;) {
    svcSleepThread(rt_focused() ? frame_ns : frame_ns * 6);
    FrameCb now[MAX_CALLBACKS];
    mutexLock(&g_cb_lock);
    const int n = g_ncbs;
    memcpy(now, g_cbs, sizeof(FrameCb) * (size_t)n);
    g_ncbs = 0;
    mutexUnlock(&g_cb_lock);
    const u64 t = dcr_monotonic_ns();
    for (int i = 0; i < n; i++) {
      if (now[i].cb64)
        now[i].cb64((int64_t)t, now[i].data);
      else if (now[i].cb)
        now[i].cb((long)t, now[i].data);
    }
  }
  return NULL;
}

void df_ndk_start(void) {
  b_pthread_t th;
  if (b_pthread_create(&th, NULL, choreographer_thread, NULL) != 0)
    debugPrintf("[ndk] the Choreographer's thread did not start\n");
}

/* ------------------------------------------------------------------ window */
void *b_ANativeWindow_toSurface(void *env, void *window) { return NULL; }


/* ------------------------------------------------------------------- media */
const char *b_AMEDIAFORMAT_KEY_CHANNEL_COUNT = "channel-count";
const char *b_AMEDIAFORMAT_KEY_COLOR_FORMAT = "color-format";
const char *b_AMEDIAFORMAT_KEY_COLOR_RANGE = "color-range";
const char *b_AMEDIAFORMAT_KEY_COLOR_STANDARD = "color-standard";
const char *b_AMEDIAFORMAT_KEY_DURATION = "durationUs";
const char *b_AMEDIAFORMAT_KEY_ENCODER_DELAY = "encoder-delay";
const char *b_AMEDIAFORMAT_KEY_FRAME_RATE = "frame-rate";
const char *b_AMEDIAFORMAT_KEY_HEIGHT = "height";
const char *b_AMEDIAFORMAT_KEY_LANGUAGE = "language";
const char *b_AMEDIAFORMAT_KEY_MIME = "mime";
const char *b_AMEDIAFORMAT_KEY_ROTATION = "rotation-degrees";
const char *b_AMEDIAFORMAT_KEY_SAMPLE_RATE = "sample-rate";
const char *b_AMEDIAFORMAT_KEY_SLICE_HEIGHT = "slice-height";
const char *b_AMEDIAFORMAT_KEY_STRIDE = "stride";
const char *b_AMEDIAFORMAT_KEY_WIDTH = "width";

#define MEDIA_ERROR (-10000) /* AMEDIA_ERROR_BASE: AMEDIA_ERROR_UNKNOWN */
#define MEDIA_TRY_LATER (-1) /* AMEDIACODEC_INFO_TRY_AGAIN_LATER */

void *b_AMediaCodec_createDecoderByType(const char *mime) { return NULL; }
int b_AMediaCodec_configure(void *c, const void *f, void *s, void *cr, uint32_t fl) { return MEDIA_ERROR; }
int b_AMediaCodec_delete(void *c) { return 0; }
int b_AMediaCodec_start(void *c) { return MEDIA_ERROR; }
int b_AMediaCodec_stop(void *c) { return 0; }
int b_AMediaCodec_flush(void *c) { return 0; }
int b_AMediaCodec_dequeueInputBuffer(void *c, int64_t timeout) { return MEDIA_TRY_LATER; }
int b_AMediaCodec_dequeueOutputBuffer(void *c, void *info, int64_t timeout) { return MEDIA_TRY_LATER; }
uint8_t *b_AMediaCodec_getInputBuffer(void *c, size_t i, size_t *size) { return NULL; }
uint8_t *b_AMediaCodec_getOutputBuffer(void *c, size_t i, size_t *size) { return NULL; }
void *b_AMediaCodec_getOutputFormat(void *c) { return NULL; }
int b_AMediaCodec_queueInputBuffer(void *c, size_t i, long off, size_t n, uint64_t t, uint32_t fl) { return MEDIA_ERROR; }
int b_AMediaCodec_releaseOutputBuffer(void *c, size_t i, int render) { return MEDIA_ERROR; }

void *b_AMediaExtractor_new(void) { return NULL; }
int b_AMediaExtractor_delete(void *e) { return 0; }
int b_AMediaExtractor_advance(void *e) { return 0; }
int64_t b_AMediaExtractor_getSampleTime(void *e) { return -1; }
int b_AMediaExtractor_getSampleTrackIndex(void *e) { return -1; }
size_t b_AMediaExtractor_getTrackCount(void *e) { return 0; }
void *b_AMediaExtractor_getTrackFormat(void *e, size_t i) { return NULL; }
int b_AMediaExtractor_readSampleData(void *e, uint8_t *buf, size_t cap) { return -1; }
int b_AMediaExtractor_seekTo(void *e, int64_t t, int mode) { return MEDIA_ERROR; }
int b_AMediaExtractor_selectTrack(void *e, size_t i) { return MEDIA_ERROR; }
int b_AMediaExtractor_setDataSource(void *e, const char *uri) { return MEDIA_ERROR; }
int b_AMediaExtractor_setDataSourceFd(void *e, int fd, int64_t off, int64_t len) { return MEDIA_ERROR; }

int b_AMediaFormat_delete(void *f) { return 0; }
int b_AMediaFormat_getFloat(void *f, const char *k, float *v) { return 0; }
int b_AMediaFormat_getInt32(void *f, const char *k, int32_t *v) { return 0; }
int b_AMediaFormat_getInt64(void *f, const char *k, int64_t *v) { return 0; }
int b_AMediaFormat_getString(void *f, const char *k, const char **v) { return 0; }
void b_AMediaFormat_setInt32(void *f, const char *k, int32_t v) {}
