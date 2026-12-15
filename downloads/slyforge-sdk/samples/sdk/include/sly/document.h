#pragma once
// C++17 guest helpers. Only ui.h's Canvas/Input and command 22 cross the ABI.
#include "ui.h"
#include "commands.h"

namespace sly::language {
struct Translation { char locale[32], key[32], pattern[48]; };
struct Args { const char* values[4]{}; };
struct Text { char bytes[48]; };

// Keep the table and fallback alive while using this catalog.
class Catalog {
    const Translation* rows;
    unsigned count;
    const char* fallback;
    friend int resolve(const Catalog&, const char*, Text&, const Args&);
public:
    template<unsigned N>
    constexpr Catalog(const Translation (&translations)[N], const char* defaultLocale = "en")
        : rows(translations), count(N), fallback(defaultLocale) {}
};

namespace document_detail {
inline char fold(char c) {
    if (c == '_') return '-';
    return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
}

inline bool token(const char* s, bool locale) {
    if (!s || !*s) return false;
    bool separator = true;
    for (unsigned i = 0; i < 32; ++i) {
        const char c = fold(s[i]);
        if (!c) return !locale || !separator;
        if (c == '-') {
            if (locale && separator) return false;
            separator = true;
        } else {
            if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && (locale || c != '.')) return false;
            separator = false;
        }
    }
    return false;
}

// Tags are case-insensitive, keys are case-sensitive. Prefix matching stops
// at the active locale's first separator and never selects a different region.
inline bool same(const char* entry, const char* requested, bool locale, bool primary = false) {
    for (unsigned i = 0; i < 32; ++i) {
        const char a = locale ? fold(entry[i]) : entry[i];
        const char b = locale ? fold(requested[i]) : requested[i];
        if (primary && b == '-') return !a;
        if (a != b) return false;
        if (!a) return true;
    }
    return false;
}

inline int expand(const char* pattern, const Args& args, Text& out) {
    const unsigned size = slyforge::ui::detail::labelLength(pattern);
    if (!size) return SLY_E_INVALID_ARGUMENT;
    Text result{};
    unsigned length = 0;
    for (unsigned i = 0; i < size; ++i) {
        if (pattern[i] == '}') return SLY_E_INVALID_ARGUMENT;
        if (pattern[i] != '{') {
            if (length == 47) return SLY_E_LIMIT;
            result.bytes[length++] = pattern[i];
            continue;
        }
        if (i + 2 >= size || pattern[i+2] != '}' || pattern[i+1] < '0' || pattern[i+1] > '3')
            return SLY_E_INVALID_ARGUMENT;
        const char* arg = args.values[pattern[i+1] - '0'];
        const unsigned n = slyforge::ui::detail::labelLength(arg);
        if (!n) return SLY_E_INVALID_ARGUMENT;
        if (length + n > 47) return SLY_E_LIMIT;
        for (unsigned j = 0; j < n; ++j) result.bytes[length++] = arg[j];
        i += 2;
    }
    out = result;
    return SLY_OK;
}
} // namespace document_detail

// Resolve on demand. A denied or unavailable locale never silently selects
// another language. The output remains unchanged on every error.
inline int resolve(const Catalog& catalog, const char* key, Text& out, const Args& args = {}) {
    using namespace document_detail;
    if (catalog.count > 32) return SLY_E_LIMIT;
    if (!token(key, false) || !token(catalog.fallback, true)) return SLY_E_INVALID_ARGUMENT;
    Locale current{};
    if (const int rc = getCurrent(current)) return rc;
    if (!token(current.code, true)) return SLY_E_INVALID_ARGUMENT;
    const char* choices[3]{};
    for (unsigned i = 0; i < catalog.count; ++i) {
        const auto& row = catalog.rows[i];
        if (!same(row.key, key, false)) continue;
        if (!token(row.locale, true)) return SLY_E_INVALID_ARGUMENT;
        const unsigned rank = same(row.locale, current.code, true) ? 0 :
                              same(row.locale, current.code, true, true) ? 1 :
                              same(row.locale, catalog.fallback, true) ? 2 : 3;
        if (rank == 3) continue;
        if (choices[rank]) return SLY_E_CONFLICT;
        choices[rank] = row.pattern;
    }
    for (const char* chosen : choices)
        if (chosen) return expand(chosen, args, out);
    return SLY_E_INVALID_ARGUMENT;
}
} // namespace sly::language

