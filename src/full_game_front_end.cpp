#include "btb/full_game_front_end.hpp"
#include "btb/retail_crt_random.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace btb::full_game {

GenericUiCatalog GenericUiCatalog::load(
    const std::filesystem::path& directory) {

    std::ifstream counts_file(
        directory / "NumUiHotArea.txt");
    std::ifstream areas_file(
        directory / "uiHotArea.txt");
    std::ifstream replacement_file(
        directory / "uiHotAreaReplace.txt");
    if (!counts_file || !areas_file || !replacement_file) {
        throw std::runtime_error(
            "missing original loaddata UI tables "
            "(NumUiHotArea, uiHotArea, uiHotAreaReplace)");
    }

    GenericUiCatalog data;
    data.counts = front_end::parse_hot_area_counts(counts_file);
    data.hot_areas = front_end::parse_hot_areas(areas_file);
    data.replacements =
        front_end::parse_replacement_table(replacement_file);

    std::string error;
    if (!data.validate(error)) {
        throw std::runtime_error(error);
    }
    return data;
}

bool GenericUiCatalog::validate(std::string& error) const {
    if (counts.size() != front_end::kScreenCount ||
        hot_areas.size() != front_end::kScreenCount ||
        replacements.size() != front_end::kScreenCount) {
        error = "original front-end UI tables do not contain 12 screens";
        return false;
    }
    for (std::size_t i = 0; i < front_end::kScreenCount; ++i) {
        if (counts[i] != front_end::kRetailHotAreaCounts[i] ||
            counts[i] < 0 ||
            hot_areas[i].areas.size() !=
                static_cast<std::size_t>(counts[i]) ||
            replacements[i].records.size() !=
                static_cast<std::size_t>(counts[i])) {
            error = "front-end UI table counts disagree at screen " +
                    std::to_string(i);
            return false;
        }
    }
    error.clear();
    return true;
}

std::optional<std::size_t> activity_select_hit(
    const front_end::HotAreaScreen& screen,
    int mouse_x, int mouse_y) noexcept {

    // The ten shipped Activity Select hot areas are four-corner rectangular
    // polygons. Use strict inequalities, matching native hover/click region
    // tests. Never silently flatten an arbitrary future polygon into a box.
    for (std::size_t i = 0; i < screen.areas.size(); ++i) {
        const auto& pts = screen.areas[i].polygon;
        if (pts.size() != 4) {
            continue;
        }
        int left = pts[0].x, right = pts[0].x;
        int top = pts[0].y, bottom = pts[0].y;
        for (const auto& p : pts) {
            left = std::min(left,p.x);
            right = std::max(right,p.x);
            top = std::min(top,p.y);
            bottom = std::max(bottom,p.y);
        }
        if (left >= right || top >= bottom) {
            continue;
        }
        bool rectangular = true;
        for (const auto& p : pts) {
            if ((p.x != left && p.x != right) ||
                (p.y != top && p.y != bottom)) {
                rectangular = false;
                break;
            }
        }
        if (rectangular && mouse_x > left && mouse_x < right &&
            mouse_y > top && mouse_y < bottom) {
            return i;
        }
    }
    return std::nullopt;
}

namespace {
std::string animation_path(const std::string& base,int frame) {
    if(base.empty()||base=="NULL")return {};
    return base+(frame>0?std::to_string(frame):std::string{})+".bmp";
}
BitmapRef ui_bitmap(const std::string& path) {
    return path.empty()||path=="NULL"?BitmapRef{}:BitmapRef::load(path);
}
BitmapRef frame_of(const std::vector<BitmapRef>& frames,int frame) {
    return frame>=0&&static_cast<std::size_t>(frame)<frames.size()
        ?frames[static_cast<std::size_t>(frame)]:BitmapRef{};
}
void add_ui_art(std::vector<Draw>& draws,BitmapRef image,int x,int y,
                bool keyed=false) {
    if(image)draws.push_back({image,x,y,std::nullopt,keyed});
}
}

MenuPointerStep resolve_menu_pointer(
    std::optional<std::size_t>& captured,
    std::optional<std::size_t> hit,
    std::optional<std::size_t> press_hit,
    const ActivityFrameInput& input) noexcept {
    if(!input.menu_release_input)
        return {hit,input.click_pulse&&hit.has_value(),input.pointer_button_held};
    if(input.click_pulse)captured=press_hit;
    const bool matches=captured&&hit&&*captured==*hit;
    MenuPointerStep step{hit,input.pointer_release_pulse&&matches,
                         input.pointer_button_held&&matches};
    if(input.pointer_button_held&&!matches)step.hover.reset();
    if(input.pointer_release_pulse||!input.pointer_button_held)captured.reset();
    return step;
}

const std::vector<ReplacementArt>& GenericUiCatalog::art(std::size_t screen) const {
    static const std::vector<ReplacementArt> none;
    if(screen>=replacements.size())return none;
    if(art_.size()!=replacements.size())art_.assign(replacements.size(),std::nullopt);
    auto& slot=art_[screen];
    if(!slot)slot=register_replacement_art(replacements[screen].records);
    return *slot;
}

