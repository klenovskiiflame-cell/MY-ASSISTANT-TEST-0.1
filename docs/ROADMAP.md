# План работ

## M0 — анализ и фиксация платформы
- [x] Инвентаризация исходного ZIP: внутри один файл merged-binary.bin, исходников нет.
- [x] Извлечены строки версии: Xiaozhi 2.6.1; бинарник собран на ESP-IDF 6.1.1 development snapshot.
- [x] Подтверждены в бинарнике строки ST7789, FT5x06, LVGL, camera, ES7210/ES8311, Opus, WebSocket, MQTT, MCP и OTA.
- [x] Сверены основные GPIO дисплея, PCA9557, I2C и SD с документацией LCKFB.
- [ ] Сверить точную ревизию платы и схему.

## M1 — аппаратный bring-up
- [x] Создан каркас ESP-IDF 5.5.4 для ESP32-S3.
- [x] Добавлен безопасный SDMMC 1-bit mount без auto-format.
- [x] Добавлена диагностика чипа, Flash, heap и версии IDF.
- [x] Добавлено I2C-сканирование без записи в регистры устройств.
- [x] Добавлена карта GPIO LCD/PCA9557.
- [x] Добавлен драйверный этап PCA9557 + ST7789 с цветовым тестом (CI run №15 успешно).
- [ ] Подтвердить I2C-адреса по UART на физической плате.
- [ ] Подтвердить отображение тестовых полос на физическом дисплее.
- [ ] Подтвердить касание и координаты FT6336 на физической плате.
- [x] Добавлена read-only диагностика FT6336: chip/vendor ID и опрос точек без reset/INT (ожидает CI и теста на плате).
- [x] Добавить LVGL 8.3 / esp_lvgl_port 1.4 и стартовый экран состояния (ожидает CI и проверки на плате).
- [x] Подключить FT6336 к LVGL pointer input собственным read-only I2C callback без записи конфигурации (CI run №29 успешно; проверка координат на плате ожидается).
- [x] Добавить QMI8658 init и получение первого акселерометрического/гироскопического sample; ждёт аппаратного подтверждения.
- [x] Добавить on-demand GC0308 capture и сохранение JPEG на SD; ждёт аппаратного подтверждения.
- [ ] Реализовать и проверить аудиокодеки ES7210/ES8311, запись/воспроизведение и AEC на плате.

## M2 — базовый ассистент
- [x] Secure BLE Wi-Fi provisioning (Security 1 / random PoP / NVS credentials); hardware validation pending.
- [x] Подключён Espressif `esp_xiaozhi` 0.2.0: cloud bootstrap, activation, MQTT+UDP/WebSocket session transport.
- [x] Добавлен OPUS uplink/downlink pipeline и push-to-talk; аппаратная проверка ожидается.
- [x] MCP tool `self.camera.take_photo`: GC0308 JPEG capture → Xiaozhi Vision → текстовый результат в чат; вызывается только по явному запросу пользователя.
- [x] ES7210 dual-mic capture + WAV-to-SD action.
- [x] ES8311 streaming playback с управлением PA_EN по TTS-событиям; аппаратная проверка ожидается.
- [ ] AEC/VAD tuning and full-duplex audio.
- [ ] Wake word / VAD / AEC tuning.
- [ ] Облачный STT/LLM/TTS.

## M3 — локальная функциональность
- [ ] SD directory manager, JSONL conversation log, notes.
- [x] Camera capture + локальное сохранение JPEG на SD (если карта смонтирована) и on-demand cloud vision через `esp_xiaozhi_camera`.
- [ ] Motion gestures.
- [x] ES7210 WAV recorder and short ES8311 speaker self-test.
- [x] Streaming OPUS player and microphone uplink added.
- [ ] AEC and VAD.

## M4 — расширение и релиз
- [ ] MCP tools, Home Assistant gateway.
- [ ] Расширить LVGL UI/animations после подтверждения дисплея и touch.
- [ ] OTA rollback and recovery.
- [ ] Stress tests, power-loss tests, documentation and release image.

- [x] Xiaozhi Opus uplink/downlink and push-to-talk UI added; hardware validation pending.
- [ ] Wake word, VAD, AEC, persistent memory, OTA and full hardware validation.
