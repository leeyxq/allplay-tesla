# This variant must keep normal settings, input, audio and receiver tests.
allplay_test(carplay-logs test_carplay_logs.c)
target_link_libraries(test-carplay-logs PRIVATE usb-export)
if(TARGET AllPlayView)
    allplay_test(carplay-host test_carplay_host.cpp)
    target_link_libraries(test-carplay-host PRIVATE qtcar_build_ids)
    add_test(NAME carplay-artifacts COMMAND python3 -B "${CMAKE_CURRENT_SOURCE_DIR}/test_carplay_only.py"
        "${ALLPLAY_UI_PROFILE_DIR}/qtcar.buildids" "$<TARGET_FILE:AllPlayView>"
        "$<TARGET_FILE:allplay-rootd>" "$<TARGET_FILE:carplay-view>" "$<TARGET_FILE:carplay-supervisor>"
        "$<TARGET_FILE:carplay-allplay>" "$<TARGET_FILE:allplay-usb>")
endif()
