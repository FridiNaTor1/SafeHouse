#pragma once
// ShadowNet's HTTPS transport (shadownet/README.md): one blocking request with a method, headers and a body, the
// status and body back (error bodies too: the API's errors are JSON). Call it off the game / UI thread.
//   Linux / macOS: the system's libcurl, loaded at run time (as launcher/update.h does), so nothing is bundled.
//   Windows: WinHTTP.   Android (incl. the Meta Quest): Java's HttpURLConnection (NativeBridge.httpRequest; no PATCH).
//   iOS, Nintendo Switch: not available yet (transportAvailable() false; the UI says ShadowNet is unavailable).
// Redirects are never followed; only https:// is used (http:// only for a local test server on 127.0.0.1).
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#elif defined(__ANDROID__)
#include "android_app.h"
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#include <dlfcn.h>
#define SHADOWNET_HTTP_CURL 1
#endif
#elif defined(__SWITCH__) || defined(CANE_SWITCH)
// (no transport)
#else
#include <dlfcn.h>
#define SHADOWNET_HTTP_CURL 1
#endif

namespace shadownet::http {

struct Request {
    std::string method = "GET";
    std::string url;
    std::vector<std::string> headers;   // "Name: value"
    std::string body;
    bool hasBody = false;
    int timeoutMs = 15000;
    size_t maxBody = 8u << 20;
};
struct Response {
    int status = 0;            // the HTTP status; 0: no answer (error says why)
    std::string body;
    std::map<std::string, std::string> headers;   // lowercase names (the ones the API uses)
    std::string error;         // a short English reason for status 0 ("no connection", ...)
    enum class Failure { None, NotFound, NoConnection, Timeout, TooLarge, Unsupported, Other } failure = Failure::None;
};

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return s;
}
inline void parseHeaderLine(std::string line, std::map<std::string, std::string>& out) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    const size_t colon = line.find(':');
    if (colon == std::string::npos || colon == 0) return;
    std::string value = line.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
    out[lower(line.substr(0, colon))] = value;
}
inline Response failed(Response::Failure f, const char* why) {
    Response r;
    r.failure = f;
    r.error = why;
    return r;
}

