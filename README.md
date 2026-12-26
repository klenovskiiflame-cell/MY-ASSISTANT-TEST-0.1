# MY ASSISTANT — прошивка для LCKFB SZPI ESP32-S3

Проект собственной прошивки для платы LCKFB 实战派 / SZPI ESP32-S3. Интеграция с облачным Xiaozhi, потоковым голосом Opus и on-demand camera vision добавлена в исходники; остаётся аппаратная проверка на реальной плате.

## Текущий статус

- [x] Базовый проект ESP-IDF 5.5.4 для ESP32-S3.
- [x] Диагностика чипа, версии ESP-IDF, Flash и свободной внутренней памяти.
- [x] SDMMC 1-bit mount без автоматического форматирования.
- [x] Создание папок ассистента на SD без удаления пользовательских файлов.
- [x] Неразрушающий тест записи/чтения файла и запрос свободного места.
- [x] I2C-сканирование SDA GPIO1 / SCL GPIO2.
- [x] Проверка ACK PCA9557 (0x19), touch family FT6336/FT5x06 (0x38), QMI8658 (0x6A); фактическое наличие подтверждается только UART-логом платы.
- [x] Драйверный этап ST7789 добавлен в исходники: PCA9557, SPI3 и тестовые цветовые полосы.
- [x] Успешная GitHub Actions сборка версии с дисплеем (run №15; build, merged BIN и artifact прошли).
- [ ] Проверка экрана и I2C на физической плате.
- [x] Добавлена безопасная диагностика FT6336: чтение ID и опрос координат без записи конфигурации.
- [x] FT6336 подключён к LVGL pointer input через read-only callback; CI run №29 успешно, физическая проверка координат ещё нужна.
- [x] Добавлен QMI8658 bring-up: WHO_AM_I, штатная конфигурация акселерометра/гироскопа и чтение первого raw sample.
- [x] Добавлен GC0308: съёмка по кнопке, JPEG-конвертация и атомарное сохранение в `/sdcard/assistant/photos`; камера возвращается в standby после кадра.
- [x] Добавлена запись 5 секунд с двух микрофонов ES7210 (48 kHz, 16-bit stereo) в WAV на SD по кнопке RECORD 5S. Добавлен отдельный короткий низкоуровневый тест ES8311: кнопка BEEP включает PA_EN только после инициализации кодека и выключает сразу после тона; звук/уровень требуют аппаратной проверки.
- [x] ES7210/ES8311 continuous Xiaozhi audio streaming is implemented: 24 kHz I2S full-duplex, 16 kHz mono Opus uplink, decoded Opus playback, push-to-talk. Physical clock/channel validation and AEC/VAD remain pending.
- [x] Добавлено BLE Wi-Fi provisioning с Security 1, одноразовым случайным PoP и сохранением Wi-Fi credentials в NVS; для первого подключения использовать приложение Espressif ESP BLE Provisioning; имя устройства и одноразовый код отображаются на экране; код не выводится в UART.
- [x] Интегрирован официальный компонент Espressif `esp_xiaozhi` 0.2.0: bootstrap/activation, MQTT+UDP или WebSocket transport, события чата.
- [x] Добавлен OPUS audio pipeline: микрофоны ES7210 → 16 kHz mono Opus uplink; декодирование ответного Opus → ES8311; push-to-talk кнопка TALK.
- [x] MCP camera tool: по явному запросу пользователя GC0308 делает JPEG, сохраняет его на SD при наличии карты и отправляет в Xiaozhi Vision; ответ возвращается в чат для озвучивания.
- [x] Добавлен стартовый экран состояния на LVGL 8.3; последний полный CI build №69 успешно собрал merged BIN для commit `f879096`.
- [ ] Долговременная локальная память, OTA и проверка восстановления после обновления.
- [ ] Wake word, VAD и AEC; текущий голосовой режим — push-to-talk.

