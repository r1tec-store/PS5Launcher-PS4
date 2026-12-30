// Interface language: the console's, unless one is chosen in PS5Launcher's settings.
// tr("English", "Russian"): Russian and English are written at each call; the others come from
// translations.h by the English text, and fall back to English when a text has no translation.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <orbis/SystemService.h>
#include "translations.h"

enum UiLanguage { LANG_EN, LANG_RU, LANG_AR, LANG_FR, LANG_ES, LANG_PT, LANG_PL, LANG_COUNT };
static const char *const LANGUAGE_NAMES[LANG_COUNT] = {"English", "Русский", "العربية", "Français", "Español", "Português", "Polski"};

static int g_language = -1; // system language number, used for localized game titles
static int g_ui = LANG_EN;  // the language the interface is in
static int g_choice = -1;   // -1: follow the console, otherwise a UiLanguage

static int consoleLanguage() { // PS4 language numbers
    switch (g_language) {
    case 8: return LANG_RU;
    case 21: return LANG_AR;
    case 2: case 22: return LANG_FR;   // French, French (Canada)
    case 3: case 20: return LANG_ES;   // Spanish, Spanish (Latin America)
    case 7: case 17: return LANG_PT;   // Portuguese, Portuguese (Brazil)
    case 16: return LANG_PL;
    default: return LANG_EN;
    }
}
static void setLanguageChoice(int choice) {
    g_choice = choice >= 0 && choice < LANG_COUNT ? choice : -1;
    g_ui = g_choice >= 0 ? g_choice : consoleLanguage();
}
// choiceFile: where the chosen language is kept (a number; no file: the console's language)
static void initLanguage(const char *choiceFile) {
    int32_t lang = -1;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG, &lang) == 0) g_language = lang;
    int choice = -1;
    if (FILE *f = fopen(choiceFile, "r")) {
        if (fscanf(f, "%d", &choice) != 1) choice = -1;
        fclose(f);
    }
    setLanguageChoice(choice);
}
static const char *tr(const char *en, const char *ru) {
    if (g_ui == LANG_EN) return en;
    if (g_ui == LANG_RU) return ru;
    static std::map<std::string, const Translation *> byText; // built once
    if (byText.empty())
        for (auto &t : TRANSLATIONS) byText[t.en] = &t;
    auto found = byText.find(en);
    if (found == byText.end()) return en;
    const Translation &t = *found->second;
    const char *s = g_ui == LANG_AR ? t.ar : g_ui == LANG_FR ? t.fr : g_ui == LANG_ES ? t.es : g_ui == LANG_PT ? t.pt : t.pl;
    return s && *s ? s : en;
}
// the row in the settings: "Language: System (Français)" or "Language: Polski"
static std::string languageLabel() {
    std::string name = g_choice < 0 ? std::string(tr("System", "Системный")) + " (" + LANGUAGE_NAMES[consoleLanguage()] + ")" : LANGUAGE_NAMES[g_choice];
    return tr("Language: ", "Язык: ") + name;
}
