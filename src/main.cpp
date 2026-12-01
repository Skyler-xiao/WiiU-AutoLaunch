// AutoLaunch - Aroma plugin that starts a game or homebrew app at boot.
// Copyright (C) 2026 Xiao
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version. It is distributed WITHOUT ANY WARRANTY; see the
// GNU General Public License for more details (LICENSE).

#include <algorithm>
#include <coreinit/mcp.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/userconfig.h>
#include <coreinit/title.h>
#include <cstdarg>
#include <cstdio>
#include <dirent.h>
#include <malloc.h>
#include <nn/acp/client.h>
#include <nn/acp/title.h>
#include <rpxloader/rpxloader.h>
#include <string>
#include <sysapp/launch.h>
#include <map>
#include <vector>
#include <vpad/input.h>
#include <wups.h>
#include <wups/button_combo/api.h>
#include <wups/config/WUPSConfigItemBoolean.h>
#include <wups/config/WUPSConfigItemButtonCombo.h>
#include <wups/config/WUPSConfigItemIntegerRange.h>
#include <wups/config/WUPSConfigItemMultipleValues.h>
#include <wups/config/WUPSConfigItemStub.h>
#include <wups/config_api.h>

WUPS_PLUGIN_NAME("AutoLaunch");
WUPS_PLUGIN_DESCRIPTION("Startet beim Hochfahren automatisch ein ausgewaehltes Spiel oder Homebrew");
WUPS_PLUGIN_VERSION("v1.0.0");
WUPS_PLUGIN_AUTHOR("Xiao");
WUPS_PLUGIN_LICENSE("GPL");

WUPS_USE_WUT_DEVOPTAB();
WUPS_USE_STORAGE("AutoLaunch");

#define APPS_DIR          "fs:/vol/external01/wiiu/apps"
#define KEY_ENABLED       "enabled"
#define KEY_TARGET        "target"
#define KEY_DELAY         "delay"
#define KEY_CANCEL        "cancelCombo"
#define KEY_SKIPMENU      "skipMenu"
#define KEY_LANGUAGE      "language"
#define KEY_LOGGING       "logging"
#define KEY_CLEARCACHE    "clearCache"
#define DEFAULT_DELAY     3
#define DEFAULT_CANCEL    WUPS_BUTTON_COMBO_BUTTON_Y
// Wii-U-Menue: 00050010-1004xx00 (JPN/USA/EUR)
#define WII_U_MENU_PREFIX 0x000500101004ull

// Gespeichert wird: "title:<16 Hex-Ziffern>" fuer installierte Titel, "file:<Dateiname>" fuer .wuhb/.rpx
static bool sEnabled = false;
static std::string sTarget;
static int sDelay     = DEFAULT_DELAY;
static WUPSButtonCombo_Buttons sCancelCombo = (WUPSButtonCombo_Buttons) DEFAULT_CANCEL; // Tasten-Kombination (VPAD-Bits), alle muessen gehalten sein
static WUPSButtonCombo_ComboHandle sCancelHandle(nullptr);
static std::optional<WUPSButtonComboAPI::ButtonCombo> sCancelComboObj;
static bool sLaunched = false;
static bool sSkipMenu = false; // experimentell: schon beim Vorstart-Titel (vor dem Menue) starten
static bool sSkipTried = false;
static bool sLogging  = false; // Log-Datei auf der SD (Standard: aus)
static int sLanguage = 0; // 0 = System, 1 = Deutsch, 2 = English
static bool sEarlySent = false; // Ziel wurde schon im Vorstart-Titel gestartet; SYSLaunchMenu muss dann verschluckt werden
static bool sCancelled = false; // Abbruch-Taste beim Boot erkannt: gesamten Autostart dieses Boots auslassen

