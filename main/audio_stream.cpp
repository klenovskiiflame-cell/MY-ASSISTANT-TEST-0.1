#include "audio_stream.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include <cstring>
#include <new>

#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_xiaozhi_chat.h"
#include "opus_encoder.h"
#include "opus_decoder.h"
#include "opus_resampler.h"

#define AUDIO_I2C_PORT I2C_NUM_0
#define AUDIO_I2S_PORT I2S_NUM_0
#define AUDIO_BOARD_RATE 24000
#define AUDIO_INPUT_CHANNELS 2
#define AUDIO_OPUS_RATE 16000
#define AUDIO_FRAME_MS 60
#define AUDIO_INPUT_FRAMES ((AUDIO_BOARD_RATE * AUDIO_FRAME_MS) / 1000)
#define AUDIO_OPUS_FRAMES ((AUDIO_OPUS_RATE * AUDIO_FRAME_MS) / 1000)
#define AUDIO_MAX_OPUS_PACKET 1000
#define AUDIO_PLAY_QUEUE_DEPTH 6

static const char *TAG = "AUDIO_STREAM";

typedef struct {
    uint16_t length;
    uint8_t data[AUDIO_MAX_OPUS_PACKET];
} opus_queue_item_t;

static i2c_master_bus_handle_t s_i2c_bus;
static bool s_owns_i2c_bus;
static i2s_chan_handle_t s_tx_channel;
static i2s_chan_handle_t s_rx_channel;
static const audio_codec_ctrl_if_t *s_out_ctrl;
static const audio_codec_ctrl_if_t *s_in_ctrl;
static const audio_codec_data_if_t *s_data_if;
static const audio_codec_if_t *s_out_codec_if;
static const audio_codec_if_t *s_in_codec_if;
static const audio_codec_gpio_if_t *s_gpio_if;
static esp_codec_dev_handle_t s_out_dev;
static esp_codec_dev_handle_t s_in_dev;
static QueueHandle_t s_play_queue;
static std::unique_ptr<OpusEncoderWrapper> s_encoder;
static std::unique_ptr<OpusDecoderWrapper> s_decoder;
static OpusResampler s_input_resampler;
static OpusResampler s_output_resampler;
static std::mutex s_codec_mutex;
static std::atomic<bool> s_initialized{false};
static std::atomic<bool> s_capture_requested{false};
static std::atomic<bool> s_speaker_requested{false};
static std::atomic<bool> s_input_open{false};
static std::atomic<bool> s_output_open{false};
static std::atomic<uint32_t> s_chat_handle{0};
static int s_decoder_rate = AUDIO_BOARD_RATE;
static int s_decoder_frame_ms = AUDIO_FRAME_MS;

static esp_err_t get_i2c_bus(void)
{
    if (s_i2c_bus != nullptr) return ESP_OK;
    esp_err_t err = i2c_master_get_bus_handle(AUDIO_I2C_PORT, &s_i2c_bus);
    if (err == ESP_OK) {
        s_owns_i2c_bus = false;
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .i2c_port = AUDIO_I2C_PORT,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = {.enable_internal_pullup = true},
    };
    err = i2c_new_master_bus(&cfg, &s_i2c_bus);
    if (err == ESP_OK) s_owns_i2c_bus = true;
    return err;
}

static esp_err_t set_pa_enabled(bool enabled)
{
    if (s_i2c_bus == nullptr) return ESP_ERR_INVALID_STATE;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x19,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = nullptr;
    esp_err_t err = i2c_master_bus_add_device(s_i2c_bus, &cfg, &dev);
    uint8_t reg = 0x01;
    uint8_t value = 0x00;
    if (err == ESP_OK) err = i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 1000);
    if (err == ESP_OK) {
        value = enabled ? static_cast<uint8_t>(value | 0x02) :
                          static_cast<uint8_t>(value & static_cast<uint8_t>(~0x02));
        const uint8_t write_data[] = {0x01, value};
        err = i2c_master_transmit(dev, write_data, sizeof(write_data), 1000);
    }
    if (dev != nullptr) {
        const esp_err_t cleanup = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup;
    }
    return err;
}

