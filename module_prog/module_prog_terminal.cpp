// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Samuil Germanovich Arkanum (https://t.me/Arcanum7)
#include "core_web/FSWebServerLib.h"

#include <Arduino.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#if defined(ESP32)
#include <LittleFS.h>
#endif

#include "module_prog.h"

#include "core_state/core_state.h"
#include "core_terminal/core_terminal.h"
#include "core_terminal/common_module.h"

// Строковые литералы терминала держим во flash на ESP8266 (экономия DRAM).
#if defined(ESP8266)
#define PROG_LOG(fmt, ...) Serial.printf_P(PSTR(fmt), ##__VA_ARGS__)
#define PROG_LOG_LN(msg)   Serial.println(F(msg))
#else
#define PROG_LOG(fmt, ...) Serial.printf(fmt, ##__VA_ARGS__)
#define PROG_LOG_LN(msg)   Serial.println(msg)
#endif

// ============================================================
// Терминальные команды программатора (только чтение)
// ============================================================

static Class_ProgBase* s_prog = nullptr;

// Состояние ядра (read-only, без побочных эффектов и без опроса чипа).
static void progPrintCoreMode() {
    int m = core_state.getMode();
    const char* mn = core_state.enumNameByIndex("system.mode", m);
    char num[16];
    if (mn == nullptr) {
        snprintf(num, sizeof(num), "%d", m);
        mn = num;
    }
    PROG_LOG("Core mode:  %s (safe: %s, idle: %s)\r\n",
             mn,
             core_state.getBool("system.safe", false) ? "yes" : "no",
             core_state.getBool("system.idle", false) ? "yes" : "no");
}

static const char* const kProgCommands[] = {
    "show", "files", "status", nullptr
};

static const char kProgHelp[] PROGMEM =
    "prog - programmer info (read-only, no chip access)\r\n"
    "  prog show                type, project, chip, state/mode, file count\r\n"
    "  prog files               firmware files with dates and status\r\n"
    "  prog files <name>        details of one file\r\n"
    "  prog status              current flash state and last result\r\n"
    "  prog help                this help\r\n";

struct ProgTermFile {
    String name;
    String type;
    size_t size;
};

static const char* progTerminalComponent(const char* prefix) {
    if (prefix != nullptr) {
        if (strcmp(prefix, "isp") == 0)   { return "submodule_isp"; }
        if (strcmp(prefix, "swd") == 0)   { return "submodule_swd"; }
        if (strcmp(prefix, "rpico") == 0) { return "submodule_rpico"; }
    }
    return "module_prog";
}

static String progNormalizeName(String name) {
    while (name.startsWith("/")) {
        name = name.substring(1);
    }
    return name;
}

static bool progFirmwareType(const String& name, String& type) {
    int dot = name.lastIndexOf('.');
    if (dot < 0) { return false; }
    String ext = name.substring(dot + 1);
    ext.toLowerCase();
    if (ext == "hex" || ext == "bin" || ext == "binary") {
        type = ext;
        return true;
    }
    return false;
}

static bool progCollectFiles(std::vector<ProgTermFile>& out) {
    out.clear();
    if (s_prog == nullptr) { return false; }
#if defined(ESP32)
    if (s_prog->_fs == nullptr) { return false; }
    File root = s_prog->_fs->open("/");
    if (!root) { return false; }
    File entry = root.openNextFile();
    size_t seen = 0;
    while (entry) {
        if (!entry.isDirectory()) {
            String name = progNormalizeName(String(entry.name()));
            String type;
            if (progFirmwareType(name, type)) {
                ProgTermFile f;
                f.name = name;
                f.type = type;
                f.size = (size_t)entry.size();
                out.push_back(f);
            }
        }
        entry.close();
        if ((++seen & 0x0F) == 0) { yield(); }
        entry = root.openNextFile();
    }
    root.close();
    return true;
#else
    return false;
#endif
}

static String progEntryStr(JsonObject entry, const char* key) {
    const char* v = entry[key].as<const char*>();
    return (v != nullptr) ? String(v) : String("");
}

static bool progFindEntry(JsonArray arr, const String& name, JsonObject& out) {
    for (JsonObject entry : arr) {
        const char* fn = entry["filename"].as<const char*>();
        if (fn != nullptr && progNormalizeName(String(fn)) == name) {
            out = entry;
            return true;
        }
    }
    return false;
}

// Ключ для сравнения дат NTP ("HH:MM:SS DD/MM/YYYY"); 0 — невалидная/unknown.
static uint64_t progDateKey(const String& s) {
    int h = 0, m = 0, sec = 0, day = 0, mon = 0, yr = 0, pos = 0;
    if (sscanf(s.c_str(), "%d:%d:%d %d/%d/%d%n",
               &h, &m, &sec, &day, &mon, &yr, &pos) != 6) {
        return 0;
    }
    if (pos != (int)s.length()) { return 0; }
    if (yr < 2000 || mon < 1 || mon > 12 || day < 1 || day > 31) { return 0; }
    if (h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59) { return 0; }
    return ((uint64_t)yr * 10000000000ULL) + ((uint64_t)mon * 100000000ULL) +
           ((uint64_t)day * 1000000ULL) + ((uint64_t)h * 10000ULL) +
           ((uint64_t)m * 100ULL) + (uint64_t)sec;
}