#if defined(SHADOWNET_HTTP_CURL)
struct Curl {
    void* (*easyInit)() = nullptr;
    int (*easySetopt)(void*, int, ...) = nullptr;
    int (*easyPerform)(void*) = nullptr;
    void (*easyCleanup)(void*) = nullptr;
    int (*easyGetinfo)(void*, int, ...) = nullptr;
    void* (*slistAppend)(void*, const char*) = nullptr;
    void (*slistFreeAll)(void*) = nullptr;
    bool ok = false;
    static Curl& get() {
        static Curl curl = load();
        return curl;
    }
    static Curl load() {
        Curl c;
#ifdef __APPLE__
        const char* names[] = {"/usr/lib/libcurl.4.dylib", "libcurl.4.dylib", "libcurl.dylib"};
#else
        const char* names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
#endif
        void* lib = nullptr;
        for (const char* name : names)
            if ((lib = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
        if (!lib) return c;
        auto sym = [&](auto& target, const char* name) { target = reinterpret_cast<std::remove_reference_t<decltype(target)>>(dlsym(lib, name)); };
        sym(c.easyInit, "curl_easy_init");
        sym(c.easySetopt, "curl_easy_setopt");
        sym(c.easyPerform, "curl_easy_perform");
        sym(c.easyCleanup, "curl_easy_cleanup");
        sym(c.easyGetinfo, "curl_easy_getinfo");
        sym(c.slistAppend, "curl_slist_append");
        sym(c.slistFreeAll, "curl_slist_free_all");
        int (*globalInit)(long) = nullptr;
        sym(globalInit, "curl_global_init");
        c.ok = c.easyInit && c.easySetopt && c.easyPerform && c.easyCleanup && c.easyGetinfo && c.slistAppend && c.slistFreeAll &&
               globalInit && globalInit(3) == 0;
        return c;
    }
};
struct CurlSink {
    Response* r;
    size_t maxBody;
    bool tooLarge = false;
    static size_t write(char* data, size_t size, size_t count, void* user) {
        auto* s = static_cast<CurlSink*>(user);
        const size_t n = size * count;
        if (s->r->body.size() + n > s->maxBody) {
            s->tooLarge = true;
            return 0;
        }
        s->r->body.append(data, n);
        return n;
    }
    static size_t header(char* data, size_t size, size_t count, void* user) {
        auto* s = static_cast<CurlSink*>(user);
        const size_t n = size * count;
        parseHeaderLine(std::string(data, n), s->r->headers);
        return n;
    }
};
inline bool transportAvailable() { return Curl::get().ok; }
inline Response send(const Request& q) {
    Curl& c = Curl::get();
    if (!c.ok) return failed(Response::Failure::Unsupported, "libcurl was not found on this system");
    Response r;
    CurlSink sink{&r, q.maxBody};
    std::unique_ptr<void, void (*)(void*)> handle(c.easyInit(), c.easyCleanup);
    if (!handle) return failed(Response::Failure::Other, "cannot start the request");
    void* h = handle.get();
    void* list = nullptr;
    for (const auto& line : q.headers) list = c.slistAppend(list, line.c_str());
    // (no "Expect: 100-continue" round trip for uploads)
    list = c.slistAppend(list, "Expect:");
    std::unique_ptr<void, void (*)(void*)> headerList(list, c.slistFreeAll);
    const bool local = q.url.rfind("http://127.0.0.1", 0) == 0;
    c.easySetopt(h, 10002 /*URL*/, q.url.c_str());
    c.easySetopt(h, 181 /*PROTOCOLS*/, local ? (1L | 2L) : 2L);   // https (http only for a local test server)
    c.easySetopt(h, 52 /*FOLLOWLOCATION*/, 0L);
    c.easySetopt(h, 78 /*CONNECTTIMEOUT*/, 10L);
    c.easySetopt(h, 155 /*TIMEOUT_MS*/, static_cast<long>(q.timeoutMs));
    c.easySetopt(h, 99 /*NOSIGNAL*/, 1L);
    c.easySetopt(h, 10023 /*HTTPHEADER*/, list);
    c.easySetopt(h, 20011 /*WRITEFUNCTION*/, &CurlSink::write);
    c.easySetopt(h, 10001 /*WRITEDATA*/, &sink);
    c.easySetopt(h, 20079 /*HEADERFUNCTION*/, &CurlSink::header);
    c.easySetopt(h, 10029 /*HEADERDATA*/, &sink);
    c.easySetopt(h, 10102 /*ACCEPT_ENCODING*/, "");
    if (q.method == "GET") {
        c.easySetopt(h, 80 /*HTTPGET*/, 1L);
    } else {
        c.easySetopt(h, 10036 /*CUSTOMREQUEST*/, q.method.c_str());
        if (q.hasBody || q.method == "POST" || q.method == "PUT" || q.method == "PATCH") {
            c.easySetopt(h, 47 /*POST*/, 1L);
            c.easySetopt(h, 30120 /*POSTFIELDSIZE_LARGE*/, static_cast<int64_t>(q.body.size()));
            c.easySetopt(h, 10015 /*POSTFIELDS*/, q.body.data());
        }
    }
    const int code = c.easyPerform(h);
    if (sink.tooLarge) return failed(Response::Failure::TooLarge, "the answer is too large");
    if (code != 0) {
        const char* why = code == 6 ? "the server name was not found" : code == 7 ? "no connection" : code == 28 ? "the connection timed out"
                        : code == 35 || code == 60 ? "the secure connection failed" : "the connection failed";
        return failed(code == 6 ? Response::Failure::NotFound : code == 7 ? Response::Failure::NoConnection
                      : code == 28 ? Response::Failure::Timeout : Response::Failure::Other, why);
    }
    long status = 0;
    c.easyGetinfo(h, 0x200002 /*RESPONSE_CODE*/, &status);
    r.status = static_cast<int>(status);
    return r;
}

#elif defined(_WIN32)
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
inline std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
inline std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
struct WinHandle {
    HINTERNET h = nullptr;
    explicit WinHandle(HINTERNET handle) : h(handle) {}
    WinHandle(const WinHandle&) = delete;
    WinHandle& operator=(const WinHandle&) = delete;
    ~WinHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};
inline bool transportAvailable() { return true; }
inline Response winFailure() {
    const DWORD e = GetLastError();
    if (e == ERROR_WINHTTP_NAME_NOT_RESOLVED) return failed(Response::Failure::NotFound, "the server name was not found");
    if (e == ERROR_WINHTTP_TIMEOUT) return failed(Response::Failure::Timeout, "the connection timed out");
    if (e == ERROR_WINHTTP_CANNOT_CONNECT || e == ERROR_WINHTTP_CONNECTION_ERROR) return failed(Response::Failure::NoConnection, "no connection");
    if (e == ERROR_WINHTTP_SECURE_FAILURE) return failed(Response::Failure::Other, "the secure connection failed");
    return failed(Response::Failure::Other, "the connection failed");
}
inline Response send(const Request& q) {
    const std::wstring url = wide(q.url);
    URL_COMPONENTS c{};
    c.dwStructSize = sizeof(c);
    wchar_t host[256] = {}, path[4096] = {};
    c.lpszHostName = host;
    c.dwHostNameLength = 255;
    c.lpszUrlPath = path;
    c.dwUrlPathLength = 4095;
    c.dwSchemeLength = c.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &c)) return failed(Response::Failure::Other, "bad address");
    std::wstring object(c.lpszUrlPath, c.dwUrlPathLength);
    if (c.lpszExtraInfo && c.dwExtraInfoLength) object.append(c.lpszExtraInfo, c.dwExtraInfoLength);
    const bool secure = c.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && q.url.rfind("http://127.0.0.1", 0) != 0) return failed(Response::Failure::Other, "only HTTPS is allowed");
    WinHandle session(WinHttpOpen(L"SafeHouse-ShadowNet", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) session.h = WinHttpOpen(L"SafeHouse-ShadowNet", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) return winFailure();
    WinHttpSetTimeouts(session.h, 10000, 10000, q.timeoutMs, q.timeoutMs);
    WinHandle connection(WinHttpConnect(session.h, host, c.nPort, 0));
    if (!connection.h) return winFailure();
    const std::wstring method = wide(q.method);
    WinHandle request(WinHttpOpenRequest(connection.h, method.c_str(), object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         secure ? WINHTTP_FLAG_SECURE : 0));
    if (!request.h) return winFailure();
    DWORD noRedirect = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirect, sizeof(noRedirect));
    std::wstring headers;
    for (const auto& line : q.headers) headers += wide(line) + L"\r\n";
    void* data = q.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(q.body.data());
    const DWORD size = static_cast<DWORD>(q.body.size());
    if (!WinHttpSendRequest(request.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : static_cast<DWORD>(-1L),
                            data, size, size, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return winFailure();
    Response r;
    DWORD status = 0, statusSize = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                        WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);
    DWORD rawSize = 0;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &rawSize, WINHTTP_NO_HEADER_INDEX);
    if (rawSize) {
        std::wstring raw(rawSize / sizeof(wchar_t) + 1, L'\0');
        if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &rawSize, WINHTTP_NO_HEADER_INDEX)) {
            const std::string text = narrow(raw.substr(0, rawSize / sizeof(wchar_t)));
            size_t start = 0;
            while (start < text.size()) {
                size_t end = text.find("\r\n", start);
                if (end == std::string::npos) end = text.size();
                parseHeaderLine(text.substr(start, end - start), r.headers);
                start = end + 2;
            }
        }
    }
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) return winFailure();
        if (!available) break;
        if (r.body.size() + available > q.maxBody) return failed(Response::Failure::TooLarge, "the answer is too large");
        const size_t at = r.body.size();
        r.body.resize(at + available);
        DWORD got = 0;
        if (!WinHttpReadData(request.h, r.body.data() + at, available, &got)) return winFailure();
        r.body.resize(at + got);
        if (!got) break;
    }
    return r;
}

