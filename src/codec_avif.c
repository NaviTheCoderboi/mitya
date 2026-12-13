#ifdef MITYA_ENABLE_AVIF

#include <avif/avif.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "mitya/codecs.h"

static int _mitya_avif_quality = MITYA_AVIF_DEFAULT_QUALITY;
static int _mitya_avif_speed = MITYA_AVIF_DEFAULT_SPEED;

void mitya_avif_get_options(mitya_avif_options_t* options) {
    if (!options) return;

    options->quality = _mitya_avif_quality;
    options->speed = _mitya_avif_speed;
}

mitya_image_result_t mitya_avif_set_options(
    const mitya_avif_options_t* options) {
    if (!options || options->quality < 0 || options->quality > 100 ||
        options->speed < 0 || options->speed > 10)
        return MITYA_IMAGE_ERROR_INVALID_ARGUMENT;

    _mitya_avif_quality = options->quality;
    _mitya_avif_speed = options->speed;

    return MITYA_IMAGE_SUCCESS;
}

static uint32_t avif_read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int avif_is_avif_brand(const uint8_t* brand) {
    return memcmp(brand, "avif", 4) == 0 || memcmp(brand, "avis", 4) == 0;
}

static mitya_image_result_t avif_probe(const void* buffer, size_t buffer_size) {
    const uint8_t* d = (const uint8_t*)buffer;

    if (!d || buffer_size < 16 || memcmp(d + 4, "ftyp", 4) != 0)
        return MITYA_IMAGE_ERROR_DECODE_FAILED;

    uint32_t box_size = avif_read_be32(d);
    size_t limit = buffer_size;
    size_t brand_offset = 8;

    if (box_size == 1) {
        // Extended size: the 64-bit size sits before the brands.
        brand_offset = 16;
    } else {
        if (box_size < 16) return MITYA_IMAGE_ERROR_DECODE_FAILED;

        if ((size_t)box_size < limit) limit = box_size;
    }

    if (brand_offset + 4 > limit) return MITYA_IMAGE_ERROR_DECODE_FAILED;

    if (avif_is_avif_brand(d + brand_offset)) return MITYA_IMAGE_SUCCESS;

    // Skip the minor_version field and scan the compatible brands.
    for (size_t off = brand_offset + 8; off + 4 <= limit; off += 4)
        if (avif_is_avif_brand(d + off)) return MITYA_IMAGE_SUCCESS;

    return MITYA_IMAGE_ERROR_DECODE_FAILED;
}

