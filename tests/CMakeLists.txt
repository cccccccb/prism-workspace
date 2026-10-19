# Release diagnostics must execute assertions used by the test suite.
add_compile_options(-UNDEBUG)

add_executable(ipc_benchmark
    ipc_benchmark.cpp
)
target_link_libraries(ipc_benchmark PRIVATE prism_core)

add_executable(tiling_decoration_test
    tiling_decoration_test.cpp
)
target_link_libraries(tiling_decoration_test PRIVATE prism_core)

add_executable(tree_engine_test
    tree_engine_test.cpp
)
target_link_libraries(tree_engine_test PRIVATE prism_core)

add_executable(tree_layout_snapshot_test tree_layout_snapshot_test.cpp)
target_link_libraries(tree_layout_snapshot_test PRIVATE prism_core)
add_test(NAME tree_layout_snapshot_test COMMAND tree_layout_snapshot_test)

add_executable(layout_snapshot_protocol_test layout_snapshot_protocol_test.cpp)
target_link_libraries(layout_snapshot_protocol_test PRIVATE prism_control)
add_test(NAME layout_snapshot_protocol_test COMMAND layout_snapshot_protocol_test)

add_executable(native_layout_snapshot_test native_layout_snapshot_test.cpp)
target_link_libraries(native_layout_snapshot_test PRIVATE prism_core prism_wayland_client)
add_test(NAME native_layout_snapshot_test COMMAND native_layout_snapshot_test)
set_tests_properties(native_layout_snapshot_test PROPERTIES TIMEOUT 40)

add_executable(layer_manager_test
    layer_manager_test.cpp
)
target_link_libraries(layer_manager_test PRIVATE prism_core)

add_executable(contracts_smoke contracts_smoke.cpp)
target_link_libraries(contracts_smoke PRIVATE prism_contracts)
add_executable(wayland_lifecycle_test wayland_lifecycle_test.cpp)
target_link_libraries(wayland_lifecycle_test PRIVATE prism_core prism_wayland_client)
add_test(NAME contracts_smoke COMMAND contracts_smoke)
add_executable(animation_timeline_test animation_timeline_test.cpp)
target_link_libraries(animation_timeline_test PRIVATE prism_animation_core)
add_test(NAME animation_timeline_test COMMAND animation_timeline_test)
add_test(NAME wayland_lifecycle_test COMMAND wayland_lifecycle_test)

add_executable(wm_render_policy_test wm_render_policy_test.cpp)
target_link_libraries(wm_render_policy_test PRIVATE prism_core)
add_test(NAME wm_render_policy_options_test COMMAND wm_render_policy_test --options)
add_test(NAME wm_render_policy_headless_test COMMAND wm_render_policy_test --headless)
set_tests_properties(wm_render_policy_headless_test PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE)