#elif defined(__ANDROID__)
inline bool transportAvailable() { return true; }
inline Response send(const Request& q) {
    static const std::vector<std::string> wanted = {"X-ShadowNet-Revision", "X-ShadowNet-SHA256", "Retry-After", "Content-Type"};
    std::vector<std::string> values;
    int status = -5;
    Response r;
    try {
        r.body = cane::android::httpRequest(q.method, q.url, q.headers, q.hasBody || !q.body.empty() ? &q.body : nullptr, q.timeoutMs, q.maxBody,
                                            status, wanted, &values);
    } catch (...) {
        return failed(Response::Failure::Other, "the connection failed");
    }
    if (status <= 0) {
        return status == -1 ? failed(Response::Failure::NotFound, "the server name was not found")
             : status == -2 ? failed(Response::Failure::NoConnection, "no connection")
             : status == -3 ? failed(Response::Failure::Timeout, "the connection timed out")
             : status == -4 ? failed(Response::Failure::TooLarge, "the answer is too large")
             : status == -7 ? failed(Response::Failure::Unsupported, "not supported on Android")
                            : failed(Response::Failure::Other, "the connection failed");
    }
    r.status = status;
    for (size_t i = 0; i < wanted.size() && i < values.size(); ++i)
        if (!values[i].empty()) r.headers[lower(wanted[i])] = values[i];
    return r;
}

#else
inline bool transportAvailable() { return false; }
inline Response send(const Request&) { return failed(Response::Failure::Unsupported, "not available on this platform yet"); }
#endif

} // namespace shadownet::http
