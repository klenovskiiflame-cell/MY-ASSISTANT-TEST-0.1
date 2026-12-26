# LCKFB SZPI ESP32-S3 — проверенная карта подключений

Источник: официальная документация LCKFB «立创·实战派 ESP32-S3»: [LVGL/touch](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/lvgl.html), [камера GC0308](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/camera.html), [аудиовход ES7210](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/audio-input-es7210.html), [аудиовыход ES8311](https://wiki.lckfb.com/zh-hans/szpi-esp32s3/beginner/audio-output-es8311.html). Сверено 27.12.2026.

## MCU и память
- Модуль: ESP32-S3-WROOM-1-N16R8; Flash 16 MB; Octal PSRAM 8 MB.
- GPIO35, GPIO36 и GPIO37 заняты Octal PSRAM; не назначать их периферии.
- GPIO46 требует корректного загрузочного уровня; не использовать без проверки схемы.

## Общая I2C-шина
| Сигнал | GPIO |
|---|---:|
| SDA | 1 |
| SCL | 2 |

К шине подключены датчик QMI8658, ёмкостный touch, аудиочипы и I/O expander. Нельзя переиспользовать эти линии под другие интерфейсы.

PCA9557 — 0x19; FT6336 — 0x38; QMI8658 — 0x6A. Модель FT6336 прямо указана в официальной документации LCKFB. I2C ACK сам по себе не подтверждает модель компонента. Адреса аудиокодеков нужно сверить с конкретной схемой до их настройки.

### Touch FT6336
- I2C address: 0x38, shared SDA GPIO1 / SCL GPIO2.
- Официальный пример LCKFB использует драйвер `esp_lcd_touch_ft5x06`; touch INT не подключён (`GPIO_NUM_NC`), RESET общий с LCD и отдельно не переключается.
- В официальном примере LCKFB заданы `x_max=BSP_LCD_V_RES` (320), `y_max=BSP_LCD_H_RES` (240), `swap_xy=true`, `mirror_x=true`, `mirror_y=false`. После swap логическая область касания соответствует экрану 320×240.
- Реализация проекта читает ID и touch frame только на чтение; собственный LVGL callback переставляет raw X/Y, зеркалит итоговую X-координату и использует одну точку. Записи конфигурации и переключения RESET/INT нет. Ориентация требует проверки на физическом экране.

## LCD ST7789, 320×240
| Сигнал | GPIO / значение |
|---|---|
| SPI MOSI | GPIO40 |
| SPI SCLK | GPIO41 |
| SPI host | SPI3_HOST |
| SPI mode | 2 |
| D/C | GPIO39 |
| CS | PCA9557 IO0, активный низкий |
| RESET | отдельный GPIO не используется в официальном примере |
| Backlight | GPIO42, PWM с инверсией выхода |

Официальный пример использует esp_lcd ST7789, RGB order, 16 bpp, invert_color(true), swap_xy(true), mirror(true, false). Частоту SPI начать с консервативного значения и проверять на физическом дисплее.

## PCA9557 I/O expander
- I2C address: 0x19.
- Регистры: input 0x00, output 0x01, polarity inversion 0x02, configuration 0x03.
- IO0 — LCD_CS; IO1 — PA_EN (усилитель динамика); IO2 — DVP_PWDN (управление камерой).
- Безопасная начальная конфигурация из официального примера: OUTPUT=0x05 (LCD_CS=1, PA_EN=0, DVP_PWDN=1), CONFIG=0xF8 (IO0..IO2 outputs, IO3..IO7 inputs).
- Не включать PA_EN автоматически. Для передачи команд дисплею LCD_CS должен быть переведён в 0.

## SDMMC TF slot
| Сигнал | GPIO |
|---|---:|
| CLK | 47 |
| CMD | 48 |
| D0 | 21 |
| Режим | SDMMC 1-bit |

Автоматическое форматирование SD запрещено.

## Камера GC0308 (DVP)

По официальному примеру LCKFB для SZPI ESP32-S3:
| Сигнал | GPIO |
|---|---:|
| XCLK | 5 |
| D0..D7 | 16, 18, 8, 17, 15, 6, 4, 9 |
| VSYNC | 3 |
| HREF | 46 |
| PCLK | 7 |
| SCCB SDA / SCL | общая I2C GPIO1 / GPIO2 |
| PWDN | PCA9557 IO2 |
| RESET | не подключён (-1) |

GPIO46 одновременно является strap pin ESP32-S3; он занят сигналом HREF в примере LCKFB. Не подключать к нему внешнюю нагрузку и не менять его начальный уровень без проверки схемы/загрузки. PCA9557 IO2 держать в HIGH (standby) до отдельного camera bring-up; LOW выводит камеру из power-down. Не включать камеру автоматически при старте.

## Аудио ES7210 / ES8311

По официальным примерам LCKFB:
| Сигнал | GPIO |
|---|---:|
| I2S MCLK | 38 |
| I2S BCLK | 14 |
| I2S WS / LRCLK | 13 |
| ES7210 TDM data input | 12 |
| ES8311 data output | 45 |
| I2C SDA / SCL | общая I2C GPIO1 / GPIO2 |
| Усилитель PA_EN | PCA9557 IO1 |

ES7210 использует TDM receive; ES8311 — standard I2S transmit. Поток Xiaozhi использует I2S0, 24 kHz hardware rate; TX и RX используют stereo slot timing для общего BCLK/WS, ES8311 mono PCM направляется в левый слот. Input downmix/resample to 16 kHz mono Opus, output decodes negotiated Opus rate to 24 kHz. Локальные тесты записи/сигнала используют I2S1, чтобы не конфликтовать с persistent streaming channels. PA_EN остаётся LOW до прихода TTS audio и выключается после TTS stop. Camera PWDN меняет только PCA9557 IO2 через read-modify-write; LCD_CS IO0 и PA_EN IO1 сохраняются. Аппаратная проверка clocking/слотов обязательна.

## Безопасность при разработке
- Не менять GPIO назначения по догадке.
- Не включать усилитель динамика и питание камеры в диагностическом тесте дисплея.
- I2C scanner показывает только ACK на адресе.
- Каждый аппаратный этап должен пройти GitHub Actions build и затем тест на реальной плате.