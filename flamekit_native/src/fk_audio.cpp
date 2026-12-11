// fk_audio.cpp: FlameKit's music player in the player's game (the Juke Box, 0.15.659).
//
// (owner 2026-12-11 13:00 "I'd like to try an add a unique item into the game called a "Juke Box". You would be able to
// pick from different kinds of music ... How near you are to it determines how loud it is, but it could have a volume
// setting to.") The Lua part (features/jukebox.lua) knows where every Juke Box is, what it plays and how far away the
// player is; this file only plays what it is told. One song at a time: the Juke Box heard loudest.
//
// THE CONTROL FILE emf\mods\flamekit\jukebox_play.dat (one writer: the Lua part; read here every 100 ms):
//   beat <n>                         n grows every second while the player is in a world; when it has not changed for
//                                    3 s (the world was left, FlameKit's Lua stopped) the music fades out
//   play <id> <file> <seconds>       the song to play: a new id starts <file> (under emf\mods\flamekit\music\, letters,
//                                    digits, _ - . and / only) at <seconds> into it; the same id goes on as it is
//   vol <0..1>                       how loud (the Juke Box's volume and the distance), faded to over about 0.3 s
//   stop                             nothing to play (no "play" line)
//   end                              (a file without it is half written: read again next time)
//
// Decoding: stb_vorbis (public domain, stb_vorbis.c beside this file), a quarter second at a time. Playing: XAudio2
// (xaudio2_9.dll, Windows 10 and later; Proton has it too), loaded when first needed: without it, a line in the log
// and no music. Everything runs on this file's own thread: the game's threads never wait for it.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <xaudio2.h>
#include <share.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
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

namespace fk_audio {
namespace {

std::atomic<bool> g_run{false};
std::thread g_thread;

struct Command {
    bool ok = false;     // the file was whole
    uint64_t beat = 0;
    uint64_t id = 0;     // 0: stop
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
    char buf[1024] = {};
    const size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    char* save = nullptr;
    for (char* line = strtok_s(buf, "\r\n", &save); line; line = strtok_s(nullptr, "\r\n", &save)) {
        char word[16] = {}, name[160] = {};
        unsigned long long n = 0;
        double d = 0;
        if (std::strcmp(line, "end") == 0) c.ok = true;
        else if (std::strcmp(line, "stop") == 0) c.id = 0;
        else if (sscanf_s(line, "beat %llu", &n) == 1) c.beat = n;
        else if (sscanf_s(line, "vol %lf", &d) == 1) c.vol = static_cast<float>(d < 0 ? 0 : d > 1 ? 1 : d);
        else if (sscanf_s(line, "%15s %llu %159s %lf", word, static_cast<unsigned>(sizeof word), &n, name, static_cast<unsigned>(sizeof name), &d) == 4 &&
                 std::strcmp(word, "play") == 0) {
            c.id = n;
            c.file = name;
            c.at = d < 0 ? 0 : d;
        }
    }
    (void)got;
    return c;
}

// One song being played: its decoder, its voice and the buffers the voice still reads.
struct Song {
    stb_vorbis* vorbis = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    int channels = 0, rate = 0;
    static constexpr int kRing = 6, kQueued = 4;
    std::vector<short> ring[kRing];
    int next = 0;
    bool decoded_all = false;
    float vol = 0;  // the voice's volume now (faded towards the asked one)

