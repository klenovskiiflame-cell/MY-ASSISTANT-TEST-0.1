# Анализ предоставленной v2.6.1 прошивки

Архив содержит только `merged-binary.bin` размером 10,164,289 байт; исходного проекта в ZIP нет. Извлечённые печатные строки показывают:

- project/version strings: `xiaozhi`, `2.6.1`;
- ESP-IDF build string: `v6.1.1-990-gf055aa2808c`;
- board class and source path: `LichuangDevBoard`, `main/boards/lckfb/szpi-esp32s3/lichuang_dev_board.cc`;
- display stack: LVGL, ST7789, FT5x06 touch driver;
- audio stack: Opus, WakeNet, MultiNet, AFE; ES7210 and ES8311 symbols;
- network: MQTT, WebSocket;
- MCP including `self.camera.take_photo`, Tavily and Firecrawl search tool descriptions;
- camera capture/upload path;
- OTA and assets partition handling.

Строки бинарника — доказательство присутствия соответствующих компонентов/путей кода, но не доказательство того, что все функции включены, настроены или работают на конкретной плате. Для точных GPIO и полной таблицы разделов нужен разбор образа/схемы и проверка на устройстве.