// ---- Uebersetzung ----
enum Str { S_AUTOSTART, S_ON, S_OFF, S_SKIPMENU, S_TARGET, S_NONE, S_DELAY, S_CANCEL, S_LANGUAGE, S_LANG_AUTO, S_SETTINGS, S_LOGGING, S_CLEAR_CACHE, S_CLEAR_NOW, S_CLEARED, S_CACHE_INFO1, S_CACHE_INFO2, S_COUNT };
static const char *kStrings[S_COUNT][2] = {
        /* S_AUTOSTART */ {"Autostart", "Autostart"},
        /* S_ON        */ {"An", "On"},
        /* S_OFF       */ {"Aus", "Off"},
        /* S_SKIPMENU  */ {"Menü überspringen (experimentell)", "Skip Wii U Menu (experimental)"},
        /* S_TARGET    */ {"Spiel / App", "Game / app"},
        /* S_NONE      */ {"(keine)", "(none)"},
        /* S_DELAY     */ {"Verzögerung (Sekunden)", "Delay (seconds)"},
        /* S_CANCEL    */ {"Abbruch-Tasten (beim Booten halten)", "Cancel buttons (hold while booting)"},
        /* S_LANGUAGE  */ {"Sprache / Language", "Language / Sprache"},
        /* S_LANG_AUTO */ {"Automatisch (System)", "Automatic (system)"},
        /* S_SETTINGS  */ {"Einstellungen", "Settings"},
        /* S_LOGGING   */ {"Log-Datei (sd:/wiiu/AutoLaunch.log)", "Log file (sd:/wiiu/AutoLaunch.log)"},
        /* S_CLEAR_CACHE */ {"Namen-Cache löschen", "Clear name cache"},
        /* S_CLEAR_NOW */ {"Zum Löschen A drücken", "Press A to clear"},
        /* S_CLEARED   */ {"Gelöscht", "Cleared"},
        /* S_CACHE_INFO1 */ {"Der Cache merkt sich Spielnamen, damit dieses Menü schnell lädt.", "The cache remembers game names so this menu opens quickly."},
        /* S_CACHE_INFO2 */ {"Löschen, wenn ein Name veraltet ist. Er wird beim nächsten Öffnen neu gelesen.", "Clear it if a name is outdated. It is re-read the next time the menu opens."},
};

// Systemsprache der Konsole: cafe.language, 3 = Deutsch
static bool systemIsGerman() {
    static int cached = -1; // einmal lesen, nicht bei jedem tr()-Aufruf
    if (cached >= 0) {
        return cached == 1;
    }
    bool german   = false;
    const int uc  = UCOpen();
    if (uc >= 0) {
        uint32_t data = 0xFFFFFFFF;
        UCSysConfig cfg = {};
        cfg.dataType = UC_DATATYPE_UNSIGNED_INT;
        cfg.dataSize = 4;
        cfg.data     = &data;
        strncpy(cfg.name, "cafe.language", sizeof(cfg.name) - 1);
        if (UCReadSysConfig(uc, 1, &cfg) >= 0) {
            german = data == 3;
        }
        UCClose(uc);
    }
    cached = german ? 1 : 0;
    return german;
}

static const char *tr(Str id) {
    const bool de = sLanguage == 1 || (sLanguage == 0 && systemIsGerman());
    return kStrings[id][de ? 0 : 1];
}

static void saveSettings() {
    WUPSStorageAPI::Store(KEY_ENABLED, sEnabled);
    WUPSStorageAPI::Store(KEY_SKIPMENU, sSkipMenu);
    WUPSStorageAPI::Store(KEY_LOGGING, sLogging);
    WUPSStorageAPI::Store(KEY_LANGUAGE, (int32_t) sLanguage);
    WUPSStorageAPI::Store(KEY_TARGET, sTarget);
    WUPSStorageAPI::Store(KEY_DELAY, (int32_t) sDelay);
    WUPSStorageAPI::Store(KEY_CANCEL, (uint32_t) sCancelCombo);
    WUPSStorageAPI::SaveStorage();
}

static bool endsWith(const std::string &s, const char *suffix) {
    const std::string suf(suffix);
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

struct Entry {
    std::string id;    // "title:..." oder "file:..."
    std::string label; // Anzeigename
};

static std::string hexId(uint64_t id) {
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx", (unsigned long long) id);
    return buf;
}

static void logf(const char *fmt, ...);
static uint32_t sT0 = 0; // Zeit von INITIALIZE_PLUGIN, Bezug fuer die Log-Zeitstempel
static uint32_t nowMs();

// Namen-Cache: ACPGetTitleMetaXml ist langsam (pro Titel ~0x4000 Byte Metadaten). Einmal geholte Namen merken wir uns
// im Speicher und in einer kleinen Datei auf der SD, damit auch das erste Oeffnen nach dem Boot schnell ist.
#define NAME_CACHE_FILE "fs:/vol/external01/wiiu/AutoLaunch.cache"
static std::map<std::string, std::string> sNameCache; // Titel-ID (hex) -> Name
static bool sNameCacheDirty = false;

static void loadNameCache() {
    if (FILE *f = fopen(NAME_CACHE_FILE, "r")) {
        char line[320];
        while (fgets(line, sizeof(line), f)) {
            std::string l(line);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) {
                l.pop_back();
            }
            const auto tab = l.find('\t');
            if (tab == 16 && l.size() > 17) {
                sNameCache[l.substr(0, 16)] = l.substr(17);
            }
        }
        fclose(f);
    }
}

