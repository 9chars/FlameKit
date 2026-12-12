// radio_stream.hpp: the Music Orb's internet radio, the parts that need no Windows (0.15.674; tested by
// tests\radio_stream_test.cpp).
//
// (owner 2026-12-12 11:52 "instead of downloading music files into the mod, is there anyway to just stream it?", 11:56
// "I would try #2 first": the Classical, Techno and Dance stations are live internet radio stations.) fk_audio.cpp
// fetches a station's stream (HTTPS, WinHTTP) and plays it; this file has what lies between:
//   stream_url_ok    the only addresses taken: https://, plain characters, not too long
//   IcyReader        a station sends its song titles inside the audio (asked with "Icy-MetaData: 1"): every
//                    <icy-metaint> bytes of audio, one length byte n, then n*16 bytes of text such as
//                    StreamTitle='Artist - Song';. The reader splits the bytes as they come (in any pieces) into the
//                    audio and the titles
//   title_text       a title as shown in the menu: UTF-8 kept, anything else read as Latin-1, no control characters
//   Mp3Stream        the audio bytes to 16-bit samples (minimp3, public domain: minimp3.h beside this file), a frame
//                    at a time, from bytes given in any pieces
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "minimp3.h"

namespace radio_stream {

inline bool stream_url_ok(const std::string& u) {
    if (u.size() < 12 || u.size() > 300 || u.compare(0, 8, "https://") != 0) return false;
    for (char c : u) {
        const unsigned char b = static_cast<unsigned char>(c);
        if (b <= 32 || b >= 127 || c == '"' || c == '\\' || c == '<' || c == '>' || c == '`' || c == '{' || c == '}' || c == '|' || c == '^')
            return false;
    }
    return true;
}

// The title as the menu shows it: valid UTF-8 as it is, other bytes as Latin-1; control characters out, at most 120
// bytes (cut between characters), spaces trimmed.
inline std::string title_text(const std::string& raw) {
    std::string out;
    size_t i = 0;
    while (i < raw.size() && out.size() < 120) {
        const unsigned char b = static_cast<unsigned char>(raw[i]);
        int len = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 0;
        bool utf8 = len > 1 && i + len <= raw.size();
        for (int k = 1; utf8 && k < len; ++k) utf8 = (static_cast<unsigned char>(raw[i + k]) & 0xC0) == 0x80;
        if (utf8 && len == 2 && b < 0xC2) utf8 = false;  // (overlong)
        if (len == 1) {
            if (b >= 32 && b != 127) out += static_cast<char>(b);
            else if (b == '\t') out += ' ';
            ++i;
        } else if (utf8) {
            if (out.size() + len > 120) break;
            out.append(raw, i, len);
            i += len;
        } else {  // Latin-1
            if (b >= 0xA0) {
                if (out.size() + 2 > 120) break;
                out += static_cast<char>(0xC0 | (b >> 6));
                out += static_cast<char>(0x80 | (b & 0x3F));
            }
            ++i;
        }
    }
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    return out.substr(a, out.find_last_not_of(' ') - a + 1);
}

// The StreamTitle of one metadata block (its text), or false when it has none.
inline bool stream_title(const std::string& meta, std::string& title) {
    const size_t at = meta.find("StreamTitle='");
    if (at == std::string::npos) return false;
    const size_t from = at + 13;
    size_t to = meta.find("';", from);
    if (to == std::string::npos) to = meta.rfind('\'');
    if (to == std::string::npos || to < from) return false;
    title = title_text(meta.substr(from, to - from));
    return true;
}

struct IcyReader {
    size_t metaint = 0;  // 0: the station sends no titles (all bytes are audio)
    size_t audio_left = 0;
    size_t meta_left = 0;
    bool in_meta = false, in_length = false;
    std::string meta;

    explicit IcyReader(size_t every = 0) : metaint(every), audio_left(every) {}

    // Splits `n` bytes into the audio (appended to `audio`) and the titles: true when a block with a StreamTitle ended
    // in these bytes (`title` then holds the last one).
    bool feed(const uint8_t* p, size_t n, std::vector<uint8_t>& audio, std::string& title) {
        if (!metaint) {
            audio.insert(audio.end(), p, p + n);
            return false;
        }
        bool got = false;
        while (n) {
            if (in_length) {
                meta_left = static_cast<size_t>(*p) * 16;
                ++p, --n;
                in_length = false;
                if (meta_left) in_meta = true, meta.clear();
                else audio_left = metaint;
            } else if (in_meta) {
                const size_t k = n < meta_left ? n : meta_left;
                meta.append(reinterpret_cast<const char*>(p), k);
                p += k, n -= k, meta_left -= k;
                if (!meta_left) {
                    in_meta = false;
                    audio_left = metaint;
                    const size_t z = meta.find('\0');
                    if (z != std::string::npos) meta.resize(z);
                    std::string t;
                    if (stream_title(meta, t)) title = t, got = true;
                }
            } else {
                const size_t k = n < audio_left ? n : audio_left;
                audio.insert(audio.end(), p, p + k);
                p += k, n -= k, audio_left -= k;
                if (!audio_left) in_length = true;
            }
        }
        return got;
    }
};

// MP3 bytes in, frames of samples out. minimp3 wants a few frames of bytes ahead to find the next frame safely, so a
// frame is decoded only with kAhead bytes waiting (or when `last` says no more will come).
struct Mp3Stream {
    static constexpr size_t kAhead = 4096;
    mp3dec_t dec{};
    std::vector<uint8_t> in;
    size_t pos = 0;
    size_t skipped = 0;  // bytes that were not audio (tags, a broken frame)

    Mp3Stream() { mp3dec_init(&dec); }
    void push(const uint8_t* p, size_t n) {
        if (pos > 65536) in.erase(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(pos)), pos = 0;
        in.insert(in.end(), p, p + n);
    }
    size_t waiting() const { return in.size() - pos; }
    // The next frame into `pcm` (room for MINIMP3_MAX_SAMPLES_PER_FRAME): its sample count per channel (0: none yet),
    // with `channels` and `rate` set.
    int next(int16_t* pcm, int& channels, int& rate, bool last = false) {
        while (waiting() >= (last ? 1 : kAhead)) {
            mp3dec_frame_info_t info{};
            const int got = mp3dec_decode_frame(&dec, in.data() + pos, static_cast<int>(waiting()), pcm, &info);
            if (info.frame_bytes <= 0) {  // no frame in all that waits: keep the tail (a frame may start in it)
                if (last || waiting() > 16384) skipped += waiting() - (last ? 0 : 1024), pos = in.size() - (last ? 0 : 1024);
                return 0;
            }
            pos += static_cast<size_t>(info.frame_bytes);
            if (got > 0) {
                channels = info.channels;
                rate = info.hz;
                return got;
            }
            skipped += static_cast<size_t>(info.frame_bytes);
        }
        return 0;
    }
};

}  // namespace radio_stream
