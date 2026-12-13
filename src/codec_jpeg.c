#ifdef MITYA_ENABLE_JPEG

// clang-format off
#include <stddef.h>
#include <stdio.h>

#include <jpeglib.h>

#include <limits.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
// clang-format on

#include "mitya/codecs.h"

static int _mitya_jpeg_quality = MITYA_JPEG_DEFAULT_QUALITY;

void mitya_jpeg_get_options(mitya_jpeg_options_t* options) {
    if (!options) return;

    options->quality = _mitya_jpeg_quality;
}

mitya_image_result_t mitya_jpeg_set_options(
    const mitya_jpeg_options_t* options) {
    if (!options || options->quality < 1 || options->quality > 100)
        return MITYA_IMAGE_ERROR_INVALID_ARGUMENT;

    _mitya_jpeg_quality = options->quality;

    return MITYA_IMAGE_SUCCESS;
}

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} jpeg_error_t;

typedef struct {
    unsigned char* data;
    unsigned long size;
    uint8_t* row;
} jpeg_encode_ctx_t;

static void jpeg_error_exit(j_common_ptr cinfo) {
    jpeg_error_t* err = (jpeg_error_t*)cinfo->err;

    longjmp(err->jump, 1);
}

static void jpeg_output_message(j_common_ptr cinfo) { (void)cinfo; }

