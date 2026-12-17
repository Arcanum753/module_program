# module_program — программатор AVR (ISP), STM32 (SWD) и RP2040 (SWD)

> **Опциональный модуль.** Подключается через `src_filter` + `build_flags`.
> **Работоспособен только в составе сборки, содержащей ядро** (см. `../../TRS.md` §2.1).

Один git-репозиторий, включающий четыре компонента: общий контейнер `module_prog/`
(`Class_ProgBase`), AVR ISP-субмодуль `submodule_isp/` (`Class_SubIsp`), STM32 SWD-субмодуль
`submodule_swd/` (`Class_SubSwd`) и RP2040 SWD-субмодуль `submodule_rpico/` (`Class_SubRpico`).
Все инструкции — общий контейнер, специфика субмодулей и руководства пользователя —
собраны в этом файле.

- **Репозиторий:** https://github.com/Arcanum753/module_program
- **Папка:** `src/module_program/`
- **Флаг активации:** `-D PROGTYPE_ISP`, `-D PROGTYPE_SWD` или `-D PROGTYPE_RPICO` (выбор субмодуля — через `src_filter`, а не через `#if PROGTYPE_*`)
- **Registry:** `object=progIsp`, `define=PROGTYPE_ISP` (ISP) либо `object=progSwd`, `define=PROGTYPE_SWD` (SWD), либо `object=progRpico`, `define=PROGTYPE_RPICO` (RP2040); `web=1`, `loop=0`; без `namespace`/`res`/`prio`
- **Только для платформы:** обе; env — `esp32-isp` / `esp32-swd` / `esp32-rpico` (RP2040 — только ESP32)
- **Зависит от модулей:** —
- **Зависит от ядра:** `core_web`, `core_sys`, `core_json`, `core_ntp`, `core_led`, `core_state`

## Состав

| Компонент | Каталог | Класс / объект | Назначение |
|-----------|---------|----------------|------------|
| `module_prog` | `src/module_program/module_prog/` | `Class_ProgBase` (абстрактный), объекта нет | общая база: проектная конфигурация, список файлов, загрузка в FS, диск, статус чипа |
| `submodule_isp` | `src/module_program/submodule_isp/` | `Class_SubIsp : public Class_ProgBase`, `progIsp` | программирование AVR по ISP |
| `submodule_swd` | `src/module_program/submodule_swd/` | `Class_SubSwd : public Class_ProgBase`, `progSwd` | программирование STM32 по SWD |
| `submodule_rpico` | `src/module_program/submodule_rpico/` | `Class_SubRpico : public Class_ProgBase`, `progRpico` | программирование RP2040 (Raspberry Pi Pico) по SWD через ROM-функции bootrom |

# module_prog — база программатора

**Каталог:** `src/module_program/module_prog/` · **Класс:** `Class_ProgBase` (абстрактный) ·
**Объект:** отсутствует · **`.ini`:** отсутствует (обрабатывается генератором как модуль без ini).

**Назначение:** общая база субмодулей программатора. Владеет проектной конфигурацией,
списком файлов прошивок, загрузкой файлов в FS (MD5 + размер), информацией о диске, опросом
статуса чипа, версионной точкой. Работа с чипом делегирована виртуальным методам.

## Функциональные требования (module_prog)

- FR-MODPROG-1: Абстрактный интерфейс для наследников: `getProgTypePrefix`, `isFlashBusy`, `getFlashPercent`, `chipSpecificInit`, `web_FileUpload2Chip`, `onFlashComplete`, `getChipCfgJsonPath`.
- FR-MODPROG-2: Конфиг `/config_prog.json` (`project`, `chip_name`), API `cfg_FileStructGet/SaveFromWeb/SetDefault/FileLoad/FileSave`.
- FR-MODPROG-3: Список `/prog_filelist.json` (`filename`, `upload_date`, `md5`, `prog_date`, `prog_status`, `prog_time`, `prog_error`, `prog_error_stage`, `prog_error_percent`, `prog_speed`).
- FR-MODPROG-4: Загрузка файлов в FS с MD5 (`web_FileUpload2FS`, `file_ComputeMD5`), удаление (`web_FileDelete`), информация о диске (`web_GetDiskInfo`).
- FR-MODPROG-5: Миграция старых путей (`config_prog_isp.json`, `config_prog_swd.json`, `isp_filelist.json`, `swd_filelist.json`).
- FR-MODPROG-6: Коды ошибок `progerr_t`: `-1` SIGN, `-2` BUSY, `-3` FLASH, `-4` ERASE, `-5` HEX, `-6` CFG, `-8` OPENFILE, `-9` INCORRECTFILE, `-10` NOFILE, `-11` HEXCRC, `-12` HEXADDR, `-13` HEXMEMOVER, `-14` CHIP_OFFLINE, `-15` CHIP_MISMATCH, `-16` CHIP_NOT_IN_CFG.

# Формат-хелперы программатора

**Каталоги:** `module_prog/format_hex.*`, `module_prog/format_bin.*`

- FR-FMT-1: Intel HEX — `hexFileLineParser`, `hexFileParseStream` (валидация), `hexFileParseStreamWrite` (потоковая запись через callback), `hexFileIsFormat`, `hexFileGetBinarySize`.
- FR-FMT-2: Проверки HEX: CRC, монотонность адресов, переполнение памяти чипа (коды −9/−10/−11/−12/−13), ошибка записи −14.
- FR-FMT-3: BIN — `binFileOpen/GetSize/ReadPage/Close/IsFormat` (`.bin`/`.binary`).
- FR-FMT-4: Формат определяется по расширению в `startFlash()`; неизвестное расширение — BIN.

# submodule_isp — программатор AVR ISP

**Каталог:** `src/module_program/submodule_isp/` · **Класс:** `Class_SubIsp : public Class_ProgBase` · **Объект:** `progIsp`
**`[registry]`:** `object=progIsp`, `define=PROGTYPE_ISP`, `web=1`, `loop=0`.

**Назначение:** программирование AVR (STK500-совместимое, bit-bang SPI + reset), чтение
сигнатуры и фьюзов, запись фьюзов, поиск чипа в базе, автомат определения чипа. Обёртка над
`ESP_AVRISP avrprog`.

