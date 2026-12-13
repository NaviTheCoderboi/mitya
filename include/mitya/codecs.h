#ifndef MITYA_CODECS_H
#define MITYA_CODECS_H

#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const mitya_codec_t mitya_codec_png;
extern const mitya_codec_t mitya_codec_pnm;
extern const mitya_codec_t mitya_codec_jpeg;
extern const mitya_codec_t mitya_codec_avif;

#ifdef MITYA_ENABLE_JPEG

#define MITYA_JPEG_DEFAULT_QUALITY 90

typedef struct {
    int quality; /* 1..100, higher is better */
} mitya_jpeg_options_t;

/* These settings are global and apply to subsequent JPEG encodes. */
void mitya_jpeg_get_options(mitya_jpeg_options_t* options);
mitya_image_result_t mitya_jpeg_set_options(
    const mitya_jpeg_options_t* options);

#endif

#ifdef MITYA_ENABLE_AVIF

#define MITYA_AVIF_DEFAULT_QUALITY 60
#define MITYA_AVIF_DEFAULT_SPEED 8

typedef struct {
    int quality; /* 0..100, higher is better */
    int speed;   /* 0..10, 10 is fastest */
} mitya_avif_options_t;

/* These settings are global and apply to subsequent AVIF encodes. */
void mitya_avif_get_options(mitya_avif_options_t* options);
mitya_image_result_t mitya_avif_set_options(
    const mitya_avif_options_t* options);

#endif

#ifdef __cplusplus
}
#endif

#endif  // MITYA_CODECS_H