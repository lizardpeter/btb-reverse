#pragma once

#include "btb/bitmap_ref.hpp"
#include "btb/game_flow.hpp"
#include "btb/front_end_ui.hpp"
#include "btb/full_game_menu_actions.hpp"
#include "btb/full_game_pregame.hpp"
#include "btb/full_game_replay_transition.hpp"
#include "btb/full_game_startup_movies.hpp"
#include "btb/player_progress.hpp"
#include "btb/retail_crt_random.hpp"
#include "btb/player_profiles.hpp"
#include "btb/profile_name_entry.hpp"
#include "btb/original_profile_screen.hpp"
#include "btb/original_help2.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace btb::full_game {

// Source-level whole-game activity registry. Each tuple matches a distinct
// pregame/init/run group in retail 0x0042A2C0's 68-state jump table.
enum class ActivityId : std::size_t {
    Herding, Dinosaur, SpudSkate, Maze, Fireworks,
    Squirrel, BobsBand, ParkDesigner, Golf, SpudMaze
};
inline constexpr std::size_t kActivityCount = 10;

struct ActivityEntry {
    ActivityId id{};
    game_flow::State pregame_setup{};
    game_flow::State pregame_update{};
    game_flow::State init{};
    game_flow::State run{};
    const char* module{};
};

inline constexpr std::array<ActivityEntry, kActivityCount> kActivities{{
    {ActivityId::Herding, game_flow::State::HerdingPregameSetup,
        game_flow::State::HerdingPregameUpdate, game_flow::State::HerdingInit,
        game_flow::State::HerdingRun, "herding"},
    {ActivityId::Dinosaur, game_flow::State::DinoPregameSetup,
        game_flow::State::DinoPregameUpdate, game_flow::State::DinoInit,
        game_flow::State::DinoRun, "dino"},
    {ActivityId::SpudSkate, game_flow::State::SpudSkatePregameSetup,
        game_flow::State::SpudSkatePregameUpdate, game_flow::State::SpudSkateInit,
        game_flow::State::SpudSkateRun, "spud_skate"},
    {ActivityId::Maze, game_flow::State::MazePregameSetup,
        game_flow::State::MazePregameUpdate, game_flow::State::MazeInit,
        game_flow::State::MazeRun, "maze"},
    {ActivityId::Fireworks, game_flow::State::FireworksPregameSetup,
        game_flow::State::FireworksPregameUpdate, game_flow::State::FireworksInit,
        game_flow::State::FireworksRun, "fireworks"},
    {ActivityId::Squirrel, game_flow::State::SquirrelPregameSetup,
        game_flow::State::SquirrelPregameUpdate, game_flow::State::SquirrelInit,
        game_flow::State::SquirrelRun, "squirrel"},
    {ActivityId::BobsBand, game_flow::State::BobsBandPregameSetup,
        game_flow::State::BobsBandPregameUpdate, game_flow::State::BobsBandInit,
        game_flow::State::BobsBandRun, "bobs_band"},
    {ActivityId::ParkDesigner, game_flow::State::ParkDesignerPregameSetup,
        game_flow::State::ParkDesignerPregameUpdate, game_flow::State::ParkDesignerInit,
        game_flow::State::ParkDesignerRun, "park_designer"},
    {ActivityId::Golf, game_flow::State::GolfPregameSetup,
        game_flow::State::GolfPregameUpdate, game_flow::State::GolfInit,
        game_flow::State::GolfRun, "golf"},
    {ActivityId::SpudMaze, game_flow::State::SpudMazePregameSetup,
        game_flow::State::SpudMazePregameUpdate, game_flow::State::SpudMazeInit,
        game_flow::State::SpudMazeRun, "spud_maze"},
}};

