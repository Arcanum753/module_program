// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Samuil Germanovich Arkanum (https://t.me/Arcanum7)
#include "main.h"

#include "Arduino.h"
#include "core_web/FSWebServerLib.h"
#include "debug_cm.h"

#if defined(ESP32)
#include <LittleFS.h>
#include <esp_task_wdt.h>
#endif


#include "submodule_swd.h"
#include "prog_swd.h"
#include "swd.h"
#include "core_sys/eertos.h"
#include "../module_prog/format_bin.h"
#include "../module_prog/format_hex.h"
#include "stm32f1_flash.h"
#include "stm32f4_flash.h"

// ===== Реализация updatePercent =====
void ESP_PROGSWD::updatePercent() {
    if (_flashFileSize > 0) {
        _percent = (uint8_t)(((float)_flashPosi / (float)_flashFileSize) * 100.0f);
        progSwd.setUploadPercent(_percent);
        DEBUGLOGSWD("%i percents \r\n", _percent);
    }
}


ESP_PROGSWD swdprog;
ESP_PROGSWD::ESP_PROGSWD(){}

#if defined(ESP32)
void ESP_PROGSWD::setFs(fs::LittleFSFS* fs) { _fs = fs; }
#endif

int ESP_PROGSWD::stm32_ChipProgrammMain( String &path)  {
  DEBUGLOGSWD(__PRETTY_FUNCTION__);    DEBUGLOGSWD("\r\n");
  
  stm32Fx_abort_all();
  stm32Fx_halt();
  
  // Выбор алгоритма по семейству чипа
  if (_chipFamily == "stm32f4") {
    stm32f4_erase_flash_dap();  // unlock + mass erase
    stm32f4_prog_enable();
  } else {
    if (!stm32f1_unlock_erase_flash()) {
      DEBUGLOGSWD("stm32_ChipProgrammMain: erase timeout\r\n");
      stm32Fx_halt();
      stm32Fx_unhalt();
      stm32Fx_rst();
      return (int)ERR_ERASE;
    }
    stm32f1_progEn();
  }
  
  // Проверяем результат прошивки
  uint8_t flash_ret = stm32_flash_file(FLASH_START_ADDR, path);
  if (flash_ret != 0) {
    DEBUGLOGSWD("stm32_ChipProgrammMain: flash_file failed with code %u\r\n", flash_ret);
    // Всё равно пытаемся вывести чип из halt
    stm32Fx_halt();
    stm32Fx_unhalt();
    stm32Fx_rst();
    return (int)flash_ret;
  }
  
  stm32Fx_halt();
  stm32Fx_unhalt();
  stm32Fx_rst();
  return 0;
}

// ===== EERTOS-кооперативная прошивка =====

void ESP_PROGSWD::beginFlashStep() {
    // Регистрируем задачу в EERTOS (будет вызываться каждый вызов loop())
    SetTask(flash_step_task_wrapper);
}

// Глобальный враппер для регистрации в EERTOS.
// Перерегистрирует себя в очереди, пока прошивка не завершена.
void ESP_PROGSWD::abortFlash(const String &text, const char *stage) {
    if (_flashState == FLASH_IDLE) { return; }
    _flashError = true;
    _flashErrorString = text;
    _flashErrorStage = stage;
    _flashErrorPercent = _percent;
    if (!_isHexFormat) { binFileClose(_flashFile); }
    _flashState = FLASH_DONE;
    DEBUGLOGSWD("abortFlash [%s]: %s\r\n", stage, text.c_str());
}

void flash_step_task_wrapper() {
    if (!core_state.busyRenew(PROG_BUSY_OWNER)
        || !core_state.isModeOwner(PROG_BUSY_OWNER)) {
        DEBUGLOGSWD("flash step aborted: busy/mode lease lost\r\n");
        swdprog.abortFlash("Programming aborted: mode/busy lease lost", "MODE_LOST");
        swdprog.flashStep();
        return;
    }
    swdprog.flashStep();
    // пока прошивка не завершена (FLASH_IDLE) — остаёмся в очереди EERTOS
    if (swdprog.isFlashBusy()) {
        SetTask(flash_step_task_wrapper);
    }
}

// ===== EERTOS-кооперативная проверка чипа =====

void ESP_PROGSWD::startChipCheck() {
    if (isChipCheckBusy()) { return; }  // защита от повторного входа
    _chipState = CHIP_INIT;
    _chipRetry = 0;
    _chipResultId = 0;
    DEBUGLOGSWD("startChipCheck: beginning chip probe\r\n");
    SetTask(chip_check_step_task_wrapper);
}