std::vector<ReplacementArt> register_replacement_art(
    const std::vector<front_end::ReplacementRecord>& records) {
    std::vector<ReplacementArt> rows;
    rows.reserve(records.size());
    for(const auto& row:records) {
        auto& images=rows.emplace_back();
        for(int f=0;f<row.hover_frame_count;++f)
            images.hover.push_back(ui_bitmap(animation_path(row.hover_bitmap_base,f)));
        for(int f=0;f<row.secondary_frame_count;++f)
            images.secondary.push_back(ui_bitmap(animation_path(row.secondary_bitmap_base,f)));
        images.optional=ui_bitmap(row.optional_surface);
        images.pressed=ui_bitmap(row.pressed_bitmap);
    }
    return rows;
}

void append_generic_ui_difficulty_art(
    std::vector<Draw>& draws,
    const std::vector<front_end::ReplacementRecord>& records,
    const std::vector<ReplacementArt>& art,
    const std::vector<front_end::ReplacementRuntimeState>& runtime,
    int difficulty) {
    if(difficulty<0||difficulty>2||runtime.size()!=records.size()||
       art.size()!=records.size())return;
    for(std::size_t i=0;i<records.size();++i) {
        const auto& row=records[i];
        if(row.target_state_or_action!=-2-difficulty||row.hover_frame_count<=0)continue;
        // 00428816..00428845: BltFast at the record's first pair (+0x570/+0x574).
        add_ui_art(draws,frame_of(art[i].hover,runtime[i].hover_animation_frame),
            row.x,row.y);
    }
}

void append_generic_ui_art(
    std::vector<Draw>& draws,
    const std::vector<front_end::ReplacementRecord>& records,
    const std::vector<ReplacementArt>& art,
    std::vector<front_end::ReplacementRuntimeState>& runtime,
    std::optional<std::size_t> hovered,bool held,int& secondary_delay,
    bool draw_hover) {
    if(runtime.size()!=records.size()||art.size()!=records.size())return;
    // The source counter counts down from five through zero, then wraps.
    const bool idle_step=--secondary_delay<0;
    if(idle_step)secondary_delay=5;
    if(hovered&&*hovered<records.size()&&draw_hover) {
        const auto& row=records[*hovered];
        const auto& state=runtime[*hovered];
        const auto& images=art[*hovered];
        if(row.hover_frame_count>0)
            add_ui_art(draws,frame_of(images.hover,state.hover_animation_frame),
                row.x,row.y);
        add_ui_art(draws,images.optional,row.secondary_x,row.secondary_y,true);
        if(held)add_ui_art(draws,images.pressed,row.x,row.y);
    }
    for(std::size_t i=0;i<records.size();++i) {
        if(hovered&&*hovered==i)continue;
        const auto& row=records[i];
        auto& state=runtime[i];
        if(row.secondary_frame_count<=0)continue;
        if(idle_step)state.secondary_animation_frame=
            (state.secondary_animation_frame+1)%row.secondary_frame_count;
        add_ui_art(draws,frame_of(art[i].secondary,state.secondary_animation_frame),
            row.secondary_x,row.secondary_y);
    }
}

std::shared_ptr<GenericUiRuntimeTable> seed_generic_ui_runtime(
    const GenericUiCatalog& catalog, std::uint32_t startup_time) {
    auto table = std::make_shared<GenericUiRuntimeTable>();
    retail::OriginalRetailRandom startup;
    startup.seed(startup_time);
    table->screens.reserve(catalog.replacements.size());
    for (const auto& screen : catalog.replacements) {
        auto& rows = table->screens.emplace_back();
        rows.reserve(screen.records.size());
        for (const auto& record : screen.records) {
            // 00407270: rand() only for rows with more than one hover voice.
            const int draw = front_end::available_hover_sound_count(record) > 1 ? startup.next_rand() : 0;
            rows.push_back(front_end::initialize_replacement_runtime(record, draw));
        }
    }
    return table;
}