// Only confirmed table-backed chooser/replay pairs are registered here.
// Instruction/pregame states own additional Bink, voice, and difficulty setup
// and must not be collapsed into a generic menu without source evidence.
struct GenericFrontEndPair {
    game_flow::State setup{};
    game_flow::State update{};
    front_end::Screen screen{};
};
inline constexpr std::array<GenericFrontEndPair, 7> kGenericFrontEndPairs{{
    {game_flow::State::DinoChooserSetup,
     game_flow::State::DinoChooserUpdate,
     front_end::Screen::DinoChooser},
    {game_flow::State::MusicChooserSetup,
     game_flow::State::MusicChooserUpdate,
     front_end::Screen::MusicChooser},
    {game_flow::State::SpudChooserSetup,
     game_flow::State::SpudChooserUpdate,
     front_end::Screen::SpudChooser},
    {game_flow::State::AdventureChooserSetup,
     game_flow::State::AdventureChooserUpdate,
     front_end::Screen::AdventurePlaygroundChooser},
    {game_flow::State::PlayAgainYesNoSetup,
     game_flow::State::PlayAgainYesNoUpdate,
     front_end::Screen::PlayAgainYesNo},
    {game_flow::State::PlayAgainDifficultySetup,
     game_flow::State::PlayAgainDifficultyUpdate,
     front_end::Screen::PlayAgainDifficulty},
    {game_flow::State::FireworksReplayChoiceSetup,
     game_flow::State::FireworksReplayChoiceUpdate,
     front_end::Screen::FireworksEditViewReplay},
}};

[[nodiscard]] constexpr const GenericFrontEndPair*
generic_front_end_pair_for_state(game_flow::State state) noexcept {
    for (const auto& pair : kGenericFrontEndPairs) {
        if (pair.setup == state || pair.update == state) {
            return &pair;
        }
    }
    return nullptr;
}

[[nodiscard]] constexpr const ActivityEntry*
activity_for_state(game_flow::State state) noexcept {
    for (const auto& activity : kActivities) {
        if (state == activity.init || state == activity.run ||
            state == activity.pregame_setup ||
            state == activity.pregame_update) {
            return &activity;
        }
    }
    return nullptr;
}

// Draws and sounds are source-neutral commands for the original shared
// bitmap/DirectSound systems. The host still needs to connect their real
// implementations; this is not an invented alternative renderer.
struct Rect {
    int left{};
    int top{};
    int right{};
    int bottom{};
    friend bool operator==(const Rect&,const Rect&) = default;
};
struct Draw {
    BitmapRef bitmap{};
    int x{};
    int y{};
    std::optional<Rect> source_rectangle{};
    bool color_keyed{};
    // The game frame is 640x480, but some original activities have their
    // own smaller world viewport (Herding: [20,20]..[620,400]).
    // Absent means ordinary full-screen DirectDraw bounds only.
    std::optional<Rect> destination_clip{};
    // Retail Fireworks draws its keyed show border AFTER all movie blits.
    bool after_activity_movie{};
};
enum class AudioOperation {
    StartBackingTrack,
    PlaySampleFile,
    StopBackingTrack,
    StopManagedSounds,
    ManagedSoundId,
    EnsureActivityLoop,
    StopActivityLoop,
    // RunMainGameFlow case 1 (0042A572..0042A673): the one-shot welcome
    // voice 0x12E and, once it has finished, one follow-up chosen by the
    // number of named profiles (Audio::named_profiles).
    RetailProfileIntroduction,
    // BeginLoadingCursorAnimation (00407960) loops the shared
    // data\sound\sting_1_out.wav CSound (0x0051C2B8) while an activity
    // initializes; each activity stops it on its first update.
    StartLoadingSting,
    StopLoadingSting,
};
struct Audio {
    AudioOperation operation{};
    std::string source_asset{};
    int sound_id{-1};
    int priority{};
    int arbitration_class{};
    bool input_interruptible{};
    int named_profiles{};
    // StartBackingTrack only: RunMainGameFlow's menu music (entername.wav,
    // actselectintro.wav) is CSound_Play(0,0) - once; PlayActivityMusicByIndex
    // uses CSound_Play(0,1) - DSBPLAY_LOOPING.
    bool play_once{};
};
struct ProgressMutation {
    progress::Slot slot{};
    std::int32_t value{1};
};

// Source 0x0042E110 gates selection using five *specific* managed voice IDs.
// Never replace an IsSoundIdPlaying(id) query with "any voice playing":
// hover narration (0x135) must not block a click on an empty profile sign.
inline constexpr std::array<int,5> kProfileGateSoundIds{{
    0x12f,0x130,0x131,0x136,0x137
}};

enum class CapturedUnderlay { Help, GlobalMovie, Modal };

// The retail game calls PlayManagedSoundById/StopAllManagedSounds in the
// middle of its frame logic, and CSound_GetFreeBuffer's rand() draws land
// between the game's own draws. Drivers that interleave rand() with voices
// submit those calls here as they happen; the host plans them at once.
class ImmediateAudio {
public:
    virtual ~ImmediateAudio() = default;
    virtual void emit(const Audio& request) = 0;
};

