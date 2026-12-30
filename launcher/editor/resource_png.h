#pragma once
#include <miniz.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace cane::mods::resource {

// Validate the same non-interlaced RGB(A)8 format as the packer. Both the
// outer ZIP and inner PNG arrive incrementally. Never allocate a full image.
class PngStream {
    enum class Part { Header, Chunk, Payload, Checksum, End };
    Part part=Part::Header;
    unsigned char buffer[33]{};
    unsigned used=0, stride=0;
    uint32_t tag=0, left=0, crc=0;
    uint64_t remaining=0;
    bool palette=false, data=false, decoded=false;
    mz_stream stream{};
    static constexpr uint32_t IDAT=0x49444154, IEND=0x49454e44, PLTE=0x504c5445;

    static uint32_t be(const unsigned char* b) {
        return (uint32_t(b[0])<<24) | (uint32_t(b[1])<<16) | (uint32_t(b[2])<<8) | uint32_t(b[3]);
    }
    bool header() {
        width=be(buffer+16);
        height=be(buffer+20);
        alpha=buffer[25]==6;
        if (std::memcmp(buffer,"\x89PNG\r\n\x1a\n",8) || be(buffer+8)!=13 ||
            std::memcmp(buffer+12,"IHDR",4) || !width || !height || width>8192 || height>8192 ||
            buffer[24]!=8 || (!alpha && buffer[25]!=2) || buffer[26] || buffer[27] || buffer[28] ||
            mz_crc32(0,buffer+12,17)!=be(buffer+29)) return false;
        stride=1+width*(alpha ? 4u : 3u);
        remaining=uint64_t(stride)*height;
        return mz_inflateInit(&stream)==MZ_OK;
    }
    bool pixels(const unsigned char* bytes, unsigned count) {
        if (decoded) return false;
        stream.next_in=bytes;
        stream.avail_in=count;
        unsigned char rows[32768];
        for (;;) {
            stream.next_out=rows;
            stream.avail_out=sizeof rows;
            const auto prior=stream.avail_in;
            const auto result=mz_inflate(&stream,MZ_NO_FLUSH);
            const auto n=sizeof rows-stream.avail_out;
            if (n>remaining) return false;
            for (size_t i=remaining%stride;i<n;i+=stride) if (rows[i]>4) return false;
            remaining-=n;
            if (result==MZ_STREAM_END) {
                decoded=true;
                return !remaining && !stream.avail_in;
            }
            // miniz can finish a back-reference from its 32 KiB dictionary
            // while asking for more input. Those bytes still count. IEND
            // below requires a real stream end, including the Adler checksum.
            if (result==MZ_BUF_ERROR && !stream.avail_in) return true;
            if (result!=MZ_OK || (!n && prior==stream.avail_in)) return false;
            if (!stream.avail_in && stream.avail_out) return true;
        }
    }
public:
    uint32_t width=0, height=0;
    bool alpha=false;
    PngStream()=default;
    PngStream(const PngStream&)=delete;
    ~PngStream() { if (stream.state) mz_inflateEnd(&stream); }
    bool complete() const { return part==Part::End; }
    bool feed(const unsigned char* bytes,size_t size) {
        while (size) {
            if (part==Part::End) return false;
            if (part==Part::Payload) {
                const auto n=unsigned(std::min<size_t>(left,size));
                if (tag==IDAT && !pixels(bytes,n)) return false;
                crc=uint32_t(mz_crc32(crc,bytes,n));
                bytes+=n;
                size-=n;
                left-=n;
                if (!left) part=Part::Checksum;
                continue;
            }
            const unsigned need=part==Part::Header?33:part==Part::Chunk?8:4;
            const auto n=unsigned(std::min<size_t>(size,need-used));
            std::memcpy(buffer+used,bytes,n);
            used+=n;
            bytes+=n;
            size-=n;
            if (used!=need) continue;
            used=0;
            if (part==Part::Header) {
                if (!header()) return false;
                part=Part::Chunk;
            } else if (part==Part::Checksum) {
                if (be(buffer)!=crc) return false;
                part=tag==IEND?Part::End:Part::Chunk;
            } else {
                left=be(buffer);
                tag=be(buffer+4);
                crc=uint32_t(mz_crc32(0,buffer+4,4));
                if (tag==IDAT) data=true;
                else if (tag==IEND) {
                    if (left || !decoded) return false;
                } else if (tag==PLTE) {
                    if (palette || data || !left || left>768 || left%3) return false;
                    palette=true;
                } else {
                    // Unknown critical chunks are not part of this format.
                    if (!(buffer[4]&32) || (data && !decoded)) return false;
                }
                part=left?Part::Payload:Part::Checksum;
            }
        }
        return true;
    }
};
} // namespace cane::mods::resource
