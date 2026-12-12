// fk_audio.cpp: FlameKit's music player in the player's game (the Juke Box, 0.15.659; the Music Orb since 0.15.671).
//
// (owner 2026-12-11 13:00 "I'd like to try an add a unique item into the game called a "Juke Box". You would be able to
// pick from different kinds of music ... How near you are to it determines how loud it is, but it could have a volume
// setting to.") The Lua part (features/jukebox.lua) knows where every Music Orb is, what it plays and how far away the
// player is; this file only plays what it is told. One thing at a time: the orb heard loudest. That is a song from the
// mod's own music folder, or (0.15.674, owner 2026-12-12 11:56 "I would try #2 first") a live internet radio station.
//
// THE CONTROL FILE emf\mods\flamekit\jukebox_play.dat (one writer: the Lua part; read here every 100 ms):
//   beat <n>                         n grows every second while the player is in a world; when it has not changed for
//                                    3 s (the world was left, FlameKit's Lua stopped) the music fades out
//                                    (0.15.679) the first beat read only starts the count: a file left by
//                                    the last game plays nothing until the beat moves
//   play <id> <file> <seconds>       the song to play: a new id starts <file> (under emf\mods\flamekit\music\, letters,
//                                    digits, _ - . and / only) at <seconds> into it; the same id goes on as it is
//   radio <id> <address>             the radio station to play: a new id tunes in to <address> (https:// only,
//                                    radio_stream.hpp stream_url_ok); the same id goes on as it is
//   vol <0..1>                       how loud (the orb's volume and the distance), faded to over about 0.3 s
//   stop                             nothing to play (no "play" or "radio" line)
//   end                              (a file without it is half written: read again next time)
//
// THE RADIO'S FILE emf\mods\flamekit\jukebox_now.dat (one writer: this file; the Lua part's menu reads it):
//   radio <id>                       the station being played (none: no "radio" line, the file says only "end")
//   state <tuning|live|lost>         tuning in (the first seconds), playing, or the stream lost (tried again)
//   title <text>                     the song now on the air as the station names it (UTF-8; empty: not said)
//   end
//
// Songs: stb_vorbis (public domain, stb_vorbis.c beside this file), a quarter second at a time. Radio: a thread of its
// own per station reads the stream over HTTPS (WinHTTP, asking for the titles with "Icy-MetaData: 1"); radio_stream.hpp
// splits the titles from the audio and decodes the MP3 (minimp3, public domain). Playing: XAudio2 (xaudio2_9.dll,
// Windows 10 and later; Proton has it too), loaded when first needed: without it, a line in the log and no music.
// Everything else runs on this file's own thread: the game's threads never wait for it.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <winhttp.h>
#include <xaudio2.h>
#include <share.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fk_log.hpp"

#pragma comment(lib, "ole32.lib")  // (CoInitializeEx: XAudio2 runs on this file's own thread)

#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_STDIO_WARNINGS
#pragma warning(push)
#pragma warning(disable : 4244 4245 4456 4457 4701 4996)
#include "stb_vorbis.c"
#pragma warning(pop)
#undef L  // (stb_vorbis.c's channel names: L"..." below is a wide string)
#undef C
#undef R

#define MINIMP3_IMPLEMENTATION
#pragma warning(push)
#pragma warning(disable : 4244 4245 4456 4457 4701 4996)
#include "radio_stream.hpp"
#pragma warning(pop)

namespace fk_audio {
namespace {

std::atomic<bool> g_run{false};
std::thread g_thread;

struct Command {
    bool ok = false;     // the file was whole
    uint64_t beat = 0;
    uint64_t id = 0;     // 0: stop
    bool radio = false;  // `file` is a station's address
    std::string file;
    double at = 0;
    float vol = 0;
};

// The file name is the Lua part's: only a plain relative path under music\ is taken.
bool safe_name(const std::string& f) {
    if (f.empty() || f.size() > 120 || f.find("..") != std::string::npos || f[0] == '/') return false;
    for (char c : f)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '/')) return false;
    return f.size() > 4 && f.compare(f.size() - 4, 4, ".ogg") == 0;
}