// Глобальный враппер для регистрации в EERTOS.
// Перерегистрирует себя в очереди, пока проверка чипа не завершена.
void chip_check_step_task_wrapper() {
    swdprog.chipCheckStep();
    if (swdprog.isChipCheckBusy()) {
        SetTask(chip_check_step_task_wrapper);
    }
}

void ESP_PROGSWD::chipCheckStep() {
    switch (_chipState) {
        case CHIP_INIT: {
            swd_gpio_init();
            _chipRetry = 0;
            _chipState = CHIP_PROBE;
            DEBUGLOGSWD("chipCheckStep: CHIP_INIT -> CHIP_PROBE\r\n");
            break;
        }
        
        case CHIP_PROBE: {
            // Одна попытка прочитать IDCODE через однократные функции без ретраев
            swd_write(0xffffffff, 32);
            swd_write(0xffffffff, 32);
            swd_write(0xe79e, 16);
            swd_write(0xffffffff, 32);
            swd_write(0xffffffff, 32);
            swd_write(0, 32);
            swd_write(0, 32);
            
            uint32_t idcode = 0;
            if (swd_DP_Read_once(DP_IDCODE, idcode) && idcode != 0) {
                _chipResultId = idcode;
                _chipState = CHIP_DONE;
                DEBUGLOGSWD("chipCheckStep: chip found, ID=0x%08x\r\n", idcode);
            } else {
                _chipRetry++;
                if (_chipRetry >= 15) {
                    _chipResultId = 0;
                    _chipState = CHIP_DONE;
                    DEBUGLOGSWD("chipCheckStep: chip NOT found after 15 attempts\r\n");
                }
                // иначе остаёмся в CHIP_PROBE — следующий вызов повторит
            }
            break;
        }
        
        case CHIP_DONE: {
            _chipState = CHIP_IDLE;
            DEBUGLOGSWD("chipCheckStep: CHIP_DONE -> CHIP_IDLE, result=0x%08x\r\n", _chipResultId);
            // Вызываем callback в module_prog_swd
            progSwd.onChipCheckComplete(_chipResultId);
            break;
        }
        
        case CHIP_IDLE:
        default:
            // Ничего не делаем
            break;
    }
}

bool ESP_PROGSWD::startFlash(uint32_t offset, String &path, uint32_t chipMemSize,
                            uint32_t pageSize, uint32_t wordSize, uint32_t cswValue) {
    if (isFlashBusy()) { return false; }  // защита от повторного входа
    if (!_fs) { return false; }
    if (!path.startsWith("/")) { path = "/" + path; }
    
    _flashPath = path;
    _flashAddr = offset;
    _flashPosi = 0;
    _flashFileSize = 0;
    _flashStartTime = 0;
    _percent = 0;
    _flashError = false;
    _flashErrorString = "";
    _flashErrorStage = "";
    _flashErrorPercent = 0;
    _flashState = FLASH_INIT;
    _chipMemSize = chipMemSize;
    _isHexFormat = false;
    _eraseStartMs = 0;
    _eraseTimeoutMs = 0;
    
    // Сохраняем параметры прошивки из конфига чипа
    // pageSize ограничиваем SWD_FLASH_CHUNK_MAX: один шаг EERTOS идёт под
    // systemLock, и большой блок блокирует веб-задачи (см. prog_swd.h).
    _pageSize = pageSize;
    if (_pageSize == 0 || _pageSize > SWD_FLASH_CHUNK_MAX) {
        _pageSize = SWD_FLASH_CHUNK_MAX;
    }
    _wordSize = wordSize;
    _cswValue = cswValue;
    _flashStart = offset;
    
    // Определяем формат по расширению файла
    if (hexFileIsFormat(path)) {
        _isHexFormat = true;
        DEBUGLOGSWD("startFlash: HEX format detected for %s\r\n", path.c_str());
        
        // Для HEX-формата сразу определяем реальный бинарный размер файла,
        // чтобы корректно рассчитывать процент прошивки.
        // Размер HEX-файла (текстовый) не равен размеру прошивки (бинарному).
        File hexSizeFile = _fs->open(path, "r");
        if (hexSizeFile) {
            int32_t binSize = hexFileGetBinarySize(hexSizeFile);
            hexSizeFile.close();
            if (binSize > 0) {
                _flashFileSize = (uint32_t)binSize;
                DEBUGLOGSWD("startFlash: HEX binary size = %u bytes (file size = %u bytes)\r\n", binSize, hexSizeFile.size());
            } else {
                DEBUGLOGSWD("startFlash: WARNING - hexFileGetBinarySize returned %d, will use file size\r\n", binSize);
            }
        }
    } else if (binFileIsFormat(path)) {
        _isHexFormat = false;
        DEBUGLOGSWD("startFlash: BIN format detected for %s\r\n", path.c_str());
    } else {
        DEBUGLOGSWD("startFlash: unknown format for %s, treating as BIN\r\n", path.c_str());
        _isHexFormat = false;
    }
    
    DEBUGLOGSWD("startFlash: %s at 0x%08x, chipMemSize=%u, pageSize=%u, wordSize=%u, csw=0x%08x\r\n",
        path.c_str(), offset, chipMemSize, pageSize, wordSize, cswValue);
    return true;
}

