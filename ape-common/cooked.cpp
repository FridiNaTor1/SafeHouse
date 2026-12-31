#include "cooked.h"

#include <algorithm>
#include <map>
#include <sstream>

namespace hp {

std::span<const uint8_t> CookedChunk::inlinePayload(std::span<const uint8_t> raw) const {
    if (external || size < 4) return {};
    const uint64_t start = uint64_t(offset) + 8;
    if (start > raw.size() || payloadSize() > raw.size() - start) return {};
    return raw.subspan(size_t(start), payloadSize());
}

std::span<const uint8_t> Cooked::payloadView(const CookedChunk& chunk, Bytes& storage) const {
    if (!chunk.external) return chunk.inlinePayload(raw);
    if (chunk.size < 4) return {};
    if (!fetch) throw std::runtime_error("cooked: an external leaf without a reader");
    storage = fetch(chunk);
    return std::span<const uint8_t>(storage).first(std::min(storage.size(), size_t(chunk.payloadSize())));
}

Cooked Cooked::parse(Bytes b) {
    Cooked c;
    c.raw = std::move(b);
    if (c.raw.size() < 8 || std::memcmp(c.raw.data(), "FORM", 4) != 0) throw std::runtime_error("Not a cooked level (no FORM)");
    auto top = chunks(c.raw, 0, uint32_t(c.raw.size()), 0);
    if (!top || top->size() != 1) throw std::runtime_error("Cooked level: damaged chunk tree");
    c.roots = std::move(*top);
    c.collectResources();
    return c;
}

void Cooked::collectResources() {
    resources.clear();
    if (roots.empty()) return;
    for (const auto& prof : roots[0].children) {
        if (prof.name() != "PROF") continue;
        std::string profile;
        for (const auto& it : prof.children) {
            if (it.name() == "PRFN") {
                const auto name = it.inlinePayload(raw);
                profile = std::string(reinterpret_cast<const char*>(name.data()), strnlen(reinterpret_cast<const char*>(name.data()), name.size()));
                continue;
            }
            // resource groups XXXF = XXXH + XXXD
            if (it.tag[3] == 'F' && it.children.size() == 2 && it.children[0].tag[3] == 'H' && it.children[1].tag[3] == 'D' &&
                std::memcmp(it.tag, it.children[0].tag, 3) == 0 && !it.children[1].external) {
                CookedResource r;
                r.profile = profile, r.group = std::string(it.name());
                r.path = headerPath(raw, it.children[0]);
                const auto data = it.children[1].inlinePayload(raw);
                r.data.assign(data.begin(), data.end());
                resources.push_back(std::move(r));
            }
        }
    }
}

std::string cookedTree(const Cooked& c) {
    std::ostringstream o;
    std::function<void(const CookedChunk&, int)> walk = [&](const CookedChunk& ch, int depth) {
        o << std::string(size_t(depth) * 2, ' ') << ch.name() << " @" << std::hex << ch.offset << std::dec << " " << ch.payloadSize();
        if (ch.name() == "PRFN" || (ch.tag[3] == 'H' && !ch.container)) {
            const std::string n = Cooked::headerPath(c.raw, ch);
            if (!n.empty()) o << "  \"" << n << "\"";
        }
        o << "\n";
        // runs of same-tag siblings are summarised after the first two
        std::map<std::string, int> seen;
        for (const auto& k : ch.children) {
            if (++seen[std::string(k.name())] <= 2 || depth < 1) walk(k, depth + 1);
        }
        for (auto& [t, n] : seen)
            if (n > 2 && depth >= 1) o << std::string(size_t(depth + 1) * 2, ' ') << "... " << n << " x " << t << "\n";
    };
    for (const auto& r : c.roots) walk(r, 0);
    o << c.resources.size() << " resources\n";
    for (const auto& r : c.resources) o << "  " << r.profile << " " << r.group << " " << r.data.size() << " " << r.path << "\n";
    return o.str();
}

}  // namespace hp
