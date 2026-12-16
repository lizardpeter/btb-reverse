// Run the reconstructed game headlessly with the same retail setup as the
// Win32 host and write a draw/sound/movie trace in the same JSON shape as
// tools/retail_emu (the original executable under emulation). The device
// records every request; movie and sound completion follow the actual
// installed Bink/WAV durations on a virtual 10 ms-per-frame clock.
//
// usage: btb_headless_game_trace <game-root> <script|-> <max-frames> <out.json> [profile-dir]
#include "btb/bink32_native_video_stream.hpp"
#include "btb/fireworks_show_native.hpp"
#include "btb/full_game_native_session.hpp"
#include "btb/full_game_retail_setup.hpp"
#include "btb/native_host_input.hpp"
#include "btb/native_input_pulse.hpp"
#include "btb/native_spud_skate_movie_bank.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace fg = btb::full_game;
namespace bk = btb::bink32_recovered;
namespace fw = btb::fireworks;

namespace {

constexpr std::uint32_t kFrameMs = 10;

std::string json_string(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) continue;
        out += c;
    }
    return out + "\"";
}

std::uint32_t read_le(std::istream& in, std::streamoff at) {
    unsigned char b[4]{};
    in.seekg(at);
    in.read(reinterpret_cast<char*>(b), 4);
    return std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 | std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
}

// Duration of a PCM WAV in milliseconds from its fmt/data chunks.
std::uint32_t wav_ms(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return 0;
    std::uint32_t avg = 0, data = 0;
    std::streamoff at = 12;
    for (int guard = 0; guard < 64 && in; ++guard) {
        const auto id = read_le(in, at), size = read_le(in, at + 4);
        if (!in) break;
        if (id == 0x20746d66) avg = read_le(in, at + 16);   // "fmt " nAvgBytesPerSec
        if (id == 0x61746164) { data = size; break; }        // "data"
        at += 8 + size + (size & 1);
    }
    return avg ? static_cast<std::uint32_t>(std::uint64_t(data) * 1000 / avg) : 0;
}

std::uint32_t bink_ms(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return 0;
    const auto frames = read_le(in, 8), rate = read_le(in, 28), div = read_le(in, 32);
    return rate ? static_cast<std::uint32_t>(std::uint64_t(frames) * 1000 * (div ? div : 1) / rate) : 0;
}

struct Clock {
    std::uint32_t ms = 100'000;
    // Spud Skate's 600x380 Bink stream is open; the Win32 device composites
    // it at (20,20) between the ordinary and after-movie draws.
    bool activity_movie_open = false;
};

class RecordingDevice final : public fg::NativeGameDevice {
public:
    RecordingDevice(const fs::path& root, const Clock& clock, std::ostringstream& out)
        : root_(root), clock_(clock), out_(out) {}
    int frame = 0;
    bool first_draw = true, first_sound = true, first_movie = true;
    std::ostringstream draws, sounds, movies;

    std::string rel(const fs::path& p) const {
        std::error_code ec;
        auto r = fs::relative(p, root_, ec);
        return ec ? p.generic_string() : r.generic_string();
    }