void ESP_PROGSWD::flashStep() {
    switch (_flashState) {
        case FLASH_INIT: {
            if (_isHexFormat) {
                // HEX-формат: открываем файл, парсер идёт кооперативно в FLASH_WRITE
                // (по одной странице за шаг EERTOS, без блокировки main loop/HTTP).
                _flashFile = _fs->open(_flashPath, "r");
                if (!_flashFile) {
                    DEBUGLOGSWD("flashStep: FAILED to open HEX %s\r\n", _flashPath.c_str());
                    _flashError = true;
                    _flashErrorString = "Failed to open HEX file";
                    _flashErrorStage = "FLASH_INIT";
                    _flashErrorPercent = 0;
                    _flashState = FLASH_DONE;
                    break;
                }
                // _flashFileSize уже установлен в startFlash() как бинарный размер HEX-файла
                // (см. hexFileGetBinarySize). Не перезаписываем его hexFile.size()!
                _flashPosi = 0;
                _flashStartTime = millis();
                _hexFirstDataLine = true;
                _hexUpperAddr = 0;
                _hexPrevAddr = 0;
                _hexTotalBins = 0;
                _hexChunkAddr = _flashStart;
                _hexChunkPos = 0;
                _hexPendingLen = 0;
                DEBUGLOGSWD("flashStep: HEX streaming started\r\n");
                _flashState = FLASH_ERASE_START;
            } else {
                // BIN-формат: открываем файл как обычно
                _flashFile = binFileOpen(*_fs, _flashPath);
                if (!_flashFile) {
                    DEBUGLOGSWD("flashStep: FAILED to open %s\r\n", _flashPath.c_str());
                    _flashError = true;
                    _flashErrorString = "Failed to open BIN file";
                    _flashErrorStage = "FLASH_INIT";
                    _flashErrorPercent = 0;
                    _flashState = FLASH_DONE;
                    break;
                }
                _flashFileSize = binFileGetSize(_flashFile);
                _flashPosi = 0;
                _flashStartTime = millis();
                DEBUGLOGSWD("Going to write %i bytes to flash\r\n", _flashFileSize);
                _flashState = FLASH_ERASE_START;
            }
            break;
        }

        case FLASH_ERASE_START: {
            // Инициализация SWD, сброс цели и запуск mass erase.
            // Ожидание BSY выполняется отдельными шагами в FLASH_ERASE_WAIT,
            // чтобы не держать systemLock несколько секунд (иначе переполняется
            // очередь событий AsyncTCP и веб-задачи встают в deadlock).
            uint32_t idcode = stm32Fx_begin();
            if (idcode == 0) {
                DEBUGLOGSWD("flashStep: STM32 not detected (IDCODE=0) — aborting!\r\n");
                binFileClose(_flashFile);
                _flashError = true;
                _flashErrorString = "STM32 not detected";
                _flashErrorStage = "FLASH_WRITE";
                _flashErrorPercent = 0;
                _flashState = FLASH_DONE;
                break;
            }
            if (idcode != SWD_STM32F103ID) {
                DEBUGLOGSWD("flashStep: WARNING unexpected IDCODE 0x%08x (expected 0x%08x), continuing...\r\n", idcode, SWD_STM32F103ID);
            }
            stm32Fx_abort_all();
            // Сброс цели до начала операций: после прерванного программирования
            // (например, WDT-сброса ESP32) контроллер flash/AP может оставаться
            // в ошибочном состоянии, и первое же обращение к FLASH_KEYR даёт FAULT.
            stm32Fx_rst();
            delay(5);
            stm32Fx_halt();

            if (_chipFamily == "stm32f4") {
                DEBUGLOGSWD("flashStep: using F4 algorithm (family=%s)\r\n", _chipFamily.c_str());
                stm32f4_flash_unlock_dap();
                if (!stm32f4_mass_erase_start()) {
                    binFileClose(_flashFile);
                    _flashError = true;
                    _flashErrorString = "Erase timeout";
                    _flashErrorStage = "FLASH_WRITE";
                    _flashErrorPercent = _percent;
                    _flashState = FLASH_DONE;
                    break;
                }
                _eraseTimeoutMs = 30000;
            } else {
                DEBUGLOGSWD("flashStep: using F1 algorithm (family=%s)\r\n", _chipFamily.c_str());
                stm32f1_erase_start();
                _eraseTimeoutMs = 2000;
            }
            _eraseStartMs = millis();
            _flashState = FLASH_ERASE_WAIT;
            break;
        }

        case FLASH_ERASE_WAIT: {
            bool busy = (_chipFamily == "stm32f4") ? stm32f4_flash_busy() : stm32f1_flash_busy();
            if (busy) {
                if (millis() - _eraseStartMs > _eraseTimeoutMs) {
                    DEBUGLOGSWD("flashStep: erase timeout\r\n");
                    binFileClose(_flashFile);
                    _flashError = true;
                    _flashErrorString = "Erase timeout";
                    _flashErrorStage = "FLASH_WRITE";
                    _flashErrorPercent = _percent;
                    _flashState = FLASH_DONE;
                }
                break;  // ждём следующий шаг EERTOS
            }
            if (_chipFamily == "stm32f4") {
                stm32f4_mass_erase_finish();
                stm32f4_prog_enable();
            } else {
                stm32f1_progEn();
            }
            DEBUGLOGSWD("flashStep: erase completed\r\n");
            _flashState = FLASH_WRITE;
            break;
        }

        case FLASH_WRITE: {
            if (_isHexFormat) {
                bool eofReached = false;
                bool yielded = false;
                String hexErrText = "";
                uint8_t lineBuf[256];

                while (!eofReached && !yielded && hexErrText.length() == 0) {
                    if (_hexPendingLen > 0) {
                        uint32_t addr = _hexPendingAddr;
                        uint8_t len = _hexPendingLen;

                        if (_hexChunkPos > 0 && (_hexChunkAddr + _hexChunkPos) != addr) {
                            uint8_t wr = stm32_hex_flush_chunk();
                            if (wr != 0) { hexErrText = "HEX: flash write error"; break; }
                            yielded = true;
                            break;
                        }
                        if (_hexChunkPos + len > _pageSize) {
                            uint8_t wr = stm32_hex_flush_chunk();
                            if (wr != 0) { hexErrText = "HEX: flash write error"; break; }
                            yielded = true;
                            break;
                        }
                        if (_hexChunkPos == 0) { _hexChunkAddr = addr; }
                        memcpy(_hexChunkBuf + _hexChunkPos, _hexPendingBuf, len);
                        _hexChunkPos += len;
                        _hexPendingLen = 0;
                        if (_hexChunkPos >= _pageSize) {
                            uint8_t wr = stm32_hex_flush_chunk();
                            if (wr != 0) { hexErrText = "HEX: flash write error"; break; }
                            yielded = true;
                            break;
                        }
                        continue;
                    }

                    if (!_flashFile.available()) { eofReached = true; break; }
                    String lineStr = _flashFile.readStringUntil('\n');
                    lineStr.trim();
                    if (lineStr.length() == 0) { continue; }
                    if (lineStr[0] != ':') { continue; }

                    uint16_t pageaddr = 0;
                    uint8_t chsum = 0;
                    uint8_t rtype = 0;
                    uint8_t readedBins = 0;
                    if (!hexFileLineParser(lineStr, pageaddr, lineBuf, chsum, rtype, readedBins)) {
                        hexErrText = "HEX: incorrect file format";
                        break;
                    }
                    if (rtype == 0x01) { eofReached = true; break; }
                    if (rtype == 0x04) {
                        if (readedBins >= 2) {
                            _hexUpperAddr = ((uint32_t)lineBuf[0] << 8) | (uint32_t)lineBuf[1];
                        }
                        continue;
                    }
                    if (rtype == 0x00) {
                        if (!_hexFirstDataLine && _hexPrevAddr > pageaddr) {
                            hexErrText = "HEX: non-monotonic address";
                            break;
                        }
                        _hexPrevAddr = pageaddr;
                        _hexFirstDataLine = false;
                    }
                    if (chsum != 0) { hexErrText = "HEX: CRC error"; break; }
                    uint32_t realAddr = (_hexUpperAddr << 16) | pageaddr;
                    if (realAddr + readedBins > _flashStart + _chipMemSize) {
                        hexErrText = "HEX: memory overflow (exceeds chip size)";
                        break;
                    }
                    if (readedBins == 0) { continue; }
                    _hexTotalBins += readedBins;
                    memcpy(_hexPendingBuf, lineBuf, readedBins);
                    _hexPendingLen = readedBins;
                    _hexPendingAddr = realAddr;
                }

                if (hexErrText.length() > 0) {
                    DEBUGLOGSWD("flashStep: HEX failed: %s\r\n", hexErrText.c_str());
                    binFileClose(_flashFile);
                    _flashError = true;
                    _flashErrorString = hexErrText;
                    _flashErrorStage = "FLASH_WRITE";
                    _flashErrorPercent = _percent;
                    _flashState = FLASH_DONE;
                    break;
                }
                if (yielded) {
                    break;  // Выходим, чтобы EERTOS перепланировал задачу
                }

                // EOF: проверяем, что данные были, и дописываем последний чанк
                if (_hexTotalBins == 0) {
                    binFileClose(_flashFile);
                    _flashError = true;
                    _flashErrorString = "HEX: incorrect file format";
                    _flashErrorStage = "FLASH_WRITE";
                    _flashErrorPercent = _percent;
                    _flashState = FLASH_DONE;
                    break;
                }
                if (_hexChunkPos > 0) {
                    uint8_t wr = stm32_hex_flush_chunk();
                    if (wr != 0) {
                        binFileClose(_flashFile);
                        _flashError = true;
                        _flashErrorString = "HEX: flash write error";
                        _flashErrorStage = "FLASH_WRITE";
                        _flashErrorPercent = _percent;
                        _flashState = FLASH_DONE;
                        break;
                    }
                }

                binFileClose(_flashFile);
                _speed = (float)((float)(_flashPosi / (float)(millis() - _flashStartTime)));
                DEBUGLOGSWD("Done flashing file, it took %i ms speed: %.4f kbs\r\n",
                    (int)(millis() - _flashStartTime), _speed);
                stm32Fx_halt();
                stm32Fx_unhalt();
                stm32Fx_rst();
                delay(5);
                DEBUGLOGSWD("flashStep: post-reset DHCSR=0x%08x\r\n", stm32f_read_register(DHCSR));
                _flashState = FLASH_DONE;
                break;
            }
            
          // Пишем буфером _pageSize, но не более 1024 байт за раз
          uint8_t buffer[1024];
            uint32_t remaining = _flashFileSize - _flashPosi;
            if (remaining == 0) {
                // Всё записали — завершаем
                if (!_isHexFormat) binFileClose(_flashFile);
                // Используем _flashPosi (реально записанные байты) для скорости
                _speed = (float)((float)(_flashPosi / (float)(millis() - _flashStartTime)));
                DEBUGLOGSWD("Done flashing file, it took %i ms speed: %.4f kbs\r\n",
                    (int)(millis() - _flashStartTime), _speed);
                
                stm32Fx_halt();
                stm32Fx_unhalt();
                stm32Fx_rst();
                delay(5);
                DEBUGLOGSWD("flashStep: post-reset DHCSR=0x%08x\r\n", stm32f_read_register(DHCSR));
                
                _flashState = FLASH_DONE;
                break;
            }
            
          // Определяем размер текущего чанка (не больше _pageSize и не больше 1024)
          uint32_t cur_len = remaining;
          if (cur_len > _pageSize) cur_len = _pageSize;
          if (cur_len > 1024) cur_len = 1024;
            
            // Читаем данные в буфер
            memset(buffer, 0x00, sizeof(buffer));
            binFileReadPage(_flashFile, buffer, cur_len);
            
            // Пишем чанк в flash
            uint8_t write_ret = stm32fX_write_bank(_flashAddr, buffer, cur_len);
            if (write_ret != 0) {
                DEBUGLOGSWD("flashStep: write_bank returned %i at addr 0x%08x — aborting!\r\n", write_ret, _flashAddr);
                if (!_isHexFormat) binFileClose(_flashFile);
                _flashError = true;
                _flashErrorString = "Flash write error at address 0x" + String(_flashAddr, HEX);
                _flashErrorStage = "FLASH_WRITE";
                _flashErrorPercent = _percent;
                _flashState = FLASH_DONE;
                break;
            }
            _flashAddr += cur_len;
            _flashPosi += cur_len;
            
            // Обновляем процент
            _percent = (uint8_t)(((float)_flashPosi / (float)_flashFileSize) * 100.0f);
            DEBUGLOGSWD("%i percents \r\n", _percent);
            progSwd.setUploadPercent(_percent);
#if defined(ESP32)
            esp_task_wdt_reset();
#endif
            
            break;  // Выходим, чтобы EERTOS перепланировал задачу
        }
        
        case FLASH_DONE: {
            // Если была ошибка — всё равно делаем halt/unhalt/rst, 
            // чтобы STM32 не завис в halt-режиме
            if (_flashError) {
                DEBUGLOGSWD("flashStep: FLASH_DONE with error, releasing target\r\n");
                stm32Fx_halt();
                stm32Fx_unhalt();
                stm32Fx_rst();
            }
            // Сообщаем о завершении — вызываем callback в module_prog_swd
            _flashState = FLASH_IDLE;
            DEBUGLOGSWD("flashStep: FLASH_DONE -> IDLE\r\n");
            progSwd.onFlashComplete();
            break;
        }
        
        case FLASH_IDLE:
        default:
            // Ничего не делаем
            break;
    }
}