Command read_command(const std::wstring& path) {
    Command c;
    FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
    if (!f) return c;
    char buf[2048] = {};
    const size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    char* save = nullptr;
    for (char* line = strtok_s(buf, "\r\n", &save); line; line = strtok_s(nullptr, "\r\n", &save)) {
        char word[16] = {}, name[400] = {};
        unsigned long long n = 0;
        double d = 0;
        if (std::strcmp(line, "end") == 0) c.ok = true;
        else if (std::strcmp(line, "stop") == 0) c.id = 0;
        else if (sscanf_s(line, "beat %llu", &n) == 1) c.beat = n;
        else if (sscanf_s(line, "vol %lf", &d) == 1) c.vol = static_cast<float>(d < 0 ? 0 : d > 1 ? 1 : d);
        else if (sscanf_s(line, "%15s %llu %399s %lf", word, static_cast<unsigned>(sizeof word), &n, name, static_cast<unsigned>(sizeof name), &d) == 4 &&
                 std::strcmp(word, "play") == 0) {
            c.id = n;
            c.radio = false;
            c.file = name;
            c.at = d < 0 ? 0 : d;
        } else if (sscanf_s(line, "%15s %llu %399s", word, static_cast<unsigned>(sizeof word), &n, name, static_cast<unsigned>(sizeof name)) == 3 &&
                   std::strcmp(word, "radio") == 0) {
            c.id = n;
            c.radio = true;
            c.file = name;
            c.at = 0;
        }
    }
    (void)got;
    return c;
}

// The voice a song or a station plays through, and the buffers it still reads (a ring of kRing, kQueued of them queued:
// a buffer is never written while the voice reads it).
struct Voice {
    IXAudio2SourceVoice* voice = nullptr;
    int channels = 0, rate = 0;
    static constexpr int kRing = 6, kQueued = 4;
    std::vector<short> ring[kRing];
    int next = 0;
    float vol = 0;  // the voice's volume now (faded towards the asked one)

    bool open(IXAudio2* xa, int ch, int hz, const std::string& name) {
        close();
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = static_cast<WORD>(ch);
        wf.nSamplesPerSec = static_cast<DWORD>(hz);
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = static_cast<WORD>(ch * 2);
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
        const HRESULT hr = xa->CreateSourceVoice(&voice, &wf);
        if (FAILED(hr)) {
            FK_LOG(fklog::kWarn, "juke box: no voice for %s (0x%08lx): not played", name.c_str(), static_cast<unsigned long>(hr));
            voice = nullptr;
            return false;
        }
        channels = ch;
        rate = hz;
        vol = 0;
        voice->SetVolume(0);
        return true;
    }
    void start() {
        if (voice) voice->Start(0);
    }
    void close() {
        if (voice) {
            voice->Stop(0);
            voice->FlushSourceBuffers();
            voice->DestroyVoice();
            voice = nullptr;
        }
        next = 0;
        vol = 0;
    }
    UINT32 queued() {
        if (!voice) return 0;
        XAUDIO2_VOICE_STATE st{};
        voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return st.BuffersQueued;
    }
    // The ring's next buffer, `frames` frames long, to fill and then submit().
    std::vector<short>& buffer(int frames) {
        std::vector<short>& b = ring[next];
        b.resize(static_cast<size_t>(frames * channels));
        return b;
    }
    bool submit(int frames) {
        XAUDIO2_BUFFER xb{};
        xb.AudioBytes = static_cast<UINT32>(frames * channels * 2);
        xb.pAudioData = reinterpret_cast<const BYTE*>(ring[next].data());
        if (FAILED(voice->SubmitSourceBuffer(&xb))) return false;
        next = (next + 1) % kRing;
        return true;
    }
    // Fades towards `want` (about 0.3 s from silent to full at 20 steps a second).
    void fade(float want) {
        if (!voice) return;
        const float step = 0.17f;
        if (std::fabs(want - vol) <= step) vol = want;
        else vol += want > vol ? step : -step;
        voice->SetVolume(vol * vol);  // (the ear hears the square more evenly)
    }
};

// One song from the music folder.
struct Song {
    stb_vorbis* vorbis = nullptr;
    Voice v;
    bool decoded_all = false;

