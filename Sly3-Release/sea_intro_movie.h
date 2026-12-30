#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

namespace sea_intro {

// One worker owns the decoder and the last displayed image. This is the
// packaged 30 Hz, progressive, I/P-only MPEG-2 intro, not a media player.
class Movie final {
    static constexpr int cx = 960, cy = 540, count = 204, fps = 30;
    struct Picture { int offset, key; };
    Picture pictures[count + 1]{};
    std::vector<uint8_t> video, bgra;
    AVCodecContext* decoder = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    SwsContext* scaler = nullptr;
    int current = -1;

    void close() noexcept
    {
        sws_freeContext(scaler);
        scaler = nullptr;
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&decoder);
        current = -1;
    }

    // Index the short stream once. A seek may only start at an I picture
    // carrying its own sequence header. Keep sequence/GOP headers together
    // with the picture they describe. No entropy decoding during this scan.
    bool index(const std::vector<uint8_t>& bytes)
    {
        if (bytes.size() < 12 || bytes.size() > 1024 * 1024) return false;
        const int size = static_cast<int>(bytes.size());
        int n = 0, sequence = -1, key = -1;
        bool extended = false;
        for (int i = 0; i + 4 <= size; ++i) {
            const uint8_t* p = bytes.data() + i;
            if (p[0] || p[1] || p[2] != 1) continue;
            const int code = p[3];
            if (code == 0xb3) {
                if (i + 12 > size || sequence >= 0 ||
                    ((p[4] << 4) | (p[5] >> 4)) != cx ||
                    (((p[5] & 15) << 8) | p[6]) != cy || (p[7] & 15) != 5) return false;
                sequence = i;
                extended = false;
            } else if (code == 0xb5) {
                if (i + 5 > size) return false;
                if ((p[4] >> 4) == 1) {
                    // Progressive 4:2:0, no dimension or rate extensions.
                    if (i + 10 > size || sequence < 0 || extended ||
                        (p[5] & 15) != 10 || (p[6] & 0xe0) || (p[9] & 0x7f)) return false;
                    extended = true;
                }
            } else if (code == 0x00) {
                if (i + 8 > size || n >= count) return false;
                const int type = (p[5] >> 3) & 7;
                if (type != 1 && type != 2) return false;
                if (sequence >= 0) {
                    if (!extended || type != 1 || (n == 0 && sequence != 0)) return false;
                    key = n;
                }
                if (key < 0) return false;
                pictures[n++] = {sequence >= 0 ? sequence : i, key};
                sequence = -1;
            }
            i += 3;
        }
        pictures[count] = {size, 0};
        return n == count && sequence < 0;
    }

    bool advance(int target)
    {
        if (target <= current) return current >= 0;
        const int key = pictures[target].key;
        if (key > current + 1) {
            avcodec_flush_buffers(decoder);
            current = key - 1;
        }
        // Even a long stall or a skip never queues the entire movie.
        // Our encoder starts a new group at least every twelve pictures.
        target = std::min(target, current + 12);
        while (current < target) {
            const int offset = pictures[current + 1].offset;
            const int length = pictures[current + 2].offset - offset;
            // Each packet needs its own zero-filled AV_INPUT_BUFFER_PADDING_SIZE.
            if (length <= 0 || av_new_packet(packet, length) < 0) return false;
            std::memcpy(packet->data, video.data() + offset, length);
            const int sent = avcodec_send_packet(decoder, packet);
            av_packet_unref(packet);
            if (sent < 0 || avcodec_receive_frame(decoder, frame) < 0 ||
                frame->width != cx || frame->height != cy || frame->format != AV_PIX_FMT_YUV420P ||
                (frame->flags & AV_FRAME_FLAG_CORRUPT) || frame->decode_error_flags ||
                (frame->pict_type != AV_PICTURE_TYPE_I && frame->pict_type != AV_PICTURE_TYPE_P))
                return false;
            ++current;
        }
        uint8_t* dst[] = {bgra.data(), nullptr, nullptr, nullptr};
        const int stride[] = {cx * 4, 0, 0, 0};
        return sws_scale(scaler, frame->data, frame->linesize, 0, cy, dst, stride) == cy;
    }

public:
    Movie() = default;
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;
    ~Movie() { close(); }

    bool init(const std::vector<uint8_t>& bytes)
    {
        close();
        if (!index(bytes)) return false;
        video = bytes;
        bgra.resize(cx * cy * 4);
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
        if (!codec || !(decoder = avcodec_alloc_context3(codec))) return false;
        decoder->max_pixels = cx * ((cy + 15) & ~15);
        decoder->thread_count = 1;
        decoder->flags |= AV_CODEC_FLAG_LOW_DELAY;
        decoder->err_recognition = AV_EF_EXPLODE | AV_EF_BITSTREAM | AV_EF_BUFFER;
        packet = av_packet_alloc();
        frame = av_frame_alloc();
        scaler = sws_getContext(cx, cy, AV_PIX_FMT_YUV420P, cx, cy, AV_PIX_FMT_BGRA,
                                SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!packet || !frame || !scaler || avcodec_open2(decoder, codec, nullptr) < 0 ||
            !advance(0)) {
            close();
            return false;
        }
        return true;
    }

    bool draw(HDC dc, int width, int height, double seconds)
    {
        if (!dc || width <= 0 || height <= 0 || !std::isfinite(seconds) || current < 0) return false;
        const int target = static_cast<int>(std::clamp(seconds * fps + 1e-6, 0.0, double(count - 1)));
        if (!advance(target)) {
            close();
            return false;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = cx;
        info.bmiHeader.biHeight = -cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        const int saved = SaveDC(dc);
        if (saved) {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
        }
        const int rows = StretchDIBits(dc, 0, 0, width, height, 0, 0, cx, cy,
                                        bgra.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        if (saved) RestoreDC(dc, saved);
        return rows > 0;
    }
};

} // namespace sea_intro
#endif