    bool observe(fg::PhysicalFrameObservation& out, std::string& error) override {
        for (std::size_t i = 0; i < slot_until_.size(); ++i) {
            out.managed.playing[i] = slot_playing_[i] && clock_.ms < slot_until_[i];
            if (!out.managed.playing[i]) slot_playing_[i] = false;
            out.any_managed_voice_playing |= out.managed.playing[i];
        }
        if (backing_ && backing_until_ && clock_.ms >= backing_until_) backing_ = false;
        out.backing_track_playing = backing_;
        out.global_movie_finished = movie_open_ && clock_.ms >= movie_until_;
        out.ui_click_playing = clock_.ms < click_until_;
        error.clear();
        return true;
    }
    bool open_global_movie(const fs::path& movie, std::string& error) override {
        movie_open_ = true;
        movie_until_ = clock_.ms + bink_ms(movie);
        event(movies, first_movie, "open", rel(movie));
        error.clear();
        return true;
    }
    bool close_global_movie(std::string& error) override {
        if (movie_open_) event(movies, first_movie, "close", "");
        movie_open_ = false;
        error.clear();
        return true;
    }
    bool open_walkthrough_movie(const fs::path& movie, std::string& error) override {
        event(movies, first_movie, "walkthrough", rel(movie));
        error.clear();
        return true;
    }
    bool close_walkthrough_movie(std::string& error) override {
        error.clear();
        return true;
    }
    bool set_original_volume(int, std::string& error) override {
        error.clear();
        return true;
    }
    bool apply_sound(const fg::ResolvedSoundEffect& effect, std::string& error) override {
        using K = fg::SoundEffectKind;
        const auto& e = effect.original;
        const std::string tag = effect.source && effect.source->found() ? rel(effect.source->absolute_path) : e.filename;
        const auto len = effect.source && effect.source->found() ? wav_ms(effect.source->absolute_path) : 0;
        switch (e.kind) {
        case K::LoadManagedWav:
            if (e.slot >= 0 && e.slot < int(slot_len_.size())) {
                slot_len_[e.slot] = len;
                slot_tag_[e.slot] = tag;
                slot_playing_[e.slot] = false;
            }
            break;
        case K::PlayManagedSlot:
            if (e.slot >= 0 && e.slot < int(slot_len_.size())) {
                slot_playing_[e.slot] = true;
                slot_until_[e.slot] = clock_.ms + slot_len_[e.slot];
                event(sounds, first_sound, "play", slot_tag_[e.slot]);
            }
            break;
        case K::StopRewindManagedSlot:
        case K::ReleaseManagedSlot:
            if (e.slot >= 0 && e.slot < int(slot_len_.size())) slot_playing_[e.slot] = false;
            break;
        case K::StartBackingWav:
            backing_ = true;
            backing_until_ = e.play_once ? clock_.ms + len : 0;
            event(sounds, first_sound, e.play_once ? "play" : "loop", tag);
            break;
        case K::StopBackingWav:
            backing_ = false;
            break;
        case K::PlayDirectSample:
        case K::EnsureActivityLoopWav:
            if (e.kind == K::PlayDirectSample || loop_tag_ != tag) event(sounds, first_sound, "play", tag);
            if (e.kind == K::EnsureActivityLoopWav) loop_tag_ = tag;
            break;
        case K::StopActivityLoopWav:
            loop_tag_.clear();
            break;
        case K::LoopLoadingSting:
            event(sounds, first_sound, "loop", tag);
            break;
        case K::StopLoadingSting:
            break;
        case K::PlayUiClick:
            click_until_ = clock_.ms + len;
            event(sounds, first_sound, "play", tag);
            break;
        }
        error.clear();
        return true;
    }
    bool draw_ordered(const std::vector<fg::ResolvedDraw>& stream, std::string& error) override {
        // Same order as Win32OriginalGameDevice::draw_ordered.
        for (const auto& d : stream)
            if (!d.original.after_activity_movie) record_draw(d, "draw");
        if (clock_.activity_movie_open) {
            std::ostringstream row;
            row << "[" << frame << ",\"movie\",0,0,\"<activity-movie>\",[0,0,600,380],[20,20],0]";
            append(draws, first_draw, row.str());
        }
        for (const auto& d : stream)
            if (d.original.after_activity_movie) record_draw(d, "draw");
        error.clear();
        return true;
    }
    bool draw_transient_cursor(const fg::ResolvedDraw& d, std::string& error) override {
        record_draw(d, "cursor");
        error.clear();
        return true;
    }
    // 0042CFD0 copies the presented back buffer into 0x51C298 and 00428E30
    // redraws it under the keyed replay art. No pixels exist here, so both
    // are recorded as events; compare.py repaints the captured frame.
    bool capture_replay_underlay(std::string& error) override {
        std::ostringstream row;
        row << "[" << frame << ",\"capture\",0,0,\"<capture>\",null,null,0]";
        append(draws, first_draw, row.str());
        error.clear();
        return true;
    }
    bool draw_replay_ordered(const std::vector<fg::ResolvedDraw>& stream, std::string& error) override {
        std::ostringstream row;
        row << "[" << frame << ",\"replay\",0,0,\"<replay-underlay>\",null,[0,0],0]";
        append(draws, first_draw, row.str());
        for (const auto& d : stream) record_draw(d, "replay");
        error.clear();
        return true;
    }
    bool print_current_frame(std::string& error) override {
        event(movies, first_movie, "print", "");
        error.clear();
        return true;
    }
    bool present(std::string& error) override {
        std::ostringstream row;
        row << "[" << frame << ",\"flip\",0,0,\"\",null,null,0]";
        append(draws, first_draw, row.str());
        error.clear();
        return true;
    }

private:
    void record_draw(const fg::ResolvedDraw& d, const char* api) {
        const auto& o = d.original;
        const std::string tag = d.source.found() ? rel(d.source.absolute_path) : o.bitmap.name();
        std::ostringstream row;
        row << "[" << frame << "," << json_string(api) << ",0,0," << json_string(tag) << ",";
        if (o.source_rectangle)
            row << "[" << o.source_rectangle->left << "," << o.source_rectangle->top << ","
                << o.source_rectangle->right << "," << o.source_rectangle->bottom << "]";
        else
            row << "null";
        row << ",[" << o.x << "," << o.y << "],";
        row << (o.color_keyed ? 1 : 0);
        if (o.destination_clip)
            row << ",[" << o.destination_clip->left << "," << o.destination_clip->top << ","
                << o.destination_clip->right << "," << o.destination_clip->bottom << "]";
        row << "]";
        append(draws, first_draw, row.str());
    }
    void event(std::ostringstream& s, bool& first, const char* kind, const std::string& tag) {
        std::ostringstream row;
        row << "[" << frame << "," << json_string(kind) << "," << json_string(tag) << "]";
        append(s, first, row.str());
    }
    static void append(std::ostringstream& s, bool& first, const std::string& row) {
        if (!first) s << ",";
        first = false;
        s << row;
    }