static void saveNameCache() {
    if (!sNameCacheDirty) {
        return;
    }
    if (FILE *f = fopen(NAME_CACHE_FILE, "w")) {
        for (const auto &kv : sNameCache) {
            fprintf(f, "%s\t%s\n", kv.first.c_str(), kv.second.c_str());
        }
        fclose(f);
        sNameCacheDirty = false;
    }
}

static uint32_t nowMs() {
    return (uint32_t) OSTicksToMilliseconds(OSGetSystemTime());
}

// Alle installierten Spiele/Apps (inkl. Forwarder-Kanaele) per MCP, Namen per ACP (mit Cache).
// Wie andere Plugins/Launchiine: ACPInitialize ohne ACPFinalize (das Wii-U-Menue nutzt ACP selbst weiter).
static void listTitles(std::vector<Entry> &out) {
    const uint32_t t0 = nowMs();
    const int mcp     = MCP_Open();
    if (mcp < 0) {
        return;
    }
    const int32_t count = MCP_TitleCount(mcp);
    int acpLookups      = 0;
    uint32_t tList      = 0;
    if (count > 0) {
        std::vector<MCPTitleListType> titles(count);
        uint32_t got = 0;
        if (MCP_TitleListByAppType(mcp, MCP_APP_TYPE_GAME, &got, titles.data(), (uint32_t) (titles.size() * sizeof(MCPTitleListType))) >= 0) {
            tList = nowMs() - t0;
            ACPMetaXml *meta = nullptr;
            bool acpInit     = false;
            for (uint32_t i = 0; i < got && i < titles.size(); i++) {
                // Nur Disc/eShop-Spiele und Demos
                const uint32_t high = (uint32_t) (titles[i].titleId >> 32);
                if (high != 0x00050000 && high != 0x00050002) {
                    continue;
                }
                const std::string hid = hexId(titles[i].titleId);
                std::string label;
                if (const auto it = sNameCache.find(hid); it != sNameCache.end()) {
                    label = it->second;
                } else {
                    if (!acpInit) {
                        ACPInitialize();
                        meta    = (ACPMetaXml *) memalign(0x40, (sizeof(ACPMetaXml) + 0x3F) & ~0x3Fu);
                        acpInit = true;
                    }
                    acpLookups++;
                    if (meta) {
                        memset(meta, 0, sizeof(ACPMetaXml));
                        if (ACPGetTitleMetaXml(titles[i].titleId, meta) == ACP_RESULT_SUCCESS && meta->shortname_en[0]) {
                            label = meta->shortname_en;
                            for (char &c : label) {
                                if (c == '\n' || c == '\t' || c == '\r') {
                                    c = ' ';
                                }
                            }
                            sNameCache[hid] = label;
                            sNameCacheDirty = true;
                        }
                    }
                }
                if (label.empty()) {
                    label = hid;
                }
                out.push_back({"title:" + hid, label});
            }
            free(meta);
        }
    }
    MCP_Close(mcp);
    saveNameCache();
    logf("Titelliste: %d Titel, MCP %u ms, gesamt %u ms, %d ACP-Abfragen", (int) out.size(), (unsigned) tList, (unsigned) (nowMs() - t0), acpLookups);
}

static void scanDir(const std::string &rel, int depth, std::vector<Entry> &out) {
    const std::string full = rel.empty() ? std::string(APPS_DIR) : std::string(APPS_DIR) + "/" + rel;
    DIR *dir               = opendir(full.c_str());
    if (!dir) {
        return;
    }
    while (const dirent *e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        const std::string relPath = rel.empty() ? name : rel + "/" + name;
        if (e->d_type == DT_DIR) {
            if (depth < 2) {
                scanDir(relPath, depth + 1, out);
            }
        } else if (endsWith(name, ".wuhb") || endsWith(name, ".rpx")) {
            out.push_back({"file:" + relPath, relPath});
        }
    }
    closedir(dir);
}