void ESP_PROGSWD::stm32Fx_write_port(bool APorDP, uint8_t address, uint32_t value, bool muted) {
  uint32_t temp = 0;
  bool state = false;
  if (APorDP)     {state = swd_AP_Write(address, value);}
  else            {state = swd_DP_Write(address, value);}
  swd_DP_Read(DP_RDBUFF, temp);
  if (!muted) { DEBUGLOGSWD("%i %s Write reg: 0x%02x : 0x%08x r: 0x%08x \r\n", state, APorDP ? "AP" : "DP",  address, value, temp);  }
}



uint32_t ESP_PROGSWD::stm32f_read_register(uint32_t address, bool muted)  {
  uint32_t temp = 0;
  bool state1 = swd_AP_Write(AP_TAR, address);
  bool state2 = swd_AP_Read(AP_DRW,    temp);
  bool state3 = swd_DP_Read(DP_RDBUFF, temp);
  bool state4 = swd_DP_Read(DP_RDBUFF, temp);
  if (!muted)
    {DEBUGLOGSWD("%i %i %i %i Read Register: 0x%08x : 0x%08x\r\n", state1, state2, state3, state4, address, temp);}
  return temp;
}

void ESP_PROGSWD::stm32Fx_write_register(uint32_t address, uint32_t value, bool muted) {
  uint32_t temp = 0;
  bool state1 = swd_AP_Write(AP_TAR, address);
  bool state2 = swd_AP_Write(AP_DRW, value);
  bool state3 = swd_DP_Read(DP_RDBUFF, temp);
  if (muted == false)	{ DEBUGLOGSWD("%i %i %i Write Register: 0x%08x : 0x%08x \r\n", state1, state2, state3, address, value); }
}


