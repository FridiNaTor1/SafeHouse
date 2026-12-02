#pragma once

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#elif defined(__ANDROID__)
#include <sys/system_properties.h>
#elif defined(__SWITCH__)
#include <switch.h>
#endif

namespace cane {
// The system's preferred languages, most wanted first (raw locale names).
inline std::vector<std::string> systemLocales() {
    std::vector<std::string> out;
    auto env = [&](const char* name) {
        const char* v = std::getenv(name);
        return v && *v ? std::string(v) : std::string();
    };
#if defined(_WIN32)
    ULONG count = 0, size = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) && size) {
        std::wstring buffer(size, L'\0');
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, buffer.data(), &size))
            for (const wchar_t* p = buffer.c_str(); *p; p += std::wcslen(p) + 1) {
                std::string name;
                for (const wchar_t* c = p; *c; ++c) name += static_cast<char>(*c < 128 ? *c : '?');
                out.push_back(name);
            }
    }
    wchar_t name[LOCALE_NAME_MAX_LENGTH];
    if (out.empty() && GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH)) {
        std::string s;
        for (const wchar_t* c = name; *c; ++c) s += static_cast<char>(*c < 128 ? *c : '?');
        out.push_back(s);
    }
#elif defined(__SWITCH__)
    u64 code = 0;
    SetLanguage language = SetLanguage_ENUS;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_SUCCEEDED(setGetSystemLanguage(&code))) setMakeLanguage(code, &language);
        setExit();
    }
    static const char* const names[] = {"ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru",
                                        "zh-TW", "en-GB", "fr-CA", "es-419", "zh-Hans", "zh-Hant", "pt-BR"};
    if (static_cast<size_t>(language) < std::size(names)) out.push_back(names[language]);
#else
    // POSIX: LANGUAGE (a list, GNU gettext) unless the locale is C, then LC_ALL, LC_MESSAGES, LANG.
    const std::string messages = !env("LC_ALL").empty() ? env("LC_ALL") : !env("LC_MESSAGES").empty() ? env("LC_MESSAGES") : env("LANG");
    if (const std::string list = env("LANGUAGE"); !list.empty() && messages != "C" && messages != "POSIX") {
        size_t start = 0;
        while (start <= list.size()) {
            const size_t end = std::min(list.find(':', start), list.size());
            if (end > start) out.push_back(list.substr(start, end - start));
            start = end + 1;
        }
    }
    if (!messages.empty()) out.push_back(messages);
#if defined(__APPLE__)
    if (CFArrayRef preferred = CFLocaleCopyPreferredLanguages()) {
        for (CFIndex i = 0; i < CFArrayGetCount(preferred); ++i) {
            char name[64];
            auto value = static_cast<CFStringRef>(CFArrayGetValueAtIndex(preferred, i));
            if (CFStringGetCString(value, name, sizeof(name), kCFStringEncodingUTF8)) out.push_back(name);
        }
        CFRelease(preferred);
    }
#elif defined(__ANDROID__)
    for (const char* property : {"persist.sys.locale", "ro.product.locale"}) {
        char value[PROP_VALUE_MAX] = {};
        if (__system_property_get(property, value) > 0) out.push_back(value);
    }
#endif
#endif
    return out;
}
} // namespace cane