struct ActivityFrameInput {
    int pointer_x{};
    int pointer_y{};
    bool click_pulse{};
    bool managed_sound_playing{};
    // Actual 80-slot DirectSound observations resolved through the original
    // sound-ID reverse map, in kProfileGateSoundIds order.
    std::array<bool,kProfileGateSoundIds.size()> profile_sound_playing{};
    // Sound-manager enable byte +0x7FB (ID 0x12F) before this frame: set
    // until the profile-screen welcome follow-up has been queued. While set,
    // 0042E110 ignores clicks on the five signs.
    bool profile_introduction_pending{};
    bool backing_track_playing{true};
    bool confirmation_resolved{};
    bool confirmation_yes{};
    int elapsed_centiseconds{};
    int frame_delta{1};
    int random_value{};
    // Normalized original directional input byte. Herding's retail
    // mapping is 0x01 Left, 0x02 Right, 0x04 Up, 0x08 Down.
    // Activity-specific providers decide how to consume this input.
    std::uint8_t directional_input_bits{};
    std::array<std::uint8_t,256> keyboard_state{};
    int translated_character{-1};
    bool pointer_button_held{};
    // Physical Bink EOS from the native Win32 decoder, observed before
    // this game's state handler. Never synthesize it from wall time.
    bool original_global_movie_finished{};
    // Original UpdateGlobalBinkMovie checks three separate input pulses when
    // the current sequence/scene-set mode allows a user to dismiss the clip.
    bool original_global_movie_skip_pulse{};
    // Explicit development-only bypass, never a physical EOS observation.
    bool skip_shared_completion_video{};
    // Source IsSoundIdPlaying(349) from the exact managed-slot map AND
    // actual DirectSound GetStatus; not inferred from any-playing.
    bool fireworks_crowd_end_sound_playing{};
    // Physical managed-voice status of 0x331..0x339 at frame entry.
    std::array<bool,9> herding_animal_sound_playing{};
    // A real logical 640x480 pointer sample, rather than the default
    // zero coordinates of headless source fixtures.
    bool pointer_position_valid{};
    // A release is distinct from the first-down pulse for retail 00429C90.
    bool pointer_release_pulse{};
    // Real host reports independent down/held/up events. The portable
    // source fixtures may still inject an already completed click.
    bool menu_release_input{};
    std::optional<std::pair<int,int>> menu_press_position{};
    // Exact physical IsSoundIdPlaying(0x49+difficulty) observations.
    // Source-only fixture drivers can omit them and use aggregate status.
    std::optional<std::array<bool,3>> maze_intro_voice_playing{};
    // Original Squirrel Lofty speech IDs 633..638. Absent only for
    // source-only fixtures; production fills this from DirectSound.
    std::optional<std::array<bool,6>> squirrel_lofty_voice_playing{};
    ImmediateAudio* immediate_audio{};
    // This tick's click pulse came from Space, not the mouse button.
    bool keyboard_click_pulse{};
    // Spud Maze's IsSoundIdPlaying queries: 0x2D0..0x2D5.
    std::optional<std::array<bool,6>> spud_voice_playing{};
    // Pets Corner's IsSoundIdPlaying queries: the grumbles 0x331..0x339.
    std::optional<std::array<bool,9>> herding_grumble_playing{};
    // Original DAT_0044DE0C; supplied by the physical Win32 host.
    // Source fixtures default to the fullscreen branch.
    bool original_windowed_display{};
    // Shared process RNG: only advance when an original call site consumes rand().
    bool physical_help_snapshot_available{};
    retail::OriginalRetailRandom* original_random{};
    // Physical host opts into original software pointer composition.
    bool native_cursor_enabled{};
    [[nodiscard]] int next_original_random() const noexcept {
        return original_random?original_random->next_rand():random_value;
    }
};

