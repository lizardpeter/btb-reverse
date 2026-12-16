# Separate opt-in product; no enhanced source is linked into btb_game.
add_executable(btb_game_enhanced WIN32
    ${BTB_ROOT}/runtime/game_main.cpp
    ${BTB_ROOT}/runtime/game_win32.cpp)
btb_require_cpp26(btb_game_enhanced PRIVATE)
target_include_directories(btb_game_enhanced PRIVATE ${BTB_ROOT}/enhanced)
target_compile_definitions(btb_game_enhanced PRIVATE BTB_ENHANCED_BUILD=1)
target_link_libraries(btb_game_enhanced PRIVATE btb_game_session btb_recompiled_core)
if(WIN32)
    target_compile_definitions(btb_game_enhanced PRIVATE UNICODE _UNICODE)
    # Compile the shared compatibility adapter separately. No ddraw.lib,
    # and no possible fallback to DirectDrawCreateEx in the enhanced target.
    get_target_property(BTB_ENHANCED_PLATFORM_SOURCES btb_original_win32_platform SOURCES)
    add_library(btb_enhanced_win32_platform STATIC ${BTB_ENHANCED_PLATFORM_SOURCES})
    target_include_directories(btb_enhanced_win32_platform PUBLIC ${BTB_ROOT}/include)
    btb_require_cpp26(btb_enhanced_win32_platform PUBLIC)
    target_compile_definitions(btb_enhanced_win32_platform PRIVATE BTB_ENHANCED_NO_DDRAW=1)
    target_link_libraries(btb_enhanced_win32_platform PUBLIC
        btb_recompiled_core btb_bink32_recovered dxguid dsound winmm ole32 gdi32 user32 comdlg32)
    target_link_libraries(btb_game_enhanced PRIVATE
        btb_enhanced_win32_platform user32 gdi32 msimg32 comdlg32 shell32)
    target_sources(btb_game_enhanced PRIVATE ${BTB_ROOT}/enhanced/enhanced_host.cpp ${BTB_ROOT}/enhanced/discord_presence.cpp ${BTB_ROOT}/enhanced/win32_scene_renderer.cpp)
    add_executable(btb_enhanced_win32_packed_tests ${BTB_ROOT}/enhanced/win32_packed_scene_test.cpp ${BTB_ROOT}/enhanced/win32_scene_renderer.cpp)
    target_include_directories(btb_enhanced_win32_packed_tests PRIVATE ${BTB_ROOT}/enhanced)
    btb_require_cpp26(btb_enhanced_win32_packed_tests PRIVATE)
    target_link_libraries(btb_enhanced_win32_packed_tests PRIVATE btb_enhanced_win32_platform)
    target_compile_definitions(btb_enhanced_win32_packed_tests PRIVATE BTB_ENHANCED_NO_DDRAW=1)
    add_test(NAME enhanced_win32_packed_scene COMMAND btb_enhanced_win32_packed_tests)
    set_tests_properties(enhanced_win32_packed_scene PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    option(BTB_REQUIRE_VULKAN "Require the Vulkan SDK (1.3 or later) when building enhanced" OFF)
    find_package(Vulkan 1.3 QUIET)
    if(Vulkan_FOUND)
        set(BTB_ENHANCED_VULKAN_SOURCES ${BTB_ROOT}/enhanced/vulkan_presenter.cpp ${BTB_ROOT}/enhanced/vulkan_scene.cpp ${BTB_ROOT}/enhanced/vulkan_swapchain.cpp ${BTB_ROOT}/enhanced/native_cursor.cpp)
        target_sources(btb_game_enhanced PRIVATE ${BTB_ENHANCED_VULKAN_SOURCES})
        target_link_libraries(btb_game_enhanced PRIVATE Vulkan::Vulkan)
        add_executable(btb_enhanced_vulkan_tests ${BTB_ROOT}/enhanced/vulkan_smoke_test.cpp ${BTB_ENHANCED_VULKAN_SOURCES} ${BTB_ROOT}/enhanced/discord_presence.cpp ${BTB_ROOT}/enhanced/win32_scene_renderer.cpp)
        btb_require_cpp26(btb_enhanced_vulkan_tests PRIVATE)
        target_include_directories(btb_enhanced_vulkan_tests PRIVATE ${BTB_ROOT}/include)
        target_compile_definitions(btb_enhanced_vulkan_tests PRIVATE UNICODE _UNICODE VK_USE_PLATFORM_WIN32_KHR NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(btb_enhanced_vulkan_tests PRIVATE Vulkan::Vulkan user32 gdi32)
        # Pixel differential of the Vulkan scene against the CPU reference.
        add_executable(btb_enhanced_vulkan_scene_tests ${BTB_ROOT}/enhanced/vulkan_scene_test.cpp ${BTB_ROOT}/enhanced/vulkan_scene.cpp)
        btb_require_cpp26(btb_enhanced_vulkan_scene_tests PRIVATE)
        target_include_directories(btb_enhanced_vulkan_scene_tests PRIVATE ${BTB_ROOT}/include)
        target_compile_definitions(btb_enhanced_vulkan_scene_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(btb_enhanced_vulkan_scene_tests PRIVATE Vulkan::Vulkan btb_bink32_recovered)
        add_test(NAME enhanced_vulkan_scene_differential COMMAND btb_enhanced_vulkan_scene_tests)
        set_tests_properties(enhanced_vulkan_scene_differential PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
        add_test(NAME enhanced_vulkan_present_resize COMMAND btb_enhanced_vulkan_tests)
        set_tests_properties(enhanced_vulkan_present_resize PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
        target_compile_definitions(btb_game_enhanced PRIVATE BTB_HAS_VULKAN=1 VK_USE_PLATFORM_WIN32_KHR NOMINMAX WIN32_LEAN_AND_MEAN)
        find_program(BTB_SLANGC slangc HINTS "$ENV{VULKAN_SDK}/Bin")
        option(BTB_REQUIRE_SLANG "Require Slang compiler for enhanced shader development" OFF)
        if(BTB_SLANGC)
            set(BTB_SHADER_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shaders")
            file(MAKE_DIRECTORY "${BTB_SHADER_OUTPUT}")
            set(BTB_SPIRV_OUTPUTS "")
            foreach(spec "blitVS;vertex" "blitPS;fragment" "movieVS;vertex" "moviePS;fragment")
                list(GET spec 0 entry)
                list(GET spec 1 stage)
                set(out "${BTB_SHADER_OUTPUT}/${entry}.spv")
                add_custom_command(OUTPUT "${out}"
                    COMMAND "${BTB_SLANGC}" "${BTB_ROOT}/enhanced/shaders/scene.slang"
                        -entry "${entry}" -stage "${stage}" -target spirv -profile spirv_1_5 -fvk-use-entrypoint-name -o "${out}"
                    DEPENDS "${BTB_ROOT}/enhanced/shaders/scene.slang" VERBATIM)
                list(APPEND BTB_SPIRV_OUTPUTS "${out}")
            endforeach()
            # The game carries its shaders inside the executable.
            set(BTB_SHADER_HEADER "${BTB_SHADER_OUTPUT}/btb_scene_shaders.hpp")
            add_custom_command(OUTPUT "${BTB_SHADER_HEADER}"
                COMMAND ${CMAKE_COMMAND} "-DOUT=${BTB_SHADER_HEADER}" "-DNAMES=BlitVS;BlitPS;MovieVS;MoviePS"
                    "-DFILES=${BTB_SHADER_OUTPUT}/blitVS.spv;${BTB_SHADER_OUTPUT}/blitPS.spv;${BTB_SHADER_OUTPUT}/movieVS.spv;${BTB_SHADER_OUTPUT}/moviePS.spv"
                    -P "${BTB_ROOT}/cmake/embed_spirv.cmake"
                DEPENDS ${BTB_SPIRV_OUTPUTS} "${BTB_ROOT}/cmake/embed_spirv.cmake" VERBATIM)
            add_custom_target(btb_enhanced_shaders ALL DEPENDS ${BTB_SPIRV_OUTPUTS} "${BTB_SHADER_HEADER}")
            foreach(target btb_game_enhanced btb_enhanced_vulkan_tests)
                target_include_directories(${target} PRIVATE "${BTB_SHADER_OUTPUT}")
                target_compile_definitions(${target} PRIVATE BTB_EMBEDDED_SCENE_SHADERS=1)
            endforeach()
            foreach(target btb_game_enhanced btb_enhanced_vulkan_tests btb_enhanced_vulkan_scene_tests)
                add_dependencies(${target} btb_enhanced_shaders)
                add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/shaders"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${BTB_SPIRV_OUTPUTS} "$<TARGET_FILE_DIR:${target}>/shaders" VERBATIM)
            endforeach()
        elseif(BTB_REQUIRE_SLANG)
            message(FATAL_ERROR "slangc is required for enhanced shader builds")
        endif()
    elseif(BTB_REQUIRE_VULKAN)
        message(FATAL_ERROR "Enhanced game requires the Vulkan SDK (1.3 or later)")
    else()
        message(WARNING "Vulkan SDK absent: enhanced target will only support source smoke tests")
    endif()
endif()
add_executable(btb_enhanced_policy_tests ${BTB_ROOT}/enhanced/presentation_policy_test.cpp)
btb_require_cpp26(btb_enhanced_policy_tests PRIVATE)
add_test(NAME enhanced_presentation_policy COMMAND btb_enhanced_policy_tests)
add_test(NAME enhanced_baseline_smoke COMMAND btb_game_enhanced --recompiled-smoke)


add_executable(btb_enhanced_frame_pacing_tests ${BTB_ROOT}/enhanced/frame_pacing_test.cpp)
btb_require_cpp26(btb_enhanced_frame_pacing_tests PRIVATE)
add_test(NAME enhanced_frame_pacing COMMAND btb_enhanced_frame_pacing_tests)



add_executable(btb_enhanced_native_movie_pixels_tests ${BTB_ROOT}/enhanced/native_movie_pixels_test.cpp)
target_include_directories(btb_enhanced_native_movie_pixels_tests PRIVATE ${BTB_ROOT}/include)
target_link_libraries(btb_enhanced_native_movie_pixels_tests PRIVATE btb_bink32_recovered)
btb_require_cpp26(btb_enhanced_native_movie_pixels_tests PRIVATE)
add_test(NAME enhanced_native_movie_pixels COMMAND btb_enhanced_native_movie_pixels_tests)

add_executable(btb_enhanced_packed_scene_tests ${BTB_ROOT}/enhanced/packed_scene_test.cpp)
target_include_directories(btb_enhanced_packed_scene_tests PRIVATE ${BTB_ROOT}/include)
btb_require_cpp26(btb_enhanced_packed_scene_tests PRIVATE)
add_test(NAME enhanced_packed_scene COMMAND btb_enhanced_packed_scene_tests)

add_executable(btb_enhanced_bmp_asset_audit ${BTB_ROOT}/tools/audit_bmp_assets.cpp)
target_include_directories(btb_enhanced_bmp_asset_audit PRIVATE ${BTB_ROOT}/include)
btb_require_cpp26(btb_enhanced_bmp_asset_audit PRIVATE)

add_executable(btb_enhanced_bmp_decoder_tests ${BTB_ROOT}/enhanced/bmp_decoder_test.cpp)
target_include_directories(btb_enhanced_bmp_decoder_tests PRIVATE ${BTB_ROOT}/include)
btb_require_cpp26(btb_enhanced_bmp_decoder_tests PRIVATE)
add_test(NAME enhanced_bmp_decoder COMMAND btb_enhanced_bmp_decoder_tests)

add_executable(btb_enhanced_presentation_activity_tests ${BTB_ROOT}/enhanced/presentation_activity_test.cpp)
target_include_directories(btb_enhanced_presentation_activity_tests PRIVATE ${BTB_ROOT}/include)
btb_require_cpp26(btb_enhanced_presentation_activity_tests PRIVATE)
add_test(NAME enhanced_presentation_activity COMMAND btb_enhanced_presentation_activity_tests)

add_executable(btb_enhanced_native_cursor_plan_tests ${BTB_ROOT}/enhanced/native_cursor_plan_test.cpp)
btb_require_cpp26(btb_enhanced_native_cursor_plan_tests PRIVATE)
add_test(NAME enhanced_native_cursor_plan COMMAND btb_enhanced_native_cursor_plan_tests)