    fs::path root_;
    const Clock& clock_;
    std::ostringstream& out_;
    std::array<std::uint32_t, btb::sound::kManagedSlotCount> slot_len_{}, slot_until_{};
    std::array<bool, btb::sound::kManagedSlotCount> slot_playing_{};
    std::array<std::string, btb::sound::kManagedSlotCount> slot_tag_{};
    std::string loop_tag_;
    bool backing_ = false, movie_open_ = false;
    std::uint32_t movie_until_ = 0;
    std::uint32_t backing_until_ = 0;  // 0: looping
    std::uint32_t click_until_ = 0;
};

// State-driven script shared with tools/retail_emu/scripts.py:
//   wait_state <n> | wait <ms> | move <x> <y> | click | key <vk> | char <c> | mark <label>
std::vector<std::vector<std::string>> load_script(const std::string& path) {
    std::vector<std::vector<std::string>> out;
    if (path == "-") return out;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        std::istringstream row(line);
        std::vector<std::string> words;
        for (std::string w; row >> w;) words.push_back(w);
        if (!words.empty()) out.push_back(std::move(words));
    }
    return out;
}

struct Runner {
    std::vector<std::vector<std::string>> steps;
    std::size_t index = 0;
    std::optional<std::uint32_t> wait_until;
    std::optional<std::uint32_t> blocked_since;
    bool release_mouse = false;
    std::vector<unsigned> release_keys;
    std::ostringstream marks;
    bool first_mark = true;
    std::optional<int> wait_frame;
    std::string error;

    bool done() const { return index >= steps.size(); }