struct ActivityFrameOutput {
    // Explicit EnableInputProcessing/DisableInputProcessing (00408440/50)
    // calls inside an activity that does not enable input every frame.
    std::optional<bool> input_processing_gate{};
    std::vector<Draw> draws{};
    std::vector<Audio> audio{};
    std::vector<ProgressMutation> progress_writes{};
    std::optional<int> shared_completion_code{};
    std::optional<std::int32_t> next_outer_state{};
    std::optional<std::int32_t> next_ui_context{};
    std::optional<std::int32_t> next_saved_state{};
    std::optional<std::int32_t> next_replay_class{};
    bool save_and_unload{};
    bool open_yes_no_confirmation{};
    bool open_leave_activity_confirmation{};
    bool open_progress_screen{};
    bool open_options_overlay{};
    bool open_whole_game_quit{};
    bool capture_original_help{};
    std::optional<std::size_t> original_help_background_count{};
    std::optional<std::size_t> original_modal_background_count{};
    std::optional<int> original_volume_percent{};
    std::optional<int> negative_ui_action{};
    std::optional<int> yes_no_context{};
    // Runtime provider failures must not silently submit a partially
    // reconstructed activity frame as if the original game succeeded.
    std::optional<std::string> fatal_error{};
    // Original global Bink (startup sequence, scene-set, pregame intro or
    // Fireworks pre-show) owns the common DirectDraw surface. Do not erase it
    // with an empty activity draw list.
    bool retain_original_global_movie_pixels{};
    // A real post-render, pre-present Win32 print-dialog request. The game
    // must not pretend a paper print or spooler job happened in this model.
    bool request_original_frame_print{};
    // 00407AF0: activities may replace the normal cursor with a source sprite.
    std::optional<Draw> original_cursor_draw{};
    bool suppress_original_default_cursor{};
};

// Native service bridge for the actual retail 0x0042E110 five-sign selector.
// The service records drawing/audio through the same source-game effects
// used by every minigame; it does not execute DirectDraw from the GameRoot.
class NativeProfileScreenDriver : public profiles::ProfileScreenServices {
public:
    [[nodiscard]] virtual bool begin_frame(
        const ActivityFrameInput&,ActivityFrameOutput&,std::string&) = 0;
    [[nodiscard]] virtual bool end_frame(std::string&) = 0;
    [[nodiscard]] virtual std::span<const Rect>
        blue_font_rectangles() const noexcept = 0;
    [[nodiscard]] virtual std::span<const Rect>
        badge_rectangles() const noexcept = 0;
};

// Each activity translates its own original native effects into shared
// commands. The root must not execute an activity without a registered driver.
class FrontEndDriver {
public:
    virtual ~FrontEndDriver() = default;
    // Source-backed pregame menus may have backgrounds selected using
    // retail 0x51C2E4. Reconfigure before each original setup instead
    // of caching the wrong Dino/Spud/Adventure bitmap across sessions.
    virtual void configure_menu_state(const RetailMenuState&) {}
    // Chooser setups only: whether 0x51C314 was set (startup movie opened).
    virtual void arm_chooser_intro(bool) noexcept {}
    [[nodiscard]] virtual bool initialize(
        const progress::Record& current_profile,
        progress::FinaleGate& finale_gate,
        std::string& error) = 0;
    virtual void synchronize_finale_gate(progress::FinaleGate gate) noexcept = 0;
    [[nodiscard]] virtual ActivityFrameOutput advance(
        const ActivityFrameInput& input) = 0;
};

class ActivityDriver {
public:
    virtual ~ActivityDriver() = default;
    // Optional recovered pregame/menu-selected runtime state. Existing
    // standalone activities need no new constructor or fixed subgame args.
    virtual void configure_menu_state(const RetailMenuState&) noexcept {}
    // Some original initializers branch on the live DAT_0044DE0C value.
    virtual void configure_display_mode(bool) noexcept {}
    // The frame input current when the original initializer runs (its
    // GetSystemTime and cursor reads).
    virtual void observe_init_input(const ActivityFrameInput&) noexcept {}
    [[nodiscard]] virtual bool initialize(
        int player_index, std::string& error) = 0;
    [[nodiscard]] virtual ActivityFrameOutput advance(
        const ActivityFrameInput& input) = 0;
    [[nodiscard]] virtual bool unload(std::string& error) = 0;
    // Recovered native activity exit and modal redraw hooks. Only drivers
    // with a source-backed implementation opt in.
    virtual bool request_confirmed_leave() noexcept {return false;}
    // 004084B0 only sets generic back/help bits for the normal cursor.
    virtual bool shared_back_available() const noexcept {return true;}
    virtual bool shared_back_starts_replay() const noexcept {return false;}
    virtual bool shared_help_available() const noexcept {return shared_back_available();}
    virtual bool resume_fireworks_replay(bool,ActivityFrameOutput&,std::string& error) {
        error="active activity has no Fireworks replay service";return false;
    }
    virtual bool static_help_region_allowed(int) const noexcept {return true;}
    virtual bool redraw_confirmation_background(ActivityFrameOutput&,std::string&) {return false;}
};