void Class_ProgBase::terminalRegister() {
    s_prog = this;
    const char* component = progTerminalComponent(getProgTypePrefix());
    TerminalRegisterModule(component, "prog", "programmer info (read-only)",
                           &Class_ProgBase::s_terminalCmd,
                           kProgCommands, kProgHelp, false);
    TerminalRegisterAlias(getProgTypePrefix(), &Class_ProgBase::s_terminalCmd);
}

void Class_ProgBase::s_terminalCmd() {
    char* sub = term.getNext();
    if (sub == nullptr || strcmp(sub, "help") == 0) {
        TerminalPrintText(kProgHelp);
        return;
    }
    if (strcmp(sub, "show") == 0)   { s_cmdShow();   return; }
    if (strcmp(sub, "files") == 0)  { s_cmdFiles();  return; }
    if (strcmp(sub, "status") == 0) { s_cmdStatus(); return; }

    PROG_LOG("Unknown prog subcommand '%s'. Type 'prog help'.\r\n", sub);
}

// ============================================================
// show — тип программатора, проект, чип, состояние, число файлов
// ============================================================

void Class_ProgBase::s_cmdShow() {
    if (term.getNext() != nullptr) {
        PROG_LOG_LN("Usage: prog show");
        return;
    }
    if (s_prog == nullptr) { return; }

    const CfgFile_ProgBase_t& cfg = s_prog->getProgConfig();
    PROG_LOG("Programmer: %s\r\n", s_prog->getProgTypePrefix());
    PROG_LOG("Project:    %s\r\n", cfg.project_name.c_str());
    PROG_LOG("Chip:       %s\r\n",
             (cfg.chip_name.length() > 0) ? cfg.chip_name.c_str() : "-");

    if (s_prog->_progRunning || s_prog->isFlashBusy()) {
        String file = progNormalizeName(s_prog->_flashPath);
        PROG_LOG("State:      running %u%% (%s)\r\n",
                 (unsigned)s_prog->getFlashPercent(), file.c_str());
    } else if (core_state.isBusy()) {
        PROG_LOG("State:      busy (%s)\r\n", core_state.busyOwner().c_str());
    } else {
        PROG_LOG_LN("State:      idle");
    }
    progPrintCoreMode();

    std::vector<ProgTermFile> files;
    if (!progCollectFiles(files)) {
        PROG_LOG_LN("Files:      FS not initialized");
    } else {
        PROG_LOG("Files:      %u\r\n", (unsigned)files.size());
    }
}

// ============================================================
// files [<name>] — таблица файлов или подробности одного файла
// ============================================================

