#include "audio.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "driver/i2c_master.h"
#include "driver/i2s_tdm.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage.h"

#define AUDIO_I2C_PORT I2C_NUM_0
#define AUDIO_I2S_PORT I2S_NUM_0
#define AUDIO_SAMPLE_RATE 48000U
#define AUDIO_CHANNELS 2U
#define AUDIO_BITS 16U
#define AUDIO_DURATION_SECONDS 5U
#define AUDIO_MIC_GAIN_DB 30.0f

static const char *TAG = "BOARD_AUDIO";

typedef struct __attribute__((packed)) {
    char riff[4];
    uint32_t riff_size;
    char wave[4];
    char fmt[4];
    uint32_t fmt_size;
    uint16_t audio_format;
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits_per_sample;
    char data[4];
    uint32_t data_size;
} wav_header_t;

static esp_err_t audio_get_i2c_bus(i2c_master_bus_handle_t *bus, bool *owns_bus)
{
    esp_err_t err = i2c_master_get_bus_handle(AUDIO_I2C_PORT, bus);
    if (err == ESP_OK) {
        *owns_bus = false;
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .i2c_port = AUDIO_I2C_PORT,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    err = i2c_new_master_bus(&cfg, bus);
    if (err == ESP_OK) *owns_bus = true;
    return err;
}

static esp_err_t set_pa_enabled(i2c_master_bus_handle_t bus, bool enabled)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x19, .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev);
    uint8_t reg = 0x01, value = 0x04;
    if (err == ESP_OK) err = i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 1000);
    if (err == ESP_OK) {
        value = enabled ? (uint8_t)(value | 0x02) : (uint8_t)(value & (uint8_t)~0x02);
        const uint8_t write_data[] = {0x01, value};
        err = i2c_master_transmit(dev, write_data, sizeof(write_data), 1000);
    }
    if (dev != NULL) {
        esp_err_t cleanup = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup;
    }
    return err;
}

static int16_t triangle_sample(uint32_t frame)
{
    const uint32_t phase = (frame * 440U) % AUDIO_SAMPLE_RATE;
    const int32_t amplitude = 1800;
    if (phase < AUDIO_SAMPLE_RATE / 4U) {
        return (int16_t)(-amplitude + (int32_t)(phase * (2U * amplitude)) / (AUDIO_SAMPLE_RATE / 4U));
    }
    if (phase < 3U * AUDIO_SAMPLE_RATE / 4U) {
        return (int16_t)(amplitude - (int32_t)((phase - AUDIO_SAMPLE_RATE / 4U) * (2U * amplitude)) /
                         (AUDIO_SAMPLE_RATE / 2U));
    }
    return (int16_t)(-amplitude + (int32_t)((phase - 3U * AUDIO_SAMPLE_RATE / 4U) * (2U * amplitude)) /
                     (AUDIO_SAMPLE_RATE / 4U));
}

