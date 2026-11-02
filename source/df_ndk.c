/* df_ndk.c -- the parts of the Android NDK Unity 6 imports and the runtime has
 * not got (android_ndk.c has the window, loopers, sensors and configuration).
 *
 * MEDIA. libmediandk is there for video and for compressed audio clips the game
 * would stream through MediaCodec. This game plays neither: no decoder can be
 * created, which is what a phone without the codec answers.
 *
 * The NDK's AChoreographer, a weak import, stays unbound: an Activity's player
 * never asks for it, only a GameActivity's does (jni_proxy.c has the Java one).
 * MIT.
 */
#include <stdint.h>
#include <stddef.h>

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