    // Applies this frame's scripted input before the game advances.
    bool name_entry = false;
    static unsigned dik_for_vk(unsigned vk) {
        static constexpr unsigned letters[26]{0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                                              0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C};
        if (vk >= 'A' && vk <= 'Z') return letters[vk - 'A'];
        switch (vk) {
        case 0x0D: return 0x1C;
        case 0x1B: return 0x01;
        case 0x20: return 0x39;
        case 0x08: return 0x0E;
        case 0x25: return 0xCB;
        case 0x26: return 0xC8;
        case 0x27: return 0xCD;
        case 0x28: return 0xD0;
        default: return 0;
        }
    }
    void step(btb::full_game::NativeHostInput& input, int& px, int& py, int state, std::uint32_t ms, int frame) {
        if (release_mouse) input.release_mouse();
        release_mouse = false;
        for (auto vk : release_keys) input.key_up(vk);
        release_keys.clear();
        while (index < steps.size()) {
            const auto& s = steps[index];
            const auto& op = s[0];
            if (op == "wait_state") {
                if (state != std::stoi(s[1])) {
                    if (!blocked_since) blocked_since = ms;
                    else if (ms - *blocked_since > 120'000) error = "script step " + std::to_string(index) + " timed out";
                    return;
                }
            } else if (op == "wait") {
                if (!wait_until) wait_until = ms + static_cast<std::uint32_t>(std::stoul(s[1]));
                if (ms < *wait_until) return;
                wait_until.reset();
            } else if (op == "frames") {
                if (!wait_frame) wait_frame = frame + std::stoi(s[1]);
                if (frame < *wait_frame) return;
                wait_frame.reset();
            } else if (op == "move") {
                px = std::stoi(s[1]);
                py = std::stoi(s[2]);
                ++index;
                return;
            } else if (op == "click") {
                input.press_mouse(px, py);
                release_mouse = true;
                ++index;
                return;
            } else if (op == "key" || op == "char") {
                const unsigned vk = s[1].size() == 1 && op == "char"
                                        ? static_cast<unsigned>(std::toupper(static_cast<unsigned char>(s[1][0])))
                                        : static_cast<unsigned>(std::stoul(s[1], nullptr, 0));
                const unsigned scan = dik_for_vk(vk);
                if (op == "char" && name_entry) {
                    // The Win32 host queues WM_CHAR with its scan code here.
                    // Unshifted key: Windows translates letters to lowercase.
                    const unsigned c = s[1].size() == 1
                                           ? static_cast<unsigned>(std::tolower(static_cast<unsigned char>(s[1][0])))
                                           : vk;
                    (void)input.queue_name_key(c == 0x08 ? 8 : c, scan);
                } else {
                    input.key_down(vk, false, scan);
                    if (op == "char") input.character(s[1].size() == 1 ? static_cast<unsigned>(s[1][0]) : vk);
                    release_keys.push_back(vk);
                }
                ++index;
                return;
            } else if (op == "hold" || op == "release") {
                const unsigned vk = static_cast<unsigned>(std::stoul(s[1], nullptr, 0));
                if (op == "hold") input.key_down(vk, false, dik_for_vk(vk));
                else input.key_up(vk);
                ++index;
                return;
            } else if (op == "mark") {
                if (!first_mark) marks << ",";
                first_mark = false;
                // Marks name the last presented frame, like the emulator's.
                marks << "[" << json_string(s[1]) << "," << frame - 1 << "," << ms << "]";
            } else {
                error = "unknown script op " + op;
                return;
            }
            blocked_since.reset();
            ++index;
        }
    }
};

// Spud Skate's five streams, paced like the Win32 host's sleep_until but on
// the virtual clock: a frame that is not yet due advances time to it.
class PacedSkateMovies final : public fg::SpudSkateMovieSource {
public:
    explicit PacedSkateMovies(Clock& clock)
        : clock_(clock), bank_([this](std::uint64_t due, std::string& error) { return pace(due, error); }) {}
    ~PacedSkateMovies() override { clock_.activity_movie_open = false; }
    bool open(const std::array<fs::path, 5>& binks, std::string& error) override {
        started_ = false;
        clock_.activity_movie_open = true;
        return bank_.open(binks, error);
    }
    bool observe(fg::SpudSkateMovieFrame& frame, std::string& error) override { return bank_.observe(frame, error); }
    bool select_quality(btb::spud_skate::StuntQuality q, std::string& error) override {
        return bank_.select_quality(q, error);
    }
    bool resynchronize_all(int frame, std::string& error) override {
        started_ = false;
        return bank_.resynchronize_all(frame, error);
    }
    bool begin_end_movie(std::string& error) override {
        started_ = false;
        return bank_.begin_end_movie(error);
    }
    bool close(std::string& error) override {
        clock_.activity_movie_open = false;
        return bank_.close(error);
    }

private:
    bool pace(std::uint64_t due_us, std::string& error) {
        const std::uint64_t now_us = std::uint64_t(clock_.ms) * 1000;
        if (!started_) {
            origin_us_ = now_us - due_us;
            started_ = true;
        }
        const auto target = origin_us_ + due_us;
        if (target > now_us) clock_.ms = static_cast<std::uint32_t>((target + 999) / 1000);
        error.clear();
        return true;
    }
    Clock& clock_;
    fg::NativeSpudSkateMovieBank bank_;
    bool started_ = false;
    std::uint64_t origin_us_ = 0;
};

struct FireworksBank {
    std::array<std::optional<bk::BinkNativeVideoStream>, 23> streams{};
    std::array<std::int64_t, 23> starts{};
    std::array<bool, 23> started{};
    fs::path dir;