## Функциональные требования (ISP)

- FR-ISP-1: Читать подпись чипа (`chipSignRead`) и находить в базе `/avrisp_cfg.json` по `signature` (`chipCfg_FindBySignature`).
- FR-ISP-2: Сверять найденный чип с `chip_name` из `/config_prog.json`; при несовпадении — `HTTP 423`/`ERR_CHIP_MISMATCH`.
- FR-ISP-3: Для неизвестной сигнатуры без заданного имени — по умолчанию flash 32768 Б, page 128 Б.
- FR-ISP-4: Прошивать HEX или BIN постранично, кооперативно (`startFlash` + `beginFlashStep`; `FLASH_IDLE/INIT/WRITE/DONE`), с прогрессом (`getPercent`) и верификацией (`chipFlashVerification`).
- FR-ISP-5: Чтение/запись фьюзов (`chipFusesRead`, `chipFusesWrite`).
- FR-ISP-6: Определять чип с повторами (15 попыток; `CHIP_IDLE/INIT/PROBE/DONE`).
- FR-ISP-7: База `/avrisp_cfg.json` — `chips[]`: `signature`, `name`, `flash_size`, `page_size`; поставка: ATmega328P (`0x1E950F`, 32768/128), ATmega168P (`0x1E940B`, 16384/128).
- FR-ISP-8: Константы: `AVRISP_SPI_FREQLOW=100000`, `AVRISP_SPI_FREQHIGH=500000`, `MEM_PAGE_SIZE=128`.
- FR-ISP-9: Выводы по умолчанию: `PIN_MISO=19`, `PIN_MOSI=23`, `PIN_SCK=18`, `PIN_RST=5`.

## Подключение AVR чипа. Распиновка

> [!WARNING]
> **ВНИМАНИЕ! ESP И AVR ЧИПЫ ДОЛЖНЫ БЫТЬ СОГЛАСОВАНЫ ПО УРОВНЮ НАПРЯЖЕНИЯ ПИТАНИЯ ИЛИ ДОЛЖЕН ИСПОЛЬЗОВАТЬСЯ СОГЛАСОВАТЕЛЬ НАПРЯЖЕНИЙ СИГНАЛЬНЫХ ЛИНИЙ!**

| ESP8266 | AVR (Atmega328p) |
|:--------|:-----------------|
| G12     | MISO (D6)        |
| G13     | MOSI (D7)        |
| G14     | SCK (D5)         |
| G5      | RST (D1)         |
| GND     | GND              |
| +3.3V   | +3.3V            |

Распиновка приведена на примере чипа Atmega328p. Любой другой AVR чип подключается аналогично на интерфейс **SPI**.

Для ESP32 пины настраиваются через `build_flags`:
```
-D PIN_MISO=19
-D PIN_MOSI=23
-D PIN_SCK=18
-D PIN_RST=5
```

## Редактирование fuse битов

Реализована возможность чтения и редактирования fuse битов подключенного чипа по маске. Редактор доступен на странице `/avrcfg.html` (вход — со страницы программатора), изначально скрыт (раскрывается чекбоксом "Expand").

## Откат прошивки

Автоматического отката нет: резервирование версий `current`/`previous` и кнопка «Rollback version» удалены. В ФС хранится единый список файлов; для отката выберите в таблице более старый файл и прошейте его вручную.

# submodule_swd — программатор STM32 SWD

**Каталог:** `src/module_program/submodule_swd/` · **Класс:** `Class_SubSwd : public Class_ProgBase` · **Объект:** `progSwd`
**`[registry]`:** `object=progSwd`, `define=PROGTYPE_SWD`, `web=1`, `loop=0`.

**Назначение:** программирование STM32 F1/F4 по SWD (bit-bang SWD поверх GPIO), проверка
IDCODE, mass-erase + program + reset. Обёртка над `ESP_PROGSWD swdprog`.

## Функциональные требования (SWD)

- FR-SWD-1: Читать IDCODE (`swd_init`), находить чип в `/swd_cfg.json` по `idcode` (`chipCfg_FindById`).
- FR-SWD-2: Сверять чип с `chip_name` из `/config_prog.json`.
- FR-SWD-3: Применять параметры чипа (`flash_start`, `flash_size`, `page_size`, `word_size`, `csw_value`); выбирать алгоритм F1/F4 по полю `family`.
- FR-SWD-4: Прошивать HEX потоково или BIN кооперативно (`startFlash` + `beginFlashStep`), с прогрессом и скоростью (`getSpeed`); шаг EERTOS ограничен `SWD_FLASH_CHUNK_MAX` (64 Б), mass erase — состояния `FLASH_ERASE_START`/`FLASH_ERASE_WAIT`.
- FR-SWD-5: Выполнять `mass_erase`/`erase_sector`, запись 16/32-битными словами, halt/unhalt/reset.
- FR-SWD-6: Значения по умолчанию: `flash_start=0x08000000`, `page_size=1024`, `word_size=2`, `csw_value=0xA2000002`.
- FR-SWD-7: База `/swd_cfg.json` — `chips[]`: `idcode`, `name`, `family`, `flash_size`, `flash_start`, `page_size`, `word_size`, `csw_value`; поставка: STM32F103C8 (`0x1BA01477`, `stm32f1`, 65536 Б), STM32F411 (`0x2BA01477`, `stm32f4`, 524288 Б).
- FR-SWD-8: Выводы по умолчанию: `SWDPIN_CLK=21`, `SWDPIN_DATA=19`.

## Подключение STM32 чипа. Распиновка

> [!WARNING]
> **ВНИМАНИЕ! ESP И STM32 ЧИПЫ ДОЛЖНЫ БЫТЬ СОГЛАСОВАНЫ ПО УРОВНЮ НАПРЯЖЕНИЯ ПИТАНИЯ ИЛИ ДОЛЖЕН ИСПОЛЬЗОВАТЬСЯ СОГЛАСОВАТЕЛЬ НАПРЯЖЕНИЙ СИГНАЛЬНЫХ ЛИНИЙ!**

| ESP32 | STM32 SWD |
|:-----|:----------|
| G21   | SWCLK     |
| G19   | SWDIO     |
| GND   | GND       |
| +3.3V | +3.3V     |