struct GameGlobals {
    game_flow::DispatcherInput dispatcher{};
    std::array<progress::Record, progress::kPlayerCount> player_progress{};
    profiles::ProfileTable profile_metadata{};
    std::optional<int> active_profile{};
    progress::FinaleGate finale_gate{};
    int shared_completion_code{-1}; // 0x00446F38: -1 idle, -2 playing
    int shared_movie_return_state{-1}; // independent 0x00446CE8
    RetailMenuState menu{};
    std::int32_t retained_herding_difficulty{}; // 0x51C340
    // 0x51C32C. Read only by the four chooser setups (0042ACC1, 0042B15F,
    // 0042B7A6, 0042C384): clear means play the activity's startup Bink
    // (and then the chooser's intro voice); set means skip both. Written by
    // every route that leaves for/returns from a chooser-backed activity.
    bool chooser_movie_skip_latch{};
    int ui_context{};
    bool input_pulse{};
};

enum class FrameKind {
    InactiveProfile,
    Intercept,
    FrontEndRequiresAdapter,
    ActivityRequiresAdapter,
    FrontEndInitialized,
    FrontEndUpdated,
    FrontEndFailed,
    ActivityInitialized,
    ActivityUpdated,
    ActivityFailed,
    StateNoOp,
    InvalidState,
};

struct GameFrame {
    FrameKind kind{FrameKind::StateNoOp};
    game_flow::DispatcherStep dispatch{};
    std::optional<ActivityId> activity{};
    ActivityFrameOutput effects{};
    std::optional<RetailMenuAction> menu_action{};
    std::optional<RetailPregameAction> pregame_action{};
    bool requires_original_walkthrough_host{};
    std::optional<int> original_walkthrough_index{};
    std::optional<std::size_t> original_pregame_backdrop_slot{};
    std::optional<int> original_global_intro_movie_index{};
    // Retail 0x0042A240 opens sceneset.bik by path, outside startupmovie.txt.
    std::optional<std::string> original_scene_set_movie_path{};
    std::optional<std::string> original_startup_sequence_movie_path{};
    std::optional<std::string> original_completion_movie_path{};
    bool close_original_global_movie{};
    std::optional<ReplayPreparationPlan> replay_preparation{};
    std::string error{};
    bool clear_input_pulse{};
    bool state_changed{};
    bool profile_saved{};
    bool clear_translated_character{};
};

// This is the shared source-level coordinator for ten native activities.
// It does not synthesize their pregame/chooser UI or invent transitions for
// unavailable modules. The dispatch result remains observable on every frame.
class GameRoot {
public:
    [[nodiscard]] const GameGlobals& globals() const noexcept { return globals_; }
    // Retail global 0x0043ED14, read by PollDirectInputAndUpdateState after
    // the game-flow update to decide whether a click plays Data\ui\click.wav.
    [[nodiscard]] bool input_processing_gate() const noexcept { return input_processing_gate_; }
    [[nodiscard]] GameGlobals& globals() noexcept { return globals_; }

