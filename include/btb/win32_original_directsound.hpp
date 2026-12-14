#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <dsound.h>

#include "btb/full_game_audio.hpp"
#include "btb/full_game_resources.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace btb::full_game {

// Actual Win32 DirectSound8 buffer provider for the reconstructed original
// game's 80 concurrently managed slots and activity-specific WAV playback.
// Does not claim a buffer is playing: each frame queries GetStatus from the
// real device and passes the results back to the source-level policy.
class Win32OriginalDirectSound final {
public:
    Win32OriginalDirectSound() = default;
    ~Win32OriginalDirectSound();
    Win32OriginalDirectSound(const Win32OriginalDirectSound&) = delete;
    Win32OriginalDirectSound& operator=(
        const Win32OriginalDirectSound&) = delete;

    [[nodiscard]] bool initialize(HWND hwnd,std::string& error);
    [[nodiscard]] bool observe(
        ManagedSoundObservation& managed,
        bool& any_managed_voice_playing,
        std::string& error);
    [[nodiscard]] bool apply(
        const ResolvedSoundEffect& effect,std::string& error);
    [[nodiscard]] bool observe_backing(bool& playing,std::string& error);
    [[nodiscard]] bool observe_click(bool& playing,std::string& error);
    // Borrowed device; native movie voice AddRefs before using it.
    [[nodiscard]] IDirectSound8* device_for_native_bink_pcm() const noexcept {
        return sound_;
    }
    [[nodiscard]] bool set_original_volume(int percent,std::string& error);
    void shutdown() noexcept;

private:
    [[nodiscard]] bool create_wave_buffer(
        const std::filesystem::path& original_file,
        IDirectSoundBuffer*& result,
        std::string& error);
    [[nodiscard]] bool play_once(
        IDirectSoundBuffer* buffer,bool loop,
        std::string& error);
    void reap_finished_samples() noexcept;
    void release_buffer(IDirectSoundBuffer*& buffer) noexcept;

    LONG music_attenuation_{};
    IDirectSound8* sound_{};
    std::array<IDirectSoundBuffer*,sound::kManagedSlotCount> slots_{};
    IDirectSoundBuffer* backing_{};
    IDirectSoundBuffer* click_{};  // 0x004FBF8C, created once like InitializeDirectInput
    IDirectSoundBuffer* sting_{};  // 0x0051C2B8, loading sting
    IDirectSoundBuffer* activity_loop_{};
    std::filesystem::path activity_loop_file_{};
    std::vector<IDirectSoundBuffer*> samples_{};
};

} // namespace btb::full_game
#endif
