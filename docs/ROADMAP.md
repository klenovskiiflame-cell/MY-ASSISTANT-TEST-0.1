# План работ

## M0 — анализ и фиксация платформы
- [x] Инвентаризация ZIP: внутри один файл `merged-binary.bin` (10,164,289 bytes), исходников нет.
- [x] Извлечены строки версии: Xiaozhi 2.6.1; сборка ESP-IDF `v6.1.1-990-gf055aa2808c`.
- [x] Подтверждены в бинарнике: LichuangDevBoard, ST7789, FT5x06 driver, LVGL, camera path, ES7210/ES8311, Opus, WakeNet/MultiNet, WebSocket, MQTT, MCP, Tavily/Firecrawl tool strings, OTA/assets partition logic.
- [x] Сверены базовые линии SD/I2C/Expansion с документацией производителя.
- [ ] Сверить точную ревизию платы и схему.

## M1 — аппаратный bring-up
- [x] Создан каркас ESP-IDF.
- [x] Добавлен безопасный SDMMC 1-bit mount без auto-format.
- [ ] Собрать проект в целевой версии ESP-IDF.
- [ ] Проверить serial boot log, flash/PSRAM.
- [x] Добавить проверенную карту подключений LCD и PCA9557 в docs/BOARD_PINMAP.md.
- [ ] Проверить I2C scan на физической плате.
- [ ] Инициализировать PCA9557 и проверить LCD ST7789.
- [ ] Проверить touch, IMU, camera, audio.

## M2 — базовый ассистент
- [ ] Wi-Fi provisioning.
- [ ] Xiaozhi protocol adapter (WebSocket/MQTT).
- [ ] Audio capture/playback и codec.
- [ ] Wake word / VAD / AEC tuning.
- [ ] Облачный STT/LLM/TTS.

## M3 — локальная функциональность
- [ ] SD directory manager, JSONL conversation log, notes.
- [ ] Camera capture + cloud vision.
- [ ] Motion gestures.
- [ ] Audio recorder/player.

## M4 — расширение и релиз
- [ ] MCP tools, Home Assistant gateway.
- [ ] LVGL UI/animations.
- [ ] OTA rollback and recovery.
- [ ] Stress tests, power-loss tests, documentation and release image.