static void listFiles(std::vector<Entry> &out) {
    scanDir("", 0, out);
}

// Diagnose-Log auf die SD (wird beim Laden des Plugins geleert)
static void logf(const char *fmt, ...) {
    if (!sLogging) {
        return;
    }
    FILE *f = fopen("fs:/vol/external01/wiiu/AutoLaunch.log", "a");
    if (!f) {
        return;
    }
    fprintf(f, "[+%6u ms] ", (unsigned) (nowMs() - sT0));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static std::vector<Entry> sMenuEntries; // muss leben, solange das Menue offen ist

static void enabledChanged(ConfigItemBoolean *, bool value) {
    sEnabled = value;
    saveSettings();
}

static void skipMenuChanged(ConfigItemBoolean *, bool value) {
    sSkipMenu = value;
    saveSettings();
}

static void languageChanged(ConfigItemMultipleValues *, uint32_t index) {
    sLanguage = index <= 2 ? (int) index : 0;
    saveSettings();
}

static void loggingChanged(ConfigItemBoolean *, bool value) {
    sLogging = value;
    saveSettings();
}

static void clearCacheChanged(ConfigItemBoolean *, bool value) {
    if (value) {
        sNameCache.clear();
        sNameCacheDirty = false;
        remove(NAME_CACHE_FILE);
    }
}

static void targetChanged(ConfigItemMultipleValues *, uint32_t index) {
    sTarget = index == 0 || index > sMenuEntries.size() ? std::string() : sMenuEntries[index - 1].id;
    saveSettings();
}

static void delayChanged(ConfigItemIntegerRange *, int32_t value) {
    sDelay = value;
    saveSettings();
}

static void cancelComboChanged(ConfigItemButtonCombo *, uint32_t value) {
    sCancelCombo = (WUPSButtonCombo_Buttons) value;
    if (sCancelComboObj) {
        WUPSButtonCombo_ComboStatus status;
        (void) sCancelComboObj->UpdateButtonCombo((WUPSButtonCombo_Buttons) value, status);
    }
    saveSettings();
}

static WUPSConfigAPICallbackStatus onConfigOpened(WUPSConfigCategoryHandle rootHandle) {
    try {
        WUPSConfigCategory root(rootHandle);
        root.add(WUPSConfigItemBoolean::CreateEx(KEY_ENABLED, tr(S_AUTOSTART), false, sEnabled, enabledChanged, tr(S_ON), tr(S_OFF)));

        root.add(WUPSConfigItemBoolean::CreateEx(KEY_SKIPMENU, tr(S_SKIPMENU), false, sSkipMenu, skipMenuChanged, tr(S_ON), tr(S_OFF)));

        const uint32_t tMenu = nowMs();
        sMenuEntries.clear();
        listTitles(sMenuEntries);
        std::sort(sMenuEntries.begin(), sMenuEntries.end(), [](const Entry &a, const Entry &b) { return a.label < b.label; });
        const size_t titleCount = sMenuEntries.size();
        const uint32_t tFiles = nowMs();
        listFiles(sMenuEntries);
        logf("Dateisuche: %d Eintraege gesamt, %u ms", (int) sMenuEntries.size(), (unsigned) (nowMs() - tFiles));
        std::sort(sMenuEntries.begin() + titleCount, sMenuEntries.end(), [](const Entry &a, const Entry &b) { return a.label < b.label; });

        std::vector<WUPSConfigItemMultipleValues::ValuePair> values;
        values.push_back({0, tr(S_NONE)});
        int current = 0;
        for (size_t i = 0; i < sMenuEntries.size(); i++) {
            values.push_back({(uint32_t) (i + 1), sMenuEntries[i].label});
            if (sMenuEntries[i].id == sTarget) {
                current = (int) (i + 1);
            }
        }
        root.add(WUPSConfigItemMultipleValues::CreateFromIndex(KEY_TARGET, tr(S_TARGET), 0, current, values, targetChanged));

        root.add(WUPSConfigItemIntegerRange::Create(KEY_DELAY, tr(S_DELAY), DEFAULT_DELAY, sDelay, 0, 60, delayChanged));

        // Standard waere 2000 ms Halten zum Erkennen und B als Abbruch-Taste. Hier: 300 ms, Abbruch der Eingabe mit "-" (damit B waehlbar ist).
        root.add(WUPSConfigItemButtonCombo::CreateEx(KEY_CANCEL, tr(S_CANCEL), DEFAULT_CANCEL, sCancelHandle,
                                                     300, WUPS_BUTTON_COMBO_BUTTON_MINUS, 250, cancelComboChanged));

        logf("Menue aufgebaut bis Sprache: %u ms", (unsigned) (nowMs() - tMenu));

        // Einstellungen (Unterkategorie): Sprache gilt nach erneutem Oeffnen des Menues
        auto settings = WUPSConfigCategory::Create(tr(S_SETTINGS));
        static const char *langNames[3];
        langNames[0] = tr(S_LANG_AUTO);
        langNames[1] = "Deutsch";
        langNames[2] = "English";
        std::vector<WUPSConfigItemMultipleValues::ValuePair> langs = {{0, langNames[0]}, {1, langNames[1]}, {2, langNames[2]}};
        settings.add(WUPSConfigItemMultipleValues::CreateFromIndex(KEY_LANGUAGE, tr(S_LANGUAGE), 0, sLanguage, langs, languageChanged));
        settings.add(WUPSConfigItemBoolean::CreateEx(KEY_LOGGING, tr(S_LOGGING), false, sLogging, loggingChanged, tr(S_ON), tr(S_OFF)));
        settings.add(WUPSConfigItemBoolean::CreateEx(KEY_CLEARCACHE, tr(S_CLEAR_CACHE), false, false, clearCacheChanged, tr(S_CLEARED), tr(S_CLEAR_NOW)));
        settings.add(WUPSConfigItemStub::Create(tr(S_CACHE_INFO1)));
        settings.add(WUPSConfigItemStub::Create(tr(S_CACHE_INFO2)));
        root.add(std::move(settings));
    } catch (...) {
        return WUPSCONFIG_API_CALLBACK_RESULT_ERROR;
    }
    return WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS;
}

static void onConfigClosed() {
    saveSettings();
}

INITIALIZE_PLUGIN() {
    sT0 = nowMs();
    WUPSConfigAPIOptionsV1 options = {.name = "AutoLaunch"};
    WUPSConfigAPI_Init(options, onConfigOpened, onConfigClosed);

    WUPSStorageAPI::GetOrStoreDefault(KEY_ENABLED, sEnabled, false);
    WUPSStorageAPI::GetOrStoreDefault(KEY_SKIPMENU, sSkipMenu, false);
    WUPSStorageAPI::GetOrStoreDefault(KEY_LOGGING, sLogging, false);
    int32_t lang = 0;
    WUPSStorageAPI::GetOrStoreDefault(KEY_LANGUAGE, lang, (int32_t) 0);
    sLanguage = lang >= 0 && lang <= 2 ? (int) lang : 0;
    WUPSStorageAPI::GetOrStoreDefault(KEY_TARGET, sTarget, std::string());
    int32_t tmp = DEFAULT_DELAY;
    WUPSStorageAPI::GetOrStoreDefault(KEY_DELAY, tmp, (int32_t) DEFAULT_DELAY);
    sDelay = std::clamp((int) tmp, 0, 60);
    uint32_t combo = DEFAULT_CANCEL;
    WUPSStorageAPI::GetOrStoreDefault(KEY_CANCEL, combo, (uint32_t) DEFAULT_CANCEL);
    sCancelCombo = combo != 0 ? (WUPSButtonCombo_Buttons) combo : (WUPSButtonCombo_Buttons) DEFAULT_CANCEL;
    // Beobachter-Kombo (tut nichts): liefert nur das Handle fuer das Config-Item "Tasten druecken"
    try {
        WUPSButtonCombo_ComboStatus status;
        sCancelComboObj = WUPSButtonComboAPI::CreateComboPressDownObserver(
                "AutoLaunch: Abbruch-Tasten", (WUPSButtonCombo_Buttons) sCancelCombo,
                [](const WUPSButtonCombo_ControllerTypes, WUPSButtonCombo_ComboHandle, void *) {}, nullptr, status);
        sCancelHandle = sCancelComboObj->getHandle();
    } catch (...) {
    }
    WUPSStorageAPI::SaveStorage();

    if (sLogging) {
        if (FILE *f = fopen("fs:/vol/external01/wiiu/AutoLaunch.log", "w")) {
            fclose(f);
        }
    }
    logf("INITIALIZE_PLUGIN");
    loadNameCache();
    RPXLoader_InitLibrary();
}

DEINITIALIZE_PLUGIN() {
    RPXLoader_DeInitLibrary();
}

static bool sVpadInit = false;

// Im frueh gestarteten Vorstart-Titel ist VPAD evtl. noch nicht initialisiert und liefert anfangs keine Samples.
// Darum VPADInit und bis zu ~400 ms auf ein gueltiges Sample warten.
static bool cancelHeld() {
    if (!sVpadInit) {
        VPADInit();
        sVpadInit = true;
    }
    VPADReadError err = VPAD_READ_NO_SAMPLES;
    for (int i = 0; i < 20; i++) {
        VPADStatus status;
        VPADRead(VPAD_CHAN_0, &status, 1, &err);
        if (err == VPAD_READ_SUCCESS) {
            const bool held = sCancelCombo != 0 && (status.hold & sCancelCombo) == sCancelCombo;
            logf("VPAD ok, hold=%08x maske=%08x -> %d", (unsigned) status.hold, (unsigned) sCancelCombo, held);
            return held;
        }
        OSSleepTicks(OSMillisecondsToTicks(20));
    }
    logf("VPAD keine Samples (err=%d)", (int) err);
    return false;
}

static bool launchTarget() {
    if (sTarget.rfind("title:", 0) == 0) {
        const uint64_t id = strtoull(sTarget.c_str() + 6, nullptr, 16);
        logf("SYSLaunchTitle(%016llx)", (unsigned long long) id);
        if (id != 0) {
            SYSLaunchTitle(id);
            return true;
        }
    } else if (sTarget.rfind("file:", 0) == 0) {
        // RPXLoader erwartet den Pfad relativ zum SD-Root (ohne fs:/vol/external01)
        const std::string path = std::string("wiiu/apps/") + sTarget.substr(5);
        const auto res = RPXLoader_LaunchHomebrew(path.c_str());
        logf("RPXLoader_LaunchHomebrew(%s) -> %d (%s)", path.c_str(), (int) res, RPXLoader_GetStatusStr(res));
        return res == RPX_LOADER_RESULT_SUCCESS;
    }
    return false;
}

static OSThread sThread;
alignas(16) static uint8_t sThreadStack[0x4000];

static int launchThread(int, void *) {
    // Verzoegerung in 50-ms-Schritten, dabei die Abbruch-Taste pruefen (auch ohne Verzoegerung einmal)
    const int steps = sDelay * 20;
    for (int i = 0; i <= steps; i++) {
        if (cancelHeld()) {
            logf("Abgebrochen durch Taste");
            return 0;
        }
        if (i < steps) {
            OSSleepTicks(OSMillisecondsToTicks(50));
        }
    }
    logf("Verzoegerung vorbei, starte");
    launchTarget();
    return 0;
}

// Experimentell: Wenn das System das Wii-U-Menue starten will (SYSLaunchMenu), starten wir stattdessen
// einmal pro Boot den gewaehlten Titel. Bleibt der Aufruf aus, greift weiter der Weg ueber das Menue.
static void startWatchdog();

static bool skipMenuNow(const char *what) {
    logf("%s aufgerufen (titleId=%016llx skip=%d tried=%d early=%d)", what, (unsigned long long) OSGetTitleID(), sSkipMenu, sSkipTried, sEarlySent);
    if (sEarlySent) {
        logf("Skip: Menuestart verschluckt (Ziel wurde schon frueh gestartet)");
        startWatchdog();
        return true;
    }
    if (!sEnabled || !sSkipMenu || sSkipTried || sLaunched || sTarget.empty()) {
        return false;
    }
    sSkipTried = true;
    if (cancelHeld()) {
        logf("Skip: abgebrochen durch Taste");
        sCancelled = true;
        return false;
    }
    logf("Skip: starte Ziel statt Menue");
    if (!launchTarget()) {
        logf("Skip: Start fehlgeschlagen, normales Menue");
        return false;
    }
    sLaunched = true;
    return true;
}

DECL_FUNCTION(void, SYSLaunchMenu) {
    if (skipMenuNow("SYSLaunchMenu")) {
        return;
    }
    real_SYSLaunchMenu();
}
WUPS_MUST_REPLACE(SYSLaunchMenu, WUPS_LOADER_LIBRARY_SYSAPP, SYSLaunchMenu);

// Sicherheitsnetz gegen schwarzes Bild: Der Menuestart wurde verschluckt, weil das Ziel schon gestartet ist. Laeuft dieser
// Prozess nach WATCHDOG_SECONDS noch (der Start hat also nicht geklappt), starten wir doch das normale Wii-U-Menue.
// Klappt der Start, wird der Prozess beendet und der Thread stirbt mit ihm.
#define WATCHDOG_SECONDS 30
static OSThread sWatchThread;
alignas(16) static uint8_t sWatchStack[0x2000];

static int watchdogThread(int, void *) {
    for (int i = 0; i < WATCHDOG_SECONDS * 10; i++) {
        OSSleepTicks(OSMillisecondsToTicks(100));
    }
    logf("Watchdog: Ziel nicht gestartet, starte Wii-U-Menue");
    real_SYSLaunchMenu();
    return 0;
}

static void startWatchdog() {
    static bool started = false;
    if (started) {
        return;
    }
    started = true;
    if (OSCreateThread(&sWatchThread, watchdogThread, 0, nullptr, sWatchStack + sizeof(sWatchStack), sizeof(sWatchStack), 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
        OSSetThreadName(&sWatchThread, "AutoLaunchWatchdog");
        OSResumeThread(&sWatchThread);
    }
}

DECL_FUNCTION(void, _SYSLaunchMenuWithCheckingAccount, uint8_t slot) {
    if (skipMenuNow("_SYSLaunchMenuWithCheckingAccount")) {
        return;
    }
    real__SYSLaunchMenuWithCheckingAccount(slot);
}
WUPS_MUST_REPLACE(_SYSLaunchMenuWithCheckingAccount, WUPS_LOADER_LIBRARY_SYSAPP, _SYSLaunchMenuWithCheckingAccount);

static void tryStart(const char *from) {
    const uint64_t id = OSGetTitleID();
    logf("%s: titleId=%016llx enabled=%d target='%s' delay=%d launched=%d skipMenu=%d", from, (unsigned long long) id, sEnabled, sTarget.c_str(), sDelay, sLaunched, sSkipMenu);
    if (sLaunched || sCancelled || !sEnabled || sTarget.empty()) {
        return;
    }
    // Frueher Start (experimentell): schon beim Start des Vorstart-Titels, ~1 s vor SYSLaunchMenu. Den spaeteren
    // SYSLaunchMenu-Aufruf verschluckt skipMenuNow dann. Schlaegt der Start fehl, bleibt der Weg ueber SYSLaunchMenu.
    if (sSkipMenu && !sSkipTried && (id >> 16) == WII_U_MENU_PREFIX && (id & 0xFFFF) == 0xe200) {
        sSkipTried = true;
        if (cancelHeld()) {
            logf("Frueh: abgebrochen durch Taste");
            sCancelled = true;
            return;
        }
        logf("Frueh: starte Ziel");
        if (launchTarget()) {
            sEarlySent = true;
            sLaunched  = true;
        }
        return;
    }
    // Nur das echte Wii-U-Menue (1004[0|1|2]00). Der Vorstart-Titel 1004e200 wird beim Wechsel beendet und reisst den Thread mit.
    if ((id >> 16) != WII_U_MENU_PREFIX || (id & 0xFFFF) == 0xe200) {
        return;
    }
    sLaunched = true;
    if (OSCreateThread(&sThread, launchThread, 0, nullptr, sThreadStack + sizeof(sThreadStack), sizeof(sThreadStack), 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
        OSSetThreadName(&sThread, "AutoLaunch");
        OSResumeThread(&sThread);
        logf("Thread gestartet");
    } else {
        logf("OSCreateThread fehlgeschlagen");
    }
}

// Das Wii-U-Menue ist die erste App nach dem Booten. Einmal pro Boot starten.
ON_APPLICATION_START() {
    tryStart("ON_APPLICATION_START");
}

ON_ACQUIRED_FOREGROUND() {
    tryStart("ON_ACQUIRED_FOREGROUND");
}