esp_err_t board_audio_speaker_test(void)
{
    i2c_master_bus_handle_t bus = NULL;
    bool owns_bus = false;
    i2s_chan_handle_t tx = NULL;
    esp_codec_dev_handle_t codec = NULL;
    const audio_codec_ctrl_if_t *ctrl_if = NULL;
    const audio_codec_data_if_t *data_if = NULL;
    const audio_codec_if_t *codec_if = NULL;
    const audio_codec_gpio_if_t *gpio_if = NULL;
    esp_err_t err = audio_get_i2c_bus(&bus, &owns_bus);
    if (err != ESP_OK) goto cleanup;

    const i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(AUDIO_I2S_PORT, I2S_ROLE_MASTER);
    err = i2s_new_channel(&chan_cfg, &tx, NULL);
    if (err != ESP_OK) goto cleanup;
    const i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_NUM_38, .bclk = GPIO_NUM_14, .ws = GPIO_NUM_13,
            .dout = GPIO_NUM_45, .din = GPIO_NUM_NC,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    i2s_std_config_t std_cfg_mutable = std_cfg;
    std_cfg_mutable.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    err = i2s_channel_init_std_mode(tx, &std_cfg_mutable);
    if (err != ESP_OK) goto cleanup;

    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = AUDIO_I2C_PORT, .addr = 0x30, /* ES8311 7-bit 0x18, codec layer takes 8-bit address */ .bus_handle = bus,
    };
    ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (ctrl_if == NULL) { err = ESP_FAIL; goto cleanup; }
    audio_codec_i2s_cfg_t data_cfg = {
        .port = AUDIO_I2S_PORT, .rx_handle = NULL, .tx_handle = tx,
    };
    data_if = audio_codec_new_i2s_data(&data_cfg);
    if (data_if == NULL) { err = ESP_FAIL; goto cleanup; }
    gpio_if = audio_codec_new_gpio();
    es8311_codec_cfg_t codec_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = -1,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .no_dac_ref = false,
        .mclk_div = I2S_MCLK_MULTIPLE_256,
    };
    codec_if = es8311_codec_new(&codec_cfg);
    if (codec_if == NULL) { err = ESP_FAIL; goto cleanup; }
    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = codec_if, .data_if = data_if,
    };
    codec = esp_codec_dev_new(&dev_cfg);
    if (codec == NULL) { err = ESP_ERR_NO_MEM; goto cleanup; }
    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = AUDIO_BITS, .channel = AUDIO_CHANNELS, .channel_mask = 0x03,
        .sample_rate = AUDIO_SAMPLE_RATE, .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
    if (esp_codec_dev_open(codec, &sample_cfg) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "ES8311 open failed");
        err = ESP_FAIL;
        goto cleanup;
    }
    if (esp_codec_dev_set_out_vol(codec, 20) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_set_out_mute(codec, false) != ESP_CODEC_DEV_OK) {
        err = ESP_FAIL;
        goto cleanup;
    }

    /* PA_EN is raised only after codec initialization and only for this short user-requested test. */
    err = set_pa_enabled(bus, true);
    if (err != ESP_OK) goto cleanup;

    int16_t pcm[1024 * AUDIO_CHANNELS];
    uint32_t frame_index = 0;
    const uint32_t total_frames = AUDIO_SAMPLE_RATE;
    ESP_LOGI(TAG, "ES8311 low-level speaker test: 440 Hz, low amplitude, 1 second");
    while (frame_index < total_frames) {
        size_t frames = 1024;
        if (frames > total_frames - frame_index) frames = total_frames - frame_index;
        for (size_t i = 0; i < frames; ++i) {
            const int16_t sample = triangle_sample(frame_index + (uint32_t)i);
            pcm[2*i] = sample;
            pcm[2*i+1] = sample;
        }
        size_t bytes_written = 0;
        err = i2s_channel_write(tx, pcm, frames * AUDIO_CHANNELS * sizeof(int16_t),
                                &bytes_written, pdMS_TO_TICKS(1000));
        if (err != ESP_OK || bytes_written == 0) {
            if (err == ESP_OK) err = ESP_FAIL;
            goto cleanup;
        }
        frame_index += (uint32_t)(bytes_written / (AUDIO_CHANNELS * sizeof(int16_t)));
    }
    err = ESP_OK;

cleanup:
    if (bus != NULL) set_pa_enabled(bus, false);
    if (codec != NULL) esp_codec_dev_delete(codec);
    if (codec_if != NULL) audio_codec_delete_codec_if(codec_if);
    if (data_if != NULL) audio_codec_delete_data_if(data_if);
    if (ctrl_if != NULL) audio_codec_delete_ctrl_if(ctrl_if);
    if (gpio_if != NULL) audio_codec_delete_gpio_if(gpio_if);
    if (tx != NULL) i2s_del_channel(tx);
    if (owns_bus && bus != NULL) i2c_del_master_bus(bus);
    return err;
}

static esp_err_t write_wav_header(FILE *file, uint32_t data_size)
{
    const wav_header_t header = {
        .riff = {'R','I','F','F'},
        .riff_size = 36U + data_size,
        .wave = {'W','A','V','E'},
        .fmt = {'f','m','t',' '},
        .fmt_size = 16,
        .audio_format = 1,
        .channels = AUDIO_CHANNELS,
        .sample_rate = AUDIO_SAMPLE_RATE,
        .byte_rate = AUDIO_SAMPLE_RATE * AUDIO_CHANNELS * (AUDIO_BITS / 8U),
        .block_align = AUDIO_CHANNELS * (AUDIO_BITS / 8U),
        .bits_per_sample = AUDIO_BITS,
        .data = {'d','a','t','a'},
        .data_size = data_size,
    };
    return fwrite(&header, sizeof(header), 1, file) == 1 ? ESP_OK : ESP_FAIL;
}

