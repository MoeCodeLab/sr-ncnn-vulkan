#include "sr_vulkan_c.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                            \
        }                                                                        \
    } while (0)

static uint8_t* read_all_file(const char* path, size_t* out_size)
{
    FILE* fp = fopen(path, "rb");
    if (!fp)
        return NULL;
    if (fseek(fp, 0, SEEK_END) != 0)
    {
        fclose(fp);
        return NULL;
    }
    long len = ftell(fp);
    if (len <= 0)
    {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    uint8_t* buf = (uint8_t*)malloc((size_t)len);
    if (!buf)
    {
        fclose(fp);
        return NULL;
    }
    if (fread(buf, 1, (size_t)len, fp) != (size_t)len)
    {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_size = (size_t)len;
    return buf;
}

int main(int argc, char** argv)
{
    const char* test_dir = (argc > 1) ? argv[1] : ".";
    const char* models_dir = (argc > 2) ? argv[2] : "";

    /* 1. Version, ABI, and feature flags */
    CHECK(sr_c_abi_version() == SR_ABI_VERSION);
    const char* ver = sr_c_get_version();
    CHECK(ver != NULL && strlen(ver) > 0);
    uint32_t features = sr_c_get_features();
    CHECK((features & SR_FEATURE_SYNC_STOP) != 0);
#ifdef SR_EXPECT_JXL
    CHECK(!!(features & SR_FEATURE_JXL) == SR_EXPECT_JXL);
    CHECK(!!(features & SR_FEATURE_AVIF_DECODE) == SR_EXPECT_AVIF);
    CHECK(!!(features & SR_FEATURE_AVIF_ENCODE) == SR_EXPECT_AVIF_ENCODE);
    CHECK(!!(features & SR_FEATURE_TIFF) == SR_EXPECT_TIFF);
    CHECK(!!(features & SR_FEATURE_OPENJPEG) == SR_EXPECT_OPENJPEG);
#endif
    printf("[C-API] version=%s abi=%u features=0x%08x\n", ver, sr_c_abi_version(), features);

    /* 2. Built-in model registry parity */
    sr_model_info_t* models = NULL;
    size_t model_count = 0;
    CHECK(sr_c_get_model_list(&models, &model_count) == SR_OK);
    CHECK(model_count == SR_BUILTIN_MODEL_GROUP_COUNT);
    CHECK(models[0].index == SR_MODEL_WAIFU2X_CUNET_UP1X_DENOISE0X);
    CHECK(models[0].tta_index == SR_MODEL_WAIFU2X_CUNET_UP1X_DENOISE0X_TTA);
    CHECK(sr_c_find_model_by_name("WAIFU2X_CUNET_UP2X") == SR_MODEL_WAIFU2X_CUNET_UP2X);
    CHECK(sr_c_find_model_by_name("MODEL_WAIFU2X_CUNET_UP2X_TTA") == SR_MODEL_WAIFU2X_CUNET_UP2X_TTA);
    CHECK(sr_c_find_model_by_name("SR_MODEL_JANAI_AUTO_ESRGAN_UP4X") == SR_MODEL_JANAI_AUTO_ESRGAN_UP4X);

    char name_buf[128];
    size_t name_len = sr_c_get_model_name(SR_MODEL_WAIFU2X_CUNET_UP2X, name_buf, sizeof(name_buf));
    CHECK(name_len > 0 && strcmp(name_buf, "WAIFU2X_CUNET_UP2X") == 0);
    sr_c_model_list_free(models, model_count);

    /* 3. Stateless codec APIs (no init required) */
    char sample_path[1024];
    snprintf(sample_path, sizeof(sample_path), "%s/0.jpg", test_dir);
    size_t jpg_size = 0;
    uint8_t* jpg_data = read_all_file(sample_path, &jpg_size);
    CHECK(jpg_data != NULL && jpg_size > 0);

    sr_probe_result_t pr;
    CHECK(sr_c_probe(jpg_data, jpg_size, -1, &pr) == SR_OK);
    CHECK(pr.is_success == 1);
    CHECK(strcmp(pr.format, "jpg") == 0);
    CHECK(pr.width > 0 && pr.height > 0);
    printf("[C-API] probe 0.jpg -> %s %dx%d\n", pr.format, pr.width, pr.height);
    sr_c_probe_result_free(&pr);

    sr_decode_raw_result_t raw;
    CHECK(sr_c_decode_raw(jpg_data, jpg_size, 64, 0, 0, -1, "rgba", 8, &raw) == SR_OK);
    CHECK(raw.is_success == 1);
    CHECK(raw.data != NULL);
    CHECK(raw.channels == 4);
    CHECK(raw.width <= 64 && raw.height <= 64);
    CHECK(raw.data_size == (size_t)raw.width * (size_t)raw.height * 4u);
    CHECK(strcmp(raw.pixel_format, "rgba") == 0);
    sr_c_decode_raw_result_free(&raw);

    /* 16-bit Display P3 PNG. Its CC0 micro ICC uses the P3 colorants with
       the sRGB transfer curve. (195,75,100,137) maps to about (211,63,99,137). */
    snprintf(sample_path, sizeof(sample_path), "%s/capi/display_p3.png", test_dir);
    size_t p3_size = 0;
    uint8_t* p3 = read_all_file(sample_path, &p3_size);
    CHECK(p3 != NULL);
    CHECK(sr_c_decode_raw(p3, p3_size, 0, 0, 0, -1, "rgba", 8, &raw) == SR_OK);
    CHECK(raw.data_size == 8 && abs(raw.data[0] - 211) <= 2 && abs(raw.data[1] - 63) <= 2);
    CHECK(abs(raw.data[2] - 99) <= 2 && raw.data[3] == 137);
    sr_c_decode_raw_result_free(&raw);
    CHECK(sr_c_decode_raw(p3, p3_size, 0, 0, 0, -1, "bgra", 16, &raw) == SR_OK);
    CHECK(raw.data_size == 16);
    const uint16_t* bgra = (const uint16_t*)raw.data;
    CHECK(abs(bgra[2] - 211 * 257) <= 514 && abs(bgra[1] - 63 * 257) <= 514);
    CHECK(abs(bgra[0] - 99 * 257) <= 514 && bgra[3] == 137 * 257);
    sr_c_decode_raw_result_free(&raw);
    free(p3);

    /* Each optional encoder must agree with the advertised features. */
    const struct { const char* format; uint32_t feature; } optional[] = {
        {"jxl", SR_FEATURE_JXL}, {"avif", SR_FEATURE_AVIF_ENCODE},
        {"tiff", SR_FEATURE_TIFF}, {"jp2", SR_FEATURE_OPENJPEG}
    };
    for (size_t i = 0; i < sizeof(optional) / sizeof(optional[0]); ++i)
    {
        sr_task_result_t encoded;
        int32_t status = sr_c_convert(jpg_data, jpg_size, optional[i].format, 64, 64, -1, -1, &encoded);
        if (features & optional[i].feature)
        {
            CHECK(status == SR_OK && encoded.is_success);
            CHECK(sr_c_decode_raw(encoded.data, encoded.data_size, 0, 0, 0, -1, "rgba", 8, &raw) == SR_OK);
            CHECK(raw.width == 64 && raw.height == 64);
            sr_c_decode_raw_result_free(&raw);
        }
        else
        {
            CHECK(status == SR_ERR_UNSUPPORTED && !encoded.is_success);
        }
        sr_c_task_result_free(&encoded);
    }

    sr_task_result_t conv;
    CHECK(sr_c_convert(jpg_data, jpg_size, "png", 32, 32, -1, -1, &conv) == SR_OK);
    CHECK(conv.is_success == 1);
    CHECK(conv.data != NULL && conv.data_size > 8);
    CHECK(conv.out_width == 32 && conv.out_height == 32);
    CHECK(strcmp(conv.format, "png") == 0);
    /* PNG magic bytes */
    CHECK(conv.data[0] == 0x89 && conv.data[1] == 'P' && conv.data[2] == 'N' && conv.data[3] == 'G');

    /* 4. Streaming AnimDecoder (single-frame + external buffer zero-alloc path) */
    sr_anim_decoder_t* anim = sr_c_anim_create(conv.data, conv.data_size, 0, 0, 0, -1, "rgba");
    CHECK(anim != NULL);
    sr_anim_snapshot_t snap;
    CHECK(sr_c_anim_get_snapshot(anim, &snap) == SR_OK);
    CHECK(snap.is_valid == 1 && snap.width == 32 && snap.height == 32);
    sr_c_anim_snapshot_free(&snap);

    size_t expected_bytes = sr_c_anim_expected_out_bytes(anim);
    CHECK(expected_bytes == 32u * 32u * 4u);
    uint8_t* ext_buf = (uint8_t*)malloc(expected_bytes);
    CHECK(ext_buf != NULL);

    sr_anim_frame_t frame;
    CHECK(sr_c_anim_next_frame_into(anim, ext_buf, expected_bytes, &frame) == SR_OK);
    CHECK(frame.status == SR_ANIM_FRAME_OK);
    CHECK(frame.used_external_buf == 1);
    CHECK(frame.pixels == ext_buf);
    CHECK(frame.width == 32 && frame.height == 32 && frame.channels == 4);
    sr_c_anim_frame_free(&frame);

    CHECK(sr_c_anim_next_frame_into(anim, ext_buf, expected_bytes, &frame) == SR_OK);
    CHECK(frame.status == SR_ANIM_FRAME_EOF);
    sr_c_anim_frame_free(&frame);

    free(ext_buf);
    sr_c_anim_destroy(anim);

    /* 5. Lifecycle + CPU mode sync & async bypass pipeline (model_index = -1) */
    CHECK(sr_c_get_lifecycle_state() == SR_STATE_UNINIT);
    int32_t init_rc = sr_c_init();
    (void)init_rc; /* May return < 0 on headless machines without Vulkan; CPU mode still works */
    CHECK(sr_c_get_lifecycle_state() == SR_STATE_INITED);
    CHECK(sr_c_set_thread_num(1, 1, 1) == SR_OK);
    CHECK(sr_c_init_set(-1, 2) == SR_OK);
    CHECK(sr_c_get_lifecycle_state() == SR_STATE_READY);

    sr_task_result_t proc_res;
    CHECK(sr_c_process(conv.data, conv.data_size, SR_MODEL_NONE, "webp", 16, 16, 0.0f, 0, 80, &proc_res) == SR_OK);
    CHECK(proc_res.is_success == 1);
    CHECK(proc_res.out_width == 16 && proc_res.out_height == 16);
    CHECK(strcmp(proc_res.format, "webp") == 0);
    sr_c_task_result_free(&proc_res);

    /* Async queue submit + load */
    int32_t task_id = sr_c_add(conv.data, conv.data_size, 42, SR_MODEL_NONE, "png", 20, 20, 0.0f, 0, -1);
    CHECK(task_id > 0);
    sr_task_result_t async_res;
    CHECK(sr_c_load(&async_res, 0) == SR_OK);
    CHECK(async_res.is_success == 1);
    CHECK(async_res.back_id == 42);
    CHECK(async_res.out_width == 20 && async_res.out_height == 20);
    sr_c_task_result_free(&async_res);

    /* Non-blocking load on empty queue -> SR_ERR_WOULD_BLOCK */
    CHECK(sr_c_load(&async_res, 1) == SR_ERR_WOULD_BLOCK);

    /* Optional real SR inference check if models_dir contains waifu2x/models-cunet */
    if (models_dir && models_dir[0] != '\0')
    {
        char probe_model[1024];
        snprintf(probe_model, sizeof(probe_model), "%s/waifu2x/models-cunet/scale2.0x_model.param", models_dir);
        FILE* mfp = fopen(probe_model, "rb");
        if (mfp)
        {
            fclose(mfp);
            CHECK(sr_c_set_model_path(models_dir) == SR_OK);
            sr_task_result_t sr_res;
            int32_t sr_rc = sr_c_process(conv.data, conv.data_size, SR_MODEL_WAIFU2X_CUNET_UP2X, "png", 0, 0, 2.0f, 32, -1, &sr_res);
            if (sr_rc != SR_OK)
            {
                char err_buf[256];
                sr_c_get_last_error(err_buf, sizeof(err_buf));
                fprintf(stderr, "[C-API] real SR failed: rc=%d code=%s msg=%s last_err=%s\n",
                        sr_rc, sr_res.error_code, sr_res.error_message ? sr_res.error_message : "", err_buf);
            }
            CHECK(sr_rc == SR_OK);
            CHECK(sr_res.is_success == 1);
            CHECK(sr_res.out_width == 64 && sr_res.out_height == 64);
            printf("[C-API] real SR 32x32 -> %dx%d (%.3fs)\n", sr_res.out_width, sr_res.out_height, sr_res.tick);
            sr_c_task_result_free(&sr_res);
        }
    }

    CHECK(sr_c_stop(1) == SR_OK);
    CHECK(sr_c_get_lifecycle_state() == SR_STATE_UNINIT);

    sr_c_task_result_free(&conv);
    free(jpg_data);
    printf("[C-API] ALL TESTS PASSED\n");
    return 0;
}