/*_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-*/
//sam code
// work
void ESP_PROGSWD::stm32Fx_halt() {
  swd_AP_Write(AP_CSW, _cswValue);
  swd_AP_Write(AP_TAR, 0xe000edf0);
  for (uint32_t retry = 0; retry < 3; retry++) {
    if (swd_AP_Write(AP_DRW, SWD_HALT)) { break; }
  }
}
// work
void ESP_PROGSWD::stm32Fx_unhalt() {
  stm32Fx_write_register(DHCSR, SWD_UNHALT, 0);
}
// work
void ESP_PROGSWD::stm32Fx_rst(){
  stm32Fx_write_register(AIRCR, SWD_RST, 0);
}
uint32_t ESP_PROGSWD::stm32Fx_begin()  {
  DEBUGLOGSWD(__FUNCTION__);	DEBUGLOGSWD("\r\n");
  swd_gpio_init();
  uint32_t temp = 0;
  temp = swd_init();
  if (temp == 0 ) { return temp; }
  if (temp == SWD_STM32F103ID) {} //TODO 

  return temp;
}


void ESP_PROGSWD::stm32Fx_abort_all()  {
  stm32Fx_write_port(0, DP_ABORT,    0x1e, 0);
  stm32Fx_write_port(0, DP_CTRLSTAT, 0x50000000, 0);
  // Ждём подтверждения включения питания отладочного и системного доменов DP.
  // Без ожидания первый же AP-доступ после сброса/перезагрузки ESP32 может
  // завершиться Bus Fault (STICKYERR), и дальнейшие чтения вернут ACK=FAULT.
  uint32_t stat = 0;
  uint32_t t0 = millis();
  while (millis() - t0 < 50) {
    if (swd_DP_Read(DP_CTRLSTAT, stat) && ((stat & 0xA0000000UL) == 0xA0000000UL)) { break; }
    delayMicroseconds(100);
  }
}


