#ifndef MITYA_CODECS_H
#define MITYA_CODECS_H

#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const mitya_codec_t mitya_codec_png;
extern const mitya_codec_t mitya_codec_pnm;
extern const mitya_codec_t mitya_codec_jpeg;

#ifdef __cplusplus
}
#endif

#endif  // MITYA_CODECS_H