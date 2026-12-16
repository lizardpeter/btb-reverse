#include "btb/full_game_fireworks.hpp"
#include "btb/fireworks_certificate_native.hpp"
#include "btb/original_asset_resolver.hpp"

#include <array>
#include <cstdint>
#include <exception>
#include <fstream>
#include <string_view>
#include <system_error>

namespace btb::full_game {
namespace {

constexpr std::string_view kGraph = "Data\\SubGameFirework\\graph\\";
constexpr std::array<std::string_view, 12> kTypeBitmaps{{
    "red_airbom_01.bmp", "small_green_01.bmp", "medium_red_01.bmp",
    "blue_large_01.bmp", "red_large_01.bmp", "medium_green_01.bmp",
    "small_blue_01.bmp", "blue_airbom_01.bmp", "red_candel_01.bmp",
    "red_spiner_01.bmp", "green_spiner_01.bmp", "blue_candel_01.bmp"
}};
// The twelve firework type surfaces, registered once.
BitmapRef type_bitmap(std::size_t type) {
    static BitmapTable table;
    return table.get(0, type, [&] { return std::string(kGraph) + std::string(kTypeBitmaps[type]); });
}

[[nodiscard]] bool strict_hit(
    const fireworks::Recti& rect, int x, int y) noexcept {
    return x > rect.left && x < rect.right &&
           y > rect.top && y < rect.bottom;
}

[[nodiscard]] std::uint32_t nonnegative_roll(int value) noexcept {
    return static_cast<std::uint32_t>(value) & 0x7fffffffU;
}

void append_sound(ActivityFrameOutput& output, int id,
                  int priority = 50, int kind = 1) {
    if (id >= 0) {
        output.audio.push_back({
            AudioOperation::ManagedSoundId, {}, id, priority, kind
        });
    }
}

} // namespace

bool FireworksDriver::initialize(int player_index, std::string& error) {
    if (initialized()) {
        error = "Fireworks already initialized; unload before reentry";
        return false;
    }
    if (player_index < 0 ||
        player_index >= static_cast<int>(progress::kPlayerCount)) {
        error = "Fireworks player index outside five retail profiles";
        return false;
    }

    std::ifstream placements(
        original_data_dir_ / "graph" / "fireworks.txt");
    std::ifstream palette(
        original_data_dir_ / "graph" / "fireworkboxes.txt");
    if (!placements || !palette) {
        error = "cannot open original Fireworks graph rectangle tables";
        return false;
    }

    try {
        auto candidate_layout = fireworks::parse_layout(placements, palette);
        fireworks::Sequence candidate_sequence;
        const auto name = fireworks::retail_grid_filename(
            static_cast<std::size_t>(player_index));
        const auto file = save_dir_ / std::string(name);

        // The first run has no player-specific file. Any existing file
        // must be the authentic 72-byte little-endian signed-int layout.
        std::error_code ec;
        const bool exists = std::filesystem::exists(file, ec);
        if (ec) {
            error = "cannot inspect Fireworks profile save: " + ec.message();
            return false;
        }
        if (exists) {
            std::ifstream input(file, std::ios::binary);
            if (!input) {
                error = "cannot open existing Fireworks profile layout";
                return false;
            }
            if (!candidate_sequence.load_retail_grid(
                    fireworks::read_retail_grid(input))) {
                error = "existing Fireworks layout has invalid cell types";
                return false;
            }
        }

        layout_ = std::move(candidate_layout);
        sequence_ = std::move(candidate_sequence);
        editor_ = fireworks::EditorRuntimeState{};
        player_index_ = player_index;
        awaiting_delete_confirmation_ = false;
        intro_audio_stage_=1;
        pre_show_movie_open_ = false;
        movie_bank_open_ = false;
        show_runtime_.reset();
        show_started_centiseconds_ = 0;
        certificate_state_={};
        error.clear();
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

Draw FireworksDriver::convert_draw(
    const fireworks::EditorDrawCommand& command) const {
    Draw result;
    result.x = command.x;
    result.y = command.y;
    result.color_keyed = command.color_keyed;

    switch (command.kind) {
    case fireworks::EditorRenderKind::Background:
        result.bitmap = bitmap<"Data\\SubGameFirework\\graph\\Bk_01e.bmp">();
        break;
    case fireworks::EditorRenderKind::Firework:
        if (command.firework_type) {
            const auto id = static_cast<int>(*command.firework_type);
            if (fireworks::original_firework_type_valid(id)) {
                result.bitmap = type_bitmap(static_cast<std::size_t>(id));
            }
        }
        break;
    case fireworks::EditorRenderKind::Actor:
        if (command.actor) {
            result.bitmap = *command.actor == fireworks::PlacementActorChannel::Bob
                 ? bitmap<"Data\\SubGameFirework\\graph\\bobsprite1_8bit.bmp">() : bitmap<"Data\\SubGameFirework\\graph\\wendysprite8_bit.bmp">();
        }
        if (command.source_rect) {
            const auto& rect = *command.source_rect;
            result.source_rectangle =
                Rect{rect.left, rect.top, rect.right, rect.bottom};
        }
        break;
    case fireworks::EditorRenderKind::MiddleOverlay:
        result.bitmap = bitmap<"Data\\SubGameFirework\\graph\\middle.bmp">();
        break;
    case fireworks::EditorRenderKind::BottomOverlay:
        result.bitmap = bitmap<"Data\\SubGameFirework\\graph\\bottom.bmp">();
        break;
    }
    return result;
}

std::optional<Draw> FireworksDriver::control_overlay(
    const fireworks::EditorControlOutput& control) {
    if (!control.surface) return std::nullopt;
    BitmapRef art{};
    switch (*control.surface) {
    case fireworks::EditorControlSurface::DeleteAllHover:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkdeleteallred.bmp">(); break;
    case fireworks::EditorControlSurface::DeleteAllPressed:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkdeletealldep.bmp">(); break;
    case fireworks::EditorControlSurface::DeleteHover:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkdeletered.bmp">(); break;
    case fireworks::EditorControlSurface::DeletePressed:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkdeletedep.bmp">(); break;
    case fireworks::EditorControlSurface::PlayHover:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkplayred.bmp">(); break;
    case fireworks::EditorControlSurface::PlayPressed:
        art = bitmap<"Data\\SubGameFirework\\graph\\fireworkplaydep.bmp">(); break;
    }
    return Draw{art, control.surface_x, control.surface_y, std::nullopt, true};
}

ActivityFrameOutput FireworksDriver::advance(
    const ActivityFrameInput& input) {
    ActivityFrameOutput output;
    if (!layout_) {
        output.fatal_error = "Fireworks editor advanced without initialization";
        return output;
    }

    using fireworks::InternalState;
    auto state = editor_.internal_state;
    // 00413F10's entry preamble starts original music index 4 and
    // input-interruptible Bob 861, then Wendy 898 after real voice EOS.
    // A Play click in that interval must wait for the second voice too.
    bool queued_intro_voice=false;
    if(intro_audio_stage_==1) {
        output.audio.push_back({AudioOperation::StartBackingTrack,
                                "Data/music/grandopening.wav"});
        output.audio.push_back({AudioOperation::StopManagedSounds});
        output.audio.push_back({AudioOperation::ManagedSoundId,{},861,50,1,true});
        intro_audio_stage_=2;queued_intro_voice=true;
    }else if(intro_audio_stage_==2&&!input.managed_sound_playing){
        output.audio.push_back({AudioOperation::ManagedSoundId,{},898,50,1,true});
        intro_audio_stage_=0;queued_intro_voice=true;
    }
    const auto draw_original_editor = [&]() {
        const auto frame = fireworks::run_retail_editor_frame(
            editor_,sequence_,*layout_,input.pointer_x,input.pointer_y);
        output.draws.reserve(frame.draw_commands.size()+1);
        for(const auto& draw:frame.draw_commands)
            output.draws.push_back(convert_draw(draw));
        if(editor_.cursor.kind==fireworks::EditorCursorKind::Delete)
            output.original_cursor_draw=Draw{bitmap<"Data/SubGameDYP/delcurs.bmp">(),input.pointer_x,input.pointer_y,std::nullopt,true};
        else if(editor_.cursor.kind==fireworks::EditorCursorKind::FireworkType&&editor_.cursor.firework_type){
            const auto type=static_cast<std::size_t>(*editor_.cursor.firework_type);
            if(type<kTypeBitmaps.size())output.original_cursor_draw=Draw{type_bitmap(type),input.pointer_x,input.pointer_y,std::nullopt,true};
        }
        for(const auto& tick:frame.placement_ticks)
            if(tick.sound_id)append_sound(output,*tick.sound_id);
    };

    // Retail state 14 redraws while any managed voice (including Play 880)
    // is still active. Only once the real DirectSound observation goes idle
    // does it open the original disk Bink and advance to state 15.
    // No clock, inferred audio status, or synthetic EOS shortcut.
    if(state == InternalState::PreShowMovieSetup) {
        if(queued_intro_voice||!fireworks::should_open_pre_show_movie(
                input.managed_sound_playing)) {
            draw_original_editor();
            return output;
        }
        if(!open_pre_show_movie_ || !cancel_pre_show_movie_) {
            output.fatal_error=
                "original Fireworks pre-show Bink open/close provider is unavailable";
            return output;
        }
        const auto movie=original_data_dir_.parent_path()/
            "movies"/"fireworkcomplete.bik";
        std::string error;
        if(!open_pre_show_movie_(movie,error)) {
            output.fatal_error=error.empty()
                ? "original fireworkcomplete.bik could not open" : error;
            return output;
        }
        pre_show_movie_open_=true;
        output.input_processing_gate=false;  // 004142BD DisableInputProcessing
        output.audio.push_back({AudioOperation::StopBackingTrack});
        editor_.internal_state=InternalState::PreShowMoviePlayback;
        // The native renderer clears the now-empty editor surface as retail
        // does before drawing the original Bink frames on later ticks.
        return output;
    }
    if(state == InternalState::PreShowMoviePlayback) {
        if(!input.original_global_movie_finished) {
            // The real Bink device already copied the image into its
            // DirectDraw target before the game-state dispatch.
            output.retain_original_global_movie_pixels=true;
            return output;
        }
        // The original global Bink service has already BinkClosed on
        // true EOS. No extra activity-owned close should affect a later movie.
        pre_show_movie_open_=false;
        output.input_processing_gate=true;  // 004142F4 EnableInputProcessing
        const auto finish=fireworks::pre_show_movie_completion_action();
        editor_.internal_state=finish.next_state;
        if(finish.stop_all_managed_sounds)
            output.audio.push_back({AudioOperation::StopManagedSounds});
        output.audio.push_back({
            AudioOperation::ManagedSoundId,{},finish.sound_id,
            finish.sound_priority,finish.arbitration_class,
            finish.mark_sound_slot_input_interruptible
        });
        // State 8 must subsequently load the authentic 23-movie bank. This
        // transition alone does not pretend the authored show is complete.
        return output;
    }
    if(state == InternalState::ShowSetup) {
        if(!open_movie_bank_ || !close_movie_bank_) {
            output.fatal_error=
                "original Fireworks 23-movie bank provider unavailable";
            return output;
        }
        std::string error;
        if(!open_movie_bank_(original_data_dir_,error)) {
            output.fatal_error=error.empty()
                ? "original Fireworks 23-movie bank cannot load" : error;
            return output;
        }
        movie_bank_open_=true;
        // Original 0x00413F10 state 8 always calls StopAllManagedSounds
        // before entering state 9; the state-15 voice ID 142 must not
        // continue underneath the authored fireworks and crowd audio.
        output.audio.push_back({AudioOperation::StopManagedSounds});
        // 00411C80 creates tune.wav; 00413F10 state 8 loops it, and
        // 00413450 resets/stops it on the certificate transition.
        // The original installed EXE has tune.wav adjacent; the retail
        // CD's Exe directory contains that same asset.
        const OriginalAssetResolver assets(original_data_dir_.parent_path().parent_path());
        const auto tune=assets.resolve("tune.wav").found()?"tune.wav":"Exe/tune.wav";
        output.audio.push_back({AudioOperation::StartBackingTrack,tune});
        show_runtime_.reset();
        show_started_centiseconds_=input.elapsed_centiseconds;
        editor_.internal_state=InternalState::ShowPlayback;
        return output;
    }
    if(state == InternalState::ShowPlayback) {
        if(!movie_bank_open_ || !advance_show_frame_) {
            output.fatal_error=
                "Fireworks show lacks the original decoder/compositor";
            return output;
        }
        fireworks::ShowFrameInput physical{};
        const auto elapsed=static_cast<std::int64_t>(
            input.elapsed_centiseconds)-
            static_cast<std::int64_t>(show_started_centiseconds_);
        physical.elapsed_ticks=static_cast<std::int32_t>(
            elapsed<0?0:elapsed>2147483647LL?2147483647LL:elapsed);
        physical.any_managed_sound_playing=input.managed_sound_playing;
        // Physical per-ID status from recovered IsSoundIdPlaying(349),
        // including the real DirectSound slot GetStatus observations.
        physical.crowd_end_sound_playing=
            input.fireworks_crowd_end_sound_playing;
        if(original_random_ && show_runtime_.crowd_phase()<3 &&
           !input.managed_sound_playing) {
            physical.random_chance_roll_0_to_9=
                original_random_->next_rand()%10;
            if(physical.random_chance_roll_0_to_9==0)
                physical.random_variant_roll_0_to_24=
                    original_random_->next_rand()%25;
        }
        fireworks::ShowFrameOutput decisions{};
        std::string error;
        if(!advance_show_frame_(
                sequence_,show_runtime_,physical,decisions,error)) {
            output.fatal_error=error.empty()
                ? "original Fireworks Bink show frame could not decode"
                : error;
            return output;
        }
        if(decisions.stop_all_before_sound)
            output.audio.push_back({AudioOperation::StopManagedSounds});
        if(decisions.sound_id) {
            append_sound(output,*decisions.sound_id,
                         decisions.sound_priority,
                         decisions.sound_arbitration_class);
        }
        if(decisions.stop_all_for_certificate)
            output.audio.push_back({AudioOperation::StopManagedSounds});
        if(decisions.enter_certificate) {
            output.audio.push_back({AudioOperation::StopBackingTrack});
            editor_.internal_state=InternalState::Certificate;
        }
        // The original authored-show background is NOT the editor's
        // Bk_01e.bmp. Its verified registered DD7 surface is 0x0050AB10.
        // Render this opaque 640x480 retail bitmap before the separately
        // queued 23-Bink effect/crowd overlays.
        output.draws.push_back({
            bitmap<"Data\\SubGameFirework\\graph\\BK_01v.bmp">(),
            0,0,std::nullopt,false
        });
        // 004115C0 loads this keyed full-screen border; 00413450 draws
        // it after the crowd, authored movies and top-middle stream.
        output.draws.push_back({bitmap<"Data/SubGameFirework/minimised.bmp">(),0,0,
            std::nullopt,true,std::nullopt,true});
        // Render_ordered clears the normal DD7 backbuffer; the native
        // game device then blits exactly the queued decoded effect movies
        // in original crowd/active/topmiddle source order.
        return output;
    }
    if(state == InternalState::Certificate) {
        if(!certificate_profile_) {
            output.fatal_error=
                "original selected-profile glyph/badge service unavailable";
            return output;
        }
        profiles::ProfileInfo profile{};
        std::span<const Rect> font{};
        std::string error;
        if(!certificate_profile_(player_index_,profile,font,error)) {
            output.fatal_error=error.empty()
                ? "original certificate profile metadata unavailable" : error;
            return output;
        }
        if(!fireworks::render_original_certificate(
                profile,font,output,error)) {
            output.fatal_error=error;
            return output;
        }
        fireworks::CertificateInteractionInput buttons{};
        buttons.mouse_x=input.pointer_x;
        buttons.mouse_y=input.pointer_y;
        buttons.click_active=input.click_pulse;
        buttons.any_managed_sound_playing=input.managed_sound_playing;
        // Source requests the CRT random stream only after the real
        // voice-busy gate, the hover hit and its one-shot latch.
        if(!buttons.click_active &&
           !fireworks::certificate_print_hit(
               buttons.mouse_x,buttons.mouse_y) &&
           !buttons.any_managed_sound_playing &&
           !certificate_state_.random_voice_latched &&
           original_random_) {
            buttons.candidate_random_mod_8=original_random_->next_rand()%8;
            // The executable draws a second independent roll only when
            // the first candidate differs from the stored candidate.
            if(fireworks::certificate_random_voice_sound_id(
                   buttons.candidate_random_mod_8)!=
               certificate_state_.last_random_candidate_id)
                buttons.playback_random_mod_8=original_random_->next_rand()%8;
        }
        auto decision=fireworks::update_certificate_interaction(
            certificate_state_,buttons);
        certificate_state_=decision.state;
        if(fireworks::certificate_print_hit(
               input.pointer_x,input.pointer_y) &&
           !input.click_pulse)
            fireworks::draw_original_certificate_print_hover(output,false);
        if(decision.sound_id)
            append_sound(output,*decision.sound_id,
                decision.sound_priority,decision.sound_arbitration_class);
        if(decision.stop_all_managed_sounds)
            output.audio.push_back({AudioOperation::StopManagedSounds});
        if(decision.action==
           fireworks::CertificateActionKind::PrintCurrentFrame) {
            // Original 0x00409730 prints the *composited* current
            // backbuffer. Request the host printer AFTER the DD7 draws
            // and BEFORE Flip/Blt. Cancellation stays inside Win32 print
            // dialog and cannot become a fake certificate completion.
            // Source 0x004138A0 does NOT draw the hover sprite here.
            // It blits the registered original 00508AD0 printbar.bmp
            // at (0,0), then exports THAT composed DD7 backbuffer.
            output.draws.push_back({
                bitmap<"Data/ui/printbar.bmp">(),0,0,std::nullopt,true
            });
            output.request_original_frame_print=true;
        }
        return output;
    }
    if(state != InternalState::Editor &&
       state != InternalState::DeleteSelected &&
       state != InternalState::EditorDragRelease) {
        output.fatal_error =
            "Fireworks show/preview/certificate requires original "
            "23-movie Bink bank; refusing synthetic completion";
        return output;
    }

    if (awaiting_delete_confirmation_ && input.confirmation_resolved) {
        if (input.confirmation_yes) {
            (void)fireworks::apply_delete_all_confirmation(
                editor_, sequence_, true);
        }
        awaiting_delete_confirmation_ = false;
    }

    const auto control = fireworks::update_editor_controls(
        editor_,
        {input.pointer_x, input.pointer_y, input.click_pulse,
         input.pointer_button_held, input.click_pulse});
    if (control.sound_id) {
        append_sound(output, *control.sound_id, 90, 1);
    }
    if (control.open_yes_no_confirmation) {
        awaiting_delete_confirmation_ = true;
        output.open_yes_no_confirmation = true;
        output.yes_no_context = control.confirmation_context;
    }

    // The 33-entry hit table is ordered: 18 grid cells, 12 palette
    // entries, then the three controls processed above.
    if (input.click_pulse &&
        (editor_.internal_state == InternalState::Editor ||
         editor_.internal_state == InternalState::DeleteSelected)) {
        for (std::size_t i = 0; i < 30; ++i) {
            const auto& region = layout_->interactive_regions[i];
            if (!strict_hit(region.rect, input.pointer_x, input.pointer_y)) {
                continue;
            }
            if (i < fireworks::kTimelineSlots) {
                const auto row = i / fireworks::kTimelineColumns;
                const auto column = i % fireworks::kTimelineColumns;
                if (editor_.internal_state == InternalState::DeleteSelected) {
                    (void)sequence_.remove(row, column);
                } else {
                    // 004126F0: the first twelve regions require Bob's
                    // state-1 latch; the last six require Wendy's.
                    // Clicking an occupied cell with the normal cursor
                    // picks up that exact type instead of replacing it.
                    const auto channel=fireworks::placement_actor_for_row(row);
                    auto& actor=editor_.actor_states[fireworks::placement_actor_index(channel)];
                    if(editor_.cursor.kind==fireworks::EditorCursorKind::Normal) {
                        if(const auto existing=sequence_.remove(row,column)) {
                            editor_.selected_type=*existing;
                            editor_.cursor={fireworks::EditorCursorKind::FireworkType,*existing};
                            actor=fireworks::PlacementActorState::PaletteLatched;
                        }
                        break;
                    }
                    const bool large=static_cast<int>(editor_.selected_type)<8;
                    if(editor_.cursor.kind!=fireworks::EditorCursorKind::FireworkType||
                       actor!=fireworks::PlacementActorState::PaletteLatched||
                       large!=(row<2))break;
                    (void)fireworks::begin_placement_region_action(
                        sequence_, row, column);
                    const auto result = fireworks::complete_placement_release(
                        editor_, sequence_, row, column,
                        original_random_?original_random_->next_rand()%4:static_cast<int>(nonnegative_roll(input.random_value) % 4));
                    if (result.sound_id) append_sound(output, *result.sound_id);
                }
            } else if (editor_.internal_state == InternalState::Editor) {
                // Source hit-test does not admit a new palette selection
                // while either actor is carrying or committing.
                if(editor_.actor_states[0]!=fireworks::PlacementActorState::Idle||
                   editor_.actor_states[1]!=fireworks::PlacementActorState::Idle)break;
                const auto palette = fireworks::process_palette_action(
                    editor_, static_cast<fireworks::FireworkType>(i - 18),
                    original_random_?original_random_->next_rand()%5:static_cast<int>(nonnegative_roll(input.random_value) % 5));
                if (palette.begin.sound_id) {
                    append_sound(output, *palette.begin.sound_id);
                }
            }
            break;
        }
    }

    draw_original_editor();
    if (const auto overlay = control_overlay(control)) {
        output.draws.push_back(*overlay);
    }
    return output;
}

bool FireworksDriver::resume_fireworks_replay(
    bool view,ActivityFrameOutput& output,std::string& error) {
    if(!initialized()||!shared_back_starts_replay()) {
        error="Fireworks replay requires retained show or certificate state";
        return false;
    }
    if(movie_bank_open_) {
        if(!close_movie_bank_) {error="Fireworks replay bank close unavailable";return false;}
        close_movie_bank_();movie_bank_open_=false;
    }
    // The authored 18-cell layout is retained. Retail state 43 writes
    // 8 for Play or 0 for Edit; Play does not rerun the pre-show clip.
    editor_=fireworks::EditorRuntimeState{};
    editor_.internal_state=view?fireworks::InternalState::ShowSetup:fireworks::InternalState::Editor;
    show_runtime_.reset();certificate_state_={};
    awaiting_delete_confirmation_=false;
    intro_audio_stage_=0;
    if(!view)output.audio.push_back({AudioOperation::StartBackingTrack,
                                    "Data/music/grandopening.wav"});
    error.clear();return true;
}

bool FireworksDriver::unload(std::string& error) {
    if (!layout_) {
        error.clear();
        return true;
    }
    // Leaving during original state-15 playback must release its real
    // x86 Bink handle. Otherwise the shared movie service would keep
    // decoding over the next native menu after Fireworks was unloaded.
    if (pre_show_movie_open_) {
        if (!cancel_pre_show_movie_) {
            error="cannot release active original Fireworks Bink decoder";
            return false;
        }
        cancel_pre_show_movie_();
        pre_show_movie_open_=false;
    }
    if(movie_bank_open_) {
        if(!close_movie_bank_) {
            error="cannot release original Fireworks 23-movie bank";
            return false;
        }
        close_movie_bank_();
        movie_bank_open_=false;
    }

    std::error_code ec;
    std::filesystem::create_directories(save_dir_, ec);
    if (ec) {
        error = "cannot create Fireworks save directory: " + ec.message();
        return false;
    }

    const auto name = fireworks::retail_grid_filename(
        static_cast<std::size_t>(player_index_));
    std::ofstream output(save_dir_ / std::string(name),
                         std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "cannot open Fireworks save layout for writing";
        return false;
    }
    try {
        fireworks::write_retail_grid(output, sequence_.retail_grid());
        output.flush();
        if (!output) {
            error = "cannot flush 72-byte Fireworks layout";
            return false;
        }
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }

    layout_.reset();
    sequence_.clear();
    editor_ = fireworks::EditorRuntimeState{};
    player_index_ = -1;
    awaiting_delete_confirmation_ = false;
    intro_audio_stage_=1;
    pre_show_movie_open_=false;
    movie_bank_open_=false;
    show_runtime_.reset();
    show_started_centiseconds_=0;
    certificate_state_={};
    error.clear();
    return true;
}

} // namespace btb::full_game