set(VIRTUAL_INPUT_PROTOCOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/virtual-input")
set(VIRTUAL_INPUT_PROTOCOL_SOURCES)
foreach(PROTOCOL IN ITEMS wlr-virtual-pointer-unstable-v1 virtual-keyboard-unstable-v1)
    set(PROTOCOL_XML "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/virtual-input/${PROTOCOL}.xml")
    set(PROTOCOL_HEADER "${VIRTUAL_INPUT_PROTOCOL_DIR}/${PROTOCOL}-client-protocol.h")
    set(PROTOCOL_CODE "${VIRTUAL_INPUT_PROTOCOL_DIR}/${PROTOCOL}-protocol.c")
    add_custom_command(
        OUTPUT "${PROTOCOL_HEADER}" "${PROTOCOL_CODE}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${VIRTUAL_INPUT_PROTOCOL_DIR}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${PROTOCOL_XML}" "${PROTOCOL_HEADER}"
        COMMAND "${WAYLAND_SCANNER}" private-code "${PROTOCOL_XML}" "${PROTOCOL_CODE}"
        DEPENDS "${PROTOCOL_XML}"
        VERBATIM)
    list(APPEND VIRTUAL_INPUT_PROTOCOL_SOURCES "${PROTOCOL_HEADER}" "${PROTOCOL_CODE}")
endforeach()
add_executable(virtual_input_test virtual_input_test.cpp ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
target_include_directories(virtual_input_test PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}")
target_link_libraries(virtual_input_test PRIVATE prism_core prism_wayland_client
    ${WAYLAND_CLIENT_LIBRARIES} ${XKBCOMMON_LIBRARIES})
add_test(NAME virtual_input_test COMMAND virtual_input_test)
set_tests_properties(virtual_input_test PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE)

add_test(NAME tree_engine_test COMMAND tree_engine_test)
add_test(NAME tiling_decoration_test COMMAND tiling_decoration_test)
add_test(NAME ipc_benchmark COMMAND ipc_benchmark)
add_test(NAME layer_manager_test COMMAND layer_manager_test)

add_executable(client_scene_test client_scene_test.cpp)
target_link_libraries(client_scene_test PRIVATE prism_client_dsl prism_client_scene)
add_test(NAME client_scene_test COMMAND client_scene_test)
target_compile_options(client_scene_test PRIVATE -UNDEBUG)
add_executable(scene_interaction_test scene_interaction_test.cpp)
target_link_libraries(scene_interaction_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(scene_interaction_test PRIVATE -UNDEBUG)
add_test(NAME scene_interaction_test COMMAND scene_interaction_test)
add_executable(client_app_templates_test client_app_templates_test.cpp)
target_link_libraries(client_app_templates_test PRIVATE prism_client_dsl prism_client_scene prism_module_session prism_theme_compiler prism_load_plan)
target_compile_options(client_app_templates_test PRIVATE -UNDEBUG)
target_compile_definitions(client_app_templates_test PRIVATE PRISM_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
if(TARGET prism_music_module AND TARGET prism_desktop_module)
    add_dependencies(client_app_templates_test prism_desktop_module prism_topbar_module
        prism_dock_module prism_music_module prism_settings_module)
    add_test(NAME client_app_templates_test COMMAND client_app_templates_test
        $<TARGET_FILE:prism_desktop_module> $<TARGET_FILE:prism_topbar_module>
        $<TARGET_FILE:prism_dock_module> $<TARGET_FILE:prism_music_module>
        $<TARGET_FILE:prism_settings_module> "${CMAKE_BINARY_DIR}/share/prism/apps/demo_player/assets")
else()
    add_test(NAME client_app_templates_test COMMAND client_app_templates_test)
endif()

add_executable(notepad_file_work_test notepad_file_work_test.cpp
    "${CMAKE_SOURCE_DIR}/prism-notepad/files.cpp")
target_link_libraries(notepad_file_work_test PRIVATE prism_contracts prism_owner_task_contract prism_text_buffer
    nlohmann_json::nlohmann_json)
target_compile_options(notepad_file_work_test PRIVATE -UNDEBUG)
add_test(NAME notepad_file_work_test COMMAND notepad_file_work_test)
set_tests_properties(notepad_file_work_test PROPERTIES TIMEOUT 30)

if(TARGET prism_app_host_runtime)
    add_executable(wm_theme_control_helper probes/wm_theme_control_helper.cpp)
    target_link_libraries(wm_theme_control_helper PRIVATE prism_control prism_theme_compiler
        nlohmann_json::nlohmann_json)
    add_executable(notepad_task_probe probes/notepad_task_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(notepad_task_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}"
        "${CMAKE_SOURCE_DIR}/prism/host" "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(notepad_task_probe PRIVATE prism_app_host_runtime
        nlohmann_json::nlohmann_json ${WAYLAND_CLIENT_LIBRARIES})
    target_compile_options(notepad_task_probe PRIVATE -fno-access-control)
    add_dependencies(notepad_task_probe prism_notepad_module)
endif()

if(TARGET prism_topbar_module)
    add_executable(topbar_group_control_test topbar_group_control_test.cpp)
    target_link_libraries(topbar_group_control_test PRIVATE prism_module_session)
    add_dependencies(topbar_group_control_test prism_topbar_module)
    add_test(NAME topbar_group_control_test COMMAND topbar_group_control_test
        $<TARGET_FILE:prism_topbar_module>)
endif()

if(TARGET prism_layout_controls_module)
    add_executable(layout_controls_module_test layout_controls_module_test.cpp)
    target_link_libraries(layout_controls_module_test PRIVATE prism_module_session
        prism_client_dsl prism_client_scene prism_theme_compiler)
    target_compile_options(layout_controls_module_test PRIVATE -UNDEBUG)
    target_compile_definitions(layout_controls_module_test PRIVATE PRISM_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    add_dependencies(layout_controls_module_test prism_layout_controls_module)
    add_test(NAME layout_controls_module_test COMMAND layout_controls_module_test
        $<TARGET_FILE:prism_layout_controls_module>)
endif()

if(TARGET prism_music_module)
    add_executable(demo_player_work_test demo_player_work_test.cpp)
    target_link_libraries(demo_player_work_test PRIVATE prism_module_session prism_task_scheduler
        nlohmann_json::nlohmann_json Threads::Threads)
    target_compile_options(demo_player_work_test PRIVATE -UNDEBUG)
    add_dependencies(demo_player_work_test prism_music_module)
    add_test(NAME demo_player_work_test COMMAND demo_player_work_test
        $<TARGET_FILE:prism_music_module>)
    set_tests_properties(demo_player_work_test PROPERTIES TIMEOUT 25)
endif()
add_executable(paint_content_test paint_content_test.cpp)
target_link_libraries(paint_content_test PRIVATE prism_display_list_contract)
target_compile_options(paint_content_test PRIVATE -UNDEBUG)
add_test(NAME paint_content_test COMMAND paint_content_test)

add_executable(paint_scene_test paint_scene_test.cpp support/reference_display_list_builder.cpp)
target_link_libraries(paint_scene_test PRIVATE prism_client_scene)
target_compile_options(paint_scene_test PRIVATE -UNDEBUG)
add_test(NAME paint_scene_test COMMAND paint_scene_test)

add_executable(render_tree_test render_tree_test.cpp)
target_link_libraries(render_tree_test PRIVATE prism_client_scene)
add_test(NAME render_tree_test COMMAND render_tree_test)
add_executable(visual_scene_test visual_scene_test.cpp)
target_link_libraries(visual_scene_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(visual_scene_test PRIVATE -UNDEBUG)
add_test(NAME visual_scene_test COMMAND visual_scene_test)
add_executable(buffer_damage_test buffer_damage_test.cpp)
target_link_libraries(buffer_damage_test PRIVATE prism_client_scene)
target_compile_options(buffer_damage_test PRIVATE -UNDEBUG)
add_test(NAME buffer_damage_test COMMAND buffer_damage_test)
add_executable(dsl_catalog_test dsl_catalog_test.cpp)
target_link_libraries(dsl_catalog_test PRIVATE prism_client_dsl Threads::Threads)
target_compile_options(dsl_catalog_test PRIVATE -UNDEBUG)
add_test(NAME dsl_catalog_test COMMAND dsl_catalog_test)
set_tests_properties(dsl_catalog_test PROPERTIES TIMEOUT 10)

add_executable(dsl_syntax_test dsl_syntax_test.cpp)
target_link_libraries(dsl_syntax_test PRIVATE prism_client_dsl)
add_test(NAME dsl_syntax_test COMMAND dsl_syntax_test)

add_executable(dsl_document_test dsl_document_test.cpp)
target_link_libraries(dsl_document_test PRIVATE prism_client_dsl prism_load_plan)
add_test(NAME dsl_document_test COMMAND dsl_document_test)
set_tests_properties(dsl_document_test PROPERTIES TIMEOUT 10)
# Syntax fixtures only: never installed into application packages.
foreach(PRISM_DSL_FIXTURE IN ITEMS master.prism preview.prism ui/Layout.prism
        ui/Toolbar.prism widgets/ui/Section.prism)
    configure_file("${CMAKE_SOURCE_DIR}/docs/design/dsl-modules/${PRISM_DSL_FIXTURE}"
        "${CMAKE_CURRENT_BINARY_DIR}/fixtures/dsl-modules/${PRISM_DSL_FIXTURE}" COPYONLY)
endforeach()

add_executable(prepared_component_test prepared_component_test.cpp)
target_link_libraries(prepared_component_test PRIVATE prism_client_dsl Threads::Threads)
target_compile_options(prepared_component_test PRIVATE -UNDEBUG)
add_test(NAME prepared_component_test COMMAND prepared_component_test)
set_tests_properties(prepared_component_test PROPERTIES TIMEOUT 10)

add_executable(theme_compiler_test theme_compiler_test.cpp)
add_executable(theme_author_frontend_test theme_author_frontend_test.cpp)
target_link_libraries(theme_author_frontend_test PRIVATE prism_theme_compiler)
add_test(NAME theme_author_frontend_test COMMAND theme_author_frontend_test)
target_link_libraries(theme_compiler_test PRIVATE prism_theme_compiler)
target_compile_options(theme_compiler_test PRIVATE -UNDEBUG)
add_test(NAME theme_compiler_test COMMAND theme_compiler_test)

# Manual protocol probes live beside tests and are never installed.
add_executable(wayland_lifecycle_probe probes/wayland_lifecycle_probe.cpp)
target_link_libraries(wayland_lifecycle_probe PRIVATE prism_wayland_client)

if(TARGET prism_skia_raster)
    add_executable(opacity_layer_bounds_test opacity_layer_bounds_test.cpp)
    target_include_directories(opacity_layer_bounds_test PRIVATE
        "${CMAKE_SOURCE_DIR}/prism/render_skia" "${PRISM_SKIA_ROOT}")
    target_link_libraries(opacity_layer_bounds_test PRIVATE prism_skia_raster)
    target_compile_options(opacity_layer_bounds_test PRIVATE -UNDEBUG)
    add_test(NAME opacity_layer_bounds_test COMMAND opacity_layer_bounds_test)
    set_tests_properties(opacity_layer_bounds_test PROPERTIES TIMEOUT 30)

    add_executable(projective_paint_test projective_paint_test.cpp)
    target_link_libraries(projective_paint_test PRIVATE prism_skia_raster)
    target_compile_options(projective_paint_test PRIVATE -UNDEBUG)
    add_test(NAME projective_paint_test COMMAND projective_paint_test)
    add_executable(skia_raster_test skia_raster_test.cpp)
    target_include_directories(skia_raster_test PRIVATE "${PRISM_SKIA_ROOT}")
    target_link_libraries(skia_raster_test PRIVATE prism_skia_raster prism_text_shaper prism_png_codec prism_client_dsl prism_client_scene)
    target_compile_definitions(skia_raster_test PRIVATE
        PRISM_TEST_IMAGE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/checker.png")
    target_compile_options(skia_raster_test PRIVATE -UNDEBUG)
    add_test(NAME skia_raster_test COMMAND skia_raster_test)

    add_executable(prism_skia_wayland_probe probes/skia_wayland_probe.cpp)
    target_link_libraries(prism_skia_wayland_probe PRIVATE
        prism_skia_raster prism_text_shaper prism_png_codec prism_client_dsl prism_client_scene prism_wayland_client)
endif()

if(TARGET prism_client_app)
    add_executable(client_frame_opportunity_test client_frame_opportunity_test.cpp)
    target_include_directories(client_frame_opportunity_test PRIVATE
        "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_frame_opportunity_test PRIVATE prism_client_app)
    target_compile_options(client_frame_opportunity_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_frame_opportunity_test COMMAND client_frame_opportunity_test)

    add_executable(prism_skia_gles_wayland_probe probes/skia_gles_wayland_probe.cpp)
    target_link_libraries(prism_skia_gles_wayland_probe PRIVATE
        prism_client_app)
    add_executable(prepared_ui_probe probes/prepared_ui_probe.cpp)
    target_link_libraries(prepared_ui_probe PRIVATE prism_client_app Threads::Threads)
    add_executable(sdk_input_snapshot_probe probes/sdk_input_snapshot_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(sdk_input_snapshot_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}")
    target_link_libraries(sdk_input_snapshot_probe PRIVATE prism_client_app
        ${WAYLAND_CLIENT_LIBRARIES})
    add_executable(sdk_popup_surface_probe probes/sdk_popup_surface_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(sdk_popup_surface_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}")
    target_link_libraries(sdk_popup_surface_probe PRIVATE prism_client_app prism_theme_compiler
        ${WAYLAND_CLIENT_LIBRARIES})
    add_executable(sdk_input_animation_probe probes/sdk_input_animation_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(sdk_input_animation_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}")
    target_link_libraries(sdk_input_animation_probe PRIVATE prism_client_app
        ${WAYLAND_CLIENT_LIBRARIES})
endif()

if(TARGET prism_skia_gles)
    add_executable(paint_cache_cost_probe probes/paint_cache_cost_probe.cpp)
    target_link_libraries(paint_cache_cost_probe PRIVATE prism_skia_gles
        prism_display_list_contract nlohmann_json::nlohmann_json)
    target_compile_options(paint_cache_cost_probe PRIVATE -UNDEBUG)
    add_executable(paint_layer_cache_test paint_layer_cache_test.cpp
        support/paint_cache_snapshot_fault.cpp)
    target_link_libraries(paint_layer_cache_test PRIVATE prism_skia_gles prism_display_list_contract)
    target_include_directories(paint_layer_cache_test PRIVATE "${PRISM_SKIA_ROOT}")
    target_link_options(paint_layer_cache_test PRIVATE
        "LINKER:--wrap=_ZN15SkSpecialImages19MakeDeferredFromGpuEP18GrRecordingContextRK7SkIRectj18GrSurfaceProxyViewRK11GrColorInfoRK14SkSurfaceProps")
    target_compile_options(paint_layer_cache_test PRIVATE -UNDEBUG)
    add_test(NAME paint_layer_cache_test COMMAND paint_layer_cache_test)
    set_tests_properties(paint_layer_cache_test PROPERTIES TIMEOUT 60)
    add_executable(paint_graph_render_test paint_graph_render_test.cpp
        support/reference_display_list_builder.cpp)
    target_link_libraries(paint_graph_render_test PRIVATE prism_client_scene prism_skia_gles)
    target_compile_options(paint_graph_render_test PRIVATE -UNDEBUG)
    add_test(NAME paint_graph_render_test COMMAND paint_graph_render_test)
    set_tests_properties(paint_graph_render_test PROPERTIES TIMEOUT 30)
    add_executable(skia_gles_parity_test skia_gles_parity_test.cpp)
    target_link_libraries(skia_gles_parity_test PRIVATE prism_skia_gles)
    add_test(NAME skia_gles_parity_test COMMAND skia_gles_parity_test)
    add_executable(skia_damage_test skia_damage_test.cpp)
    target_link_libraries(skia_damage_test PRIVATE prism_skia_gles prism_text_shaper prism_wayland_egl)
    target_compile_options(skia_damage_test PRIVATE -UNDEBUG)
    add_test(NAME skia_damage_test COMMAND skia_damage_test)
    set_tests_properties(skia_damage_test PROPERTIES TIMEOUT 30)
    add_executable(skia_multi_target_test skia_multi_target_test.cpp)
    target_link_libraries(skia_multi_target_test PRIVATE prism_skia_gles)
    add_test(NAME skia_multi_target_test COMMAND skia_multi_target_test)
    set_tests_properties(skia_multi_target_test PROPERTIES TIMEOUT 35)
endif()

if(TARGET prism_wayland_egl)
    add_executable(wayland_egl_lifetime_test wayland_egl_lifetime_test.cpp)
    target_link_libraries(wayland_egl_lifetime_test PRIVATE prism_wayland_egl)
    add_test(NAME wayland_egl_lifetime_test COMMAND wayland_egl_lifetime_test)
endif()

if(TARGET prism_skia_gles AND TARGET prism_wayland_egl)
    add_executable(wayland_shared_egl_probe probes/wayland_shared_egl_probe.cpp)
    target_link_libraries(wayland_shared_egl_probe PRIVATE prism_skia_gles prism_wayland_egl)
    add_executable(scene_popup_surface_probe probes/scene_popup_surface_probe.cpp)
    target_link_libraries(scene_popup_surface_probe PRIVATE
        prism_client_dsl prism_client_scene prism_text_shaper prism_theme_compiler
        prism_skia_gles prism_wayland_egl)
endif()

add_executable(image_resources_test image_resources_test.cpp)
target_link_libraries(image_resources_test PRIVATE prism_client_dsl prism_client_scene)
add_test(NAME image_resources_test COMMAND image_resources_test)
target_compile_options(image_resources_test PRIVATE -UNDEBUG)

# Isolated protocol and waiting gates; no fixtures enter production installs.
add_executable(wayland_submit_test wayland_submit_test.cpp)
target_link_libraries(wayland_submit_test PRIVATE prism_wayland_client ${WAYLAND_SERVER_LIBRARIES} Threads::Threads)
if(TARGET prism_client_app)
    target_link_libraries(wayland_submit_test PRIVATE prism_client_app)
    target_compile_definitions(wayland_submit_test PRIVATE PRISM_CLIENT_APP_TEST=1)
endif()
target_include_directories(wayland_submit_test PRIVATE ${WAYLAND_SERVER_INCLUDE_DIRS}
    "${CMAKE_BINARY_DIR}/prism" "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
target_compile_options(wayland_submit_test PRIVATE -UNDEBUG)
add_dependencies(wayland_submit_test prism_wayland_protocol_headers)
add_test(NAME wayland_submit_test COMMAND wayland_submit_test)
set_tests_properties(wayland_submit_test PROPERTIES TIMEOUT 25)

add_executable(wayland_popup_client_test wayland_popup_client_test.cpp)
target_link_libraries(wayland_popup_client_test PRIVATE prism_wayland_client
    ${WAYLAND_SERVER_LIBRARIES} Threads::Threads)
target_include_directories(wayland_popup_client_test PRIVATE ${WAYLAND_SERVER_INCLUDE_DIRS}
    "${CMAKE_BINARY_DIR}/prism" "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_dependencies(wayland_popup_client_test prism_wayland_protocol_headers prism_surface_protocol)
add_test(NAME wayland_popup_client_test COMMAND wayland_popup_client_test)
set_tests_properties(wayland_popup_client_test PROPERTIES TIMEOUT 35)

add_executable(child_surface_intent_test child_surface_intent_test.cpp)
target_link_libraries(child_surface_intent_test PRIVATE prism_client_scene)
target_include_directories(child_surface_intent_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
add_test(NAME child_surface_intent_test COMMAND child_surface_intent_test)

add_executable(dialog_surface_test dialog_surface_test.cpp)
target_link_libraries(dialog_surface_test PRIVATE prism_client_scene)
add_test(NAME dialog_surface_test COMMAND dialog_surface_test)

add_executable(wayland_dialog_wm_test wayland_dialog_wm_test.cpp)
target_link_libraries(wayland_dialog_wm_test PRIVATE prism_core prism_wayland_client)
target_include_directories(wayland_dialog_wm_test PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_test(NAME wayland_dialog_wm_test COMMAND wayland_dialog_wm_test)
set_tests_properties(wayland_dialog_wm_test PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)

add_executable(wm_surface_projection_gpu_test wm_surface_projection_gpu_test.cpp)
# White-box pixel comparison exercises both internal presentation paths without
# adding test switches or entry points to the compositor.
target_compile_options(wm_surface_projection_gpu_test PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-fno-access-control>)
target_link_libraries(wm_surface_projection_gpu_test PRIVATE prism_core prism_wayland_client ${WAYLAND_CLIENT_LIBRARIES})
target_include_directories(wm_surface_projection_gpu_test PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_test(NAME wm_surface_projection_gpu_test COMMAND wm_surface_projection_gpu_test)
set_tests_properties(wm_surface_projection_gpu_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45 RUN_SERIAL TRUE)

add_executable(wm_surface_projection_math_test wm_surface_projection_math_test.cpp)
target_link_libraries(wm_surface_projection_math_test PRIVATE prism_contracts)
add_test(NAME wm_surface_projection_math_test COMMAND wm_surface_projection_math_test)

add_executable(wayland_popup_wm_test wayland_popup_wm_test.cpp)
target_link_libraries(wayland_popup_wm_test PRIVATE prism_core prism_wayland_client)
target_include_directories(wayland_popup_wm_test PRIVATE
    "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_test(NAME wayland_popup_wm_test COMMAND wayland_popup_wm_test)
set_tests_properties(wayland_popup_wm_test PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)

add_library(timer_module_fixture MODULE fixtures/timer_module.cpp)
target_link_libraries(timer_module_fixture PRIVATE prism_contracts)
add_executable(module_timer_wait_test module_timer_wait_test.cpp)
target_link_libraries(module_timer_wait_test PRIVATE prism_module_session)
target_compile_options(module_timer_wait_test PRIVATE -UNDEBUG)
add_dependencies(module_timer_wait_test timer_module_fixture)
add_test(NAME module_timer_wait_test COMMAND module_timer_wait_test $<TARGET_FILE:timer_module_fixture>)
add_executable(event_wait_test event_wait_test.cpp)
target_link_libraries(event_wait_test PRIVATE prism_contracts Threads::Threads)
target_compile_options(event_wait_test PRIVATE -UNDEBUG)
add_test(NAME event_wait_test COMMAND event_wait_test)
set_tests_properties(event_wait_test PROPERTIES TIMEOUT 5)

add_executable(pollable_queue_test pollable_queue_test.cpp)
target_include_directories(pollable_queue_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_link_libraries(pollable_queue_test PRIVATE Threads::Threads)
target_compile_features(pollable_queue_test PRIVATE cxx_std_20)
add_test(NAME pollable_queue_test COMMAND pollable_queue_test)
set_tests_properties(pollable_queue_test PROPERTIES TIMEOUT 15)

add_executable(terminal_signal_test terminal_signal_test.cpp)
target_include_directories(terminal_signal_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_link_libraries(terminal_signal_test PRIVATE Threads::Threads)
target_compile_features(terminal_signal_test PRIVATE cxx_std_20)
target_compile_options(terminal_signal_test PRIVATE -UNDEBUG)
add_test(NAME terminal_signal_test COMMAND terminal_signal_test)
set_tests_properties(terminal_signal_test PROPERTIES TIMEOUT 5)

add_executable(render_worker_lifecycle_test render_worker_lifecycle_test.cpp
    "${CMAKE_SOURCE_DIR}/prism/runtime/render_worker_lifecycle.cpp")
target_include_directories(render_worker_lifecycle_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_link_libraries(render_worker_lifecycle_test PRIVATE Threads::Threads)
target_compile_features(render_worker_lifecycle_test PRIVATE cxx_std_20)
target_compile_options(render_worker_lifecycle_test PRIVATE -UNDEBUG)
add_test(NAME render_worker_lifecycle_test COMMAND render_worker_lifecycle_test)
set_tests_properties(render_worker_lifecycle_test PROPERTIES TIMEOUT 10)

add_executable(render_command_test render_command_test.cpp)
target_include_directories(render_command_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_link_libraries(render_command_test PRIVATE Threads::Threads)
target_compile_features(render_command_test PRIVATE cxx_std_20)
target_compile_options(render_command_test PRIVATE -UNDEBUG)
add_test(NAME render_command_test COMMAND render_command_test)

# Launch contracts and module fixtures stay exclusively in test targets.
add_executable(app_module_abi_smoke app_module_abi_smoke.c)
target_include_directories(app_module_abi_smoke PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
add_test(NAME app_module_abi_smoke COMMAND app_module_abi_smoke)
add_executable(launch_package_test launch_package_test.cpp)
target_link_libraries(launch_package_test PRIVATE prism_launch)
add_test(NAME launch_package_test COMMAND launch_package_test)
add_executable(launch_protocol_test launch_protocol_test.cpp)
target_link_libraries(launch_protocol_test PRIVATE prism_launch)
add_test(NAME launch_protocol_test COMMAND launch_protocol_test)
foreach(fixture IN ITEMS valid wrong_abi missing_destroy)
    add_library(app_module_fixture_${fixture} MODULE fixtures/app_module_v1.c)
    target_include_directories(app_module_fixture_${fixture} PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
endforeach()
target_compile_definitions(app_module_fixture_wrong_abi PRIVATE TEST_MODULE_ABI=2)
target_compile_definitions(app_module_fixture_missing_destroy PRIVATE TEST_MISSING_DESTROY=1)
add_executable(launch_module_test launch_module_test.cpp)
target_link_libraries(launch_module_test PRIVATE prism_launch)
add_dependencies(launch_module_test app_module_fixture_valid app_module_fixture_wrong_abi app_module_fixture_missing_destroy)
add_test(NAME launch_module_test COMMAND launch_module_test
    $<TARGET_FILE:app_module_fixture_valid>
    $<TARGET_FILE:app_module_fixture_wrong_abi>
    $<TARGET_FILE:app_module_fixture_missing_destroy>)
# Checks remain active in Release configurations too.
foreach(test IN ITEMS launch_package_test launch_protocol_test launch_module_test)
    target_compile_options(${test} PRIVATE -UNDEBUG)
endforeach()

add_executable(launch_shell_permit_test launch_shell_permit_test.cpp)
target_link_libraries(launch_shell_permit_test PRIVATE prism_launch)
target_compile_options(launch_shell_permit_test PRIVATE -UNDEBUG)
add_test(NAME launch_shell_permit_test COMMAND launch_shell_permit_test)

if(TARGET prism_music_module)
    add_executable(music_module_test music_module_test.cpp)
    target_link_libraries(music_module_test PRIVATE prism_module_session)
    target_compile_options(music_module_test PRIVATE -UNDEBUG)
    add_dependencies(music_module_test prism_music_module)
    add_test(NAME music_module_test COMMAND music_module_test $<TARGET_FILE:prism_music_module>)
endif()

add_executable(launch_stream_test launch_stream_test.cpp)
target_link_libraries(launch_stream_test PRIVATE prism_launch)
target_compile_options(launch_stream_test PRIVATE -UNDEBUG)
add_test(NAME launch_stream_test COMMAND launch_stream_test)
foreach(mode IN ITEMS hang crash child)
    add_library(host_lifecycle_fixture_${mode} MODULE fixtures/host_lifecycle_module.cpp)
    target_link_libraries(host_lifecycle_fixture_${mode} PRIVATE prism_contracts Threads::Threads)
endforeach()
target_compile_definitions(host_lifecycle_fixture_hang PRIVATE TEST_HANG_INIT=1)
target_compile_definitions(host_lifecycle_fixture_crash PRIVATE TEST_CRASH_INIT=1)
target_compile_definitions(host_lifecycle_fixture_child PRIVATE TEST_CHILD_LAUNCH=1)
add_executable(module_launch_test module_launch_test.cpp)
target_link_libraries(module_launch_test PRIVATE prism_module_session)
target_compile_options(module_launch_test PRIVATE -UNDEBUG)
add_dependencies(module_launch_test host_lifecycle_fixture_child)
add_test(NAME module_launch_test COMMAND module_launch_test $<TARGET_FILE:host_lifecycle_fixture_child>)

add_executable(session_control_test session_control_test.cpp)
target_link_libraries(session_control_test PRIVATE prism_launch)
target_compile_options(session_control_test PRIVATE -UNDEBUG)
add_test(NAME session_control_test COMMAND session_control_test)
if(TARGET prism_desktop_module AND TARGET prism_settings_module)
    add_executable(shell_modules_test shell_modules_test.cpp)
    target_link_libraries(shell_modules_test PRIVATE prism_module_session)
    target_compile_options(shell_modules_test PRIVATE -UNDEBUG)
    add_test(NAME shell_modules_test COMMAND shell_modules_test
        $<TARGET_FILE:prism_desktop_module> $<TARGET_FILE:prism_topbar_module>
        $<TARGET_FILE:prism_dock_module> $<TARGET_FILE:prism_settings_module>)
endif()
add_library(legacy_module_fixture MODULE fixtures/legacy_module.c)
target_link_libraries(legacy_module_fixture PRIVATE prism_contracts)
add_executable(legacy_module_test legacy_module_test.cpp)
target_link_libraries(legacy_module_test PRIVATE prism_launch)
target_compile_options(legacy_module_test PRIVATE -UNDEBUG)
add_test(NAME legacy_module_test COMMAND legacy_module_test $<TARGET_FILE:legacy_module_fixture>)

add_executable(native_bsp_test native_bsp_test.cpp)
target_link_libraries(native_bsp_test PRIVATE prism_core prism_wayland_client)
target_compile_options(native_bsp_test PRIVATE -UNDEBUG)
add_test(NAME native_bsp_test COMMAND native_bsp_test)
set_tests_properties(native_bsp_test PROPERTIES TIMEOUT 40)

add_executable(surface_effects_state_test surface_effects_state_test.cpp)
target_link_libraries(surface_effects_state_test PRIVATE prism_core)
add_test(NAME surface_effects_state_test COMMAND surface_effects_state_test)

add_executable(effect_dependencies_test effect_dependencies_test.cpp)
target_link_libraries(effect_dependencies_test PRIVATE prism_core)
target_compile_options(effect_dependencies_test PRIVATE -UNDEBUG)
add_test(NAME effect_dependencies_test COMMAND effect_dependencies_test)

add_executable(render_scheduling_probe probes/render_scheduling_probe.cpp)
target_link_libraries(render_scheduling_probe PRIVATE prism_core prism_wayland_client)
target_include_directories(render_scheduling_probe PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
target_compile_options(render_scheduling_probe PRIVATE -UNDEBUG)
add_test(NAME render_scheduling_probe COMMAND render_scheduling_probe)
set_tests_properties(render_scheduling_probe PROPERTIES TIMEOUT 90)

add_executable(theme_protocol_test theme_protocol_test.cpp)
target_link_libraries(theme_protocol_test PRIVATE prism_launch prism_theme_compiler)
target_compile_options(theme_protocol_test PRIVATE -UNDEBUG)
add_test(NAME theme_protocol_test COMMAND theme_protocol_test)

add_executable(performance_samples_test performance_samples_test.cpp)
target_include_directories(performance_samples_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_compile_options(performance_samples_test PRIVATE -UNDEBUG)
add_test(NAME performance_samples_test COMMAND performance_samples_test)

add_executable(metrics_test metrics_test.cpp "${CMAKE_SOURCE_DIR}/demos/demo_settings/metrics.cpp")
target_include_directories(metrics_test PRIVATE "${CMAKE_SOURCE_DIR}/demos/demo_settings")
target_compile_definitions(metrics_test PRIVATE PRISM_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
add_test(NAME metrics_test COMMAND metrics_test)

add_executable(json_boundary_test json_boundary_test.cpp)
target_link_libraries(json_boundary_test PRIVATE prism_core prism_launch)
target_compile_options(json_boundary_test PRIVATE -UNDEBUG)
add_test(NAME json_boundary_test COMMAND json_boundary_test)
set_tests_properties(json_boundary_test PROPERTIES TIMEOUT 10)

add_executable(ui_load_test ui_load_test.cpp)
target_link_libraries(ui_load_test PRIVATE prism_client_scene Threads::Threads)
target_compile_options(ui_load_test PRIVATE -UNDEBUG)
add_test(NAME ui_load_test COMMAND ui_load_test)
set_tests_properties(ui_load_test PROPERTIES TIMEOUT 10)

add_executable(ui_presentation_test ui_presentation_test.cpp)
target_link_libraries(ui_presentation_test PRIVATE prism_contracts)
target_compile_options(ui_presentation_test PRIVATE -UNDEBUG)
add_test(NAME ui_presentation_test COMMAND ui_presentation_test)

add_executable(load_session_test load_session_test.cpp)
target_link_libraries(load_session_test PRIVATE prism_ui_loader)
target_compile_options(load_session_test PRIVATE -UNDEBUG)
add_test(NAME load_session_test COMMAND load_session_test)
set_tests_properties(load_session_test PROPERTIES TIMEOUT 20)

if(TARGET prism_app_host_runtime)
    add_library(async_master_fixture MODULE fixtures/async_master_module.cpp)
    target_link_libraries(async_master_fixture PRIVATE prism_contracts)
    add_executable(async_master_probe probes/async_master_probe.cpp)
    target_link_libraries(async_master_probe PRIVATE prism_app_host_runtime Threads::Threads)
    target_compile_options(async_master_probe PRIVATE -UNDEBUG)
    add_dependencies(async_master_probe async_master_fixture)
endif()

if(TARGET prism_app_host_runtime)
    add_executable(host_driver_prepare_test host_driver_prepare_test.cpp)
    target_include_directories(host_driver_prepare_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/host")
    target_link_libraries(host_driver_prepare_test PRIVATE prism_app_host_runtime)
    target_compile_options(host_driver_prepare_test PRIVATE -UNDEBUG -fno-access-control)
    target_link_options(host_driver_prepare_test PRIVATE
        -Wl,--wrap=eglQueryString -Wl,--wrap=eglGetDisplay -Wl,--wrap=eglInitialize
        -Wl,--wrap=eglCreateContext -Wl,--wrap=eglCreateWindowSurface
        -Wl,--wrap=wl_display_connect)
    add_test(NAME host_driver_prepare_test COMMAND host_driver_prepare_test)
    set_tests_properties(host_driver_prepare_test PROPERTIES TIMEOUT 10)

    add_executable(host_pump_timing_test host_pump_timing_test.cpp)
    target_include_directories(host_pump_timing_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/host"
        "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(host_pump_timing_test PRIVATE prism_app_host_runtime)
    target_compile_options(host_pump_timing_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME host_pump_timing_test COMMAND host_pump_timing_test)
    set_tests_properties(host_pump_timing_test PROPERTIES TIMEOUT 10)

    add_executable(host_preview_lifecycle_test host_preview_lifecycle_test.cpp)
    target_include_directories(host_preview_lifecycle_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/host"
        "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(host_preview_lifecycle_test PRIVATE prism_app_host_runtime Threads::Threads)
    target_compile_options(host_preview_lifecycle_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME host_preview_lifecycle_test COMMAND host_preview_lifecycle_test)
    set_tests_properties(host_preview_lifecycle_test PROPERTIES TIMEOUT 20)

    add_executable(host_master_overlap_test host_master_overlap_test.cpp)
    target_include_directories(host_master_overlap_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/host"
        "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(host_master_overlap_test PRIVATE prism_app_host_runtime Threads::Threads)
    target_compile_options(host_master_overlap_test PRIVATE -UNDEBUG -fno-access-control)
    target_link_options(host_master_overlap_test PRIVATE
        "-Wl,--wrap=_ZN5prism3sdk22PackageFrontendRequestERKNS_6launch10AppPackageERKNS1_15PackageFrontendENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE")
    add_test(NAME host_master_overlap_test COMMAND host_master_overlap_test)
    set_tests_properties(host_master_overlap_test PROPERTIES TIMEOUT 30)

    add_executable(demo_startup_probe probes/demo_startup_probe.cpp)
    target_link_libraries(demo_startup_probe PRIVATE prism_app_host_runtime prism_theme_compiler
        Threads::Threads nlohmann_json::nlohmann_json)
    target_compile_options(demo_startup_probe PRIVATE -UNDEBUG)

    add_executable(frontend_cost_probe probes/frontend_cost_probe.cpp)
    target_link_libraries(frontend_cost_probe PRIVATE prism_app_host_runtime
        nlohmann_json::nlohmann_json Threads::Threads)
    target_compile_options(frontend_cost_probe PRIVATE -UNDEBUG)
endif()

add_executable(task_scheduler_test task_scheduler_test.cpp)
target_link_libraries(task_scheduler_test PRIVATE prism_task_scheduler prism_client_dsl)
target_compile_options(task_scheduler_test PRIVATE -UNDEBUG)
add_test(NAME task_scheduler_test COMMAND task_scheduler_test)
set_tests_properties(task_scheduler_test PROPERTIES TIMEOUT 30)

add_executable(session_task_budget_test session_task_budget_test.cpp)
target_link_libraries(session_task_budget_test PRIVATE prism_task_budget)
target_compile_options(session_task_budget_test PRIVATE -UNDEBUG)
add_test(NAME session_task_budget_test COMMAND session_task_budget_test)
set_tests_properties(session_task_budget_test PROPERTIES TIMEOUT 25)

add_executable(load_plan_test load_plan_test.cpp)
target_link_libraries(load_plan_test PRIVATE prism_load_plan)
target_compile_options(load_plan_test PRIVATE -UNDEBUG)
add_test(NAME load_plan_test COMMAND load_plan_test)
set_tests_properties(load_plan_test PROPERTIES TIMEOUT 20)

add_executable(master_load_session_test master_load_session_test.cpp)
target_link_libraries(master_load_session_test PRIVATE prism_ui_loader)
target_compile_options(master_load_session_test PRIVATE -UNDEBUG)
add_test(NAME master_load_session_test COMMAND master_load_session_test)
set_tests_properties(master_load_session_test PROPERTIES TIMEOUT 25)

add_executable(image_scheduler_test image_scheduler_test.cpp)
target_link_libraries(image_scheduler_test PRIVATE prism_client_scene prism_task_scheduler)
target_compile_options(image_scheduler_test PRIVATE -UNDEBUG)
add_test(NAME image_scheduler_test COMMAND image_scheduler_test)
set_tests_properties(image_scheduler_test PROPERTIES TIMEOUT 25)

# Explicit bounded native performance probe; not a CTest timing gate or installed product.
add_executable(scene_transaction_scaling_probe probes/scene_transaction_scaling.cpp)
target_link_libraries(scene_transaction_scaling_probe PRIVATE prism_client_scene nlohmann_json::nlohmann_json)

add_executable(scene_node_ownership_test scene_node_ownership_test.cpp)
target_link_libraries(scene_node_ownership_test PRIVATE prism_client_scene)
target_compile_options(scene_node_ownership_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME scene_node_ownership_test COMMAND scene_node_ownership_test)
set_tests_properties(scene_node_ownership_test PROPERTIES TIMEOUT 20)

add_executable(scene_region_transaction_test scene_region_transaction_test.cpp)
target_link_libraries(scene_region_transaction_test PRIVATE prism_client_scene)
target_compile_options(scene_region_transaction_test PRIVATE -UNDEBUG)
add_test(NAME scene_region_transaction_test COMMAND scene_region_transaction_test)
set_tests_properties(scene_region_transaction_test PROPERTIES TIMEOUT 20)

add_executable(scene_transition_test scene_transition_test.cpp)
target_link_libraries(scene_transition_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(scene_transition_test PRIVATE -UNDEBUG)
add_test(NAME scene_transition_test COMMAND scene_transition_test)
set_tests_properties(scene_transition_test PROPERTIES TIMEOUT 20)

add_executable(scene_state_test scene_state_test.cpp)
target_link_libraries(scene_state_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(scene_state_test PRIVATE -UNDEBUG)
add_test(NAME scene_state_test COMMAND scene_state_test)
set_tests_properties(scene_state_test PROPERTIES TIMEOUT 20)

# Async business fixtures exercise the CPU-only bridge; no production installs.
add_library(module_work_fixture MODULE fixtures/module_work.cpp)
target_link_libraries(module_work_fixture PRIVATE prism_contracts Threads::Threads)
target_compile_options(module_work_fixture PRIVATE -UNDEBUG)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(module_work_fixture PRIVATE -fno-gnu-unique)
endif()
add_library(module_work_load_fixture MODULE fixtures/module_work_load.c)
target_link_libraries(module_work_load_fixture PRIVATE prism_contracts)
add_library(module_work_partial_fixture MODULE fixtures/module_work_partial.c)
target_link_libraries(module_work_partial_fixture PRIVATE prism_contracts)
add_executable(module_work_test module_work_test.cpp)
target_link_libraries(module_work_test PRIVATE prism_module_session prism_task_scheduler ${CMAKE_DL_LIBS})
target_compile_options(module_work_test PRIVATE -UNDEBUG)
add_dependencies(module_work_test module_work_fixture module_work_load_fixture module_work_partial_fixture)
add_test(NAME module_work_test COMMAND module_work_test $<TARGET_FILE:module_work_fixture>
    $<TARGET_FILE:module_work_load_fixture> $<TARGET_FILE:module_work_partial_fixture>)
set_tests_properties(module_work_test PROPERTIES TIMEOUT 30)

if(TARGET prism_app_host_runtime)
    add_library(async_business_fixture MODULE fixtures/async_business_module.cpp)
    target_link_libraries(async_business_fixture PRIVATE prism_contracts)
    add_executable(async_business_probe probes/async_business_probe.cpp)
    target_link_libraries(async_business_probe PRIVATE prism_app_host_runtime Threads::Threads
        nlohmann_json::nlohmann_json)
    target_compile_options(async_business_probe PRIVATE -UNDEBUG)
    add_dependencies(async_business_probe async_business_fixture)
endif()

add_executable(scene_input_snapshot_test scene_input_snapshot_test.cpp)
target_link_libraries(scene_input_snapshot_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(scene_input_snapshot_test PRIVATE -UNDEBUG)
add_test(NAME scene_input_snapshot_test COMMAND scene_input_snapshot_test)
set_tests_properties(scene_input_snapshot_test PROPERTIES TIMEOUT 20)

add_executable(layout_control_protocol_test layout_control_protocol_test.cpp)
target_link_libraries(layout_control_protocol_test PRIVATE prism_launch)
add_test(NAME layout_control_protocol_test COMMAND layout_control_protocol_test)
add_executable(scene_gesture_test scene_gesture_test.cpp)
target_link_libraries(scene_gesture_test PRIVATE prism_client_dsl prism_client_scene)
add_test(NAME scene_gesture_test COMMAND scene_gesture_test)
add_executable(layout_control_authority_test layout_control_authority_test.cpp)
target_link_libraries(layout_control_authority_test PRIVATE prism_core)
add_test(NAME layout_control_authority_test COMMAND layout_control_authority_test)

add_executable(layout_control_bridge_test layout_control_bridge_test.cpp)
target_link_libraries(layout_control_bridge_test PRIVATE prism_module_session)
add_test(NAME layout_control_bridge_test COMMAND layout_control_bridge_test)
add_library(layout_control_module_fixture MODULE fixtures/layout_control_module.c)
target_link_libraries(layout_control_module_fixture PRIVATE prism_contracts)
add_executable(module_control_test module_control_test.cpp)
target_link_libraries(module_control_test PRIVATE prism_module_session)
add_dependencies(module_control_test layout_control_module_fixture)
add_test(NAME module_control_test COMMAND module_control_test $<TARGET_FILE:layout_control_module_fixture>)
add_executable(native_layout_control_test native_layout_control_test.cpp)
target_link_libraries(native_layout_control_test PRIVATE prism_core prism_wayland_client)
add_test(NAME native_layout_control_test COMMAND native_layout_control_test)
set_tests_properties(native_layout_control_test PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)

add_executable(native_group_mode_test native_group_mode_test.cpp)
target_link_libraries(native_group_mode_test PRIVATE prism_core prism_wayland_client)
add_test(NAME native_group_mode_test COMMAND native_group_mode_test)
set_tests_properties(native_group_mode_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

add_executable(group_pointer_probe probes/group_pointer_probe.cpp ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
target_include_directories(group_pointer_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}")
target_link_libraries(group_pointer_probe PRIVATE prism_client_dsl prism_client_scene
    prism_theme_compiler ${WAYLAND_CLIENT_LIBRARIES} ${XKBCOMMON_LIBRARIES})

add_executable(tree_boundary_constraints_test tree_boundary_constraints_test.cpp)
target_link_libraries(tree_boundary_constraints_test PRIVATE prism_core)
add_test(NAME tree_boundary_constraints_test COMMAND tree_boundary_constraints_test)
add_executable(native_boundary_control_test native_boundary_control_test.cpp)
target_link_libraries(native_boundary_control_test PRIVATE prism_core prism_wayland_client)
target_include_directories(native_boundary_control_test PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_test(NAME native_boundary_control_test COMMAND native_boundary_control_test)
set_tests_properties(native_boundary_control_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

add_executable(native_window_control_test native_window_control_test.cpp)
target_link_libraries(native_window_control_test PRIVATE prism_core prism_wayland_client)
target_include_directories(native_window_control_test PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
add_test(NAME native_window_control_test COMMAND native_window_control_test)
set_tests_properties(native_window_control_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

add_executable(motion_contract_test motion_contract_test.cpp)
target_link_libraries(motion_contract_test PRIVATE prism_theme_compiler)
target_compile_options(motion_contract_test PRIVATE -UNDEBUG)
add_test(NAME motion_contract_test COMMAND motion_contract_test)
add_executable(animation_geometry_test animation_geometry_test.cpp)
target_link_libraries(animation_geometry_test PRIVATE prism_animation_core)
target_compile_options(animation_geometry_test PRIVATE -UNDEBUG)
add_test(NAME animation_geometry_test COMMAND animation_geometry_test)

add_executable(native_geometry_motion_test native_geometry_motion_test.cpp)
target_link_libraries(native_geometry_motion_test PRIVATE prism_core prism_wayland_client)
target_include_directories(native_geometry_motion_test PRIVATE "${CMAKE_BINARY_DIR}/prism/platform/wayland_client")
target_compile_options(native_geometry_motion_test PRIVATE -UNDEBUG)
add_test(NAME native_geometry_motion_test COMMAND native_geometry_motion_test)
set_tests_properties(native_geometry_motion_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

add_executable(animation_group_geometry_test animation_group_geometry_test.cpp)
target_link_libraries(animation_group_geometry_test PRIVATE prism_animation_core)
target_compile_options(animation_group_geometry_test PRIVATE -UNDEBUG)
add_test(NAME animation_group_geometry_test COMMAND animation_group_geometry_test)

add_executable(group_geometry_layout_test group_geometry_layout_test.cpp)
target_link_libraries(group_geometry_layout_test PRIVATE prism_core)
target_compile_options(group_geometry_layout_test PRIVATE -UNDEBUG)
add_test(NAME group_geometry_layout_test COMMAND group_geometry_layout_test)

if(TARGET prism_notepad_module)
    add_executable(notepad_test notepad_test.cpp ../prism-notepad/module.cpp ../prism-notepad/notepad.cpp ../prism-notepad/notepad_tasks.cpp ../prism-notepad/notepad_files.cpp ../prism-notepad/notepad_publish.cpp ../prism-notepad/notepad_feedback.cpp ../prism-notepad/files.cpp)
    target_link_libraries(notepad_test PRIVATE prism_frontend_compilation prism_launch prism_client_scene prism_client_dsl prism_load_plan nlohmann_json::nlohmann_json)
    target_compile_options(notepad_test PRIVATE -UNDEBUG)
    add_test(NAME notepad_test COMMAND notepad_test "${PROJECT_SOURCE_DIR}/prism-notepad")
endif()
if(TARGET prism_notepad_module AND TARGET prism_skia_raster)
    add_executable(notepad_visual_test notepad_visual_test.cpp)
    target_link_libraries(notepad_visual_test PRIVATE prism_frontend_compilation prism_launch prism_client_scene prism_load_plan prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(notepad_visual_test PRIVATE -UNDEBUG)
    add_test(NAME notepad_visual_test COMMAND notepad_visual_test "${PROJECT_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/notepad-previews")
endif()

add_executable(skill_visual_example_test skill_visual_example_test.cpp)
target_link_libraries(skill_visual_example_test PRIVATE prism_client_dsl prism_client_scene
    prism_text_shaper prism_theme_compiler)
target_compile_definitions(skill_visual_example_test PRIVATE PRISM_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
target_compile_options(skill_visual_example_test PRIVATE -UNDEBUG)
add_test(NAME skill_visual_example_test COMMAND skill_visual_example_test)

if(TARGET prism_text_shaper AND TARGET prism_settings_module)
    add_executable(demo_layout_test demo_layout_test.cpp)
    target_link_libraries(demo_layout_test PRIVATE prism_frontend_compilation prism_launch prism_client_scene prism_load_plan prism_theme_compiler prism_text_shaper)
    add_test(NAME demo_layout_test COMMAND demo_layout_test "${PROJECT_SOURCE_DIR}")
endif()

add_executable(viewport_conditions_test viewport_conditions_test.cpp)
target_link_libraries(viewport_conditions_test PRIVATE prism_client_scene prism_client_dsl)
add_test(NAME viewport_conditions_test COMMAND viewport_conditions_test)

add_executable(dsl_enabled_test dsl_enabled_test.cpp)
target_link_libraries(dsl_enabled_test PRIVATE prism_client_scene prism_client_dsl)
target_compile_options(dsl_enabled_test PRIVATE -UNDEBUG)
add_test(NAME dsl_enabled_test COMMAND dsl_enabled_test)

add_executable(text_line_height_test text_line_height_test.cpp)
target_link_libraries(text_line_height_test PRIVATE prism_client_scene prism_client_dsl)
target_compile_options(text_line_height_test PRIVATE -UNDEBUG)
add_test(NAME text_line_height_test COMMAND text_line_height_test)

if(TARGET prism_skia_raster)
    add_executable(interface_controls_probe probes/interface_controls_probe.cpp)
    target_link_libraries(interface_controls_probe PRIVATE prism_client_scene prism_client_dsl
        prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(interface_controls_probe PRIVATE -UNDEBUG)
    add_test(NAME interface_controls_test COMMAND interface_controls_probe "${CMAKE_SOURCE_DIR}")
endif()

add_executable(control_value_test control_value_test.cpp)
target_link_libraries(control_value_test PRIVATE prism_client_scene)
target_compile_options(control_value_test PRIVATE -UNDEBUG)
add_test(NAME control_value_test COMMAND control_value_test)

add_library(control_value_module_fixture MODULE fixtures/control_value_module.c)
target_link_libraries(control_value_module_fixture PRIVATE prism_contracts)
add_executable(checkbox_test checkbox_test.cpp)
target_link_libraries(checkbox_test PRIVATE prism_client_scene prism_client_dsl prism_module_session)
target_compile_options(checkbox_test PRIVATE -UNDEBUG)
add_dependencies(checkbox_test control_value_module_fixture)
add_test(NAME checkbox_test COMMAND checkbox_test $<TARGET_FILE:control_value_module_fixture>)

add_library(control_value_partial_fixture MODULE fixtures/control_value_partial.c)
target_link_libraries(control_value_partial_fixture PRIVATE prism_contracts)
add_executable(control_value_abi_test control_value_abi_test.cpp)
target_link_libraries(control_value_abi_test PRIVATE prism_module_session)
target_compile_options(control_value_abi_test PRIVATE -UNDEBUG)
add_dependencies(control_value_abi_test control_value_module_fixture control_value_partial_fixture legacy_module_fixture)
add_test(NAME control_value_abi_test COMMAND control_value_abi_test
    $<TARGET_FILE:control_value_module_fixture> $<TARGET_FILE:control_value_partial_fixture>
    $<TARGET_FILE:legacy_module_fixture>)

if(TARGET prism_skia_raster)
    add_executable(checkbox_visual_probe probes/checkbox_visual_probe.cpp)
    target_link_libraries(checkbox_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_module_session prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(checkbox_visual_probe PRIVATE -UNDEBUG)
    add_dependencies(checkbox_visual_probe control_value_module_fixture)
    add_test(NAME checkbox_visual_test COMMAND checkbox_visual_probe "${CMAKE_SOURCE_DIR}"
        $<TARGET_FILE:control_value_module_fixture>)
endif()

add_library(choice_module_fixture MODULE fixtures/choice_module.c)
target_link_libraries(choice_module_fixture PRIVATE prism_contracts)
add_executable(choice_test choice_test.cpp)
target_link_libraries(choice_test PRIVATE prism_client_scene prism_client_dsl prism_module_session)
target_compile_options(choice_test PRIVATE -UNDEBUG)
add_dependencies(choice_test choice_module_fixture)
add_test(NAME choice_test COMMAND choice_test $<TARGET_FILE:choice_module_fixture>)

if(TARGET prism_skia_raster)
    add_executable(choice_visual_probe probes/choice_visual_probe.cpp)
    target_link_libraries(choice_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_module_session prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(choice_visual_probe PRIVATE -UNDEBUG)
    add_dependencies(choice_visual_probe choice_module_fixture)
    add_test(NAME choice_visual_test COMMAND choice_visual_probe "${CMAKE_SOURCE_DIR}"
        $<TARGET_FILE:choice_module_fixture>)
endif()

add_executable(control_value_delivery_test control_value_delivery_test.cpp)
target_link_libraries(control_value_delivery_test PRIVATE prism_client_scene prism_client_dsl prism_module_session)
target_compile_options(control_value_delivery_test PRIVATE -UNDEBUG)
add_dependencies(control_value_delivery_test control_value_module_fixture)
add_test(NAME control_value_delivery_test COMMAND control_value_delivery_test $<TARGET_FILE:control_value_module_fixture>)

add_library(slider_module_fixture MODULE fixtures/slider_module.c)
target_link_libraries(slider_module_fixture PRIVATE prism_contracts)
add_executable(slider_test slider_test.cpp)
target_link_libraries(slider_test PRIVATE prism_client_scene prism_client_dsl prism_module_session)
target_compile_options(slider_test PRIVATE -UNDEBUG)
add_dependencies(slider_test slider_module_fixture)
add_test(NAME slider_test COMMAND slider_test $<TARGET_FILE:slider_module_fixture>)
if(TARGET prism_skia_raster)
    add_executable(slider_visual_probe probes/slider_visual_probe.cpp)
    target_link_libraries(slider_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_module_session prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(slider_visual_probe PRIVATE -UNDEBUG)
    add_dependencies(slider_visual_probe slider_module_fixture)
    add_test(NAME slider_visual_test COMMAND slider_visual_probe "${CMAKE_SOURCE_DIR}"
        $<TARGET_FILE:slider_module_fixture>)
endif()

add_executable(scroll_view_test scroll_view_test.cpp)
target_link_libraries(scroll_view_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
target_compile_options(scroll_view_test PRIVATE -UNDEBUG)
add_test(NAME scroll_view_test COMMAND scroll_view_test "${CMAKE_SOURCE_DIR}/resources/themes")
if(TARGET prism_skia_raster)
    add_executable(scroll_visual_probe probes/scroll_visual_probe.cpp)
    target_link_libraries(scroll_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_theme_compiler prism_text_shaper prism_skia_raster)
    target_compile_options(scroll_visual_probe PRIVATE -UNDEBUG)
    add_test(NAME scroll_visual_test COMMAND scroll_visual_probe "${CMAKE_SOURCE_DIR}")
endif()

add_executable(popup_core_test popup_core_test.cpp)
target_link_libraries(popup_core_test PRIVATE prism_popup_core)
add_test(NAME popup_core_test COMMAND popup_core_test)
add_executable(popup_positioner_test popup_positioner_test.cpp)
target_link_libraries(popup_positioner_test PRIVATE prism_popup_positioner_contract)
target_compile_options(popup_positioner_test PRIVATE -UNDEBUG)
add_test(NAME popup_positioner_test COMMAND popup_positioner_test)

add_executable(scene_popup_test scene_popup_test.cpp)
target_link_libraries(scene_popup_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
add_executable(popup_surface_plan_test popup_surface_plan_test.cpp)
target_link_libraries(popup_surface_plan_test PRIVATE prism_client_scene)
add_test(NAME popup_surface_plan_test COMMAND popup_surface_plan_test)

add_executable(popup_surface_adoption_test popup_surface_adoption_test.cpp)
target_link_libraries(popup_surface_adoption_test PRIVATE prism_client_scene)
add_test(NAME popup_surface_adoption_test COMMAND popup_surface_adoption_test)

add_executable(popup_surface_effects_test popup_surface_effects_test.cpp)
target_link_libraries(popup_surface_effects_test PRIVATE prism_client_scene)
add_test(NAME popup_surface_effects_test COMMAND popup_surface_effects_test)

add_executable(popup_backdrop_barrier_test popup_backdrop_barrier_test.cpp)
target_link_libraries(popup_backdrop_barrier_test PRIVATE prism_contracts)
target_include_directories(popup_backdrop_barrier_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
target_compile_options(popup_backdrop_barrier_test PRIVATE -UNDEBUG)
add_test(NAME popup_backdrop_barrier_test COMMAND popup_backdrop_barrier_test)
add_test(NAME scene_popup_test COMMAND scene_popup_test "${CMAKE_SOURCE_DIR}/resources/themes")
if(TARGET prism_skia_raster)
    add_executable(popup_visual_probe probes/popup_visual_probe.cpp)
    target_link_libraries(popup_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_theme_compiler prism_text_shaper prism_skia_raster)
    add_test(NAME popup_visual_test COMMAND popup_visual_probe "${CMAKE_SOURCE_DIR}")
endif()

add_executable(scene_menu_test scene_menu_test.cpp)
target_link_libraries(scene_menu_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
add_test(NAME scene_menu_test COMMAND scene_menu_test "${CMAKE_SOURCE_DIR}/resources/themes")

add_executable(task_session_test task_session_test.cpp)
target_link_libraries(task_session_test PRIVATE prism_owner_task_core Threads::Threads)
target_compile_options(task_session_test PRIVATE -UNDEBUG)
add_test(NAME task_session_test COMMAND task_session_test)

add_executable(task_presentation_test task_presentation_test.cpp)
target_link_libraries(task_presentation_test PRIVATE prism_task_presentation_core prism_owner_task_core)
target_compile_options(task_presentation_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME task_presentation_test COMMAND task_presentation_test)

add_executable(scene_owner_modal_motion_test scene_owner_modal_motion_test.cpp)
target_link_libraries(scene_owner_modal_motion_test PRIVATE prism_client_scene prism_client_dsl)
target_compile_options(scene_owner_modal_motion_test PRIVATE -UNDEBUG)
add_test(NAME scene_owner_modal_motion_test COMMAND scene_owner_modal_motion_test)

add_executable(scene_owner_modal_test scene_owner_modal_test.cpp)
target_link_libraries(scene_owner_modal_test PRIVATE prism_client_scene prism_client_dsl
    prism_theme_compiler)
target_compile_options(scene_owner_modal_test PRIVATE -UNDEBUG)
add_test(NAME scene_owner_modal_test COMMAND scene_owner_modal_test)

if(TARGET prism_client_app)
    add_executable(client_owner_task_motion_test client_owner_task_motion_test.cpp)
    target_include_directories(client_owner_task_motion_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_owner_task_motion_test PRIVATE prism_client_app prism_theme_compiler prism_load_plan)
    target_compile_options(client_owner_task_motion_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_owner_task_motion_test COMMAND client_owner_task_motion_test)
    add_executable(client_owner_task_test client_owner_task_test.cpp)
    target_include_directories(client_owner_task_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_owner_task_test PRIVATE prism_client_app)
    # Private access only assembles the isolated metadata fixture; production
    # APIs keep the real submission and Scene adoption gates.
    target_compile_options(client_owner_task_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_owner_task_test COMMAND client_owner_task_test)
endif()
if(TARGET prism_skia_raster)
    add_executable(menu_visual_probe probes/menu_visual_probe.cpp)
    target_link_libraries(menu_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_theme_compiler prism_text_shaper prism_skia_raster)
    add_test(NAME menu_visual_test COMMAND menu_visual_probe "${CMAKE_SOURCE_DIR}")
endif()

add_executable(rounded_region_test rounded_region_test.cpp)
target_link_libraries(rounded_region_test PRIVATE prism_contracts)
add_test(NAME rounded_region_test COMMAND rounded_region_test)
add_executable(contour_contract_test contour_contract_test.cpp)
target_link_libraries(contour_contract_test PRIVATE prism_contour_contract)
target_compile_options(contour_contract_test PRIVATE -UNDEBUG)
add_test(NAME contour_contract_test COMMAND contour_contract_test)
add_executable(contour_mixed_raster_test contour_mixed_raster_test.cpp)
target_link_libraries(contour_mixed_raster_test PRIVATE prism_contour_contract)
add_test(NAME contour_mixed_raster_test COMMAND contour_mixed_raster_test)
add_executable(dsl_contour_test dsl_contour_test.cpp)
target_link_libraries(dsl_contour_test PRIVATE prism_load_plan)
add_test(NAME dsl_contour_test COMMAND dsl_contour_test)
add_executable(panel_contour_test panel_contour_test.cpp)
target_link_libraries(panel_contour_test PRIVATE prism_contour_contract)
add_test(NAME panel_contour_test COMMAND panel_contour_test)
add_executable(dsl_contour_recipe_test dsl_contour_recipe_test.cpp)
target_link_libraries(dsl_contour_recipe_test PRIVATE prism_load_plan)
add_test(NAME dsl_contour_recipe_test COMMAND dsl_contour_recipe_test)
add_executable(scene_attached_panel_test scene_attached_panel_test.cpp)
target_link_libraries(scene_attached_panel_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
add_test(NAME scene_attached_panel_test COMMAND scene_attached_panel_test "${CMAKE_SOURCE_DIR}")
add_executable(surface_effect_contract_test surface_effect_contract_test.cpp)
target_link_libraries(surface_effect_contract_test PRIVATE prism_surface_effect_contract)
add_test(NAME surface_effect_contract_test COMMAND surface_effect_contract_test)
add_executable(surface_effects_protocol_test surface_effects_protocol_test.cpp)
target_link_libraries(surface_effects_protocol_test PRIVATE prism_core ${WAYLAND_CLIENT_LIBRARIES})
add_test(NAME surface_effects_protocol_test COMMAND surface_effects_protocol_test)
add_test(NAME surface_effects_contour_gpu_test COMMAND surface_effects_protocol_test --gpu)
set_tests_properties(surface_effects_protocol_test surface_effects_contour_gpu_test
    PROPERTIES TIMEOUT 45)
add_executable(surface_effects_coverage_test surface_effects_coverage_test.cpp)
target_include_directories(surface_effects_coverage_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/src/wm")
target_link_libraries(surface_effects_coverage_test PRIVATE prism_core)
add_test(NAME surface_effects_coverage_test COMMAND surface_effects_coverage_test)
add_executable(wayland_effects_client_test wayland_effects_client_test.cpp)
target_link_libraries(wayland_effects_client_test PRIVATE prism_wayland_client prism_core)
add_test(NAME wayland_effects_client_test COMMAND wayland_effects_client_test)
set_tests_properties(wayland_effects_client_test PROPERTIES TIMEOUT 25)
if(TARGET prism_skia_raster)
    add_executable(attached_panel_visual_probe probes/attached_panel_visual_probe.cpp)
    target_link_libraries(attached_panel_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_skia_raster prism_text_shaper prism_theme_compiler)
    add_test(NAME attached_panel_visual_test COMMAND attached_panel_visual_probe "${CMAKE_SOURCE_DIR}")
    add_executable(contour_render_test contour_render_test.cpp)
    target_link_libraries(contour_render_test PRIVATE prism_skia_raster)
    target_compile_options(contour_render_test PRIVATE -UNDEBUG)
    add_test(NAME contour_render_test COMMAND contour_render_test)
    add_executable(scene_contour_test scene_contour_test.cpp)
    target_link_libraries(scene_contour_test PRIVATE prism_client_scene prism_client_dsl prism_skia_raster)
    add_test(NAME scene_contour_test COMMAND scene_contour_test)
    add_executable(scene_contour_visual_probe probes/scene_contour_visual_probe.cpp)
    target_link_libraries(scene_contour_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_skia_raster prism_text_shaper prism_theme_compiler)
    add_test(NAME scene_contour_visual_test COMMAND scene_contour_visual_probe "${CMAKE_SOURCE_DIR}")
    add_executable(rounded_scene_test rounded_scene_test.cpp)
    target_link_libraries(rounded_scene_test PRIVATE prism_client_scene prism_client_dsl prism_skia_raster)
    add_test(NAME rounded_scene_test COMMAND rounded_scene_test)
endif()

add_library(owner_task_fixture SHARED fixtures/owner_task_module.c)
target_include_directories(owner_task_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
add_library(owner_task_old_fixture SHARED fixtures/owner_task_partial.c)
target_include_directories(owner_task_old_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_compile_definitions(owner_task_old_fixture PRIVATE TEST_OWNER_TASK_EXACT_PREFIX=1)
add_library(owner_task_partial_fixture SHARED fixtures/owner_task_partial.c)
target_include_directories(owner_task_partial_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
add_executable(module_owner_task_test module_owner_task_test.cpp)
target_link_libraries(module_owner_task_test PRIVATE prism_module_session ${CMAKE_DL_LIBS} Threads::Threads)
add_dependencies(module_owner_task_test owner_task_fixture owner_task_old_fixture owner_task_partial_fixture)
add_test(NAME module_owner_task_test COMMAND module_owner_task_test
    $<TARGET_FILE:owner_task_fixture> $<TARGET_FILE:owner_task_old_fixture>
    $<TARGET_FILE:owner_task_partial_fixture>)

add_library(close_fixture SHARED fixtures/close_module.c)
target_include_directories(close_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
add_library(close_old_fixture SHARED fixtures/close_module.c)
target_include_directories(close_old_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_compile_definitions(close_old_fixture PRIVATE TEST_CLOSE_PREFIX=1)
add_library(close_partial_fixture SHARED fixtures/close_module.c)
target_include_directories(close_partial_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
target_compile_definitions(close_partial_fixture PRIVATE TEST_CLOSE_PREFIX=1 TEST_CLOSE_PARTIAL=1)
add_executable(module_close_test module_close_test.cpp)
target_link_libraries(module_close_test PRIVATE prism_module_session ${CMAKE_DL_LIBS} Threads::Threads)
target_compile_options(module_close_test PRIVATE -UNDEBUG -fno-access-control)
add_dependencies(module_close_test close_fixture close_old_fixture close_partial_fixture legacy_module_fixture)
add_test(NAME module_close_test COMMAND module_close_test $<TARGET_FILE:close_fixture>
    $<TARGET_FILE:close_old_fixture> $<TARGET_FILE:close_partial_fixture>
    $<TARGET_FILE:legacy_module_fixture>)

if(TARGET prism_client_app)
    add_executable(client_close_test client_close_test.cpp)
    target_include_directories(client_close_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_close_test PRIVATE prism_client_app Threads::Threads)
    target_compile_options(client_close_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_close_test COMMAND client_close_test)
endif()
add_executable(owner_task_panel_test owner_task_panel_test.cpp)
target_link_libraries(owner_task_panel_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
add_test(NAME owner_task_panel_test COMMAND owner_task_panel_test)

add_executable(owner_feedback_session_test owner_feedback_session_test.cpp)
target_link_libraries(owner_feedback_session_test PRIVATE prism_owner_feedback_core)
target_compile_options(owner_feedback_session_test PRIVATE -UNDEBUG)
add_test(NAME owner_feedback_session_test COMMAND owner_feedback_session_test)

add_executable(owner_feedback_test owner_feedback_test.cpp)
target_link_libraries(owner_feedback_test PRIVATE prism_owner_feedback_contract)
target_compile_options(owner_feedback_test PRIVATE -UNDEBUG)
add_test(NAME owner_feedback_test COMMAND owner_feedback_test)

add_executable(owner_feedback_panel_test owner_feedback_panel_test.cpp)
target_link_libraries(owner_feedback_panel_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
target_compile_options(owner_feedback_panel_test PRIVATE -UNDEBUG)
add_test(NAME owner_feedback_panel_test COMMAND owner_feedback_panel_test)

if(TARGET prism_client_app)
    add_executable(client_feedback_test client_feedback_test.cpp)
    target_include_directories(client_feedback_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_feedback_test PRIVATE prism_client_app prism_theme_compiler)
    target_compile_options(client_feedback_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_feedback_test COMMAND client_feedback_test)
    find_package(PNG REQUIRED)
    add_executable(owner_feedback_visual_probe probes/owner_feedback_visual_probe.cpp)
    target_link_libraries(owner_feedback_visual_probe PRIVATE prism_client_scene prism_client_dsl
        prism_theme_compiler prism_text_shaper prism_skia_raster PNG::PNG)
    target_compile_options(owner_feedback_visual_probe PRIVATE -UNDEBUG)
endif()

add_library(feedback_fixture SHARED fixtures/feedback_module.c)
add_library(feedback_no_action_fixture SHARED fixtures/feedback_module.c)
target_compile_definitions(feedback_no_action_fixture PRIVATE TEST_FEEDBACK_NO_ACTION=1)
add_library(feedback_old_fixture SHARED fixtures/feedback_module.c)
target_compile_definitions(feedback_old_fixture PRIVATE TEST_FEEDBACK_PREFIX=1)
add_library(feedback_partial_fixture SHARED fixtures/feedback_module.c)
target_compile_definitions(feedback_partial_fixture PRIVATE TEST_FEEDBACK_PREFIX=1 TEST_FEEDBACK_PARTIAL=1)
foreach(fixture feedback_fixture feedback_no_action_fixture feedback_old_fixture feedback_partial_fixture)
    target_include_directories(${fixture} PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
endforeach()
add_executable(module_feedback_test module_feedback_test.cpp)
target_include_directories(module_feedback_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/host")
target_link_libraries(module_feedback_test PRIVATE prism_module_session ${CMAKE_DL_LIBS} Threads::Threads)
target_compile_options(module_feedback_test PRIVATE -UNDEBUG -fno-access-control)
add_dependencies(module_feedback_test feedback_fixture feedback_no_action_fixture feedback_old_fixture feedback_partial_fixture)
add_test(NAME module_feedback_test COMMAND module_feedback_test $<TARGET_FILE:feedback_fixture>
    $<TARGET_FILE:feedback_no_action_fixture> $<TARGET_FILE:feedback_old_fixture>
    $<TARGET_FILE:feedback_partial_fixture>)

add_executable(file_task_model_test file_task_model_test.cpp)
target_link_libraries(file_task_model_test PRIVATE prism_file_task_model)
target_compile_options(file_task_model_test PRIVATE -UNDEBUG)
add_test(NAME file_task_model_test COMMAND file_task_model_test)
set_tests_properties(file_task_model_test PROPERTIES TIMEOUT 30)

add_executable(owner_task_refresh_test owner_task_refresh_test.cpp)
target_link_libraries(owner_task_refresh_test PRIVATE prism_client_scene prism_client_dsl prism_owner_task_core)
target_compile_options(owner_task_refresh_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME owner_task_refresh_test COMMAND owner_task_refresh_test)

add_executable(owner_file_panel_test owner_file_panel_test.cpp)
target_link_libraries(owner_file_panel_test PRIVATE prism_client_scene prism_client_dsl prism_theme_compiler)
target_compile_options(owner_file_panel_test PRIVATE -UNDEBUG)
add_test(NAME owner_file_panel_test COMMAND owner_file_panel_test)

if(TARGET prism_client_app)
    add_executable(client_owner_file_panel_test client_owner_file_panel_test.cpp)
    target_include_directories(client_owner_file_panel_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_owner_file_panel_test PRIVATE prism_client_app prism_theme_compiler prism_load_plan)
    target_compile_options(client_owner_file_panel_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_owner_file_panel_test COMMAND client_owner_file_panel_test)
endif()

if(TARGET prism_app_host_runtime)
    add_library(owner_task_provider_fixture SHARED fixtures/owner_task_provider_module.c)
    target_include_directories(owner_task_provider_fixture PRIVATE "${CMAKE_SOURCE_DIR}/prism/include")
    add_executable(owner_task_provider_probe probes/owner_task_provider_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(owner_task_provider_probe PRIVATE "${CMAKE_SOURCE_DIR}/prism/host"
        "${CMAKE_SOURCE_DIR}/prism/runtime" "${VIRTUAL_INPUT_PROTOCOL_DIR}")
    target_compile_options(owner_task_provider_probe PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-access-control>)
    target_link_libraries(owner_task_provider_probe PRIVATE prism_app_host_runtime
        ${WAYLAND_CLIENT_LIBRARIES} ${XKBCOMMON_LIBRARIES} ${CMAKE_DL_LIBS}
        nlohmann_json::nlohmann_json)
    add_dependencies(owner_task_provider_probe owner_task_provider_fixture)
endif()

if(TARGET prism_client_app)
    add_executable(client_confirmation_test client_confirmation_test.cpp)
    target_include_directories(client_confirmation_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_confirmation_test PRIVATE prism_client_app prism_theme_compiler prism_load_plan)
    target_compile_options(client_confirmation_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_confirmation_test COMMAND client_confirmation_test)

    add_executable(client_owner_task_presentation_test client_owner_task_presentation_test.cpp)
    target_include_directories(client_owner_task_presentation_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_owner_task_presentation_test PRIVATE prism_client_app prism_theme_compiler prism_load_plan)
    target_compile_options(client_owner_task_presentation_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_owner_task_presentation_test COMMAND client_owner_task_presentation_test)

    add_executable(client_owner_task_paint_test client_owner_task_paint_test.cpp)
    target_include_directories(client_owner_task_paint_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(client_owner_task_paint_test PRIVATE prism_client_app prism_theme_compiler prism_load_plan)
    target_compile_options(client_owner_task_paint_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME client_owner_task_paint_test COMMAND client_owner_task_paint_test)
endif()

add_executable(scene_tooltip_dsl_test scene_tooltip_dsl_test.cpp)
target_link_libraries(scene_tooltip_dsl_test PRIVATE prism_frontend_compilation prism_launch prism_client_scene prism_client_dsl prism_load_plan prism_theme_compiler)
target_compile_options(scene_tooltip_dsl_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME scene_tooltip_dsl_test COMMAND scene_tooltip_dsl_test "${CMAKE_SOURCE_DIR}")

add_executable(scene_tooltip_test scene_tooltip_test.cpp)
target_link_libraries(scene_tooltip_test PRIVATE prism_client_scene prism_client_dsl)
target_include_directories(scene_tooltip_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
target_compile_options(scene_tooltip_test PRIVATE -UNDEBUG)
add_test(NAME scene_tooltip_test COMMAND scene_tooltip_test)

add_executable(session_confirmation_test session_confirmation_test.cpp)
target_link_libraries(session_confirmation_test PRIVATE prism_session_confirmation_core)
target_compile_options(session_confirmation_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME session_confirmation_test COMMAND session_confirmation_test)

if(TARGET prism_app_host_runtime)
    add_executable(tooltip_native_probe probes/tooltip_native_probe.cpp
        ${VIRTUAL_INPUT_PROTOCOL_SOURCES})
    target_include_directories(tooltip_native_probe PRIVATE "${VIRTUAL_INPUT_PROTOCOL_DIR}"
        "${CMAKE_SOURCE_DIR}/prism/host" "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(tooltip_native_probe PRIVATE prism_app_host_runtime
        nlohmann_json::nlohmann_json ${WAYLAND_CLIENT_LIBRARIES})
    target_compile_options(tooltip_native_probe PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-access-control>)
    add_dependencies(tooltip_native_probe prism_notepad_module)
endif()

foreach(PRISM_MODULE_TEST dsl_source_test dsl_resource_test dsl_module_graph_test dsl_module_lock_test)
    add_executable(${PRISM_MODULE_TEST} ${PRISM_MODULE_TEST}.cpp)
    target_link_libraries(${PRISM_MODULE_TEST} PRIVATE prism_dsl_module nlohmann_json::nlohmann_json)
    target_compile_options(${PRISM_MODULE_TEST} PRIVATE -UNDEBUG)
    add_test(NAME ${PRISM_MODULE_TEST} COMMAND ${PRISM_MODULE_TEST})
    set_tests_properties(${PRISM_MODULE_TEST} PROPERTIES TIMEOUT 15)
endforeach()

add_executable(catalog_digest_cache_test catalog_digest_cache_test.cpp)
target_link_libraries(catalog_digest_cache_test PRIVATE prism_dsl_module Threads::Threads)
target_compile_options(catalog_digest_cache_test PRIVATE -UNDEBUG)
add_test(NAME catalog_digest_cache_test COMMAND catalog_digest_cache_test)
set_tests_properties(catalog_digest_cache_test PROPERTIES TIMEOUT 15)

target_link_libraries(dsl_resource_test PRIVATE prism_dsl_preparation)

add_executable(property_binder_test property_binder_test.cpp)
target_link_libraries(property_binder_test PRIVATE prism_client_dsl prism_dsl_module)
target_compile_options(property_binder_test PRIVATE -UNDEBUG)
add_test(NAME property_binder_test COMMAND property_binder_test)

add_executable(scene_property_contract_test scene_property_contract_test.cpp)
target_link_libraries(scene_property_contract_test PRIVATE prism_client_dsl prism_client_scene)
target_compile_options(scene_property_contract_test PRIVATE -UNDEBUG)
add_test(NAME scene_property_contract_test COMMAND scene_property_contract_test)

foreach(PRISM_TYPED_TEST dsl_value_catalog_test dsl_typed_module_test)
    add_executable(${PRISM_TYPED_TEST} ${PRISM_TYPED_TEST}.cpp)
    target_link_libraries(${PRISM_TYPED_TEST} PRIVATE prism_dsl_semantic)
    target_compile_options(${PRISM_TYPED_TEST} PRIVATE -UNDEBUG)
    add_test(NAME ${PRISM_TYPED_TEST} COMMAND ${PRISM_TYPED_TEST})
    set_tests_properties(${PRISM_TYPED_TEST} PROPERTIES TIMEOUT 10)
endforeach()

add_executable(dsl_extension_test dsl_extension_test.cpp)
target_link_libraries(dsl_extension_test PRIVATE prism_dsl_semantic)
target_compile_options(dsl_extension_test PRIVATE -UNDEBUG)
add_test(NAME dsl_extension_test COMMAND dsl_extension_test)
set_tests_properties(dsl_extension_test PROPERTIES TIMEOUT 10)

add_executable(dsl_geometry_test dsl_geometry_test.cpp)
target_link_libraries(dsl_geometry_test PRIVATE prism_dsl_semantic prism_client_scene)
target_compile_options(dsl_geometry_test PRIVATE -UNDEBUG)
add_test(NAME dsl_geometry_test COMMAND dsl_geometry_test)
set_tests_properties(dsl_geometry_test PROPERTIES TIMEOUT 10)

add_executable(dsl_domain_test dsl_domain_test.cpp)
target_link_libraries(dsl_domain_test PRIVATE prism_dsl_semantic)
target_compile_options(dsl_domain_test PRIVATE -UNDEBUG)
add_test(NAME dsl_domain_test COMMAND dsl_domain_test)
set_tests_properties(dsl_domain_test PROPERTIES TIMEOUT 10)

add_executable(dsl_theme_domain_test dsl_theme_domain_test.cpp)
target_link_libraries(dsl_theme_domain_test PRIVATE prism_dsl_semantic prism_theme_compiler)
target_compile_options(dsl_theme_domain_test PRIVATE -UNDEBUG)
add_test(NAME dsl_theme_domain_test COMMAND dsl_theme_domain_test)
set_tests_properties(dsl_theme_domain_test PROPERTIES TIMEOUT 10)

add_executable(dsl_motion_domain_test dsl_motion_domain_test.cpp)
target_link_libraries(dsl_motion_domain_test PRIVATE prism_dsl_semantic prism_theme_compiler)
target_compile_options(dsl_motion_domain_test PRIVATE -UNDEBUG)
add_test(NAME dsl_motion_domain_test COMMAND dsl_motion_domain_test)
set_tests_properties(dsl_motion_domain_test PROPERTIES TIMEOUT 10)

add_executable(dsl_component_expansion_test dsl_component_expansion_test.cpp)
target_link_libraries(dsl_component_expansion_test PRIVATE prism_dsl_expansion)
target_compile_options(dsl_component_expansion_test PRIVATE -UNDEBUG)
add_test(NAME dsl_component_expansion_test COMMAND dsl_component_expansion_test)
set_tests_properties(dsl_component_expansion_test PROPERTIES TIMEOUT 10)

add_executable(dsl_component_preparation_test dsl_component_preparation_test.cpp)
target_link_libraries(dsl_component_preparation_test PRIVATE prism_dsl_preparation prism_client_scene)
target_compile_options(dsl_component_preparation_test PRIVATE -UNDEBUG -fno-access-control)
add_test(NAME dsl_component_preparation_test COMMAND dsl_component_preparation_test)
set_tests_properties(dsl_component_preparation_test PROPERTIES TIMEOUT 30)

add_executable(dsl_resource_binding_test dsl_resource_binding_test.cpp)
target_link_libraries(dsl_resource_binding_test PRIVATE prism_dsl_preparation prism_load_plan
    prism_png_codec prism_client_scene)
target_compile_options(dsl_resource_binding_test PRIVATE -UNDEBUG)
add_test(NAME dsl_resource_binding_test COMMAND dsl_resource_binding_test)
set_tests_properties(dsl_resource_binding_test PROPERTIES TIMEOUT 15)

if(TARGET prism_client_app)
    add_executable(dsl_resource_install_test dsl_resource_install_test.cpp)
    target_include_directories(dsl_resource_install_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
    target_link_libraries(dsl_resource_install_test PRIVATE prism_client_app prism_dsl_preparation
        prism_load_plan)
    target_compile_options(dsl_resource_install_test PRIVATE -UNDEBUG -fno-access-control)
    add_test(NAME dsl_resource_install_test COMMAND dsl_resource_install_test)
    set_tests_properties(dsl_resource_install_test PROPERTIES TIMEOUT 15)
endif()

add_executable(resource_pack_test resource_pack_test.cpp)
target_include_directories(resource_pack_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/runtime")
target_link_libraries(resource_pack_test PRIVATE prism_resource_pack prism_dsl_preparation)
target_compile_options(resource_pack_test PRIVATE -UNDEBUG)
add_dependencies(resource_pack_test prism-resource-pack)
add_test(NAME resource_pack_test COMMAND resource_pack_test $<TARGET_FILE:prism-resource-pack>)
set_tests_properties(resource_pack_test PROPERTIES TIMEOUT 20)

add_executable(frontend_compilation_test frontend_compilation_test.cpp)
target_link_libraries(frontend_compilation_test PRIVATE prism_frontend_compilation prism_launch prism_resource_pack)
target_compile_options(frontend_compilation_test PRIVATE -UNDEBUG)
add_test(NAME frontend_compilation_test COMMAND frontend_compilation_test)
set_tests_properties(frontend_compilation_test PROPERTIES TIMEOUT 20)

add_executable(frontend_task_test frontend_task_test.cpp)
target_link_libraries(frontend_task_test PRIVATE prism_frontend_task)
target_compile_options(frontend_task_test PRIVATE -UNDEBUG)
add_test(NAME frontend_task_test COMMAND frontend_task_test)
set_tests_properties(frontend_task_test PROPERTIES TIMEOUT 20)

add_executable(frontend_composition_test frontend_composition_test.cpp)
target_link_libraries(frontend_composition_test PRIVATE prism_frontend_task prism_client_scene)
target_compile_options(frontend_composition_test PRIVATE -UNDEBUG)
add_test(NAME frontend_composition_test COMMAND frontend_composition_test)
set_tests_properties(frontend_composition_test PROPERTIES TIMEOUT 30)

add_executable(package_frontend_test package_frontend_test.cpp)
target_link_libraries(package_frontend_test PRIVATE prism_package_frontend prism_ui_loader)
target_compile_options(package_frontend_test PRIVATE -UNDEBUG)
add_test(NAME package_frontend_test COMMAND package_frontend_test "${CMAKE_BINARY_DIR}/share/prism/apps" "${PROJECT_SOURCE_DIR}/docs/skills/prism-app-ui/assets/starter")
set_tests_properties(package_frontend_test PROPERTIES TIMEOUT 30)

# Resource-backed shared UI fixtures use the same pure module compiler as Host.
target_link_libraries(client_confirmation_test PRIVATE prism_frontend_compilation)
target_link_libraries(client_feedback_test PRIVATE prism_frontend_compilation)
target_link_libraries(client_owner_task_motion_test PRIVATE prism_frontend_compilation)
target_link_libraries(owner_feedback_panel_test PRIVATE prism_frontend_compilation)
target_link_libraries(client_owner_task_paint_test PRIVATE prism_frontend_compilation)
target_link_libraries(client_owner_task_presentation_test PRIVATE prism_frontend_compilation)
target_link_libraries(owner_task_panel_test PRIVATE prism_frontend_compilation)
target_link_libraries(scene_tooltip_dsl_test PRIVATE prism_frontend_compilation)
target_link_libraries(client_owner_file_panel_test PRIVATE prism_frontend_compilation)
target_link_libraries(owner_feedback_visual_probe PRIVATE prism_frontend_compilation)

target_link_libraries(owner_file_panel_test PRIVATE prism_frontend_compilation)

add_executable(shared_frontend_test shared_frontend_test.cpp)
target_link_libraries(shared_frontend_test PRIVATE prism_package_frontend prism_ui_loader prism_client_scene)
add_test(NAME shared_frontend_test COMMAND shared_frontend_test)
set_tests_properties(shared_frontend_test PROPERTIES TIMEOUT 25)

add_executable(author_tool_test author_tool_test.cpp)
target_link_libraries(author_tool_test PRIVATE prism_resource_pack nlohmann_json::nlohmann_json)
target_compile_options(author_tool_test PRIVATE -UNDEBUG)
add_dependencies(author_tool_test prism-frontend)
add_test(NAME author_tool_test COMMAND author_tool_test $<TARGET_FILE:prism-frontend>
    "${PROJECT_SOURCE_DIR}/docs/skills/prism-app-ui/assets/starter" "${CMAKE_BINARY_DIR}/share/prism")
set_tests_properties(author_tool_test PROPERTIES TIMEOUT 45)

add_executable(wm_output_frame_reuse_test wm_output_frame_reuse_test.cpp)
target_link_libraries(wm_output_frame_reuse_test PRIVATE prism_core)
add_test(NAME wm_output_frame_reuse_test COMMAND wm_output_frame_reuse_test)

add_executable(wm_offscreen_allocator_test wm_offscreen_allocator_test.cpp)
target_link_libraries(wm_offscreen_allocator_test PRIVATE prism_core)
add_test(NAME wm_offscreen_allocator_test COMMAND wm_offscreen_allocator_test)
set_tests_properties(wm_offscreen_allocator_test PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)

add_executable(scene_build_budget_probe probes/scene_build_budget.cpp)
target_link_libraries(scene_build_budget_probe PRIVATE prism_client_scene nlohmann_json::nlohmann_json)
target_compile_options(scene_build_budget_probe PRIVATE -fno-access-control)

add_executable(scene_build_publication_probe probes/scene_build_publication.cpp)
target_link_libraries(scene_build_publication_probe PRIVATE prism_client_scene nlohmann_json::nlohmann_json)
target_compile_options(scene_build_publication_probe PRIVATE -fno-access-control)