static mitya_image_result_t jpeg_probe(const void* buffer, size_t buffer_size) {
    const uint8_t* d = (const uint8_t*)buffer;

    if (!d || buffer_size < 3) return MITYA_IMAGE_ERROR_DECODE_FAILED;

    return (d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
               ? MITYA_IMAGE_SUCCESS
               : MITYA_IMAGE_ERROR_DECODE_FAILED;
}

static mitya_image_result_t jpeg_decode(const void* buffer, size_t buffer_size,
                                        mitya_image_t* image) {
    if (jpeg_probe(buffer, buffer_size) != MITYA_IMAGE_SUCCESS)
        return MITYA_IMAGE_ERROR_DECODE_FAILED;

    if ((unsigned long long)buffer_size > ULONG_MAX)
        return MITYA_IMAGE_ERROR_DECODE_FAILED;

    struct jpeg_decompress_struct* cinfo =
        (struct jpeg_decompress_struct*)malloc(sizeof *cinfo);
    if (!cinfo) return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;

    jpeg_error_t jerr;
    cinfo->err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit;
    jerr.pub.output_message = jpeg_output_message;

    volatile int created = 0;
    volatile int image_created = 0;

    if (setjmp(jerr.jump)) {
        if (image_created) mitya_image_destroy(image);
        if (created) jpeg_destroy_decompress(cinfo);

        free(cinfo);

        return MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    jpeg_create_decompress(cinfo);
    created = 1;

    jpeg_mem_src(cinfo, (const unsigned char*)buffer,
                 (unsigned long)buffer_size);
    jpeg_read_header(cinfo, TRUE);

    cinfo->out_color_space =
        (cinfo->jpeg_color_space == JCS_GRAYSCALE) ? JCS_GRAYSCALE : JCS_RGB;

    jpeg_start_decompress(cinfo);

    if (cinfo->output_width == 0 || cinfo->output_height == 0 ||
        (cinfo->output_components != 1 && cinfo->output_components != 3)) {
        jpeg_destroy_decompress(cinfo);
        free(cinfo);

        return MITYA_IMAGE_ERROR_DECODE_FAILED;
    }

    mitya_image_result_t res = mitya_image_create(
        image, cinfo->output_width, cinfo->output_height,
        (uint8_t)cinfo->output_components, MITYA_IMAGE_TYPE_U8);

    if (res != MITYA_IMAGE_SUCCESS) {
        jpeg_destroy_decompress(cinfo);
        free(cinfo);

        return res;
    }

    image_created = 1;

    while (cinfo->output_scanline < cinfo->output_height) {
        JSAMPROW row =
            (JSAMPROW)((uint8_t*)image->pixels +
                       (size_t)cinfo->output_scanline * image->row_stride);

        if (jpeg_read_scanlines(cinfo, &row, 1) != 1) {
            mitya_image_destroy(image);
            jpeg_destroy_decompress(cinfo);
            free(cinfo);

            return MITYA_IMAGE_ERROR_DECODE_FAILED;
        }
    }

    jpeg_finish_decompress(cinfo);
    jpeg_destroy_decompress(cinfo);
    free(cinfo);

    return MITYA_IMAGE_SUCCESS;
}

static mitya_image_result_t jpeg_encode(const mitya_image_t* image,
                                        void** buffer, size_t* buffer_size) {
    if (image->type != MITYA_IMAGE_TYPE_U8)
        return MITYA_IMAGE_ERROR_ENCODE_FAILED;

    if (image->channels < 1 || image->channels > 4)
        return MITYA_IMAGE_ERROR_ENCODE_FAILED;

    jpeg_encode_ctx_t* ctx = (jpeg_encode_ctx_t*)calloc(1, sizeof *ctx);
    if (!ctx) return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;

    struct jpeg_compress_struct* cinfo =
        (struct jpeg_compress_struct*)malloc(sizeof *cinfo);
    if (!cinfo) {
        free(ctx);

        return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;
    }

    if (image->channels == 2 || image->channels == 4) {
        int row_components = (image->channels <= 2) ? 1 : 3;

        if ((size_t)image->width > SIZE_MAX / (size_t)row_components) {
            free(cinfo);
            free(ctx);

            return MITYA_IMAGE_ERROR_ENCODE_FAILED;
        }

        ctx->row =
            (uint8_t*)malloc((size_t)image->width * (size_t)row_components);
        if (!ctx->row) {
            free(cinfo);
            free(ctx);

            return MITYA_IMAGE_ERROR_OUT_OF_MEMORY;
        }
    }

    jpeg_error_t jerr;
    cinfo->err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit;
    jerr.pub.output_message = jpeg_output_message;

    volatile int created = 0;

    if (setjmp(jerr.jump)) {
        free(ctx->row);
        free(ctx->data);

        if (created) jpeg_destroy_compress(cinfo);

        free(cinfo);
        free(ctx);

        return MITYA_IMAGE_ERROR_ENCODE_FAILED;
    }

    int components = (image->channels <= 2) ? 1 : 3;

    jpeg_create_compress(cinfo);
    created = 1;

    jpeg_mem_dest(cinfo, &ctx->data, &ctx->size);

    cinfo->image_width = image->width;
    cinfo->image_height = image->height;
    cinfo->input_components = components;
    cinfo->in_color_space = (components == 1) ? JCS_GRAYSCALE : JCS_RGB;

    jpeg_set_defaults(cinfo);
    jpeg_set_quality(cinfo, _mitya_jpeg_quality, TRUE);

    jpeg_start_compress(cinfo, TRUE);

    while (cinfo->next_scanline < cinfo->image_height) {
        const uint8_t* src = (const uint8_t*)image->pixels +
                             (size_t)cinfo->next_scanline * image->row_stride;

        JSAMPROW row;

        if (image->channels == components) {
            row = (JSAMPROW)src;
        } else {
            for (uint32_t x = 0; x < image->width; ++x)
                memcpy(ctx->row + (size_t)x * (size_t)components,
                       src + (size_t)x * (size_t)image->channels,
                       (size_t)components);

            row = (JSAMPROW)ctx->row;
        }

        if (jpeg_write_scanlines(cinfo, &row, 1) != 1) {
            free(ctx->row);
            free(ctx->data);
            jpeg_destroy_compress(cinfo);
            free(cinfo);
            free(ctx);

            return MITYA_IMAGE_ERROR_ENCODE_FAILED;
        }
    }

    jpeg_finish_compress(cinfo);
    jpeg_destroy_compress(cinfo);
    free(cinfo);

    *buffer = ctx->data;
    *buffer_size = (size_t)ctx->size;

    free(ctx->row);
    free(ctx);

    return MITYA_IMAGE_SUCCESS;
}

const mitya_codec_t mitya_codec_jpeg = {jpeg_probe, jpeg_encode, jpeg_decode};

#endif /* MITYA_ENABLE_JPEG */