Сборка с дисплейным тестом подтверждена: [run №15](https://github.com/klenovskiiflame-cell/MY-ASSISTANT-TEST-0.1/actions/runs/52005227136). CI для Pull Request включён и проверен: [run №16](https://github.com/klenovskiiflame-cell/MY-ASSISTANT-TEST-0.1/actions/runs/52005329030). LVGL touch input собрался успешно в [run №29](https://github.com/klenovskiiflame-cell/MY-ASSISTANT-TEST-0.1/actions/runs/52009227129). Последний интегрированный PR #11 (Xiaozhi voice + vision, камера, IMU, аудио и BLE provisioning) собран успешно в [run №69](https://github.com/klenovskiiflame-cell/MY-ASSISTANT-TEST-0.1/actions/runs/52015782608); artifact `MY_ASSISTANT_TEST_0.1_ESP32-S3` создан для commit `f879096`. Проверка сборки не равна проверке на физическом устройстве.

## Плата и GPIO

Проект ориентирован на ESP32-S3-WROOM-1-N16R8: 16 MB Flash и 8 MB Octal PSRAM. Реальные параметры экземпляра следует подтвердить по UART.

Подробная карта и ограничения: [docs/BOARD_PINMAP.md](docs/BOARD_PINMAP.md). Инструкции: [подключение Xiaozhi](docs/XIAOZHI_SETUP.md), [camera vision](docs/XIAOZHI_VISION.md), [аудиотракт](docs/XIAOZHI_AUDIO.md), [аппаратная приёмка](docs/VALIDATION_CHECKLIST.md). GPIO камеры и аудиотракта сверены с [официальным руководством LCKFB по камере](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/camera.html), [ES7210](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/audio-input-es7210.html) и [ES8311](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/audio-output-es8311.html); камера запускается только по кнопке PHOTO или явному запросу через Xiaozhi MCP tool и после кадра возвращается в standby; запись с микрофонов запускается только при удержании TALK или отдельном диагностическом REC 5S; PA_EN включается только во время TTS.

| Функция | GPIO / адрес |
|---|---|
| I2C SDA / SCL | GPIO1 / GPIO2 |
| SDMMC CLK / CMD / D0 | GPIO47 / GPIO48 / GPIO21 |
| LCD ST7789 MOSI / SCLK / D-C | GPIO40 / GPIO41 / GPIO39 |
| LCD SPI host / mode | SPI3_HOST / mode 2 |
| LCD CS | PCA9557 0x19, IO0 (active-low) |
| Усилитель динамика enable | PCA9557 IO1 (в тесте остаётся выключенным) |
| Camera power-down | PCA9557 IO2 |
| LCD backlight | GPIO42, active-low |

GPIO35–37 заняты Octal PSRAM. GPIO46 требует особого внимания к загрузочному уровню. Не назначать периферию на эти линии.

## Дисплейный тест

Прошивка сканирует I2C, затем конфигурирует PCA9557: PA_EN остаётся выключенным, LCD_CS переводится в активный низкий уровень. Далее инициализирует ST7789 по SPI3 и отправляет три тестовые цветовые полосы. Backlight GPIO42 включается активным низким уровнем после инициализации панели.

Тест дисплея и стартовый экран LVGL добавлены в прошивку, но ещё должны быть проверены на реальной плате. UI показывает статус дисплея, touch-диагностики, сети, AI и SD. FT6336 подключён к LVGL как read-only pointer input: считывается первая точка касания, записи конфигурации и переключения INT/RESET нет. На экране добавлена кнопка TEST TOUCH с визуальной реакцией. Преобразование координат повторяет документированную ориентацию LCKFB, но требует проверки на физической плате. Штатный `esp_lcd_touch_ft5x06` не используется, поскольку его инициализация записывает пороги и тайминги в регистры контроллера. При ошибке PCA9557 дисплейный этап останавливается.

## SD / TF

SDMMC 1-bit: CLK GPIO47, CMD GPIO48, D0 GPIO21. Ожидается FAT32. Автоформатирование выключено (format_if_mount_failed = false).

Создаваемые каталоги: /sdcard/assistant/{config,memory,notes,recordings,photos,music,cache,backups,logs,diagnostics}

Проверочный файл: /sdcard/assistant/diagnostics/boot_test.txt.

## I2C и неопределённости

Шина I2C общая: SDA GPIO1, SCL GPIO2. Документированные адреса PCA9557, FT6336/FT5x06 family и QMI8658 приведены в pin map. I2C ACK не доказывает модель устройства. Адреса и режимы аудиокодеков не используются как подтверждённые, пока не сверены с конкретной схемой/ревизией.

## Сборка

Локальная установка ESP-IDF не требуется. GitHub Actions использует контейнер Espressif ESP-IDF 5.5.4 (требуется `esp_xiaozhi` >=5.5).

1. Откройте вкладку Actions.
2. Выберите workflow Build MY ASSISTANT test firmware.
3. Откройте успешный запуск и скачайте artifact MY_ASSISTANT_TEST_0.1_ESP32-S3.

Локально при наличии ESP-IDF 5.5.4:
    idf.py set-target esp32s3
    idf.py build

## Безопасность

- Автоматическое форматирование SD запрещено.
- Не используйте erase-all без необходимости.
- Перед заменой заводской прошивки сохраните оригинальный образ.
- Не прошивайте отдельные бинарники, не сверив partition table и адреса из workflow.
- Не коммитьте API-ключи, Wi-Fi пароли и другие секреты.
- Не включайте усилитель, камеру и аудиотракт до их отдельных проверок.
- Сборка в CI подтверждает компиляцию и создание merged-бинарника, но не гарантирует работу платы.

## Структура

- main/app_main.c — диагностика чипа, I2C и SD.
- main/display.c — инициализация PCA9557/ST7789, тестовый паттерн и передача handles в LVGL.
- main/app_ui.c — статусный экран LVGL и push-to-talk кнопка.
- main/xiaozhi.c — Xiaozhi bootstrap, активация, события чата и управление audio session.
- main/audio_stream.cpp — OPUS encode/decode и потоковый ES7210/ES8311 audio path.
- main/touch.c — read-only диагностика FT6336 и LVGL pointer input по I2C.
- components/storage/ — SD mount.
- partitions/partitions.csv — таблица разделов Flash.
- sdkconfig.defaults — настройки ESP-IDF.
- scripts/FLASH_INSTRUCTIONS_RU.md — инструкции по прошивке.
- docs/BOARD_PINMAP.md — карта подключений.
- docs/TECHNICAL_SPEC.md и docs/ROADMAP.md — требования и план.

## Следующий этап

Следующий этап — первый контролируемый запуск на физической плате: экран/touch, SD, IMU, камера, микрофоны, динамик, BLE provisioning, Xiaozhi activation, push-to-talk и vision. Подробный порядок — docs/VALIDATION_CHECKLIST.md. PR #11 пока открыт; artifact собран с его head commit и доступен в Actions даже до merge. Не считать функции аппаратно проверенными до прохождения чек-листа.