Пины SWD настраиваются через `build_flags`:
```
-D SWDPIN_CLK=21
-D SWDPIN_DATA=19
```

Поддерживаемые семейства STM32:
- STM32F1 (протестировано)
- STM32F4 (протестировано)

Восстановление SWD: `swd_recover_line()` выполняет line reset, JTAG-to-SWD и очищает
sticky-ошибки DP (`DP_ABORT=0x1e`) в ветках ошибок `swd_transfer()` и `swd_transfer16()`.
Он вызывается только для FAULT (ack=4) и ошибки паритета. **WAIT (ack=2) — штатный
ответ** (posted AP-запись на STM32F1 ещё выполняется, `DP_RDBUFF` отвечает WAIT, следующий
запрос успешен), его нужно просто повторить (`swd_write(0, 32)` и `return false` без
`line reset`): line reset на WAIT переводил цель в нерабочее состояние (`ack=7` навсегда).

HIL 2026-12-15 (вторая сессия, исправлено): **повторная инициализация SWD-пина ломала обмен.**
`swd_gpio_init()` переводит `SWDPIN_DATA` в `INPUT_PULLUP`, но не сбрасывал `turn_state`.
Второй `swd_init()` (в `flashStep` → `stm32Fx_begin`) видел `turn_state=1` («линия уже
выход»), `swd_write()` не вызывал `swd_turn(1)` — данные не выдавались на линию, IDCODE
читался «мусорным» (`0x079905ae`, `0x647b2fe4`), а все AP-записи шли как `0 0 0`.
Исправлено: `turn_state = 0;` в начале `swd_gpio_init()`. Дополнительно `swd_init()`
инициализирует `idcode = 0` и возвращает 0 при неудачном чтении (раньше возвращалось
неинициализированное значение стека, из-за чего `flashByPath` уходил в ветку
`Chip '<name>' not found in swd_cfg.json (IDCODE=0x...)` вместо `Chip offline`).
Лог после фикса: `swd_init` → `idcode: 1ba01477` (дважды), `1 DP Write ...` вместо `0 ...`.

HIL 2026-12-15: STM32F411 (`STM32F411-F411Test-2.bin`, 20 040 Б) прошит через `/prog/flash`
с `prog_status=ok`, `lastInstalledVersion=2`, 48 179 мс, 0.43 КБ/с; STM32F103C8 `.bin`
(37 084 Б) прошит (`prog_status=ok`), `.hex` 104 КБ прошивался минуты с `Task watchdog`
reset (см. известные проблемы).

HIL 2026-12-15 (вечер, F103): **исправлен `stm32Fx_unhalt()` — писал `SWD_UNHALT` в
`DEMCR` (0xe000edfc) вместо `DHCSR` (0xe000edf0).** Из-за этого `C_HALT` не снимался и
после `SYSRESETREQ` ядро оставалось в halt («выполнение кода зависает»). После исправления
`DHCSR` после reset читается как `0x03010000` (`S_HALT=0`). Также убран debug-принт на
каждый WAIT (он заливал serial и замедлял прошивку в ~5 раз: 625 КБ лога на 71%).
Проверено: `/prog/flash` F103 `.bin` v3 — 100%, `prog_status=ok`, ~39 с, 0.94–0.96 КБ/с;
после смены пары chip/project и возврата — повторное скачивание + autoFlash `ok`,
успешный `flashed ok=true` с `filename=STM32F103C8-F103Test-3.bin` дошёл на сервер,
`prog_date` обновился, `prog_time=39777` мс. `swd_init` оба раза читает `0x1ba01477`.
Дополнительно (F103, вечер): **HEX-ветка `flashStep()` переведена на кооперативный
потоковый парсер** (постранично в FLASH_WRITE, `stm32_hex_flush_chunk()`, промежуточные
чанки через `stm32fX_write_bank`, `esp_task_wdt_reset()` на страницу) — раньше
`hexFileParseStreamWrite()` выполнялась целиком в одном шаге EERTOS, main loop/HTTP
блокировались, `async_tcp` ловил `Task watchdog`. HIL: `STM32F103C8-F103Test-1.hex`
(104 392 Б текст / 37 084 Б бинарь) — 100%, 40 с, 0.93 КБ/с, `prog_status=ok`, HTTP/прогресс
отвечают. `stm32f1_unlock_erase_flash()` теперь возвращает `bool` и при таймауте 2 с
даёт ошибку `Erase timeout` (FLASH_INIT/FLASH_WRITE, `ERR_ERASE` в legacy-пути).
Периодический autoFlash (без ручного `/progclient/check`): после смены пары и возврата
check сработал через 58 с, download → flash → `idle` за 100.7 с, `flashed ok=true`
и `downloaded` дошли, `prog_date` обновился (`prog_time=39623` мс).
HIL F411 (устройство на COM4, DHCP `192.168.88.114`, прошивка ESP32 `0.009.20261215_2334.0141`):
`/prog/flash` `STM32F411-F411Test-2.bin` — 34 с, 0.59 КБ/с, `prog_status=ok`,
после reset в лог выводится `post-reset DHCSR=0x03010000` (`S_HALT=0`, unhalt корректен);
периодический autoFlash — check через 60 с, download → flash → `idle` за 99 с,
`downloaded` и `flashed ok=true` с `filename=STM32F411-F411Test-2.bin` дошли,
`prog_date` обновился (`prog_time=34684` мс).
HIL F411 HEX (2026-12-15, продолжение): `STM32F411-F411Test-1.hex` (56 459 Б) загружен
в FS через `POST /fs/upload` и прошит `/prog/flash` — 100 %, 35.9 с, 0.57 КБ/с,
`prog_status=ok`, `prog_time=35891` мс, `post-reset DHCSR=0x03010000`; бинарный
эквивалент совпадает с v2 `.bin` (20 040 Б, MD5 `e479736b69a1e5f13b9dc690ef9e7597`).
HIL F103 (2026-12-16): `GET /prog/chipstatus` исправлен — поле `chipstatus` и результат
`onChipCheckComplete`: `checking` на время EERTOS-проверки, затем (в пределах
`CHIP_STATUS_TIMEOUT`) `connected`/`disconnected` + `chipid|0x...|0`; `busy` при
прошивке. Проверено на F103: `chipstatus|connected|div`, `chipid|0x1ba01477|div`.
Искусственный `Erase timeout`: временный хук `SWD_ERASE_TIMEOUT_TEST` в
`stm32f1_flash_busy()` (удалён после теста, в релиз не входит); `/prog/flash` —
`200 ok`, затем `progStatus|error`, `progError|Erase timeout`, `stage=FLASH_WRITE`,
`percent=0`, `prog_time=3239` мс; цель отпущена. После удаления хука чистая прошивка
`0.011.20261216_0012.0145`: штатная прошивка v3 `.bin` — 39.7 с, 0.96 КБ/с,
`prog_status=ok`, `DHCSR=0x03010000`.
HIL 2026-12-17 (STM32F411 через `module_progclient`, env `esp32-swd-progclient`, COM4,
`192.168.88.114`, прошивка ESP32 `0.013.20261217_2340.0174`): **устранён deadlock
systemLock/AsyncTCP при прошивке**. Симптом: `task_wdt` (`async_tcp`) на 5–50 % прошивки →
сброс ESP32 → цель в ошибочном состоянии SWD (`ack=4/7`, `Flash write error at address
0x08000000`) до сброса/перезагрузки STM32; ручной `/prog/flash` и клиентская прошивка
после сброса цели проходили. Причина: `flashStep()` выполнялся под `systemLock`
(блок записи 1024 Б ≈ 1.5 с и mass erase ≈ 3 с), веб-запрос (`/progclient/status` от
открытой страницы) в `async_tcp` ждал `systemLock`, очередь событий AsyncTCP (32)
переполнялась, lwIP tcpip-поток вставал в `xQueueSend(..., portMAX_DELAY)`, а затем
`request->send()` → `tcpip_api_call()` бесконечно ждал tcpip-поток. Исправлено:
`SWD_FLASH_CHUNK_MAX=64` (шаг ~0.1 с), кооперативное ожидание BSY (`FLASH_ERASE_START`/
`FLASH_ERASE_WAIT`, `stm32f4_mass_erase_start/finish`, `stm32f1_erase_start`), `stm32Fx_rst()`
перед началом операций (лечит цель после прерывания), ожидание power-up ACK DP в
`stm32Fx_abort_all()`, `stm32Fx_halt()` — 3 попытки с выходом по успеху, проверка ACK в
`swd_recover_line()` перед отправкой данных `DP_ABORT`. HIL: два цикла подряд через сервер
(v8/v9, тот же `.bin` 20 372 Б) при активном опросе `/progclient/status`: 100 % за ~36.5 с,
`prog_status=ok`, `state=idle`, `installed`, без `task_wdt`. Сборки: `esp32-swd-progclient`,
`esp32-swd` — SUCCESS.