/*_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-_-*/



uint8_t ESP_PROGSWD::stm32_flash_file(uint32_t offset, String &path) {
  // проверка на инициализированность файловой системы
  if (!_fs) { return 2; }

	uint32_t addr = offset;
	uint32_t file_size = 0;
	std::vector<char> hexBinBuf;
	bool isHex = hexFileIsFormat(path);

	if (isHex) {
		// HEX-формат: потоковый парсинг файла в бинарный буфер
		File hexFile = _fs->open(path, "r");
		if (!hexFile) {
			DEBUGLOGSWD("stm32_flash_file: FAILED to open HEX %s\r\n", path.c_str());
			return 1;
		}
		
		uint32_t totalBins = 0;
		int32_t parseRet = hexFileParseStream(hexFile, hexBinBuf, FLASH_START_ADDR, _chipMemSize, totalBins);
		hexFile.close();
		
		if (parseRet < 0) {
			DEBUGLOGSWD("stm32_flash_file: HEX validation failed (err=%d)\r\n", parseRet);
			return 1;
		}
		file_size = (uint32_t)parseRet;
		DEBUGLOGSWD("Going to write %i bytes from HEX to flash\r\n", file_size);
	} else {
		// BIN-формат: открываем файл
		File file = binFileOpen(*_fs, path);
		if (!file) { return 1; }
		file_size = binFileGetSize(file);
		DEBUGLOGSWD("Going to write %i bytes from BIN to flash\r\n", file_size);
		
		uint8_t buffer[1024] = {0x00};
		long millis_start = millis();

		for (uint32_t posi = 0; posi < file_size; posi += _pageSize)  {
			uint32_t cur_len = (file_size - posi >= _pageSize) ? _pageSize : file_size - posi;
			if (cur_len > 1024) cur_len = 1024;
			binFileReadPage(file, buffer, cur_len);
			stm32fX_write_bank(addr, buffer, cur_len);
			addr += cur_len;
			uint8_t percent = (uint16_t)(((float)posi / (float)file_size) * 100);
			DEBUGLOGSWD("%i percents \r\n", percent);
			progSwd.setUploadPercent(percent);
#if defined(ESP32)
			esp_task_wdt_reset();
#endif
			delay(1);
		}
		binFileClose(file);
		_speed = (float)((float)(file_size / (float)(millis() - millis_start)));
		DEBUGLOGSWD("Done flashing file, it took %i ms speed: %.4f kbs\r\n", (int)(millis() - millis_start), _speed);
		return 0;
	}
	
	// HEX: прошиваем из буфера
	uint8_t buffer[1024] = {0x00};
	long millis_start = millis();
	
	for (uint32_t posi = 0; posi < file_size; posi += _pageSize)  {
		uint32_t cur_len = (file_size - posi >= _pageSize) ? _pageSize : file_size - posi;
		if (cur_len > 1024) cur_len = 1024;
		memcpy(buffer, hexBinBuf.data() + posi, cur_len);
		stm32fX_write_bank(addr, buffer, cur_len);
		addr += cur_len;
		uint8_t percent = (uint16_t)(((float)posi / (float)file_size) * 100);
		DEBUGLOGSWD("%i percents \r\n", percent);
		progSwd.setUploadPercent(percent);
#if defined(ESP32)
		esp_task_wdt_reset();
#endif
		delay(1);
	}
	_speed = (float)((float)(file_size / (float)(millis() - millis_start)));
	DEBUGLOGSWD("Done flashing file, it took %i ms speed: %.4f kbs\r\n", (int)(millis() - millis_start), _speed);
	return 0;
}