    void close() {
        if (voice) {
            voice->Stop(0);
            voice->FlushSourceBuffers();
            voice->DestroyVoice();
            voice = nullptr;
        }
        if (vorbis) {
            stb_vorbis_close(vorbis);
            vorbis = nullptr;
        }
        decoded_all = false;
        next = 0;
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
        channels = info.channels;
        rate = static_cast<int>(info.sample_rate);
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
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = static_cast<WORD>(channels);
        wf.nSamplesPerSec = static_cast<DWORD>(rate);
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = static_cast<WORD>(channels * 2);
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
        const HRESULT hr = xa->CreateSourceVoice(&voice, &wf);
        if (FAILED(hr)) {
            FK_LOG(fklog::kWarn, "juke box: no voice for %s (0x%08lx): not played", name.c_str(), static_cast<unsigned long>(hr));
            voice = nullptr;
            close();
            return false;
        }
        vol = 0;
        voice->SetVolume(0);
        feed();
        voice->Start(0);
        FK_LOG(fklog::kInfo, "juke box: playing %s from %.1f s (%d channels, %d Hz)", name.c_str(), at, channels, rate);
        return true;
    }
    // Keeps kQueued quarter seconds ahead of the voice (a ring of kRing, so a buffer is never written while it is read).
    void feed() {
        if (!voice || !vorbis) return;
        XAUDIO2_VOICE_STATE st{};
        voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        for (UINT32 q = st.BuffersQueued; q < kQueued && !decoded_all; ++q) {
            std::vector<short>& b = ring[next];
            const int frames = rate / 4;
            b.resize(static_cast<size_t>(frames * channels));
            const int got = stb_vorbis_get_samples_short_interleaved(vorbis, channels, b.data(), frames * channels);
            if (got <= 0) {
                decoded_all = true;
                voice->Discontinuity();
                break;
            }
            XAUDIO2_BUFFER xb{};
            xb.AudioBytes = static_cast<UINT32>(got * channels * 2);
            xb.pAudioData = reinterpret_cast<const BYTE*>(b.data());
            if (FAILED(voice->SubmitSourceBuffer(&xb))) break;
            next = (next + 1) % kRing;
        }
    }
    bool finished() {
        if (!voice) return true;
        if (!decoded_all) return false;
        XAUDIO2_VOICE_STATE st{};
        voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return st.BuffersQueued == 0;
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

void run(std::wstring dir) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    bool tried = false;
    Song song;
    uint64_t playing_id = 0, last_beat = 0;
    std::string playing_file;
    auto beat_seen = std::chrono::steady_clock::now();
    bool beat_lost = false, stopped = true;
    float want = 0;
    int tick = 0;
    const std::wstring control = dir + L"jukebox_play.dat";
    while (g_run.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (++tick % 2 == 0) {
            const Command c = read_command(control);
            const auto now = std::chrono::steady_clock::now();
            if (c.ok) {
                if (c.beat != last_beat) {
                    last_beat = c.beat;
                    beat_seen = now;
                    beat_lost = false;
                }
                const bool stale = now - beat_seen > std::chrono::seconds(3);
                if (stale && !beat_lost) {
                    beat_lost = true;
                    FK_LOG(fklog::kInfo, "juke box: no word from FlameKit's Lua for 3 s: the music stops");
                }
                stopped = c.id == 0;
                want = stale || stopped ? 0.0f : c.vol;
                if (!stale && c.id != 0 && c.id != playing_id && safe_name(c.file)) {
                    playing_id = c.id;
                    playing_file = c.file;
                    if (!tried) {
                        tried = true;
                        HMODULE lib = LoadLibraryW(L"xaudio2_9.dll");
                        using Create = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
                        Create create = lib ? reinterpret_cast<Create>(GetProcAddress(lib, "XAudio2Create")) : nullptr;
                        if (!create || FAILED(create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !xa ||
                            FAILED(xa->CreateMasteringVoice(&master))) {
                            FK_LOG(fklog::kWarn, "juke box: XAudio2 (xaudio2_9.dll) cannot be used here: no Juke Box music in this game");
                            if (xa) xa->Release();
                            xa = nullptr;
                        } else {
                            FK_LOG(fklog::kInfo, "juke box: XAudio2 ready");
                        }
                    }
                    std::string rel = c.file;
                    for (char& ch : rel)
                        if (ch == '/') ch = '\\';
                    if (xa) song.open(xa, dir + L"music\\" + std::wstring(rel.begin(), rel.end()), c.file, c.at);
                }
            }
        }
        song.feed();
        song.fade(want);
        // asked to stop (or no beat): once faded out, the song is closed and its id forgotten, so the same id from the
        // Lua part later (the beat back) opens it again at the place the file then names. A song only turned down to 0
        // by the distance goes on silently, in time for when the player comes back.
        if (song.voice && song.vol == 0 && want == 0 && (beat_lost || stopped)) {
            FK_LOG(fklog::kInfo, "juke box: %s stopped", playing_file.c_str());
            song.close();
            playing_id = 0;
        }
        if (song.voice && song.finished()) {
            FK_LOG(fklog::kInfo, "juke box: %s ended", playing_file.c_str());
            song.close();  // (the id stays: the Lua part starts the next song with a new one)
        }
    }
    song.close();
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