# submodule_rpico — программатор RP2040 SWD

**Каталог:** `src/module_program/submodule_rpico/` · **Класс:** `Class_SubRpico : public Class_ProgBase` · **Объект:** `progRpico`
**`[registry]`:** `object=progRpico`, `define=PROGTYPE_RPICO`, `web=1`, `loop=0`.
**Платформа:** только ESP32 (env `esp32-rpico`).

**Назначение:** программирование flash Raspberry Pi Pico (RP2040) по SWD из файловой
системы. Внешняя QSPI-flash у RP2040 не имеет регистров записи, поэтому стирание/запись
выполняются ROM-функциями bootrom (`connect_internal_flash`, `flash_exit_xip`,
`flash_range_erase`, `flash_range_program`, `flash_flush_cache`, `flash_enter_cmd_xip`),
которые запускаются на самом RP2040 небольшим Thumb-блобом из SRAM.

## Функциональные требования (RP2040)

- FR-RPICO-1: Читать DPIDR (`rp_swd_init`), ожидать `0x0BC12477` (RP2040); иначе — `CHIP_OFFLINE`.
- FR-RPICO-2: Находить чип в `/rpico_cfg.json` по `idcode`; при отсутствии файла — встроенный дефолт RP2040.
- FR-RPICO-3: Сверять чип с `chip_name` из `/config_prog.json` (`423` при несовпадении).
- FR-RPICO-4: halt ядра, отключение IRQ (NVIC ICER), power-up DP, загрузка блоба в SRAM,
  резолв 6 ROM-функций через `rom_table_lookup`.
- FR-RPICO-5: Прошивать `.bin`/`.binary` кооперативно (EERTOS), чанками по 4096 Б:
  `flash_range_erase` (4-КБ сектор, `0x20`) + `flash_range_program` (страницы по 256 Б,
  хвост дополняется `0xFF`), с прогрессом и скоростью.
- FR-RPICO-6: Проверять записанное чтением через XIP (`0x10000000 + offset`) и сравнением с файлом.
- FR-RPICO-7: Сбрасывать цель `AIRCR.SYSRESETREQ` (fallback — `WATCHDOG_CTRL.TRIGGER`),
  записывать статус в `prog_filelist.json` как в SWD.
- FR-RPICO-8: Значения по умолчанию: `flash_start=0x10000000`, `flash_size=2097152`,
  `sector_size=4096`, `page_size=256`.
- FR-RPICO-9: Выводы по умолчанию: `SWDPIN_CLK=21`, `SWDPIN_DATA=19` (как у SWD).
- FR-RPICO-10: RP2350 не поддерживается (другие ROM-функции/QMI).

## Подключение RP2040 (Raspberry Pi Pico). Распиновка

> [!WARNING]
> **ВНИМАНИЕ! ESP И RP2040 ДОЛЖНЫ БЫТЬ СОГЛАСОВАНЫ ПО УРОВНЮ НАПРЯЖЕНИЯ ПИТАНИЯ.**
> Не подключайте USB Pico одновременно с питанием 3.3V от ESP32.

| ESP32 | Pico (debug header) |
|:-----|:--------------------|
| G21   | SWCLK               |
| G19   | SWDIO               |
| GND   | GND                 |
| +3.3V | 3V3                 |
| G22   | RUN (pin 30)        |