bool ActivitySelectDriver::initialize(
    const progress::Record& record,
    progress::FinaleGate& finale_gate,
    std::string& error) {

    if (!catalog_.validate(error)) {
        initialized_ = false;
        return false;
    }
    constexpr std::size_t kSelectIndex = 1;
    const auto& records = catalog_.replacements[kSelectIndex].records;
    if (records.size() != 10 ||
        initial_random_draws_.size() != records.size()) {
        error = "Activity Select requires one supplied native random "
                "draw per ten UI replacement records";
        initialized_ = false;
        return false;
    }

    finale_gate = progress::update_finale_gate_from_progress(
        finale_gate, record);
    ui_state_ = {};
    ui_state_.fireworks_finale_locked = finale_gate.locked;
    secondary_delay_=0;
    captured_area_.reset();
    replacement_runtime_.clear();
    replacement_runtime_.reserve(records.size());
    // 00429150 registers the screen's bitmaps as it loads.
    (void)catalog_.art(kSelectIndex);
    for (std::size_t i = 0; i < records.size(); ++i) {
        replacement_runtime_.push_back(
            front_end::initialize_replacement_runtime(
                records[i], initial_random_draws_[i]));
    }
    if (shared_runtime_) {
        auto& table = shared_runtime_->screens.at(kSelectIndex);
        if (table.size() != records.size()) {
            error = "shared Activity Select runtime table is malformed";
            initialized_ = false;
            return false;
        }
        for (auto& row : table) {
            row.hover_animation_delay = front_end::kGenericUiHoverAnimationDelay;
            row.secondary_animation_frame = 0;
        }
        replacement_runtime_ = table;
    }
    initialized_ = true;
    error.clear();
    return true;
}

void ActivitySelectDriver::synchronize_finale_gate(
    progress::FinaleGate gate) noexcept {
    ui_state_.fireworks_finale_locked = gate.locked;
}

ActivityFrameOutput ActivitySelectDriver::advance_frame(
    const ActivityFrameInput& input) {

    ActivityFrameOutput out;
    if (backdrop_) out.draws.push_back(*backdrop_);
    if (!initialized_) {
        return out;
    }
    const auto& records = screen().records;

    // The native generic UI updater checks its armed click before initiating
    // further interaction. Audio completion gates the actual transition.
    if (ui_state_.transition_pending) {
        const int pending = ui_state_.pending_area_index;
        if (pending < 0 ||
            pending >= static_cast<int>(records.size())) {
            ui_state_.transition_pending = false;
            ui_state_.pending_area_index = -1;
            return out;
        }

        const auto resolution = front_end::resolve_generic_ui_click(
            ui_state_, records[static_cast<std::size_t>(pending)],
            input.managed_sound_playing);
        switch (resolution.route) {
        case front_end::DeferredRoute::WaitForManagedSound:
        case front_end::DeferredRoute::None:
            return out;
        case front_end::DeferredRoute::OpenOptions:
            out.open_options_overlay = true;
            break;
        case front_end::DeferredRoute::OpenProgressScreen:
            out.open_progress_screen = true;
            if (resolution.stop_all_managed_sounds) {
                out.audio.push_back({
                    AudioOperation::StopManagedSounds
                });
            }
            break;
        case front_end::DeferredRoute::ApplyTargetCode:
            if (resolution.target_code) {
                const auto target = *resolution.target_code;
                if (game_flow::valid_state_value(target)) {
                    out.next_outer_state = target;
                } else {
                    // Back and Help are negative UI actions, not negative
                    // indexes into the 68-entry outer-state jump table.
                    out.negative_ui_action = target;
                }
            }
            break;
        }
        return out;
    }

    const auto hit = activity_select_hit(
        catalog_.hot_areas[1], input.pointer_x, input.pointer_y);
    const auto press_hit=input.menu_press_position
        ? activity_select_hit(catalog_.hot_areas[1],input.menu_press_position->first,
                              input.menu_press_position->second) : hit;
    const auto pointer=resolve_menu_pointer(captured_area_,hit,press_hit,input);
    const auto hovered=pointer.hover;
    const auto prior = ui_state_.selected_area_one_based;
    const auto current = hovered
        ? static_cast<int>(*hovered + 1) : 0;

    if (current != prior) {
        if (current == 0) {
            static_cast<void>(
                front_end::leave_generic_ui_area(ui_state_));
        } else {
            const auto i = *hovered;
            auto step = front_end::enter_generic_ui_area(
                ui_state_, records[i], replacement_runtime_[i],
                static_cast<int>(i), true);
            if (step.hover_sound_id) {
                out.audio.push_back({
                    AudioOperation::ManagedSoundId, {},
                    *step.hover_sound_id,
                    step.hover_sound_priority,
                    step.hover_sound_arbitration_class
                });
            }
        }
    }

    if (hovered && current==prior) {
        const auto i = *hovered;
        static_cast<void>(front_end::update_hover_animation(
            records[i], replacement_runtime_[i]));
    }

    append_generic_ui_art(out.draws,records,catalog_.art(1),replacement_runtime_,
                          hovered,pointer.depressed,secondary_delay_,
                          current==prior||pointer.depressed);
    if (pointer.activate && hovered) {
        const auto i = *hovered;
        const auto armed = front_end::arm_generic_ui_click(
            ui_state_, records[i], static_cast<int>(i));
        if (armed.stop_all_managed_sounds) {
            out.audio.push_back({AudioOperation::StopManagedSounds});
        }
        if (armed.click_sound_id) {
            out.audio.push_back({
                AudioOperation::ManagedSoundId, {},
                *armed.click_sound_id,
                armed.click_sound_priority,
                armed.click_sound_arbitration_class
            });
        }
    }
    return out;
}

} // namespace btb::full_game