    void close() {
        v.close();
        if (vorbis) {
            stb_vorbis_close(vorbis);
            vorbis = nullptr;
        }
        decoded_all = false;
    }
    // Opens `path` and places it at `at` seconds; false (and a log line) when it cannot be played.
    bool open(IXAudio2* xa, const std::wstring& path, const std::string& name, double at) {
        close();
        FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
        if (!f) {
            FK_LOG(fklog::kWarn, "juke box: %s is not there: nothing played", name.c_str());
            return false;
        }
        int err = 0;
        vorbis = stb_vorbis_open_file(f, 1, &err, nullptr);  // (closes the file itself)
        if (!vorbis) {
            FK_LOG(fklog::kWarn, "juke box: %s cannot be read (stb_vorbis error %d): nothing played", name.c_str(), err);
            return false;
        }
        const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
        const int channels = info.channels, rate = static_cast<int>(info.sample_rate);
        if (channels < 1 || channels > 2 || rate < 8000 || rate > 96000) {
            FK_LOG(fklog::kWarn, "juke box: %s has %d channels at %d Hz: not played", name.c_str(), channels, rate);
            close();
            return false;
        }
        const unsigned sample = static_cast<unsigned>(at * rate);
        if (sample > 0 && !stb_vorbis_seek(vorbis, sample)) {
            FK_LOG(fklog::kInfo, "juke box: %s is shorter than %.1f s: not played", name.c_str(), at);
            close();
            return false;
        }
        if (!v.open(xa, channels, rate, name)) {
            close();
            return false;
        }
        feed();
        v.start();
        FK_LOG(fklog::kInfo, "juke box: playing %s from %.1f s (%d channels, %d Hz)", name.c_str(), at, channels, rate);
        return true;
    }
    // Keeps kQueued quarter seconds ahead of the voice.
    void feed() {
        if (!v.voice || !vorbis) return;
        for (UINT32 q = v.queued(); q < Voice::kQueued && !decoded_all; ++q) {
            const int frames = v.rate / 4;
            std::vector<short>& b = v.buffer(frames);
            const int got = stb_vorbis_get_samples_short_interleaved(vorbis, v.channels, b.data(), frames * v.channels);
            if (got <= 0) {
                decoded_all = true;
                v.voice->Discontinuity();
                break;
            }
            if (!v.submit(got)) break;
        }
    }
    bool finished() { return !v.voice || (decoded_all && v.queued() == 0); }
};

// ---- the radio ----

// What a station's thread hands over: the audio bytes, the title, how it goes. The thread alone uses its HTTP handles:
// told to quit, it ends after its next read (a live stream sends something every fraction of a second; a dead one is
// given up after WinHTTP's 15 s), and the player does not wait for that (Radio::retired).
struct Net {
    std::mutex m;
    std::vector<uint8_t> bytes;  // audio not yet taken
    std::string title;
    bool title_new = false;
    int state = 0;               // 0 tuning in, 1 live, 2 lost (tried again)
    std::atomic<bool> quit{false}, done{false};
};

// Splits an https:// address for WinHTTP: host, port and the path with its query.
bool split_url(const std::string& url, std::wstring& host, INTERNET_PORT& port, std::wstring& path) {
    const std::wstring w(url.begin(), url.end());
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t h[256] = {}, p[1024] = {}, x[1024] = {};
    uc.lpszHostName = h, uc.dwHostNameLength = 255;
    uc.lpszUrlPath = p, uc.dwUrlPathLength = 1023;
    uc.lpszExtraInfo = x, uc.dwExtraInfoLength = 1023;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS || !h[0]) return false;
    host = h;
    port = uc.nPort;
    path = std::wstring(p[0] ? p : L"/") + x;
    return true;
}

// A header of the answer (as text), empty when it has none.
std::string header(HINTERNET request, const wchar_t* name) {
    wchar_t buf[256] = {};
    DWORD len = sizeof buf - sizeof(wchar_t);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, buf, &len, WINHTTP_NO_HEADER_INDEX)) return {};
    std::string out;
    for (const wchar_t* c = buf; *c; ++c) out += *c < 128 ? static_cast<char>(*c) : '?';
    return out;
}