void Class_ProgBase::s_cmdFiles() {
    if (s_prog == nullptr) { return; }

    char* arg = term.getNext();
    String filter = "";
    if (arg != nullptr) {
        if (term.getNext() != nullptr) {
            PROG_LOG_LN("Usage: prog files [<name>]");
            return;
        }
        filter = progNormalizeName(String(arg));
        if (filter.length() == 0) {
            PROG_LOG_LN("Usage: prog files [<name>]");
            return;
        }
    }

    std::vector<ProgTermFile> files;
    if (!progCollectFiles(files)) {
        PROG_LOG_LN("FS not initialized");
        return;
    }

    JsonDocument flDoc;
    bool hasList = s_prog->filelist_LoadReadOnly(flDoc);
    JsonArray flArr = flDoc.as<JsonArray>();

    if (filter.length() > 0) {
        const ProgTermFile* found = nullptr;
        for (size_t i = 0; i < files.size(); i++) {
            if (files[i].name == filter) {
                found = &files[i];
                break;
            }
        }
        if (found == nullptr) {
            PROG_LOG("File not found: %s\r\n", filter.c_str());
            return;
        }

        String uploaded = "", programmed = "", status = "";
        String progTime = "", progSpeed = "", progError = "";
        String progStage = "", progErrPct = "";
        JsonObject entry;
        if (hasList && progFindEntry(flArr, found->name, entry)) {
            uploaded   = progEntryStr(entry, "upload_date");
            programmed = progEntryStr(entry, "prog_date");
            status     = progEntryStr(entry, "prog_status");
            progTime   = progEntryStr(entry, "prog_time");
            progSpeed  = progEntryStr(entry, "prog_speed");
            progError  = progEntryStr(entry, "prog_error");
            progStage  = progEntryStr(entry, "prog_error_stage");
            progErrPct = progEntryStr(entry, "prog_error_percent");
        }

        String sizeStr = formatBytes(found->size);
        PROG_LOG("Name:       %s\r\n", found->name.c_str());
        PROG_LOG("Type:       %s\r\n", found->type.c_str());
        PROG_LOG("Size:       %s (%lu bytes)\r\n", sizeStr.c_str(),
                 (unsigned long)found->size);
        PROG_LOG("Uploaded:   %s\r\n",
                 (uploaded.length() > 0) ? uploaded.c_str() : "-");
        PROG_LOG("Programmed: %s\r\n",
                 (programmed.length() > 0) ? programmed.c_str() : "-");
        PROG_LOG("Status:     %s\r\n",
                 (status.length() > 0) ? status.c_str() : "-");
        if (status == "error") {
            if (progError.length() > 0)  { PROG_LOG("Error:      %s\r\n", progError.c_str()); }
            if (progStage.length() > 0)  { PROG_LOG("Stage:      %s\r\n", progStage.c_str()); }
            if (progErrPct.length() > 0) { PROG_LOG("Percent:    %s%%\r\n", progErrPct.c_str()); }
            if (progTime.length() > 0)   { PROG_LOG("Time:       %s ms\r\n", progTime.c_str()); }
        } else if (status == "ok") {
            if (progTime.length() > 0)  { PROG_LOG("Time:       %s ms\r\n", progTime.c_str()); }
            if (progSpeed.length() > 0) { PROG_LOG("Speed:      %s KB/s\r\n", progSpeed.c_str()); }
        }
        return;
    }

    if (files.empty()) {
        PROG_LOG_LN("No firmware files.");
        return;
    }

    PROG_LOG_LN("");
    PROG_LOG_LN("NAME                           TYPE    SIZE          UPLOADED             PROGRAMMED           STATUS");
    for (size_t i = 0; i < files.size(); i++) {
        const ProgTermFile& f = files[i];
        String uploaded = "-", programmed = "-", status = "-";
        JsonObject entry;
        if (hasList && progFindEntry(flArr, f.name, entry)) {
            uploaded   = progEntryStr(entry, "upload_date");
            programmed = progEntryStr(entry, "prog_date");
            status     = progEntryStr(entry, "prog_status");
            if (uploaded.length() == 0)   { uploaded = "-"; }
            if (programmed.length() == 0) { programmed = "-"; }
            if (status.length() == 0)     { status = "-"; }
        }
        String sizeStr = formatBytes(f.size) + " (" + String((unsigned long)f.size) + ")";
        PROG_LOG("%-30s %-7s %-13s %-20s %-20s %s\r\n",
                 f.name.c_str(), f.type.c_str(), sizeStr.c_str(),
                 uploaded.c_str(), programmed.c_str(), status.c_str());
        if ((i & 0x0F) == 0) { yield(); }
    }
}

// ============================================================
// status — текущая прошивка и итог последней
// ============================================================

void Class_ProgBase::s_cmdStatus() {
    if (term.getNext() != nullptr) {
        PROG_LOG_LN("Usage: prog status");
        return;
    }
    if (s_prog == nullptr) { return; }

    if (s_prog->_progRunning || s_prog->isFlashBusy()) {
        String file = progNormalizeName(s_prog->_flashPath);
        PROG_LOG("State: running %u%% (%s)\r\n",
                 (unsigned)s_prog->getFlashPercent(), file.c_str());
    } else if (core_state.isBusy()) {
        PROG_LOG("State: busy (%s)\r\n", core_state.busyOwner().c_str());
    } else {
        PROG_LOG_LN("State: idle");
    }
    progPrintCoreMode();

    JsonDocument flDoc;
    String lastFile = "";
    String lastStatus = "";
    String lastDate = "";
    String lastTime = "";
    String lastSpeed = "";
    String lastError = "";
    uint64_t bestKey = 0;

    if (s_prog->filelist_LoadReadOnly(flDoc)) {
        JsonArray arr = flDoc.as<JsonArray>();
        for (JsonObject entry : arr) {
            String entryDate = progEntryStr(entry, "prog_date");
            uint64_t key = progDateKey(entryDate);
            if (key == 0 || key <= bestKey) { continue; }
            bestKey = key;
            lastFile   = progEntryStr(entry, "filename");
            lastStatus = progEntryStr(entry, "prog_status");
            lastDate   = entryDate;
            lastTime   = progEntryStr(entry, "prog_time");
            lastSpeed  = progEntryStr(entry, "prog_speed");
            lastError  = progEntryStr(entry, "prog_error");
        }
    }

    if (lastFile.length() > 0) {
        PROG_LOG("Last: %s %s %s\r\n",
                 lastFile.c_str(),
                 (lastStatus.length() > 0) ? lastStatus.c_str() : "-",
                 lastDate.c_str());
        if (lastStatus == "error") {
            if (lastError.length() > 0) { PROG_LOG("Last error: %s\r\n", lastError.c_str()); }
        } else if (lastStatus == "ok") {
            if (lastTime.length() > 0 || lastSpeed.length() > 0) {
                PROG_LOG("Last time: %s ms, speed: %s KB/s\r\n",
                         (lastTime.length() > 0) ? lastTime.c_str() : "-",
                         (lastSpeed.length() > 0) ? lastSpeed.c_str() : "-");
            }
        }
    } else {
        PROG_LOG_LN("Last: -");
    }

    String flashError = s_prog->getFlashError();
    if (flashError.length() > 0 && flashError != lastError) {
        PROG_LOG("Last error: %s\r\n", flashError.c_str());
    }
}