uint8_t ESP_PROGSWD::stm32_hex_flush_chunk() {
  if (_hexChunkPos == 0) { return 0; }
  uint8_t ret = stm32fX_write_bank(_hexChunkAddr, _hexChunkBuf, _hexChunkPos);
  if (ret != 0) {
    DEBUGLOGSWD("stm32_hex_flush_chunk: write_bank returned %u at addr 0x%08x\r\n", ret, _hexChunkAddr);
    return ret;
  }
  _flashPosi += _hexChunkPos;
  _hexChunkAddr += _hexChunkPos;
  _hexChunkPos = 0;
  if (_flashFileSize > 0) {
    _percent = (uint8_t)(((float)_flashPosi / (float)_flashFileSize) * 100.0f);
    progSwd.setUploadPercent(_percent);
    DEBUGLOGSWD("%i percents \r\n", _percent);
  }
#if defined(ESP32)
  esp_task_wdt_reset();
#endif
  return 0;
}


uint8_t ESP_PROGSWD::stm32fX_write_bank(uint32_t addr, uint8_t buffer[], uint32_t size) {
  if (size > _pageSize) {    return 2;  }
  uint8_t _ret = 0;

  if (_wordSize == 2) {
    uint32_t csw16 = (_cswValue & ~CSW_SIZE) | CSW_SIZE16;
    swd_AP_Write(AP_CSW, csw16);
  } else {
    swd_AP_Write(AP_CSW, _cswValue);
  }

  for (int posi = 0; posi < size; posi += _wordSize)   {
    if (_wordSize == 4) {
      uint32_t data32 = ((uint32_t)buffer[posi + 3] << 24) |
                        ((uint32_t)buffer[posi + 2] << 16) |
                        ((uint32_t)buffer[posi + 1] << 8)  |
                        ((uint32_t)buffer[posi + 0]);
      _ret = stm32Fx_write_flash_32bit(addr + posi, data32);
      if ( _ret != 1 ) {return 1;}
    } else {
      uint16_t data16b0 = (buffer[posi + 1] << 8) | (buffer[posi + 0]);
      uint32_t tmp = (uint32_t)data16b0 << (8U *((addr + posi) & 2U) );
      _ret = stm32Fx_write_flash_16bit(addr + posi, tmp);
      if ( _ret != 1 ) {return 1;}
    }
  }
  // После цикла записи: восстановить CSW в 32-битный режим, подождать BSY
  if (_wordSize == 2) {
    swd_AP_Write(AP_CSW, _cswValue);
    uint32_t timeout = millis();
    while (stm32f1_flash_busy()) {
      if (millis() - timeout > 500) { break; }
      delayMicroseconds(50);
    }
    // Очистить EOP/PGERR флаги после BSY-цикла для следующего банка
    stm32f1_clear_eop(FLASH_BANK1_OFFSET);
  }
  return 0;
}