// The station's thread: tunes in and reads until told to quit; a lost stream is tried again after 2, 5, 10, then every
// 30 s. The audio bytes go to `n->bytes` (at most 1 MB waiting: the player takes them as it plays).
void stream(std::shared_ptr<Net> n, std::string url) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    if (!split_url(url, host, port, path)) {
        FK_LOG(fklog::kWarn, "juke box: radio: %s is not an address that can be played", url.c_str());
        std::lock_guard<std::mutex> l(n->m);
        n->state = 2;
        n->done = true;
        return;
    }
    static const int kWait[] = {2, 5, 10, 30};
    int tries = 0;
    while (!n->quit.load()) {
        std::string why;
        bool played = false;
        const HINTERNET session = WinHttpOpen(L"FlameKit", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session) WinHttpSetTimeouts(session, 8000, 8000, 10000, 15000);  // (before the handles made from it)
        const HINTERNET connect = session ? WinHttpConnect(session, host.c_str(), port, 0) : nullptr;
        const HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                               WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)
                                          : nullptr;
        if (!request) why = "no connection (WinHTTP error " + std::to_string(GetLastError()) + ")";
        else if (!WinHttpSendRequest(request, L"Icy-MetaData: 1\r\n", static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                 !WinHttpReceiveResponse(request, nullptr))
            why = "no answer (WinHTTP error " + std::to_string(GetLastError()) + ")";
        else {
            DWORD code = 0, len = sizeof code;
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len,
                                WINHTTP_NO_HEADER_INDEX);
            const std::string type = header(request, L"Content-Type");
            if (code != 200) why = "the answer was HTTP " + std::to_string(code);
            else if (type.find("audio/mpeg") == std::string::npos && type.find("audio/mp3") == std::string::npos)
                why = "the stream is not MP3 (" + type + ")";
            else {
                radio_stream::IcyReader icy(static_cast<size_t>(std::strtoul(header(request, L"icy-metaint").c_str(), nullptr, 10)));
                FK_LOG(fklog::kInfo, "juke box: radio: tuned in to %s (%s, %s kbit/s, titles every %zu bytes)", url.c_str(),
                       header(request, L"icy-name").c_str(), header(request, L"icy-br").c_str(), icy.metaint);
                std::vector<uint8_t> buf(16384), audio;
                why = "the station ended the stream";
                for (;;) {
                    DWORD read = 0;
                    if (!WinHttpReadData(request, buf.data(), static_cast<DWORD>(buf.size()), &read)) {
                        why = "the stream broke off (WinHTTP error " + std::to_string(GetLastError()) + ")";
                        break;
                    }
                    if (read == 0 || n->quit.load()) break;
                    audio.clear();
                    std::string title;
                    const bool titled = icy.feed(buf.data(), read, audio, title);
                    std::lock_guard<std::mutex> l(n->m);
                    if (n->bytes.size() + audio.size() > (1u << 20)) n->bytes.erase(n->bytes.begin(), n->bytes.begin() + static_cast<std::ptrdiff_t>(n->bytes.size() / 2));
                    n->bytes.insert(n->bytes.end(), audio.begin(), audio.end());
                    if (titled && title != n->title) n->title = title, n->title_new = true;
                    if (!played) played = true, n->state = 1;
                }
            }
        }
        if (request) WinHttpCloseHandle(request);
        if (!n->quit.load()) {
            std::lock_guard<std::mutex> l(n->m);
            n->state = 2;
        }
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
        if (n->quit.load()) break;
        if (played) tries = 0;
        const int wait = kWait[(std::min)(tries++, 3)];
        FK_LOG(fklog::kInfo, "juke box: radio: %s: %s; tuning in again in %d s", url.c_str(), why.c_str(), wait);
        for (int i = 0; i < wait * 10 && !n->quit.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    n->done = true;
}

// The station being played: its thread, its decoder, its voice. Playing starts (and starts again after the stream ran
// dry) only with kLead seconds decoded, so a slow moment of the network is not heard as stutter.
struct Radio {
    static constexpr double kLead = 1.5;
    std::shared_ptr<Net> net;
    std::thread thread;
    std::string url;
    uint64_t id = 0;
    radio_stream::Mp3Stream mp3;
    std::vector<short> pcm;  // decoded, not yet given to the voice (at pcm_ch channels, pcm_hz)
    int pcm_ch = 0, pcm_hz = 0;
    bool waiting = true;     // gathering kLead seconds before (again) playing
    Voice v;
    std::string title;
    int state = -1;

    struct Retired {
        std::shared_ptr<Net> net;
        std::thread thread;
    };
    std::vector<Retired> retired;  // stations told to quit whose threads have not ended yet

