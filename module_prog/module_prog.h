// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Samuil Germanovich Arkanum (https://t.me/Arcanum7)
#ifndef _MODULE_PROG_BASE_H
#define _MODULE_PROG_BASE_H

#include "main.h"
#include <FS.h>
#include "ESPAsyncWebServer.h"
#include "core_web/FSWebServerLib.h"
#include "common/common.h"
#include "debug.h"
#include "core_ntp/core_ntp.h"
#include "core_json/core_json.h"
#include "core_state/core_state.h"
#include "mod_context.h"

#ifdef DEBUG_PROG
#define DEBUGLOGPROG(...)  DBG_MOD("[M_PROG] ", __VA_ARGS__)
#else
#define DEBUGLOGPROG(...)
#endif

#include "module_prog_types.h"

class Class_ProgBase {
public:
	Class_ProgBase(uint8_t in);
	virtual bool begin();
	void begin(ModContext& ctx);
#if defined(ESP32)
	void setFs(fs::LittleFSFS* fs);
#endif

	// Чисто виртуальные — субмодуль ОБЯЗАН реализовать
	virtual const char* getProgTypePrefix() = 0;
	virtual bool isFlashBusy() = 0;
	virtual uint8_t getFlashPercent() = 0;
	virtual bool chipSpecificInit() = 0;
	virtual void web_FileUpload2Chip(AsyncWebServerRequest *request) = 0;
	virtual void onFlashComplete() = 0;
	virtual const char* getChipCfgJsonPath() = 0;

	// Виртуальные с реализацией по умолчанию
	virtual void registerCustomRoutes() {}
	virtual void web_CheckChipStatus(AsyncWebServerRequest *request);
	virtual bool chip_IsConnected();
	virtual void onChipCheckComplete(const String &) {}

	// cfg
	int			cfg_FileStructGet(CfgFile_ProgBase_t &_inStruct);
	int			cfg_FileSaveFromWeb(CfgFile_ProgBase_t &_inStruct);
	void		cfg_SetDefault();
	bool		cfg_FileLoad();
	bool		cfg_FileSave();
	bool		web_GetFilesListExe(String &str);
	bool		web_GetDiskInfoExe(String &_str);

	// WEB
	void	registerCommonRoutes();
	void	web_Init();

	// Терминал (информационные команды, только чтение)
	void	terminalRegister();

	// Migration from old file paths
	void	_migrateOldFiles();

	// Handlers
	void	web_GetFilesList(AsyncWebServerRequest *request);
	void	web_GetDiskInfo(AsyncWebServerRequest *request);
	void	web_FileDelete(AsyncWebServerRequest *request);
	int		web_FileUpload2FS(String filename, size_t index, uint8_t *data, size_t len, bool final);
	void	web_FileUpload2FS_Status(AsyncWebServerRequest *request);
	void	web_FileUploadProgress(AsyncWebServerRequest *request);
	void	web_FileUploadSize(AsyncWebServerRequest *request);
	void	web_setMD5(AsyncWebServerRequest *request);
	void	setUploadPercent(uint8_t p) { _uploadPercent = p; }

	// filelist management
	bool	filelist_EnsureLoaded(JsonDocument &doc);
	bool	filelist_LoadReadOnly(JsonDocument &doc);
	void	filelist_Clear();
	bool	filelist_AddEntry(const String &filename, const String &upload_date, const String &md5);
	bool	filelist_RemoveEntry(const String &filename);
	bool	filelist_FileExists(const String &filename);
	bool	filelist_SetProgStatus(const String &filename, const String &prog_date, const String &prog_status, const String &prog_error = "", const String &prog_time = "", const String &prog_error_stage = "", const String &prog_error_percent = "", const String &prog_speed = "");
	String	filelist_GetLastSuccessFilename();
	String	file_ComputeMD5(const String &path);

	// Программный API для module_progclient (композиция, без знания о железе)
	const CfgFile_ProgBase_t& getProgConfig() const { return CfgFile_Prog; }
	progerr_t registerDownloadedFile(const String &filename, const String &md5);
	progerr_t startFlashByFilename(const String &filename);
	bool isProgRunning() const { return _progRunning; }
	const String& getFlashError() const { return _flashErrorText; }

	// Project config page (project.html)
	void	web_ProjectInfo(AsyncWebServerRequest *request);
	void	web_ProjectSave(AsyncWebServerRequest *request);
	void	web_ProjectChips(AsyncWebServerRequest *request);
	void	web_ProjectChipInfo(AsyncWebServerRequest *request);
	virtual void _chipInfoAppendFields(class JsonObject &out, class JsonObject &chip);

	// Version — virtual, submodules override
	virtual String getVersionStr() { return String(""); }
	virtual String getGeneratedTime() { return String(""); }
	virtual String getCommitDateStr() { return String(""); }
	void html_ver_get(AsyncWebServerRequest *request);

public:
	String _hexfileProg;
	String _hexfileCheck;
	String _hexFileUploadStatus;

	uint16_t _uploadPercent = 0;
	uint32_t _uploadFileSize = 0;
	volatile bool _progRunning = false;
	int _progResult = -1;
	uint32_t _progStartTime = 0;
	String _flashPath;
	String _flashNtpStr;
#if defined(ESP32)
	fs::LittleFSFS*   _fs = nullptr;
#endif
	File _fsUploadFile;
	size_t _fileUploadBytes = 0;
	uint32_t _uploadLastChunkTime = 0;

	String _browserFileMD5;
	uint32_t _browserFileSize = 0;
	String _browserFileName;
	bool _fileUploadError = false;
	String _uploadFilename;

	String _chipIdstr;
	uint32_t _chipId = 0;
	bool     _chipConnected = false;
	uint32_t _chipStatusTime = 0;

private:
	static void s_terminalCmd();
	static void s_cmdShow();
	static void s_cmdFiles();
	static void s_cmdStatus();

protected:
	void _cleanupStaleUpload();
	bool _progBusyAcquire();
	void _releaseProgBusy();
	bool _progUploadBusyAcquire();
	// Запуск прошивки конкретным субмодулем: проверка чипа + startFlash + beginFlashStep.
	virtual progerr_t flashByPath(const String &path) = 0;
	// Аренда глобального busy для входящей загрузки файла в FS.
	bool _uploadBusyHeld = false;
	String _uploadBusyRejectText;
	CfgFile_ProgBase_t CfgFile_Prog;
	String _flashErrorText;
	uint8_t _in;
};

#endif