// for stm32f4
bool ESP_PROGSWD::stm32Fx_write_flash_32bit(uint32_t address, uint32_t value, bool muted) {
  uint32_t temp = 0;
  bool ret = false;

  bool state1 = swd_AP_Write(AP_TAR, address);
  bool state2 = swd_AP_Write(AP_DRW, value);
  bool state3 = swd_DP_Read(DP_RDBUFF, temp);
       state3 = swd_DP_Read(DP_RDBUFF, temp);
  
  // Для STM32F4 ожидаем завершения программирования слова
  if (_chipFamily == "stm32f4") {
    stm32f4_wait_busy(100);
  }
  
  if (muted == false) {
    DEBUGLOGSWD("%i %i %i Write 0x%08x : 0x%08x  read 0x%08x \r\n" ,
        state1, state2, state3, address, value, temp );	
  }
  return ret = state1 * state2 * state3;
}

// for stm32f1
bool ESP_PROGSWD::stm32Fx_write_flash_16bit(uint32_t address, uint32_t value, bool muted) {
  uint32_t temp = 0;
  bool state1 = swd_AP_Write(AP_TAR, address);
  bool state2 = swd_AP_Write(AP_DRW, value);
  bool state3 = swd_DP_Read(DP_RDBUFF, temp);
       state3 = swd_DP_Read(DP_RDBUFF, temp);
  
  if (muted == false) {
    DEBUGLOGSWD("%i %i %i Write 0x%08x : 0x%08x  read 0x%08x \r\n", state1, state2, state3, address, value, temp);
  }
  return state1 && state2 && state3;
}