    bool on() const { return net != nullptr; }
    // Joins the retired threads that have ended (`all`: every one, waiting for them: the player is closing).
    void reap(bool all) {
        for (size_t i = 0; i < retired.size();) {
            if (all || retired[i].net->done.load()) {
                if (retired[i].thread.joinable()) retired[i].thread.join();
                retired.erase(retired.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }
    void open(uint64_t new_id, const std::string& address) {
        close();
        id = new_id;
        url = address;
        net = std::make_shared<Net>();
        thread = std::thread(stream, net, url);
        FK_LOG(fklog::kInfo, "juke box: radio: tuning in to %s", url.c_str());
    }
    void close() {
        v.close();
        if (net) {
            net->quit = true;
            retired.push_back({net, std::move(thread)});
            FK_LOG(fklog::kInfo, "juke box: radio: %s stopped", url.c_str());
        }
        net.reset();
        mp3 = radio_stream::Mp3Stream();
        pcm.clear();
        pcm_ch = pcm_hz = 0;
        waiting = true;
        title.clear();
        state = -1;
        id = 0;
    }
    // Takes the thread's bytes, decodes, and keeps the voice kQueued quarter seconds ahead.
    void feed(IXAudio2* xa) {
        reap(false);
        if (!net) return;
        std::vector<uint8_t> in;
        {
            std::lock_guard<std::mutex> l(net->m);
            in.swap(net->bytes);
            if (net->title_new) title = net->title, net->title_new = false;
            state = net->state;
        }
        if (mp3.waiting() > (512u << 10)) {  // (the sound card a little slower than the station, for hours: back to live)
            FK_LOG(fklog::kInfo, "juke box: radio: %s: %zu bytes behind: skipped to now", url.c_str(), mp3.waiting());
            mp3 = radio_stream::Mp3Stream();
        }
        if (!in.empty()) mp3.push(in.data(), in.size());
        int16_t frame[MINIMP3_MAX_SAMPLES_PER_FRAME];
        while (pcm_hz == 0 || pcm.size() < static_cast<size_t>(pcm_hz * pcm_ch * 3)) {
            int ch = 0, hz = 0;
            const int got = mp3.next(frame, ch, hz);
            if (got <= 0) break;
            if (ch < 1 || ch > 2 || hz < 8000 || hz > 96000) continue;
            if (ch != pcm_ch || hz != pcm_hz) {  // (the first frame, or the station changed its format: a new voice)
                if (pcm_hz) FK_LOG(fklog::kInfo, "juke box: radio: %s is now %d channels at %d Hz", url.c_str(), ch, hz);
                v.close();
                pcm.clear();
                pcm_ch = ch, pcm_hz = hz;
                waiting = true;
            }
            pcm.insert(pcm.end(), frame, frame + got * ch);
        }
        if (!pcm_hz || !xa) return;
        const size_t quarter = static_cast<size_t>(pcm_hz / 4) * static_cast<size_t>(pcm_ch);
        if (v.voice && v.queued() == 0 && !waiting) {
            waiting = true;
            FK_LOG(fklog::kInfo, "juke box: radio: %s ran dry: waiting for %.1f s of it", url.c_str(), kLead);
        }
        if (waiting) {
            if (pcm.size() < static_cast<size_t>(kLead * pcm_hz) * static_cast<size_t>(pcm_ch)) return;
            waiting = false;
            if (!v.voice) {
                if (!v.open(xa, pcm_ch, pcm_hz, url)) return;
                v.start();
                FK_LOG(fklog::kInfo, "juke box: radio: playing %s (%d channels, %d Hz)", url.c_str(), pcm_ch, pcm_hz);
            }
        }
        for (UINT32 q = v.queued(); q < Voice::kQueued && pcm.size() >= quarter; ++q) {
            std::vector<short>& b = v.buffer(pcm_hz / 4);
            std::memcpy(b.data(), pcm.data(), quarter * sizeof(short));
            pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(quarter));
            if (!v.submit(pcm_hz / 4)) break;
        }
    }
};

// Writes jukebox_now.dat (only when it changed).
void write_now(const std::wstring& path, const Radio& r, std::string& last) {
    std::string text = "end\n";
    if (r.on()) {
        static const char* kState[] = {"tuning", "live", "lost"};
        text = "radio " + std::to_string(r.id) + "\nstate " + kState[r.state < 0 || r.state > 2 ? 0 : r.state] + "\ntitle " + r.title + "\nend\n";
    }
    if (text == last) return;
    const std::wstring tmp = path + L".tmp";
    FILE* f = _wfsopen(tmp.c_str(), L"wb", _SH_DENYWR);
    if (!f) return;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) last = text;
}

void run(std::wstring dir) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    bool tried = false;
    Song song;
    Radio radio;
    uint64_t playing_id = 0, last_beat = 0;
    std::string playing_file, now_written = "-";
    auto beat_seen = std::chrono::steady_clock::now();
    // (0.15.679, owner 2026-12-12 13:23 "I still hear music playing for a brief moment before the title screen loads")
    // the file as the last game left it says "play" with some beat: that is no word from this game's Lua part. The first
    // beat read is only where counting starts; the music waits for the beat to move.
    bool read_once = false, beat_lost = true, stopped = true;
    float want = 0;
    int tick = 0;
    const std::wstring control = dir + L"jukebox_play.dat", now_file = dir + L"jukebox_now.dat";
    auto audio = [&]() {
        if (!tried) {
            tried = true;
            HMODULE lib = LoadLibraryW(L"xaudio2_9.dll");
            using Create = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
            Create create = lib ? reinterpret_cast<Create>(GetProcAddress(lib, "XAudio2Create")) : nullptr;
            if (!create || FAILED(create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !xa || FAILED(xa->CreateMasteringVoice(&master))) {
                FK_LOG(fklog::kWarn, "juke box: XAudio2 (xaudio2_9.dll) cannot be used here: no Juke Box music in this game");
                if (xa) xa->Release();
                xa = nullptr;
            } else {
                FK_LOG(fklog::kInfo, "juke box: XAudio2 ready");
            }
        }
        return xa;
    };
    while (g_run.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (++tick % 2 == 0) {
            const Command c = read_command(control);
            const auto now = std::chrono::steady_clock::now();
            if (c.ok) {
                if (!read_once) {
                    read_once = true;
                    last_beat = c.beat;
                } else if (c.beat != last_beat) {
                    last_beat = c.beat;
                    beat_seen = now;
                    beat_lost = false;
                }
                if (!beat_lost && now - beat_seen > std::chrono::seconds(3)) {
                    beat_lost = true;
                    FK_LOG(fklog::kInfo, "juke box: no word from FlameKit's Lua for 3 s: the music stops");
                }
                const bool stale = beat_lost;
                stopped = c.id == 0;
                want = stale || stopped ? 0.0f : c.vol;
                if (!stale && c.id != 0 && c.id != playing_id && (c.radio ? radio_stream::stream_url_ok(c.file) : safe_name(c.file))) {
                    playing_id = c.id;
                    playing_file = c.file;
                    if (c.radio) {
                        song.close();
                        if (audio()) radio.open(c.id, c.file);
                    } else {
                        radio.close();
                        std::string rel = c.file;
                        for (char& ch : rel)
                            if (ch == '/') ch = '\\';
                        if (audio()) song.open(xa, dir + L"music\\" + std::wstring(rel.begin(), rel.end()), c.file, c.at);
                    }
                }
            }
            write_now(now_file, radio, now_written);
        }
        song.feed();
        radio.feed(xa);
        song.v.fade(want);
        radio.v.fade(want);
        // asked to stop (or no beat): once faded out, the song or station is closed and its id forgotten, so the same id
        // from the Lua part later (the beat back) opens it again (a song at the place the file then names). One only
        // turned down to 0 by the distance goes on silently, in time for when the player comes back.
        if (want == 0 && (beat_lost || stopped) && playing_id != 0 && song.v.vol == 0 && radio.v.vol == 0) {
            FK_LOG(fklog::kInfo, "juke box: %s stopped", playing_file.c_str());
            song.close();
            radio.close();
            playing_id = 0;
        }
        if (song.v.voice && song.finished()) {
            FK_LOG(fklog::kInfo, "juke box: %s ended", playing_file.c_str());
            song.close();  // (the id stays: the Lua part starts the next song with a new one)
        }
    }
    song.close();
    radio.close();
    radio.reap(true);
    if (master) master->DestroyVoice();
    if (xa) xa->Release();
    if (SUCCEEDED(co)) CoUninitialize();
}

}  // namespace

// Starts the player (the player's game only; once). `flamekit_dir`: ...\emf\mods\flamekit\ (with the backslash).
void start(const std::wstring& flamekit_dir) {
    if (g_run.exchange(true)) return;
    g_thread = std::thread(run, flamekit_dir);
    FK_LOG(fklog::kInfo, "juke box: the music player is waiting for jukebox_play.dat");
}

void stop() {
    if (!g_run.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

}  // namespace fk_audio