esp_err_t board_audio_record_five_seconds(void)
{
    if (!storage_sd_is_mounted()) {
        ESP_LOGW(TAG, "Recording cancelled: microSD is not mounted");
        return ESP_ERR_INVALID_STATE;
    }

    i2c_master_bus_handle_t i2c_bus = NULL;
    bool owns_i2c_bus = false;
    i2s_chan_handle_t rx_channel = NULL;
    esp_codec_dev_handle_t codec = NULL;
    const audio_codec_ctrl_if_t *ctrl_if = NULL;
    const audio_codec_data_if_t *data_if = NULL;
    const audio_codec_if_t *codec_if = NULL;
    FILE *file = NULL;
    char temp_path[112] = {0};
    char final_path[112] = {0};
    esp_err_t err = audio_get_i2c_bus(&i2c_bus, &owns_i2c_bus);
    if (err != ESP_OK) goto cleanup;

    const i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    err = i2s_new_channel(&chan_cfg, NULL, &rx_channel);
    if (err != ESP_OK) goto cleanup;

    const i2s_tdm_config_t tdm_cfg = {
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT,
            I2S_SLOT_MODE_STEREO,
            I2S_TDM_SLOT0 | I2S_TDM_SLOT1),
        .clk_cfg = {
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .sample_rate_hz = AUDIO_SAMPLE_RATE,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .gpio_cfg = {
            .mclk = GPIO_NUM_38,
            .bclk = GPIO_NUM_14,
            .ws = GPIO_NUM_13,
            .dout = GPIO_NUM_NC,
            .din = GPIO_NUM_12,
        },
    };
    err = i2s_channel_init_tdm_mode(rx_channel, &tdm_cfg);
    if (err != ESP_OK) goto cleanup;

    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = AUDIO_I2C_PORT,
        .addr = 0x82, /* LCKFB 7-bit address 0x41; codec layer takes 8-bit address */
        .bus_handle = i2c_bus,
    };
    ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (ctrl_if == NULL) { err = ESP_FAIL; goto cleanup; }

    audio_codec_i2s_cfg_t data_cfg = {
        .port = AUDIO_I2S_PORT,
        .rx_handle = rx_channel,
        .tx_handle = NULL,
    };
    data_if = audio_codec_new_i2s_data(&data_cfg);
    if (data_if == NULL) { err = ESP_FAIL; goto cleanup; }

    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = ctrl_if,
        .master_mode = false,
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
        .mclk_src = ES7210_MCLK_FROM_PAD,
        .mclk_div = I2S_MCLK_MULTIPLE_256,
    };
    codec_if = es7210_codec_new(&es7210_cfg);
    if (codec_if == NULL) { err = ESP_FAIL; goto cleanup; }

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    codec = esp_codec_dev_new(&dev_cfg);
    if (codec == NULL) { err = ESP_ERR_NO_MEM; goto cleanup; }

    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = AUDIO_BITS,
        .channel = AUDIO_CHANNELS,
        .channel_mask = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
        .sample_rate = AUDIO_SAMPLE_RATE,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
    if (esp_codec_dev_open(codec, &sample_cfg) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "ES7210 open failed");
        err = ESP_FAIL;
        goto cleanup;
    }
    if (esp_codec_dev_set_in_gain(codec, AUDIO_MIC_GAIN_DB) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "Could not set ES7210 microphone gain; using codec default");
    }

    const uint32_t data_size = AUDIO_SAMPLE_RATE * AUDIO_CHANNELS * (AUDIO_BITS / 8U) * AUDIO_DURATION_SECONDS;
    const uint64_t stamp = (uint64_t)esp_timer_get_time();
    snprintf(temp_path, sizeof(temp_path), "/sdcard/assistant/recordings/mic_%llu.wav.tmp",
             (unsigned long long)stamp);
    snprintf(final_path, sizeof(final_path), "/sdcard/assistant/recordings/mic_%llu.wav",
             (unsigned long long)stamp);
    file = fopen(temp_path, "wb+");
    if (file == NULL) { err = ESP_FAIL; goto cleanup; }
    wav_header_t blank = {0};
    if (fwrite(&blank, sizeof(blank), 1, file) != 1) { err = ESP_FAIL; goto cleanup; }

    ESP_LOGI(TAG, "Recording started: two microphones, 48 kHz, 16-bit, 5 seconds");
    uint8_t buffer[4096];
    uint32_t recorded = 0;
    while (recorded < data_size) {
        size_t bytes_read = 0;
        err = i2s_channel_read(rx_channel, buffer, sizeof(buffer), &bytes_read, pdMS_TO_TICKS(1500));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I2S capture failed: %s", esp_err_to_name(err));
            goto cleanup;
        }
        if (bytes_read == 0) continue;
        if (bytes_read > data_size - recorded) bytes_read = data_size - recorded;
        if (fwrite(buffer, 1, bytes_read, file) != bytes_read) {
            err = ESP_FAIL;
            goto cleanup;
        }
        recorded += (uint32_t)bytes_read;
    }

    if (fseek(file, 0, SEEK_SET) != 0 || write_wav_header(file, recorded) != ESP_OK ||
        fflush(file) != 0 || fsync(fileno(file)) != 0) {
        err = ESP_FAIL;
        goto cleanup;
    }
    if (fclose(file) != 0) { file = NULL; err = ESP_FAIL; goto cleanup; }
    file = NULL;
    if (rename(temp_path, final_path) != 0) { err = ESP_FAIL; goto cleanup; }
    ESP_LOGI(TAG, "Recording saved: %s (%u bytes PCM)", final_path, (unsigned)recorded);
    err = ESP_OK;

cleanup:
    if (file != NULL) fclose(file);
    if (err != ESP_OK && temp_path[0] != '\0') unlink(temp_path);
    if (codec != NULL) esp_codec_dev_delete(codec);
    if (codec_if != NULL) audio_codec_delete_codec_if(codec_if);
    if (data_if != NULL) audio_codec_delete_data_if(data_if);
    if (ctrl_if != NULL) audio_codec_delete_ctrl_if(ctrl_if);
    if (rx_channel != NULL) i2s_del_channel(rx_channel);
    if (owns_i2c_bus && i2c_bus != NULL) i2c_del_master_bus(i2c_bus);
    return err;
}
