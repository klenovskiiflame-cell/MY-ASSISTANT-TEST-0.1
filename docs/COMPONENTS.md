# Managed ESP-IDF components

| Component | Version | Purpose |
|---|---:|---|
| `lvgl/lvgl` | `~8.3.0` | LVGL UI |
| `espressif/esp_lvgl_port` | `~1.4.0` | LCD/touch port |
| `espressif/esp32-camera` | `^2.0.15` | GC0308 DVP capture |
| `espressif/esp_codec_dev` | `>=1.4.0,<1.5.0` | ES7210 / ES8311 codec layer |
| `espressif/esp_xiaozhi` | `~0.2.0` | Xiaozhi bootstrap, activation, MQTT/WebSocket chat, vision protocol APIs |
| `78/esp-opus-encoder` | `~2.4.1` | Opus encoder/decoder wrappers |
| `78/esp-opus` | `^1.0.5` | Opus codec core |

The Xiaozhi component requires ESP-IDF >=5.5, so CI is pinned to Espressif's `espressif/idf:v5.5.4` container. The audio pipeline negotiates downlink sample rate with Xiaozhi; the current board-side I2S clocks are configured for 24 kHz. Hardware validation is still required.
