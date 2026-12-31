set(platform "${PROJECT_SOURCE_DIR}/platform")
set(host "${PROJECT_SOURCE_DIR}/host")

add_library(vehicle_inputs STATIC vehicle_inputs.cpp ../common/vehicle_link.cpp ../common/vehicle_bus.cpp)
target_link_libraries(vehicle_inputs PUBLIC allplay_core PkgConfig::DBUS Threads::Threads OpenSSL::Crypto)
target_compile_options(vehicle_inputs PRIVATE -Wall -Wextra -Wpedantic)

add_library(allplay_audio STATIC audio_output.cpp media_route.cpp)
target_compile_options(allplay_audio PRIVATE -Wall -Wextra)
target_link_libraries(allplay_audio PUBLIC allplay_core PRIVATE PkgConfig::MEDIA PkgConfig::PLAYBACK)
target_link_libraries(vehicle_inputs PRIVATE allplay_audio)

pkg_check_modules(VIDEO_X11 REQUIRED IMPORTED_TARGET libva libva-x11 x11)
add_library(native_video STATIC native_video.cpp "${host}/media/ffmpeg_decoder.cpp")
target_include_directories(native_video PUBLIC "${host}")
target_compile_options(native_video PRIVATE -Wall -Wextra)
target_link_libraries(native_video PUBLIC allplay_core PkgConfig::MEDIA PkgConfig::VIDEO_X11)

# Status page icon, scaled from the full-size artwork.
add_executable(app_icon_gen app_icon_gen.c)
target_link_libraries(app_icon_gen PRIVATE PkgConfig::CAIRO)
set_target_properties(app_icon_gen PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
set(app_icon_png "${PROJECT_SOURCE_DIR}/assets/allplay-1254.png")
add_custom_command(OUTPUT app_icon.c
    COMMAND app_icon_gen "${app_icon_png}" "${CMAKE_CURRENT_BINARY_DIR}/app_icon.c"
    DEPENDS "${app_icon_png}" VERBATIM)
add_library(app_icon STATIC "${CMAKE_CURRENT_BINARY_DIR}/app_icon.c")
target_include_directories(app_icon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(carplay-allplay "${platform}/posix/net_native.cpp")
target_compile_definitions(carplay-allplay PRIVATE ALLPLAY_HOTSPOT)

target_sources(carplay-allplay PRIVATE receiver.cpp microphone.cpp ../common/mfi_channel.cpp)
target_include_directories(carplay-allplay PRIVATE "${platform}")
target_link_libraries(carplay-allplay PRIVATE app_icon adapter_address allplay_audio vehicle_inputs
    native_video PkgConfig::CAIRO PkgConfig::PLAYBACK)
