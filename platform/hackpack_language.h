#pragma once

namespace cane::settings {

struct HackpackLanguage {
    int index;
    const char* strings;
    const char* code;
    const char* region;
    const char* label;
};

inline constexpr HackpackLanguage kHackpackLanguages[] = {
    {0, "English", "en", nullptr, "English (US)"},
    {16, "EnglishUk", "en", "GB", "English (UK)"},
    {1, "French", "fr", nullptr, "Français"},
    {2, "Italian", "it", nullptr, "Italiano"},
    {3, "German", "de", nullptr, "Deutsch"},
    {4, "SpanishLtm", "es", nullptr, "Español (Latinoamérica)"},
    {4, "Spanish", "es", "ES", "Español (España)"},
    {5, "Dutch", "nl", nullptr, "Nederlands"},
    {6, "Portuguese", "pt", nullptr, "Português"},
    {17, "PortugueseBr", "pt", "BR", "Português (Brasil)"},
    {7, "Finnish", "fi", nullptr, "Suomi"},
    {8, "Swedish", "sv", nullptr, "Svenska"},
    {9, "Danish", "da", nullptr, "Dansk"},
    {10, "Norwegian", "no", nullptr, "Norsk"},
    {11, "Polish", "pl", nullptr, "Polski"},
    {12, "Russian", "ru", nullptr, "Русский"},
};

}  // namespace cane::settings