    void install(ActivityId id, std::unique_ptr<ActivityDriver> driver);
    void install_activity_select(std::unique_ptr<FrontEndDriver> driver);
    void install_profile_screen(
        std::unique_ptr<NativeProfileScreenDriver> driver);
    [[nodiscard]] bool install_generic_front_end_pair(
        game_flow::State setup_state,
        std::unique_ptr<FrontEndDriver> driver);
    [[nodiscard]] bool install_pregame_front_end_pair(
        game_flow::State setup_state,
        std::unique_ptr<FrontEndDriver> driver);
    [[nodiscard]] bool select_profile(int index) noexcept;
    [[nodiscard]] bool configure_startup_video_sequence(
        std::span<const OriginalVideoSequenceEntry> entries,
        std::string& error);
    // Non-retail --skip-bink mode: skip the intro sequence, not profile setup.
    void skip_startup_video_sequence() noexcept;
    [[nodiscard]] bool configure_completion_movies(std::istream&,std::string&);
    [[nodiscard]] bool configure_credits(std::istream&,std::string&);
    [[nodiscard]] bool configure_options(std::istream&,std::string&);
    [[nodiscard]] bool configure_contextual_help(std::istream&,std::string&);
    // Original window-menu commands 0x9c41 (Options) and 0x3e9 (Exit).
    [[nodiscard]] bool request_window_options() noexcept;
    [[nodiscard]] bool window_options_requested() const noexcept {return window_options_pending_;}
    [[nodiscard]] bool accepts_native_name_input() const noexcept {
        return name_entry_&&name_entry_phase_==2&&!name_entry_->awaiting_accept_voice&&
            !contextual_help_.active&&!globals_.dispatcher.options_active&&
            globals_.dispatcher.shutdown_phase==application::ShutdownPhase::Running;
    }
    void request_window_credits() noexcept;
    [[nodiscard]] bool load_profile_files(
        const std::filesystem::path& directory,
        std::string& error);
    [[nodiscard]] bool save_profile_files(
        const std::filesystem::path& directory,
        std::string& error) const;
    void configure_profile_directory(std::filesystem::path directory) {
        profile_directory_ = std::move(directory);
    }
    void set_outer_state(game_flow::State state) noexcept;
    void begin_original_help(help::State&,bool name_popup,bool progress_screen,help::Services&);
    [[nodiscard]] bool delete_profile(int index);
    // Supplies the original loaddata/fontdatablue.txt rectangles. The
    // five-sign selector still owns deciding which profile to create.
    [[nodiscard]] bool begin_profile_name_entry(
        int index,std::span<const Rect> blue_font_rectangles,
        std::span<const Rect> fonttools_badge_rectangles);
    // Invokes original 0042E110 against the ONE live profile/progress table.
    // Providers perform the required original rendering/audio/help/I/O calls.
    void update_original_profile_screen(profiles::ProfileScreenState&,
        const profiles::ProfileScreenInput&,profiles::ProfileScreenServices&);
    [[nodiscard]] GameFrame advance(const ActivityFrameInput& input);
    [[nodiscard]] bool unload_current(std::string& error);

private:
    [[nodiscard]] GameFrame advance_profile_name_entry(
        const ActivityFrameInput&,GameFrame);
    void apply_effects(const ActivityFrameOutput& output);
    std::vector<Draw> modal_background_{};
    std::optional<bool> pending_modal_choice_{};
    int modal_hover_{-1},modal_armed_{-1};
    bool shared_back_hover_{};
    bool pending_confirmed_leave_{};
    bool progress_intro_pending_{},progress_back_hover_{},progress_help_hover_{};
    int progress_hover_slot_{-1};
    bool quit_voice_pending_{},options_voice_pending_{},window_options_pending_{};
    int options_x_{},options_y_{},slider_left_{},slider_right_{};
    int volume_percent_{80};
    bool options_configured_{};
    std::vector<Draw> last_presentable_draws_{};
    std::vector<BitmapRef> credits_{};  // registered when credits.txt is read
    std::size_t credit_index_{};
    int credit_start_cs_{};
    [[nodiscard]] GameFrame advance_impl(const ActivityFrameInput&);
    help::State contextual_help_{};
    bool help_configured_{},help_hover_{};
    int help_exit_delay_{};
    std::vector<Draw> help_background_{};
    void consume_menu_action(
        game_flow::State update,
        GameFrame& result);
    void consume_pregame_action(
        game_flow::State update,
        GameFrame& result) noexcept;
    std::array<std::unique_ptr<ActivityDriver>, kActivityCount> drivers_{};
    std::unique_ptr<FrontEndDriver> activity_select_driver_{};
    std::unique_ptr<NativeProfileScreenDriver> profile_screen_driver_{};
    profiles::ProfileScreenState profile_screen_state_{};
    std::array<std::unique_ptr<FrontEndDriver>,game_flow::kStateCount>
        generic_front_end_drivers_{};
    std::array<bool,game_flow::kStateCount>
        generic_front_end_initialized_{};
    bool activity_select_initialized_{};
    std::optional<ActivityId> initialized_activity_{};
    GameGlobals globals_{};
    std::filesystem::path profile_directory_{};
    std::optional<profiles::NameEntryState> name_entry_{};
    std::vector<Rect> name_entry_blue_font_{};
    std::array<Rect,6> name_entry_badges_{};
    int name_entry_phase_{};
    int name_entry_blink_{};
    // Open only once on state 0x41, then wait for real native Bink EOS.
    bool scene_set_movie_opened_{};
    std::vector<std::string> completion_movies_{};
    bool shared_movie_opened_{};
    std::vector<OriginalVideoSequenceEntry> startup_video_sequence_{};
    std::size_t startup_video_index_{};
    bool startup_video_opened_{};
    bool profile_intro_music_pending_{};
    bool input_processing_gate_{true};  // 0x0043ED14, InitializeDirectInput sets 1
    bool loading_sting_playing_{};
    void update_input_processing_gate(const GameFrame& frame) noexcept;
};

} // namespace btb::full_game