RST (RUN) опционален: если задан `RPICO_RST_PIN` (в env `esp32-rpico` — GPIO22),
он используется как резерв при отсутствии ответа SWD (и в диагностике `/rpico/diag?rst`).
Перед обычным подключением сброс **не** выполняется: после RUN-reset debug-порт RP2040
некоторое время не отвечает. После прошивки цель перезапускается `AIRCR.SYSRESETREQ`
(fallback — watchdog).

Пины SWD настраиваются через `build_flags`:
```
-D SWDPIN_CLK=21
-D SWDPIN_DATA=19
-D RPICO_RST_PIN=22   # -1 = не использовать
-D RPICO_SWD_DELAY=2  # мкс на полутакт; 2 проверено на HIL (~2.4 КБ/с)
```

### Особенности RP2040 (SWDv2 multi-drop) — проверено на HIL

- RP2040 — **DPv2**: после line reset обязательна запись `TARGETSEL` (`0x01002927`, core 0)
  специальной последовательностью **8 out + 5 in (Trn+ACK+Trn) + 33 out (data+parity)**
  (как в OpenOCD `cmsis_dap_metacmd_targetsel`). Без TARGETSEL DPIDR читается, но AP
  недоступен (ACK=FAULT/7).
- Если DP в dormant — перед line reset нужна последовательность **Dormant-to-SWD**
  (8 high + 128-битный selection alert + activation `0x1a`, см. OpenOCD `swd_seq_dormant_to_swd`).
- **`DP_SELECT` (0x08) только пишется.** Чтение 0x08 на DPv2 — это `RESEND`, оно не
  отвечает (ACK=7) и срывает протокол.
- **`AP_IDR` (0xFC) читается только при `APBANKSEL=0xF`**; иначе AP возвращает FAULT,
  выставляется `STICKYERR` и все последующие AP-доступы падают. Перед доступом к AP
  полезно очищать ошибки записью `DP_ABORT=0x1E`.
- Блоб исполняется из SRAM (`0x20000200`), PC пишется чётным адресом (Thumb на M0+ всегда).
- ROM-функции на стенде: IF=0x2490, EX=0x23E4, RE=0x236C, RP=0x23B4, FC=0x2350, CX=0x2320.

Диагностика bring-up (под auth): `GET /rpico/diag?levels=1` — уровни SWCLK/SWDIO
(включая «плавающий» тест подтяжек цели); `GET /rpico/diag?rst=<ms>` — удержать RUN
в низком уровне; `/rpico/diag?probe=1` — матрица (пины × turnaround); `/rpico/diag?halt=1`
— проверка DHCSR; `/rpico/diag?steps=1` — пошаговый AP-доступ; `/rpico/diag?ap=1` — AP с/без TARGETSEL.

## Тестовые прошивки и Thumb-блоб

- `tools/rpico_test_fw/` — CMake-проект (pico-sdk) с 4 целями мигания LED GPIO25
  (100/500/1000/2000 мс) и `build_fw.py`; результат кладётся в `<ядро>/hex_bin/pico_*.bin`.
- `tools/rp2040_algo/` — исходник Thumb-блоба (`rp2040_algo.s`) и `build_algo.py`,
  который генерирует `submodule_rpico/rp2040_algo.h` (блоб коммитится вместе с
  заголовком; пересборка — только при изменении `.s`). Раскладка SRAM:
  блоб `0x20000200`, params `0x20000400`, lookup params `0x20000480`,
  буфер данных `0x20001000`, стек `0x20040000`.

# Веб-интерфейс (общий для ISP, SWD и RP2040)

Общие маршруты: `/prog/diskinfo`, `/prog/fileslist`, `/prog/delete`, `POST /prog/uploadfile`,
`/prog/uploadstat`, `/prog/setmd5`, `/prog/uploadsize`, `/prog/progress`, `/prog/flash`,
`/prog/ver`, `/prog/chipstatus`, `/project/info`, `/project/save`, `/project/chips`,
`/project/chipinfo`, `GET /prog`. Все защищены `checkAuth`. Страница `/project.html`
принадлежит `module_progclient` (маршрут `/project` не регистрируется: AsyncWebServer
сопоставляет URI по префиксу и перехватил бы `/project/*`); без клиента API `/project/*`
остаётся, а `chip_name` читается из `/config_prog.json` (для ISP доступен на `/avrcfg.html`).

ISP-специфичные маршруты: `GET /avr/fuseread`, `POST /avr/fusewrite`, `/avr/info`,
`POST /avr/save`, `GET /avr/readsignature`, `GET /avrcfg`.

SWD- и RP2040-специфичных маршрутов нет — используются только общие маршруты `module_prog`.

Веб-файлы: `_menu.html`, `prog.html`, `avrcfg.html`, `avrisp_cfg.json`,
`swd_cfg.json`, `rpico_cfg.json`, `avrisp.json` (устаревший); страница проекта и
`config_prog.json` — в `module_progclient`;
shared `spark-md5.js` — из `core_ota`.

## Программный запуск прошивки

`Class_ProgBase` предоставляет публичный API для `module_progclient`:
`getProgConfig()`, `registerDownloadedFile()`, `startFlashByFilename()`, `isProgRunning()`,
`isFlashBusy()`, `getFlashError()`. Субмодули реализуют защищённый
`virtual progerr_t flashByPath(const String&) = 0`; `startFlashByFilename()` проверяет
занятость/файл, выставляет `_progRunning` и вызывает `flashByPath()`. Веб-обработчик
`web_FileUpload2Chip` использует тот же путь, поэтому ручной и автоматический запуск
идентичны.

После успешной ISP-прошивки `flashStep` вызывает `pmode_end()`, отпускает RESET и цель
сразу запускает новую прошивку; отдельный `/prog/chipstatus` для этого не нужен.

`GET /prog/chipstatus` в SWD: `chipstatus|busy|div` при прошивке, `chipstatus|checking|div`
во время EERTOS-проверки/при её запуске; после `onChipCheckComplete` (в пределах
`CHIP_STATUS_TIMEOUT`) — `chipstatus|connected|div` + `chipid|0x...|div` или
`chipstatus|disconnected|div` + `chipid|0|div`. При устаревании кэша проверка
запускается заново.

# Конфигурация

