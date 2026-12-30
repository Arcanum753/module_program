# module_program

Опциональный мультицелевой программатор для [EspModular-Core](https://github.com/Arcanum753/EspModular-Core): AVR ISP, STM32 SWD и RP2040 SWD в одном репозитории.
/ Optional multi-target programmer module for EspModular-Core: AVR ISP, STM32 SWD and RP2040 SWD in one repository.

## Features

- One repository with a common programmer core (`module_prog/`, `Class_ProgBase`) and three submodules:
  - `submodule_isp` — AVR ISP (STK500-compatible bit-bang SPI + reset), chip signature/fuse operations;
  - `submodule_swd` — STM32 F1/F4 SWD over GPIO, IDCODE check, mass erase, program and reset;
  - `submodule_rpico` — RP2040/Raspberry Pi Pico SWD flashing using ROM functions and a Thumb blob in SRAM.
- Supports HEX and BIN firmware files with streaming/cooperative flashing, progress, verification and speed reporting.
- Common web UI for file upload, project/chip selection and programming; AVR fuse editor on `/avrcfg.html`.
- Uses global `busy` (`prog` owner) and core mode `prog`; read-only terminal diagnostics via `prog`.
- Default pins:
  - AVR ISP: MISO=19, MOSI=23, SCK=18, RST=5 (`PIN_MISO/MOSI/SCK/RST`);
  - STM32 SWD and RP2040 SWD: CLK=21, DATA=19 (`SWDPIN_CLK/DATA`); RP2040 optional RUN=22 (`RPICO_RST_PIN`).
- Platforms: ESP8266 for ISP/SWD, ESP32 for all (RP2040 submodule — ESP32 only).
- Environments: `esp32-isp`, `esp32-swd`, `esp32-rpico` from the submodule `.ini` files (no top-level `module_program.ini`).

## Resources (`core_state`)

Does not publish `core_state` resources.

## Configuration

| File | Owner | Fields |
|---|---|---|
| `/config_prog.json` | `module_prog` | `project`, `chip_name` (shared by ISP/SWD/RP2040) |
| `/prog_filelist.json` | `module_prog` | `filename`, `upload_date`, `md5`, `prog_date`, `prog_status`, `prog_time`, `prog_error`, `prog_error_stage`, `prog_error_percent`, `prog_speed` |
| `/avrisp_cfg.json` | `submodule_isp` | `chips[]`: `signature`, `name`, `flash_size`, `page_size` |
| `/swd_cfg.json` | `submodule_swd` | `chips[]`: `idcode`, `name`, `family`, `flash_size`, `flash_start`, `page_size`, `word_size`, `csw_value` |
| `/rpico_cfg.json` | `submodule_rpico` | `chips[]`: `idcode`, `name`, `family`, `flash_size`, `flash_start`, `sector_size`, `page_size` |

Legacy config names (`config_prog_isp.json`, `config_prog_swd.json`, `isp_filelist.json`, `swd_filelist.json`) are migrated on startup.

## Web & Terminal

Web pages: `prog.html` (programmer), `avrcfg.html` (AVR fuse editor); menu item `web/_menu.html`; `/project.html` belongs to `module_progclient`.

Common HTTP endpoints (auth-protected):

- `/prog/diskinfo`, `/prog/fileslist`, `/prog/delete`, `POST /prog/uploadfile`, `/prog/uploadstat`, `/prog/setmd5`, `/prog/uploadsize`, `/prog/progress`, `/prog/flash`, `/prog/ver`, `/prog/chipstatus`, `GET /prog`;
- `/project/info`, `/project/save`, `/project/chips`, `/project/chipinfo`.

ISP-specific endpoints: `GET /avr/fuseread`, `POST /avr/fusewrite`, `/avr/info`, `POST /avr/save`, `GET /avr/readsignature`, `GET /avrcfg`.

Terminal command `prog` (read-only; hidden aliases `isp`/`swd`/`rpico` by active submodule):

| Subcommand | Description |
|---|---|
| `prog show` | Programmer type, project, chip, state, core mode, file count |
| `prog files` | Table of firmware files (`NAME`, `TYPE`, `SIZE`, `UPLOADED`, `PROGRAMMED`, `STATUS`) |
| `prog files <name>` | Details for one file (error reason/stage/percent or time/speed) |
| `prog status` | Current state, core mode and last flash result |
| `prog help` | Help |

## Installation

This repository contains nested components and has no top-level `module_program.ini`.

1. Clone this repository into `src/module_program` (or run `python python/fetch_modules.py --env <env>`, e.g. `esp32-isp`).
2. Add the common base and one submodule to the target env `src_filter`, for example:
   ```ini
   src_filter = ${platformio.src_filter} +<module_program/module_prog/> +<module_program/submodule_isp/> +<module_udp/>
   ```
   Use `submodule_swd/` for STM32 or `submodule_rpico/` for RP2040.
3. Add the `.ini` files of the selected submodules to `extra_configs` in `platformio.ini`:
   ```ini
   extra_configs =
       src/module_program/submodule_isp/submodule_isp.ini
       src/module_program/submodule_swd/submodule_swd.ini
       src/module_program/submodule_rpico/submodule_rpico.ini
   ```
   Unused entries can be commented out; `module_prog` has no `.ini` of its own.
4. Build the env; the active submodule is registered via `[registry]`.

```bash
pio run -e esp32-isp
pio run -e esp32-swd
pio run -e esp32-rpico
```

See [`AGENTS.md`](AGENTS.md) for pinouts, supported chips, user guides and protocol details.

## License / Лицензия

[MIT License](LICENSE) — распространяется в виде **«как есть» (as-is)** без гарантий и ответственности автора. При использовании в производных проектах приветствуется ссылка на репозиторий и автора: **Фарсиев Ш. А. (псевдоним — Самуил Германович Арканум, [Arcanum753](https://github.com/Arcanum753))**.