static mitya_image_result_t avif_decode(const void* buffer, size_t buffer_size,
                                        mitya_image_t* image) {
    if (avif_probe(buffer, buffer_size) != MITYA_IMAGE_SUCCESS)
        return MITYA_IMAGE_ERROR_DECODE_FAILED;

    avifDecoder* decoder = avifDecoderCreate();
    if (!decoder) return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;

    avifImage* avif_image = avifImageCreateEmpty();
    if (!avif_image) {
        avifDecoderDestroy(decoder);

        return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;
    }

    avifResult r = avifDecoderReadMemory(decoder, avif_image,
                                         (const uint8_t*)buffer, buffer_size);

    if (r != AVIF_RESULT_OK) {
        avifImageDestroy(avif_image);
        avifDecoderDestroy(decoder);

        return (r == AVIF_RESULT_OUT_OF_MEMORY)
                   ? MITYA_IMAGE_ERROR_OUT_OF_MEMORY
                   : MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    if (avif_image->width == 0 || avif_image->height == 0) {
        avifImageDestroy(avif_image);
        avifDecoderDestroy(decoder);

        return MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    avifRGBFormat rgb_format;
    uint8_t channels;

    if (avif_image->alphaPlane) {
        if (avif_image->yuvFormat == AVIF_PIXEL_FORMAT_YUV400) {
            rgb_format = AVIF_RGB_FORMAT_GRAYA;
            channels = 2;
        } else {
            rgb_format = AVIF_RGB_FORMAT_RGBA;
            channels = 4;
        }
    } else if (avif_image->yuvFormat == AVIF_PIXEL_FORMAT_YUV400) {
        rgb_format = AVIF_RGB_FORMAT_GRAY;
        channels = 1;
    } else {
        rgb_format = AVIF_RGB_FORMAT_RGB;
        channels = 3;
    }

    int out_depth = avif_image->depth > 8 ? 16 : 8;
    mitya_image_pixel_type_t type =
        out_depth == 16 ? MITYA_IMAGE_TYPE_U16 : MITYA_IMAGE_TYPE_U8;

    mitya_image_result_t res = mitya_image_create(
        image, avif_image->width, avif_image->height, channels, type);

    if (res != MITYA_IMAGE_SUCCESS) {
        avifImageDestroy(avif_image);
        avifDecoderDestroy(decoder);

        return (res == MITYA_IMAGE_ERROR_INVALID_ARGUMENT)
                   ? MITYA_IMAGE_ERROR_DECODE_FAILED
                   : res;
    }

    if (image->row_stride > UINT32_MAX) {
        mitya_image_destroy(image);
        avifImageDestroy(avif_image);
        avifDecoderDestroy(decoder);

        return MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, avif_image);
    rgb.format = rgb_format;
    rgb.depth = (uint32_t)out_depth;
    rgb.pixels = (uint8_t*)image->pixels;
    rgb.rowBytes = (uint32_t)image->row_stride;

    r = avifImageYUVToRGB(avif_image, &rgb);

    avifImageDestroy(avif_image);
    avifDecoderDestroy(decoder);

    if (r != AVIF_RESULT_OK) {
        mitya_image_destroy(image);

        return (r == AVIF_RESULT_OUT_OF_MEMORY)
                   ? MITYA_IMAGE_ERROR_OUT_OF_MEMORY
                   : MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    return MITYA_IMAGE_SUCCESS;
}

static mitya_image_result_t avif_encode(const mitya_image_t* image,
                                        void** buffer, size_t* buffer_size) {
    if (image->type != MITYA_IMAGE_TYPE_U8)
        return MITYA_IMAGE_ERROR_ENCODE_FAILED;

    avifPixelFormat yuv_format;
    avifRGBFormat rgb_format;

    switch (image->channels) {
        case 1:
            yuv_format = AVIF_PIXEL_FORMAT_YUV400;
            rgb_format = AVIF_RGB_FORMAT_GRAY;
            break;
        case 2:
            yuv_format = AVIF_PIXEL_FORMAT_YUV400;
            rgb_format = AVIF_RGB_FORMAT_GRAYA;
            break;
        case 3:
            yuv_format = AVIF_PIXEL_FORMAT_YUV444;
            rgb_format = AVIF_RGB_FORMAT_RGB;
            break;
        case 4:
            yuv_format = AVIF_PIXEL_FORMAT_YUV444;
            rgb_format = AVIF_RGB_FORMAT_RGBA;
            break;
        default:
            return MITYA_IMAGE_ERROR_ENCODE_FAILED;
    }

    if (image->row_stride > UINT32_MAX) return MITYA_IMAGE_ERROR_ENCODE_FAILED;

    avifImage* avif_image =
        avifImageCreate(image->width, image->height, 8, yuv_format);
    if (!avif_image) return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;

    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, avif_image);
    rgb.format = rgb_format;
    rgb.depth = 8;
    rgb.pixels = (uint8_t*)image->pixels;
    rgb.rowBytes = (uint32_t)image->row_stride;

    avifResult r = avifImageRGBToYUV(avif_image, &rgb);

    if (r != AVIF_RESULT_OK) {
        avifImageDestroy(avif_image);

        return (r == AVIF_RESULT_OUT_OF_MEMORY)
                   ? MITYA_IMAGE_ERROR_OUT_OF_MEMORY
                   : MITYA_IMAGE_ERROR_ENCODE_FAILED;
    }

    avifEncoder* encoder = avifEncoderCreate();
    if (!encoder) {
        avifImageDestroy(avif_image);

        return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;
    }

    encoder->quality = _mitya_avif_quality;
    encoder->qualityAlpha = _mitya_avif_quality;
    encoder->speed = _mitya_avif_speed;
    encoder->maxThreads = 1;

    avifRWData output = AVIF_DATA_EMPTY;
    r = avifEncoderWrite(encoder, avif_image, &output);

    avifEncoderDestroy(encoder);
    avifImageDestroy(avif_image);

    if (r != AVIF_RESULT_OK) {
        avifRWDataFree(&output);

        return (r == AVIF_RESULT_OUT_OF_MEMORY)
                   ? MITYA_IMAGE_ERROR_OUT_OF_MEMORY
                   : MITYA_IMAGE_ERROR_ENCODE_FAILED;
    }

    if (output.size == 0) {
        avifRWDataFree(&output);

        return MITYA_IMAGE_ERROR_ENCODE_FAILED;
    }

    uint8_t* data = (uint8_t*)malloc(output.size);
    if (!data) {
        avifRWDataFree(&output);

        return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;
    }

    size_t size = output.size;

    memcpy(data, output.data, size);
    avifRWDataFree(&output);

    *buffer = data;
    *buffer_size = size;

    return MITYA_IMAGE_SUCCESS;
}

const mitya_codec_t mitya_codec_avif = {avif_probe, avif_encode, avif_decode};

#endif /* MITYA_ENABLE_AVIF */