static esp_err_t open_input(void)
{
    if (s_input_open.load()) return ESP_OK;
    esp_codec_dev_sample_info_t sample = {
        .bits_per_sample = 16,
        .channel = AUDIO_INPUT_CHANNELS,
        .channel_mask = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
        .sample_rate = AUDIO_BOARD_RATE,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
    if (esp_codec_dev_open(s_in_dev, &sample) != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (esp_codec_dev_set_in_gain(s_in_dev, 26.0f) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "Could not set ES7210 gain; retaining codec default");
    }
    s_input_open.store(true);
    ESP_LOGI(TAG, "ES7210 capture opened: 24 kHz stereo");
    return ESP_OK;
}

static void close_input(void)
{
    if (s_input_open.exchange(false)) {
        esp_codec_dev_close(s_in_dev);
        ESP_LOGI(TAG, "ES7210 capture closed");
    }
}

static esp_err_t open_output(void)
{
    if (s_output_open.load()) return ESP_OK;
    esp_codec_dev_sample_info_t sample = {
        .bits_per_sample = 16,
        .channel = 1,
        .channel_mask = ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0),
        .sample_rate = AUDIO_BOARD_RATE,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
    if (esp_codec_dev_open(s_out_dev, &sample) != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (esp_codec_dev_set_out_vol(s_out_dev, 35) != ESP_CODEC_DEV_OK) {
        esp_codec_dev_close(s_out_dev);
        return ESP_FAIL;
    }
    esp_err_t err = set_pa_enabled(true);
    if (err != ESP_OK) {
        esp_codec_dev_close(s_out_dev);
        return err;
    }
    s_output_open.store(true);
    ESP_LOGI(TAG, "ES8311 playback opened");
    return ESP_OK;
}

static void close_output(void)
{
    if (s_output_open.exchange(false)) {
        set_pa_enabled(false);
        esp_codec_dev_close(s_out_dev);
        ESP_LOGI(TAG, "ES8311 playback closed; PA_EN low");
    } else {
        set_pa_enabled(false);
    }
}

static void microphone_task(void *arg)
{
    (void)arg;
    std::vector<int16_t> stereo(AUDIO_INPUT_FRAMES * AUDIO_INPUT_CHANNELS);
    std::vector<int16_t> mono(AUDIO_INPUT_FRAMES);
    std::vector<int16_t> opus_pcm(AUDIO_OPUS_FRAMES);
    while (true) {
        if (!s_capture_requested.load()) {
            close_input();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (open_input() != ESP_OK) {
            ESP_LOGE(TAG, "Could not open ES7210 input");
            s_capture_requested.store(false);
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        const int read_err = esp_codec_dev_read(
            s_in_dev, stereo.data(), static_cast<int>(stereo.size() * sizeof(int16_t)));
        if (read_err != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "ES7210 read failed: %d", static_cast<int>(read_err));
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!s_capture_requested.load()) continue;

        for (size_t i = 0; i < AUDIO_INPUT_FRAMES; ++i) {
            const int32_t mixed = static_cast<int32_t>(stereo[i * 2]) +
                                  static_cast<int32_t>(stereo[i * 2 + 1]);
            mono[i] = static_cast<int16_t>(mixed / 2);
        }
        s_input_resampler.Process(mono.data(), static_cast<int>(AUDIO_INPUT_FRAMES), opus_pcm.data());

        std::vector<uint8_t> opus;
        if (!s_encoder->Encode(std::move(opus_pcm), opus) || opus.empty()) {
            opus_pcm.resize(AUDIO_OPUS_FRAMES);
            continue;
        }
        opus_pcm.resize(AUDIO_OPUS_FRAMES);

        const uint32_t chat = s_chat_handle.load();
        if (chat != 0 && esp_xiaozhi_chat_is_audio_channel_opened(chat)) {
            const esp_err_t send_err = esp_xiaozhi_chat_send_audio_data(
                chat, reinterpret_cast<const char *>(opus.data()), opus.size());
            if (send_err != ESP_OK && send_err != ESP_ERR_TIMEOUT && send_err != ESP_FAIL) {
                ESP_LOGW(TAG, "Xiaozhi uplink send failed: %s", esp_err_to_name(send_err));
            }
        }
    }
}

static void playback_task(void *arg)
{
    (void)arg;
    opus_queue_item_t item = {};
    while (true) {
        if (xQueueReceive(s_play_queue, &item, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (!s_speaker_requested.load()) continue;
            if (open_output() != ESP_OK) {
                ESP_LOGE(TAG, "Could not open ES8311 output");
                continue;
            }
            std::vector<uint8_t> packet(item.data, item.data + item.length);
            std::vector<int16_t> pcm;
            {
                std::lock_guard<std::mutex> lock(s_codec_mutex);
                if (s_decoder == nullptr || !s_decoder->Decode(std::move(packet), pcm) || pcm.empty()) continue;
                if (s_decoder_rate != AUDIO_BOARD_RATE) {
                    std::vector<int16_t> resampled(s_output_resampler.GetOutputSamples(static_cast<int>(pcm.size())));
                    s_output_resampler.Process(pcm.data(), static_cast<int>(pcm.size()), resampled.data());
                    pcm = std::move(resampled);
                }
            }
            const int write_err = esp_codec_dev_write(
                s_out_dev, pcm.data(), static_cast<int>(pcm.size() * sizeof(int16_t)));
            if (write_err != ESP_CODEC_DEV_OK) {
                ESP_LOGW(TAG, "ES8311 playback write failed: %d", static_cast<int>(write_err));
            }
        } else if (!s_speaker_requested.load()) {
            close_output();
        }
    }
}

extern "C" esp_err_t board_audio_stream_init(void)
{
    bool expected = false;
    if (!s_initialized.compare_exchange_strong(expected, true)) return ESP_OK;

    esp_err_t err = get_i2c_bus();
    if (err != ESP_OK) goto fail;

    {
        const i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(AUDIO_I2S_PORT, I2S_ROLE_MASTER);
        err = i2s_new_channel(&chan_cfg, &s_tx_channel, &s_rx_channel);
        if (err != ESP_OK) goto fail;
    }
    {
        const i2s_std_config_t tx_cfg = {
            .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_BOARD_RATE),
            .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
            .gpio_cfg = {
                .mclk = GPIO_NUM_38, .bclk = GPIO_NUM_14, .ws = GPIO_NUM_13,
                .dout = GPIO_NUM_45, .din = I2S_GPIO_UNUSED,
                .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
            },
        };
        err = i2s_channel_init_std_mode(s_tx_channel, &tx_cfg);
        if (err != ESP_OK) goto fail;
    }
    {
        const i2s_tdm_config_t rx_cfg = {
            .clk_cfg = {
                .sample_rate_hz = AUDIO_BOARD_RATE,
                .clk_src = I2S_CLK_SRC_DEFAULT,
                .mclk_multiple = I2S_MCLK_MULTIPLE_256,
                .bclk_div = 8,
            },
            .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
                I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
                static_cast<i2s_tdm_slot_mask_t>(I2S_TDM_SLOT0 | I2S_TDM_SLOT1)),
            .gpio_cfg = {
                .mclk = GPIO_NUM_38, .bclk = GPIO_NUM_14, .ws = GPIO_NUM_13,
                .dout = I2S_GPIO_UNUSED, .din = GPIO_NUM_12,
                .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
            },
        };
        err = i2s_channel_init_tdm_mode(s_rx_channel, &rx_cfg);
        if (err != ESP_OK) goto fail;
    }

    {
        audio_codec_i2s_cfg_t data_cfg = {
            .port = AUDIO_I2S_PORT, .rx_handle = s_rx_channel, .tx_handle = s_tx_channel,
        };
        s_data_if = audio_codec_new_i2s_data(&data_cfg);
        if (s_data_if == nullptr) { err = ESP_FAIL; goto fail; }
    }
    {
        audio_codec_i2c_cfg_t out_i2c = {
            .port = AUDIO_I2C_PORT, .addr = 0x30, .bus_handle = s_i2c_bus,
        };
        s_out_ctrl = audio_codec_new_i2c_ctrl(&out_i2c);
        if (s_out_ctrl == nullptr) { err = ESP_FAIL; goto fail; }
        s_gpio_if = audio_codec_new_gpio();
        if (s_gpio_if == nullptr) { err = ESP_FAIL; goto fail; }
        es8311_codec_cfg_t out_cfg = {
            .ctrl_if = s_out_ctrl, .gpio_if = s_gpio_if,
            .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
            .pa_pin = -1, .pa_reverted = false, .master_mode = false,
            .use_mclk = true, .digital_mic = false,
            .invert_mclk = false, .invert_sclk = false,
            .no_dac_ref = false, .mclk_div = I2S_MCLK_MULTIPLE_256,
        };
        s_out_codec_if = es8311_codec_new(&out_cfg);
        if (s_out_codec_if == nullptr) { err = ESP_FAIL; goto fail; }
        esp_codec_dev_cfg_t dev_cfg = {
            .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = s_out_codec_if, .data_if = s_data_if,
        };
        s_out_dev = esp_codec_dev_new(&dev_cfg);
        if (s_out_dev == nullptr) { err = ESP_ERR_NO_MEM; goto fail; }
    }
    {
        audio_codec_i2c_cfg_t in_i2c = {
            .port = AUDIO_I2C_PORT, .addr = 0x82, .bus_handle = s_i2c_bus,
        };
        s_in_ctrl = audio_codec_new_i2c_ctrl(&in_i2c);
        if (s_in_ctrl == nullptr) { err = ESP_FAIL; goto fail; }
        es7210_codec_cfg_t in_cfg = {
            .ctrl_if = s_in_ctrl, .master_mode = false,
            .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
            .mclk_src = ES7210_MCLK_FROM_PAD,
            .mclk_div = I2S_MCLK_MULTIPLE_256,
        };
        s_in_codec_if = es7210_codec_new(&in_cfg);
        if (s_in_codec_if == nullptr) { err = ESP_FAIL; goto fail; }
        esp_codec_dev_cfg_t dev_cfg = {
            .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = s_in_codec_if, .data_if = s_data_if,
        };
        s_in_dev = esp_codec_dev_new(&dev_cfg);
        if (s_in_dev == nullptr) { err = ESP_ERR_NO_MEM; goto fail; }
    }

    s_encoder.reset(new (std::nothrow) OpusEncoderWrapper(AUDIO_OPUS_RATE, 1, AUDIO_FRAME_MS));
    s_decoder.reset(new (std::nothrow) OpusDecoderWrapper(AUDIO_BOARD_RATE, 1, AUDIO_FRAME_MS));
    if (!s_encoder || !s_decoder) { err = ESP_ERR_NO_MEM; goto fail; }
    s_encoder->SetComplexity(0);
    s_input_resampler.Configure(AUDIO_BOARD_RATE, AUDIO_OPUS_RATE);
    s_output_resampler.Configure(AUDIO_BOARD_RATE, AUDIO_BOARD_RATE);

    s_play_queue = xQueueCreate(AUDIO_PLAY_QUEUE_DEPTH, sizeof(opus_queue_item_t));
    if (s_play_queue == nullptr) { err = ESP_ERR_NO_MEM; goto fail; }

    if (xTaskCreate(microphone_task, "xiaozhi_mic", 8192, nullptr, 7, nullptr) != pdPASS) {
        err = ESP_ERR_NO_MEM; goto fail;
    }
    if (xTaskCreate(playback_task, "xiaozhi_play", 6144, nullptr, 6, nullptr) != pdPASS) {
        err = ESP_ERR_NO_MEM; goto fail;
    }

    set_pa_enabled(false);
    ESP_LOGI(TAG, "Xiaozhi audio pipeline ready: ES7210 24 kHz stereo -> Opus 16 kHz mono; ES8311 24 kHz output");
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "Audio stream initialization failed: %s", esp_err_to_name(err));
    s_initialized.store(false);
    if (s_in_dev) { esp_codec_dev_delete(s_in_dev); s_in_dev = nullptr; }
    if (s_out_dev) { esp_codec_dev_delete(s_out_dev); s_out_dev = nullptr; }
    if (s_in_codec_if) { audio_codec_delete_codec_if(s_in_codec_if); s_in_codec_if = nullptr; }
    if (s_out_codec_if) { audio_codec_delete_codec_if(s_out_codec_if); s_out_codec_if = nullptr; }
    if (s_in_ctrl) { audio_codec_delete_ctrl_if(s_in_ctrl); s_in_ctrl = nullptr; }
    if (s_out_ctrl) { audio_codec_delete_ctrl_if(s_out_ctrl); s_out_ctrl = nullptr; }
    if (s_gpio_if) { audio_codec_delete_gpio_if(s_gpio_if); s_gpio_if = nullptr; }
    if (s_data_if) { audio_codec_delete_data_if(s_data_if); s_data_if = nullptr; }
    if (s_rx_channel) { i2s_del_channel(s_rx_channel); s_rx_channel = nullptr; }
    if (s_tx_channel) { i2s_del_channel(s_tx_channel); s_tx_channel = nullptr; }
    if (s_owns_i2c_bus && s_i2c_bus) { i2c_del_master_bus(s_i2c_bus); s_i2c_bus = nullptr; }
    return err;
}

extern "C" void board_audio_stream_set_chat_handle(uint32_t chat_handle)
{
    s_chat_handle.store(chat_handle);
}

extern "C" void board_audio_stream_set_decoder_params(int sample_rate, int frame_duration_ms)
{
    if (sample_rate < 8000 || sample_rate > 48000 || frame_duration_ms < 10 || frame_duration_ms > 120) return;
    std::lock_guard<std::mutex> lock(s_codec_mutex);
    if (s_decoder_rate == sample_rate && s_decoder_frame_ms == frame_duration_ms) return;
    s_decoder.reset(new (std::nothrow) OpusDecoderWrapper(sample_rate, 1, frame_duration_ms));
    if (s_decoder == nullptr) {
        ESP_LOGE(TAG, "Failed to allocate negotiated Opus decoder");
        return;
    }
    s_decoder_rate = sample_rate;
    s_decoder_frame_ms = frame_duration_ms;
    if (sample_rate != AUDIO_BOARD_RATE) s_output_resampler.Configure(sample_rate, AUDIO_BOARD_RATE);
    ESP_LOGI(TAG, "Negotiated Xiaozhi downlink: %d Hz, %d ms", sample_rate, frame_duration_ms);
}

extern "C" void board_audio_stream_start_capture(void)
{
    if (s_initialized.load()) s_capture_requested.store(true);
}

extern "C" void board_audio_stream_stop_capture(void)
{
    s_capture_requested.store(false);
}

extern "C" void board_audio_stream_set_speaker_enabled(bool enabled)
{
    s_speaker_requested.store(enabled);
    if (!enabled && s_play_queue != nullptr) xQueueReset(s_play_queue);
}

extern "C" void board_audio_stream_enqueue_opus(const uint8_t *data, size_t length)
{
    if (data == nullptr || length == 0 || length > AUDIO_MAX_OPUS_PACKET || s_play_queue == nullptr) return;
    opus_queue_item_t item = {};
    item.length = static_cast<uint16_t>(length);
    memcpy(item.data, data, length);
    if (xQueueSend(s_play_queue, &item, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Downlink audio queue full; dropping Opus packet");
    }
}
