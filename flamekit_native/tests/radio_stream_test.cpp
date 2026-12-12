// radio_stream_test.cpp: the Music Orb radio's parts that need no Windows (src\radio_stream.hpp, 0.15.674).
//   radio_stream_test <tests\data\radio_test.mp3>
// The MP3 (2.5 s of tones with an ID3 tag in front, made with ffmpeg/LAME) decodes to the same samples whether its bytes
// come all at once or in small uneven pieces, also through the title reader with titles between; the titles come out
// whole; a title in Latin-1 or with control characters is made plain UTF-8; only https:// addresses are taken.
#define MINIMP3_IMPLEMENTATION
#include "../src/radio_stream.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace radio_stream;

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

static std::vector<int16_t> decode(const std::vector<uint8_t>& bytes, size_t piece, int& frames, int& ch, int& hz) {
    Mp3Stream s;
    std::vector<int16_t> out;
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    frames = 0;
    unsigned seed = 7;
    for (size_t at = 0; at <= bytes.size();) {
        size_t n = piece ? 1 + (seed = seed * 1103515245u + 12345u) % piece : bytes.size();
        if (at + n > bytes.size()) n = bytes.size() - at;
        s.push(bytes.data() + at, n);
        at += n;
        const bool last = at >= bytes.size();
        for (int got; (got = s.next(pcm, ch, hz, last)) > 0;) out.insert(out.end(), pcm, pcm + got * ch), ++frames;
        if (last) break;
    }
    return out;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: radio_stream_test <radio_test.mp3>\n");
        return 2;
    }
    std::vector<uint8_t> mp3;
    if (FILE* f = std::fopen(argv[1], "rb")) {
        uint8_t b[4096];
        for (size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) mp3.insert(mp3.end(), b, b + n);
        std::fclose(f);
    }
    check(mp3.size() > 10000, "the test MP3 is there");

    int fa = 0, fb = 0, ca = 0, cb = 0, ha = 0, hb = 0;
    const std::vector<int16_t> whole = decode(mp3, 0, fa, ca, ha);
    const std::vector<int16_t> pieces = decode(mp3, 700, fb, cb, hb);
    check(ca == 2 && ha == 44100, "stereo at 44100 Hz");
    check(whole.size() / 2 > 44100 * 2 && whole.size() / 2 < 44100 * 3, "about 2.5 s of samples");
    check(fa == fb && whole == pieces, "the same samples from pieces as from the whole");

    // the title reader: every 1000 bytes of audio a block (empty, or a title), fed in pieces of 1..300 bytes
    std::vector<uint8_t> icy;
    const char* titles[] = {"First Song", "Zweites Lied", "Third - Song (Remix)"};
    int t = 0;
    for (size_t at = 0, block = 0; at < mp3.size(); at += 1000, ++block) {
        const size_t n = mp3.size() - at < 1000 ? mp3.size() - at : 1000;
        icy.insert(icy.end(), mp3.begin() + static_cast<std::ptrdiff_t>(at), mp3.begin() + static_cast<std::ptrdiff_t>(at + n));
        if (n < 1000) break;
        if (block % 7 == 3 && t < 3) {
            std::string m = std::string("StreamTitle='") + titles[t++] + "';StreamUrl='';";
            m.resize((m.size() + 15) / 16 * 16, '\0');
            icy.push_back(static_cast<uint8_t>(m.size() / 16));
            icy.insert(icy.end(), m.begin(), m.end());
        } else {
            icy.push_back(0);
        }
    }
    IcyReader r(1000);
    std::vector<uint8_t> audio;
    std::vector<std::string> seen;
    unsigned seed = 3;
    for (size_t at = 0; at < icy.size();) {
        size_t n = 1 + (seed = seed * 1103515245u + 12345u) % 300;
        if (at + n > icy.size()) n = icy.size() - at;
        std::string title;
        if (r.feed(icy.data() + at, n, audio, title)) seen.push_back(title);
        at += n;
    }
    check(audio == mp3, "the title reader gives back exactly the audio");
    check(seen.size() == 3 && seen[0] == titles[0] && seen[1] == titles[1] && seen[2] == titles[2], "the three titles, whole, in order");
    std::vector<uint8_t> none;
    std::string tt;
    IcyReader plain(0);
    plain.feed(mp3.data(), mp3.size(), none, tt);
    check(none == mp3, "a station without titles: all bytes are audio");

    check(title_text("Caf\xe9 del Mar") == "Caf\xc3\xa9 del Mar", "a Latin-1 title becomes UTF-8");
    check(title_text("Caf\xc3\xa9") == "Caf\xc3\xa9", "a UTF-8 title stays");
    check(title_text("  A\x01\tB\x7f ") == "A B", "control characters out, spaces trimmed");
    std::string longer(118, 'x');
    check(title_text(longer + "\xc3\xa9\xc3\xa9") == longer + "\xc3\xa9", "at most 120 bytes, cut between characters");
    std::string got;
    check(stream_title("StreamTitle='It''s - Me';", got) && got == "It''s - Me", "StreamTitle with a quote inside");
    check(!stream_title("StreamUrl='x';", got), "a block without StreamTitle");

    check(stream_url_ok("https://stream.srg-ssr.ch/srgssr/rsc_de/mp3/128"), "an https address");
    check(!stream_url_ok("http://stream.srg-ssr.ch/srgssr/rsc_de/mp3/128"), "not http");
    check(!stream_url_ok("https://a.b/ c"), "no spaces");
    check(!stream_url_ok("https://a.b/\"x"), "no quotes");
    check(!stream_url_ok("https://" + std::string(300, 'a')), "not too long");

    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