| Файл | Владелец | Основные поля |
|------|----------|---------------|
| `/config_prog.json` | `module_prog` | `project`, `chip_name` (один файл для ISP, SWD и RP2040) |
| `/prog_filelist.json` | `module_prog` | `filename`, `upload_date`, `md5`, `prog_date`, `prog_status`, `prog_time`, `prog_error`, `prog_error_stage`, `prog_error_percent`, `prog_speed` |
| `/avrisp_cfg.json` | `submodule_isp` | `chips[]`: `signature`, `name`, `flash_size`, `page_size` |
| `/swd_cfg.json` | `submodule_swd` | `chips[]`: `idcode`, `name`, `family`, `flash_size`, `flash_start`, `page_size`, `word_size`, `csw_value` |
| `/rpico_cfg.json` | `submodule_rpico` | `chips[]`: `idcode`, `name`, `family`, `flash_size`, `flash_start`, `sector_size`, `page_size` |

`config_prog_isp.json` / `config_prog_swd.json` — устаревшие имена, мигрируются при старте.

# Аппаратные интерфейсы

| Интерфейс | Назначение | Выводы по умолчанию |
|-----------|-----------|---------------------|
| AVR ISP | MISO/MOSI/SCK/RST | 19 / 23 / 18 / 5 |
| STM32 SWD | CLK/DATA | 21 / 19 |
| RP2040 SWD | CLK/DATA | 21 / 19 |

# Руководство пользователя AVR-ISP программатора

Пошаговая инструкция по прошивке AVR чипа (AtMega/AtTiny) через веб-интерфейс.

> Поддерживаются файлы прошивки в форматах: `.hex`, `.bin`, `binary` (сырой бинарный файл).

## Шаг 1. Подключите AVR чип к ESP