namespace slyforge::ui {
// Counter is a guest-side convenience, translated to a normal Canvas label.
inline constexpr unsigned Counter = 5;
struct Widget {
    unsigned id;
    Item item;
    unsigned focusColor = 0; // non-zero marks an interactive label
};
struct View { unsigned generation = 0; };

class Document {
    const Widget* widgets;
    unsigned count;
    friend int show(Document, View&);
public:
    template<unsigned N> constexpr Document(const Widget (&items)[N]) : widgets(items), count(N) {}
};

namespace document_detail {
struct Binding { unsigned id, focusColor; bool counter; };
struct Model {
    Canvas canvas;
    Binding bindings[32];
    int find(unsigned id) const {
        for (unsigned i = 0; i < canvas.count; ++i)
            if (bindings[i].id == id) return int(i);
        return -1;
    }
};

// One canvas belongs to this module. Prepare a replacement in the other
// buffer so a failed submission cannot corrupt the current document.
inline Model models[2]{};
inline unsigned generation = 0;
inline bool mounted = false, focused = false;
inline Model& active() { return models[generation & 1]; }
inline Model& scratch() { return models[(generation & 1) ^ 1]; }
inline bool live(View view) { return mounted && view.generation == generation; }
inline bool digits(int value, char* out) {
    if (value < 0 || value > 999999999) return false;
    unsigned n = 1;
    for (int v = value; v >= 10; v /= 10) ++n;
    out[n] = 0;
    do { out[--n] = char('0' + value % 10); value /= 10; } while (n);
    return true;
}
} // namespace document_detail

// Mount a complete non-modal snapshot. A successful replacement retires
// every copy of the previous view. Passing a Widget array constructs Document.
inline int show(Document document, View& out) {
    using namespace document_detail;
    if (document.count > 32 || generation == ~0u) return SLY_E_LIMIT;
    if (!document.count) return SLY_E_INVALID_ARGUMENT;
    auto& next = scratch();
    next.canvas.reset();
    for (unsigned i = 0; i < document.count; ++i) {
        const auto& w = document.widgets[i];
        if (!w.id || next.find(w.id) >= 0) return SLY_E_INVALID_ARGUMENT;
        const auto& item = w.item;
        if (w.focusColor && (item.op != Label || !(w.focusColor & 255u) || item.rgba == w.focusColor))
            return SLY_E_INVALID_ARGUMENT;
        if (item.op == Counter) {
            char text[10];
            if (item.text[0] || !digits(item.value, text) ||
                !next.canvas.label(item.x, item.y, item.width, item.height, text, item.rgba))
                return SLY_E_INVALID_ARGUMENT;
        } else if (!next.canvas.add(item)) return SLY_E_INVALID_ARGUMENT;
        next.bindings[i] = {w.id, w.focusColor, item.op == Counter};
    }
    if (const int rc = submit(next.canvas)) return rc;
    out.generation = ++generation;
    mounted = true;
    focused = false;
    return SLY_OK;
}

// Stage any number of edits before present() or focus(). There are no
// asynchronous host tickets for local edits. Failed edits leave the draft intact.
inline int setText(View view, unsigned widget, const sly::language::Catalog& catalog,
                   const char* key, const sly::language::Args& args = {}) {
    using namespace document_detail;
    if (!live(view)) return SLY_E_STALE_HANDLE;
    auto& model = active();
    const int i = model.find(widget);
    if (i < 0 || model.bindings[i].counter || model.canvas.items[i].op != Label) return SLY_E_INVALID_ARGUMENT;
    sly::language::Text text;
    if (const int rc = sly::language::resolve(catalog, key, text, args)) return rc;
    for (unsigned j = 0; j < sizeof text.bytes; ++j) model.canvas.items[i].text[j] = text.bytes[j];
    return SLY_OK;
}

inline int setValue(View view, unsigned widget, int value) {
    using namespace document_detail;
    if (!live(view)) return SLY_E_STALE_HANDLE;
    auto& model = active();
    const int i = model.find(widget);
    if (i < 0) return SLY_E_INVALID_ARGUMENT;
    auto& item = model.canvas.items[i];
    if (model.bindings[i].counter) return digits(value, item.text) ? SLY_OK : SLY_E_INVALID_ARGUMENT;
    if (item.op != Bar || value < 0 || value > 100) return SLY_E_INVALID_ARGUMENT;
    item.value = value;
    return SLY_OK;
}

inline int present(View view) {
    using namespace document_detail;
    if (!live(view)) return SLY_E_STALE_HANDLE;
    const int rc = submit(active().canvas);
    if (!rc) focused = false;
    return rc;
}

// Only the host-selected owner receives available input. Renew every update.
// On Back, lost ownership, or a second Toggle, publish a passive view or hide.
inline int focus(View view, unsigned widget, Input& out) {
    using namespace document_detail;
    if (!live(view)) return SLY_E_STALE_HANDLE;
    auto& model = active();
    const int i = model.find(widget);
    if (i < 0 || !model.bindings[i].focusColor) return SLY_E_INVALID_ARGUMENT;
    Input pad{};
    if (const int rc = input(pad)) return rc;
    if (pad.available != 1 || pad.reserved || (pad.pressed & Back) || bool(pad.pressed & Toggle) == focused) {
        focused = false;
        return SLY_E_NOT_READY;
    }
    auto& label = model.canvas.items[i];
    const auto normal = label.rgba;
    label.rgba = model.bindings[i].focusColor;
    model.canvas.modal = 1;
    const int rc = submit(model.canvas);
    model.canvas.modal = 0;
    label.rgba = normal;
    if (!rc) {
        focused = true;
        out = pad;
    }
    return rc;
}

// Discard local state during SLY_WORLD_UNLOADING, when host calls are disabled.
inline void forget() { document_detail::mounted = document_detail::focused = false; }

inline int hide(View view) {
    using namespace document_detail;
    if (!live(view)) return SLY_E_STALE_HANDLE;
    auto& clear = scratch().canvas;
    clear.reset();
    if (const int rc = submit(clear)) return rc;
    forget();
    return SLY_OK;
}
} // namespace slyforge::ui