    static std::vector<std::uint8_t> read(const fs::path& p) {
        std::ifstream f(p, std::ios::binary | std::ios::ate);
        const auto n = f ? static_cast<std::size_t>(f.tellg()) : 0;
        std::vector<std::uint8_t> bytes(n);
        f.seekg(0);
        f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(n));
        return bytes;
    }
    bool open(const fs::path& source, std::string& error) {
        dir = source.parent_path();
        for (std::size_t i = 0; i < streams.size(); ++i) {
            streams[i] = bk::BinkNativeVideoStream::open(read(dir / fw::kOriginalFireworkBinkNames[i]));
            if (!streams[i]) {
                error = "Fireworks clip open failed";
                return false;
            }
        }
        started.fill(false);
        error.clear();
        return true;
    }
    void close() {
        for (auto& s : streams) s.reset();
    }
    bool advance(const fw::Sequence& seq, fw::RetailShowRuntime& runtime, fw::ShowFrameInput in,
                 fw::ShowFrameOutput& out, std::string& error) {
        const auto now = std::int64_t(in.elapsed_ticks) * 10000;
        return fw::advance_native_fireworks_show(
            seq, runtime, in,
            [&](std::size_t i, int, int, bool& finished, std::string& e) {
                auto& stream = *streams.at(i);
                finished = stream.at_end();
                if (finished) return true;
                if (!started[i]) {
                    started[i] = true;
                    starts[i] = now;
                }
                const auto due = stream.frame_timestamp_us(stream.frame_number() + 1);
                if (!due || now - starts[i] < std::int64_t(*due)) return true;
                if (!stream.decode_next()) {
                    e = "Fireworks decode failed";
                    return false;
                }
                return true;
            },
            [&](std::size_t i, std::string&) {
                streams.at(i)->rewind();
                started[i] = false;
                return true;
            },
            out, error);
    }
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::cerr << "usage: btb_headless_game_trace <game-root> <script|-> <frames> <out.json> [profile-dir]\n";
        return 2;
    }
    const fs::path root = argv[1];
    Runner script{load_script(argv[2])};
    const int frames = std::stoi(argv[3]);
    const fs::path out_path = argv[4];
    const fs::path profile_dir = argc > 5 ? fs::path(argv[5]) : fs::temp_directory_path() / "btb-headless-profiles";

    Clock clock;
    std::ostringstream unused;
    RecordingDevice device(root, clock, unused);
    btb::retail::OriginalRetailRandom random;
    random.apply_original_startup_tick_count(clock.ms);  // 0x004027FB srand(GetTickCount())
    FireworksBank bank;

    fg::GameRoot game;
    fg::RetailGameSetup setup;
    setup.root = root;
    setup.profile_dir = profile_dir;
    setup.random = &random;
    // tools/retail_emu's fixed wall clock makes the original's time(NULL)
    // return this value; seed the same startup stream.
    setup.startup_time = 1028635200;
    setup.movies.make_spud_skate_movies = [&clock] { return std::make_unique<PacedSkateMovies>(clock); };
    setup.movies.open_fireworks_pre_show = [&](const fs::path& movie, std::string& error) {
        return device.open_global_movie(movie, error);
    };
    setup.movies.cancel_fireworks_pre_show = [&] {
        std::string ignored;
        (void)device.close_global_movie(ignored);
    };
    setup.movies.open_fireworks_bank = [&](const fs::path& source, std::string& error) {
        return bank.open(source, error);
    };
    setup.movies.close_fireworks_bank = [&] { bank.close(); };
    setup.movies.advance_fireworks_show = [&](const fw::Sequence& seq, fw::RetailShowRuntime& runtime,
                                              fw::ShowFrameInput in, fw::ShowFrameOutput& out, std::string& error) {
        return bank.advance(seq, runtime, in, out, error);
    };
    fg::RetailGameConfiguration config;
    std::string error;
    if (!fg::configure_retail_game(game, setup, config, error)) {
        std::cerr << "setup failed: " << error << "\n";
        return 3;
    }
    fg::NativeGameSession session(game, device, fg::OriginalAssetResolver{root}, std::move(config.startups),
                                  std::move(config.walkthroughs));
    std::ifstream sounds(root / "Data" / "sound" / "binklist.txt");
    if (!sounds) sounds.open(root / "loaddata" / "binklist.txt");
    const auto loaded = session.load_sound_catalog(sounds);
    if (!loaded.success) {
        std::cerr << "sound catalog: " << loaded.error << "\n";
        return 3;
    }

    btb::full_game::NativeHostInput input;
    int px = 320, py = 240;
    std::string failure;
    std::ostringstream states, rand_states;
    int last_state = -1;
    std::uint32_t last_rand = random.state();
    bool first_rand = true;
    std::optional<std::uint32_t> finished_at;
    const std::uint32_t tail_ms = 2000;
    for (int f = 1; f <= frames; ++f) {
        device.frame = f;
        clock.ms += kFrameMs;
        const int state = game.globals().dispatcher.current_state;
        if (state != last_state) {
            states << (last_state < 0 ? "" : ",") << "[" << f << "," << clock.ms << "," << state << "]";
            last_state = state;
        }
        // Retail polls DirectInput at the END of RunActiveGameFrame, so
        // input the emulated script gives during frame N reaches the game
        // in frame N+1. Sample what the previous step gave, then run this
        // frame's step for the next sample.
        auto sample = input.sample(px, py, clock.ms, game.accepts_native_name_input());
        const auto click = fg::consume_native_click(input.click_pulse);
        script.name_entry = game.accepts_native_name_input();
        script.step(input, px, py, state, clock.ms, f);
        if (!script.error.empty()) {
            failure = script.error;
            break;
        }
        if (script.done()) {
            if (!finished_at) finished_at = clock.ms;
            else if (clock.ms - *finished_at >= tail_ms) break;
        }
        sample.pointer_position_valid = true;
        sample.native_cursor_enabled = true;
        sample.original_windowed_display = false;  // 0x44DE0C: retail starts fullscreen, as in the emulator
        sample.original_random = &random;
        sample.click_pulse = click.activity_click;
        const auto frame = session.tick(sample, click.primary_input_click, false, false);
        if (random.state() != last_rand) {
            // [frame, state before, state after]; the draw count is recovered
            // by stepping the CRT LCG (compare.py).
            rand_states << (first_rand ? "" : ",") << "[" << f << "," << last_rand << "," << random.state() << "]";
            first_rand = false;
            last_rand = random.state();
        }
        if (frame.failure) {
            failure = "state " + std::to_string(game.globals().dispatcher.current_state) + " stage " +
                      std::to_string(static_cast<int>(frame.failure->stage)) + ": " + frame.failure->message;
            break;
        }
    }
    std::ofstream out(out_path);
    out << "{\"frames\":" << device.frame << ",\"error\":" << (failure.empty() ? "null" : json_string(failure))
        << ",\"draws\":[" << device.draws.str() << "],\"sounds\":[" << device.sounds.str() << "],\"movies\":["
        << device.movies.str() << "],\"states\":[" << states.str() << "],\"marks\":[" << script.marks.str()
        << "],\"rand\":[" << rand_states.str() << "],\"script_done\":" << (script.done() ? "true" : "false")
        << ",\"state\":" << game.globals().dispatcher.current_state << "}\n";
    std::cout << "frames=" << device.frame << " state=" << game.globals().dispatcher.current_state
              << (failure.empty() ? "" : " error=" + failure) << "\n";
    return failure.empty() ? 0 : 1;
}