Подключите AVR чип к ESP согласно распиновке, приведённой в разделе [Подключение AVR чипа. Распиновка](#подключение-avr-чипа-распиновка). Убедитесь, что уровни напряжения согласованы.

## Шаг 2. Включите ESP и подключитесь к веб-интерфейсу

Подайте питание на ESP. Подключитесь к веб-интерфейсу через браузер (по IP-адресу или через `http://<имя>_<серийник>.local`).

## Шаг 3. Откройте страницу программатора

В меню веб-интерфейса перейдите на страницу **AVR fOTA** (`/prog.html`).

## Шаг 4. Настройте проект (однократно)

При сборке с `module_progclient` нажмите **Project configuration** (или перейдите на
`/project.html`):
- В поле **Project name** введите название проекта (например, `MyAVRProject`).
- Из выпадающего списка **Chip** выберите целевой чип AVR (например, `ATmega328p`).
- Нажмите **Save**.
- После сохранения отобразится информация о чипе: сигнатура, размер flash, размер страницы.

> Конфигурация проекта сохраняется в ФС ESP и восстанавливается автоматически при последующих сессиях.

## Шаг 5. Загрузите файл прошивки

На странице `/prog.html`:
- Нажмите кнопку **Choose File** (или **Browse**) и выберите файл прошивки (форматы `.hex`, `.bin` или `binary`) на вашем компьютере.
- Нажмите кнопку **Upload firmware file**.
- Дождитесь завершения загрузки — прогресс отображается в индикаторе **Upload progress**.
- После успешной загрузки файл появится в таблице файлов прошивки.

## Шаг 6. Выберите файл в таблице

В таблице файлов прошивки кликните на строку с загруженным файлом — строка выделится. Отобразится информация:
- **Name** — имя файла.
- **Type** — тип файла (например, `hex`, `bin`, `binary`).
- **Size** — размер файла.
- **Upload date** — дата загрузки.
- **Program date** — дата последней прошивки этим файлом.
- **Status** — результат последней прошивки (ok/error, дата).

## Шаг 7. Нажмите Program

Убедитесь, что нужный файл выделен в таблице, и нажмите кнопку **Program**.
- Начнётся процесс прошивки AVR чипа.
- Прогресс отображается в индикаторе **Programming progress**.
- Дождитесь завершения (100%).

## Шаг 8. Проверьте результат

После завершения прошивки:
- В списке файлов обновится дата и статус последней прошивки.
- AVR чип перезапустится и начнёт выполнять новую прошивку.

## Шаг 9. Откат к предыдущей версии (при необходимости)

Автоматического отката нет. Если новая прошивка работает некорректно, выделите в таблице ранее загруженный файл и нажмите **Program** — он будет прошит как обычный файл.

# Руководство пользователя SWD программатора

> [!WARNING]
> **Прошивка STM32 через SWD может длиться продолжительное время (до нескольких минут), особенно для чипов с большим объёмом flash-памяти. Не прерывайте процесс и не отключайте питание ESP до завершения прошивки!**

Пошаговая инструкция по прошивке STM32 чипа через SWD.

> Поддерживаются файлы прошивки в форматах: `.hex`, `.bin`, `binary` (сырой бинарный файл).

## Шаг 1. Подключите STM32 чип к ESP

Подключите STM32 чип к ESP согласно распиновке, приведённой в разделе [Подключение STM32 чипа. Распиновка](#подключение-stm32-чипа-распиновка). Убедитесь, что уровни напряжения согласованы.

## Шаг 2. Включите ESP и подключитесь к веб-интерфейсу

Подайте питание на ESP. Подключитесь к веб-интерфейсу через браузер (по IP-адресу или через `http://<имя>_<серийник>.local`).

## Шаг 3. Откройте страницу программатора

В меню веб-интерфейса перейдите на страницу **STM32 SWD** (`/prog.html`).

## Шаг 4. Настройте проект (однократно)

При сборке с `module_progclient` нажмите **Project configuration** (или перейдите на
`/project.html`):
- В поле **Project name** введите название проекта (например, `MySTM32Project`).
- Из выпадающего списка **Chip** выберите целевой чип STM32 (например, `STM32F103C8`).
- Нажмите **Save**.
- После сохранения отобразится информация о чипе: IDCODE, семейство, размер flash, размер страницы.

> Конфигурация проекта сохраняется в ФС ESP и восстанавливается автоматически при последующих сессиях.

## Шаг 5. Загрузите файл прошивки

На странице `/prog.html`:
- Нажмите кнопку **Choose File** (или **Browse**) и выберите файл прошивки (форматы `.hex`, `.bin` или `binary`) на вашем компьютере.
- Нажмите кнопку **Upload firmware file**.
- Дождитесь завершения загрузки — прогресс отображается в индикаторе **Upload progress**.
- После успешной загрузки файл появится в таблице файлов прошивки.

## Шаг 6. Выберите файл в таблице

В таблице файлов прошивки кликните на строку с загруженным файлом — строка выделится. Отобразится информация:
- **Name** — имя файла.
- **Type** — тип файла (например, `hex`, `bin`, `binary`).
- **Size** — размер файла.
- **Upload date** — дата загрузки.
- **Program date** — дата последней прошивки этим файлом.
- **Status** — результат последней прошивки (ok/error, дата).

## Шаг 7. Нажмите Program

Убедитесь, что нужный файл выделен в таблице, и нажмите кнопку **Program**.
- Начнётся процесс прошивки STM32 чипа через SWD.
- **Внимание:** прошивка может длиться от нескольких секунд до нескольких минут в зависимости от размера flash-памяти чипа.
- Прогресс отображается в индикаторе **Programming progress**.
- **Не закрывайте страницу и не отключайте питание ESP до завершения прошивки!**
- Дождитесь завершения (100%).

## Шаг 8. Проверьте результат

После завершения прошивки:
- В списке файлов обновится дата и статус последней прошивки.
- STM32 чип перезапустится и начнёт выполнять новую прошивку.

## Шаг 9. Откат к предыдущей версии (при необходимости)

Автоматического отката нет. Если новая прошивка работает некорректно, выделите в таблице ранее загруженный файл и нажмите **Program** — он будет прошит как обычный файл.

# Руководство пользователя RP2040 (Pico) программатора

> [!WARNING]
> **Не отключайте питание ESP и Pico во время прошивки.** Прерывание стирания/записи
> оставит Pico с частично затёртой flash; восстановление — BOOTSEL + USB с ПК.

1. Подключите Pico по SWD (CLK=G21, DATA=G19, GND, 3V3) и подайте питание.
2. Прошейте ESP с env `esp32-rpico` (`pio run -e esp32-rpico -t upload`); ФС можно не
   обновлять: `/rpico_cfg.json` с дефолтом RP2040 создаётся при старте, если его нет.
   **Если на устройстве старая ФС без страниц модуля**, второй колонки меню и `/prog.html`
   не будет: загрузите `page_head.html`, `prog.html` (и `project.html` при
   `module_progclient`) через `POST /fs/upload?path=/...` (raw body,
   `Content-Type: application/octet-stream`) — Wi-Fi-конфиги сохранятся. Полный
   `pio run -e esp32-rpico -t uploadfs` тоже обновит страницы, но сбросит Wi-Fi-конфиги,
   `secret.json` и файлы прошивок на ФС.
3. Откройте `/project.html`, укажите имя проекта и чип `RP2040`, нажмите **Save**.
4. На `/prog.html` загрузите `.bin` (HEX не поддерживается), выделите файл и нажмите **Program**.
5. Дождитесь 100%: прогресс идёт по секторам 4 КБ, затем выполняется verify и сброс Pico.
6. Pico перезапустится и начнёт выполнять новую прошивку; в таблице файлов появится статус
   `ok`, время и скорость.

Тестовые прошивки (мигание LED GPIO25) собираются `tools/rpico_test_fw/build_fw.py` и
кладутся в `<ядро>/hex_bin/` как `pico_100ms.bin`, `pico_500ms.bin`, `pico_1s.bin`, `pico_2s.bin`.

## Полное обновление ФС с сохранением пользовательских данных

`pio run -e esp32-rpico -t uploadfs` перезаписывает образ ФС целиком (страницы модулей и
дефолтные конфиги), но удаляет пользовательские файлы. Порядок (проверено 2026-11-20):

1. Сохранить по одному файлу (`GET /fs/download?path=/...`): `config_wifi*.json`,
   `secret.json`, `config_sys.json`, `config_ntp/time/prog/udp/state.json`,
   `prog_filelist.json`, `rpico_cfg.json`, `/macros/*.lua`, `pico_*.bin`.
2. Выполнить `pio run -e esp32-rpico -t uploadfs` (устройство перезагрузится). Wi-Fi берётся
   из `config_wifi0.json` образа; в репозитории слот 0 содержит рабочую сеть, поэтому IP
   сохраняется.
3. Восстановить файлы: `POST /fs/upload?path=/...` с `Content-Type: application/octet-stream`.
   Для макросов предварительно `POST /fs/mkdir?path=/macros` (ответ `409`, если каталог уже есть).
4. Проверить `/fs/info` (поле `fsVersion`), `/prog/fileslist` и страницы фронта.

> Если в образе слот 0 не содержит рабочей сети, после `uploadfs` устройство уйдёт в AP:
> Wi-Fi восстанавливается через терминал (`wifi set 0 ssid <...>`, `wifi set 0 pass <...>`,
> `wifi apply`) или страницу Wi-Fi в AP-режиме.

# Слоистая структура

Из `../../LAYERS.md`: `module_prog` — общие cfg/filelist/md5/миграция; типы в
`module_prog_types.h`, не-веб логика в `module_prog_engine.cpp`.
`submodule_isp` — аппаратная часть в `prog_isp.*`, типы в `submodule_isp_types.h`,
engine-часть в `submodule_isp_engine.cpp`.
`submodule_swd` — аппаратная часть в `swd.*`/`stm32f*_flash.*`, типы в
`submodule_swd_types.h`, engine-часть в `submodule_swd_engine.cpp`.
`submodule_rpico` — bit-bang PHY в `rp_sw.*`, низкий уровень RP2040 в `rp2040_swd.*`,
автомат прошивки в `prog_rpico.*`, типы в `submodule_rpico_types.h`, engine-часть в
`submodule_rpico_engine.cpp`; исполняемый на цели блоб — `rp2040_algo.h` (генерируется).
Выделение слоёв выполнено.

# Критерии приёмки

- AC-7: AVR ISP: чтение сигнатуры/фьюзов, прошивка HEX/BIN, верификация, прогресс; при неверном чипе — ошибка без повреждения конфига.
- AC-8: STM32 SWD: чтение IDCODE, определение чипа, mass-erase + прошивка + reset; алгоритмы F1/F4 выбираются верно.
- AC-9: RP2040 SWD: DPIDR `0x0BC12477`, резолв ROM-функций, прошивка `.bin` + verify, программный reset; Pico мигает с заданным периодом.

# Ограничения и известные проблемы

- OPEN-9: Отладочные команды программатора (`flash`, `flash2`, `stm32`, `swdf`, `avr`) в текущем коде отсутствуют — удалены при разделении на слои; терминальная команда программатора не регистрируется. Планируется `isp`/`swd` (см. план терминальных команд).
- **SWD (стенд F103, 2026-12-15): «AP недоступен» — ложная тревога, исправлено.**
  `DP_RDBUFF` после posted AP-записи штатно получает один WAIT и проходит на ретрае; ошибкой
  была реакция `swd_recover_line()` (line reset) на WAIT в `123e0e3` и debug-принт на
  каждый WAIT. После выделения WAIT в отдельную ветку и исправления `stm32Fx_unhalt()`
  F103 прошивается и запускается (см. HIL выше). HEX-WDT и таймаут масс-стирания также
  исправлены. Для будущих HIL полезно завести `SWD_RST_PIN` по аналогии с RP2040.
- **SWD/progclient (2026-12-17): deadlock web/AsyncTCP при прошивке под `systemLock` — исправлено**
  (см. HIL 2026-12-17 выше): шаг записи ограничен 64 Б, mass erase кооперативный, цель
  сбрасывается перед началом операций.
- **ISP (стенд ATmega328P, 2026-12-15): транзиентная `Chip offline - unable to read signature`.**
  Один промежуточный цикл autoFlash не прочитал сигнатуру (`flashed ok=false`); повторный
  ручной `/prog/flash` и последующие autoFlash-циклы, а также ручная прошивка `.hex`/`.bin`
  прошли (`prog_status=ok`). Не локализовано, отложено на следующую сессию: проверить
  питание/линии SPI/RESET, логи `[M_ISP]` (`chipSignRead`, `pmode_*`, `chipCheckStep`),
  ретраи и тайминги поиска чипа. Наблюдение — Desktop `avr-fota - что осталось.md`.

# Терминальные команды

Активных команд нет; блоки `flash`/`flash2`/`stm32`/`swdf`/`avr` в коде не найдены — команды удалены (см. OPEN-9). Планируются `isp`/`swd`.

# Тестирование

- Host unit-тесты (уровень 1): `format_hex.*`/`format_bin.*` — CRC, переполнение адресов,
  коды ошибок −9…−13, постраничное чтение BIN; поиск чипа по сигнатуре/IDCODE на моковых
  JSON-базах (см. `../../TESTING.md`).
- HIL-стенд (уровень 5): реальный ATmega328P/STM32F103, прошивка эталонного HEX,
  верификация, чтение fuses/IDCODE, проверка `CHIP_MISMATCH` (см. `../../TESTING.md`).
- HIL 2026-12-15 (программаторы в `module_progclient`): STM32F411 `.bin` v2 — `ok`
  (48.2 с, 0.43 КБ/с; повторно 34 с, 0.59 КБ/с, `DHCSR=0x03010000`), `.hex` v1 — `ok`
  (35.9 с, 0.57 КБ/с, `prog_time=35891` мс, `DHCSR=0x03010000`); STM32F103C8 `.bin`
  v2/v3 — `ok`, `.hex` исправлен (кооперативный парсер: 40 с, 0.93 КБ/с, без WDT);
  ATmega328P `.bin/.hex` v3–v5 — `ok` (v5 `.bin`: 3.5 с, периодический autoFlash 58.5/49.3 с;
  v4 `.hex` 18 255 Б: ручной `/prog/flash` 4.3 с, `prog_time=4059` мс, бинарный эквивалент
  совпадает с v5 `.bin` по MD5);
  RP2040 `.bin` v1–v2 — `ok` (~6 с); регресс 2026-12-16 (свежая прошивка
  `0.011.20261216_0016.0146`): `RP2040-PicoTest-6.bin` — 100 %, 7.1 с, 2.31 КБ/с,
  `prog_status=ok`, verify/reset `done: ok`, `state=idle`, `lastInstalledVersion=6`.
- HIL 2026-12-17 (STM32F411, `192.168.88.114`, `esp32-swd-progclient`): после фикса
  deadlock два autoFlash-цикла подряд (v8/v9) при активном `/progclient/status` — 100 % за
  ~36.5 с, `prog_status=ok`, `state=idle`, без `task_wdt`.
- RP2040 (HIL): Pico, прошивка `pico_100ms.bin`/`pico_500ms.bin`/`pico_1s.bin`/`pico_2s.bin`
  из `hex_bin/`, проверка мигания LED GPIO25 и статуса `ok` в списке файлов.
  **Пройдено 2026-11-20:** все 4 прошивки прошиты и подтверждены пользователем
  (0.1/0.5/1/2 с), verify и reset работают; скорость 2.36 КБ/с при `RPICO_SWD_DELAY=2`.
- Фронт после полного `uploadfs` (2026-11-20, `esp32-rpico`): 13 страниц, 8 ассетов и
  13 API-эндпоинтов — все `200`; меню с второй колонкой (Programmer / Project config / UDP);
  end-to-end `/prog/flash` для `pico_500ms.bin` — 100 %, status `ok`, 2.34 КБ/с;
  Pico мигает ~0.5 с. Конфиги, макросы и прошивки после backup+restore сохранены.
- Thumb-блоб: после `build_algo.py` проверить `objdump -d` — только 16-битные Thumb-инструкции
  (Cortex-M0+), без вызовов `__aeabi_*`.

# Ссылки

- Ядро и конвенции: `../../TRS.md`
- Слоистая структура: `../../LAYERS.md`
- Общие утилиты: `../../TRS.md` §3.1.12 (`common/`)
- Сборка: `../../BUILD.md`
- Реестр компонентов: `../../INVENTORY.md`

> Если модуль читается вне дерева ядра (standalone), корневые документы доступны в
> репозитории ядра avr-fota.
