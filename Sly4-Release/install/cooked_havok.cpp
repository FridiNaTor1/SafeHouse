#include "cooked_havok.h"

#include "../ape-common/archive_io.h"
#include "../File Extractor/hackpack/hp_hknative_build.h"

#include <limits>

namespace cane::sly4 {
namespace {

template <class Chunks, class Visit>
void visitAnimations(Chunks& chunks, const Visit& visit) {
    for (auto& chunk : chunks) {
        if (chunk.children.size() == 2) {
            auto& header = chunk.children[0];
            auto& data = chunk.children[1];
            if (!data.external &&
                ((chunk.name() == "HKAF" && header.name() == "HKAH" && data.name() == "HKAD") ||
                 (chunk.name() == "HKSF" && header.name() == "HKSH" && data.name() == "HKSD"))) {
                visit(data);
                continue;
            }
        }
        visitAnimations(chunk.children, visit);
    }
}

std::optional<hp::Bytes> convert(std::span<const uint8_t> bytes) {
    if (bytes.empty()) return std::nullopt;
    try {
        return hp::hkn::buildNative(hp::Bytes(bytes.begin(), bytes.end()));
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void appendUInt32(hp::Bytes& out, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(uint8_t(value >> shift));
}

void installPayload(hp::Cooked& cooked, hp::CookedChunk& chunk, std::span<const uint8_t> native) {
    const auto padding = (8 + 16 - cooked.raw.size() % 16) % 16;
    if (uint64_t(cooked.raw.size()) + padding + 8 + native.size() > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Native animation data exceeds the cooked level size limit.");

    cooked.raw.insert(cooked.raw.end(), padding, 0);
    chunk.offset = uint32_t(cooked.raw.size());
    chunk.size = uint32_t(native.size() + 4);
    cooked.raw.insert(cooked.raw.end(), chunk.tag, chunk.tag + 4);
    appendUInt32(cooked.raw, chunk.size);
    cooked.raw.insert(cooked.raw.end(), native.begin(), native.end());
}

}  // namespace

bool isCookedLevel(std::string_view member) {
    const auto path = ape::NormalizeArchivePath(member);
    return path.starts_with("levels/") && path.ends_with(".san.cooked");
}

HavokStats convertCookedHavok(hp::Cooked& cooked) {
    HavokStats stats;
    visitAnimations(cooked.roots, [&](hp::CookedChunk& chunk) {
        const auto original = chunk.inlinePayload(cooked.raw);
        if (hp::hkn::isNative(original.data(), original.size())) {
            ++stats.native;
        } else if (const auto native = convert(original)) {
            installPayload(cooked, chunk, *native);
            ++stats.converted;
        } else {
            ++stats.failed;
        }
    });
    return stats;
}

}  // namespace cane::sly4
