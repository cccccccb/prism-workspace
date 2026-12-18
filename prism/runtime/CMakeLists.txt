add_library(prism_text_buffer STATIC text_buffer.cpp)
set_target_properties(prism_text_buffer PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(prism_text_buffer PUBLIC prism_contracts)

add_library(prism_task_budget STATIC session_task_budget.cpp session_task_budget_leases.cpp)
target_link_libraries(prism_task_budget PUBLIC Threads::Threads)
target_include_directories(prism_task_budget PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_task_budget PUBLIC cxx_std_20)

add_library(prism_dsl_schema STATIC
    dsl_schema.cpp
    dsl_catalog.cpp
    dsl_catalog_builder.cpp
    value_contract.cpp
    resource_contract.cpp
    resource_reference.cpp
    dsl_value_catalog.cpp
    dsl_standard_values.cpp
    dsl_extension_catalog.cpp
    dsl_standard_extensions.cpp
    dsl_geometry_catalog.cpp
    dsl_standard_geometry.cpp
    dsl_domain_catalog.cpp
    dsl_standard_domains.cpp
    dsl_standard_theme.cpp
    dsl_standard_motion.cpp
    node_property_contract.cpp
    component_contract.cpp
    dsl_standard_properties.cpp
    dsl_standard_types.cpp)
target_link_libraries(prism_dsl_schema PUBLIC prism_contracts)
target_include_directories(prism_dsl_schema PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_dsl_schema PUBLIC cxx_std_20)

add_library(prism_popup_core STATIC popup_placement.cpp popup_session.cpp)
target_link_libraries(prism_popup_core PUBLIC prism_contracts)
target_compile_features(prism_popup_core PUBLIC cxx_std_20)

add_library(prism_owner_task_core STATIC task_session.cpp)
target_include_directories(prism_owner_task_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_owner_task_core PUBLIC cxx_std_20)

add_library(prism_task_presentation_core STATIC task_presentation.cpp)
target_link_libraries(prism_task_presentation_core PUBLIC prism_contracts)
target_include_directories(prism_task_presentation_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_task_presentation_core PUBLIC cxx_std_20)

add_library(prism_owner_feedback_core STATIC owner_feedback_session.cpp)
target_link_libraries(prism_owner_feedback_core PUBLIC prism_contracts)

add_library(prism_session_confirmation_core STATIC session_confirmation.cpp)
target_link_libraries(prism_session_confirmation_core PUBLIC prism_session_confirmation_contract)

add_library(prism_client_scene STATIC
    owner_file_panel.cpp
    owner_task_panel.cpp
    owner_feedback_panel.cpp
    owner_task_text.cpp
    scene_text_metrics.cpp
    control_value.cpp
    control_value_delivery.cpp
    scene_choice.cpp
    scene_control.cpp
    scene_menu.cpp
    scene_owner_modal.cpp
    scene_owner_modal_input.cpp
    scene_popup.cpp
    scene_popup_surface.cpp
    scene_dialog_surface.cpp
    popup_surface_prepare.cpp
    popup_surface_local.cpp
    popup_surface_layout_cache.cpp
    popup_surface_effects.cpp
    surface_effect_geometry.cpp
    scene_popup_adoption.cpp
    scene_popup_scroll.cpp
    scene_popup_input.cpp
    scene_tooltip.cpp
    scene_tooltip_input.cpp
    scene_tooltip_tree.cpp
    scene_scroll.cpp
    scene_scroll_input.cpp
    scene_slider.cpp
    scene_slider_stream.cpp
    scene_slider_input.cpp
    scene_text.cpp
    scene_text_layout.cpp
    scene_build.cpp
    scene_build_publish.cpp
    scene_projected_input.cpp
    scene.cpp
    scene_models.cpp
    scene_contour.cpp
    scene_contour_recipe.cpp
    scene_input.cpp
    scene_input_snapshot.cpp
    scene_input_work.cpp
    scene_root_input_work.cpp
    scene_input_touch.cpp
    scene_input_events.cpp
    scene_gesture.cpp
    scene_state.cpp
    scene_animation.cpp
    scene_nodes.cpp
    scene_theme.cpp
    scene_construction.cpp
    scene_binding_work.cpp
    scene_transaction.cpp
    scene_global_validation.cpp
    scene_region_retirement.cpp
    scene_region_publication.cpp
    scene_region_validation.cpp
    scene_region_capture.cpp
    scene_region_preparation.cpp
    scene_region_projection.cpp
    scene_properties.cpp
    scene_property_contract.cpp
    scene_regions.cpp
    scene_snapshot.cpp
    layout_engine.cpp
    render_tree.cpp
    display_list_builder.cpp
    paint_builder_state.cpp
    image_resources.cpp
    ui_load.cpp
    theme_tokens.cpp
    buffer_damage.cpp)
target_link_libraries(prism_client_scene PUBLIC prism_owner_feedback_contract prism_owner_task_contract prism_popup_core prism_popup_positioner_contract prism_text_buffer prism_animation_core prism_display_list_contract prism_surface_effect_contract prism_dsl_schema prism_theme_contract prism_task_scheduler Threads::Threads)
target_include_directories(prism_client_scene PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_client_scene PUBLIC cxx_std_20)

# The frontend is deliberately a separate target: the retained Scene and
# renderer never need to include AST, parser, or legacy prism_core headers.
add_library(prism_client_dsl STATIC
    dsl_frontend.cpp
    property_binder.cpp
    extension_binder.cpp
    dsl_tooltip.cpp
    geometry_fields.cpp
    geometry_binder.cpp
    prepared_component.cpp prepared_label.cpp)
target_link_libraries(prism_client_dsl PUBLIC prism_dsl_schema prism_dsl_syntax prism_theme_contract prism_contour_contract)
target_include_directories(prism_client_dsl PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

add_library(prism_task_scheduler STATIC task_scheduler.cpp)
target_link_libraries(prism_task_scheduler PUBLIC prism_task_budget)
target_include_directories(prism_task_scheduler PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

add_library(prism_file_task_model STATIC file_task_model.cpp file_task_model_worker.cpp)
target_link_libraries(prism_file_task_model PUBLIC prism_task_scheduler prism_owner_task_contract)
target_include_directories(prism_file_task_model PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_file_task_model PUBLIC cxx_std_20)

add_library(prism_ui_loader STATIC load_session.cpp master_load_session.cpp master_load_tasks.cpp)
target_link_libraries(prism_ui_loader PUBLIC prism_frontend_task prism_client_dsl prism_load_plan prism_task_scheduler)
target_include_directories(prism_ui_loader PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

if(PRISM_SKIA_ROOT)
    pkg_check_modules(PRISM_HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
    pkg_check_modules(PRISM_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
    pkg_check_modules(PRISM_PNG REQUIRED IMPORTED_TARGET libpng)
    add_library(prism_text_shaper STATIC text_shaper.cpp)
    target_include_directories(prism_text_shaper PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
    target_compile_features(prism_text_shaper PUBLIC cxx_std_20)
    target_link_libraries(prism_text_shaper PUBLIC
        PkgConfig::PRISM_HARFBUZZ PkgConfig::PRISM_FREETYPE)

    add_library(prism_png_codec STATIC png_codec.cpp)
    target_include_directories(prism_png_codec PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
    target_compile_features(prism_png_codec PUBLIC cxx_std_20)
    target_link_libraries(prism_png_codec PUBLIC PkgConfig::PRISM_PNG)
endif()

if(PRISM_ENABLE_GLES AND PRISM_SKIA_ROOT)
    add_library(prism_client_app STATIC
        client_application.cpp
        client_application_animation.cpp
        client_application_commands.cpp
        client_application_frame.cpp
        client_application_frame_build.cpp
        client_application_gesture.cpp
        client_application_control.cpp
        client_application_task.cpp
        client_application_task_preparation.cpp
        client_application_task_refresh.cpp
        client_application_task_presentation.cpp
        client_application_confirmation.cpp
        client_application_file_panel.cpp
        client_application_feedback.cpp
        client_application_feedback_input.cpp
        client_application_tooltip.cpp
        client_application_scene.cpp
        client_application_state.cpp
        client_application_resources.cpp
        client_application_render.cpp
        client_application_popup.cpp
        client_application_install.cpp
        client_application_install_commit.cpp
        client_application_upload.cpp
        client_application_work_turn.cpp
        client_render_owner.cpp
        client_render_owner_commands.cpp
        client_render_owner_submit.cpp
        client_render_owner_popup.cpp
        client_render_owner_popup_submit.cpp
        render_worker_lifecycle.cpp)
    target_include_directories(prism_client_app PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
    target_link_libraries(prism_client_app PUBLIC prism_owner_feedback_core prism_client_scene prism_client_dsl prism_owner_task_core prism_task_presentation_core prism_png_codec prism_text_shaper prism_skia_gles prism_wayland_egl)
endif()

# Pure Interface/Slot compilation and immutable critical composition.
add_library(prism_dsl_domain STATIC domain_binder.cpp domain_retention.cpp)
target_link_libraries(prism_dsl_domain PUBLIC prism_dsl_schema prism_dsl_syntax)
target_compile_features(prism_dsl_domain PUBLIC cxx_std_20)

add_library(prism_load_plan STATIC load_plan.cpp loading_domain_handler.cpp load_layout.cpp load_composition.cpp)
target_link_libraries(prism_load_plan PUBLIC prism_client_dsl prism_dsl_domain)
target_include_directories(prism_load_plan PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_compile_features(prism_load_plan PUBLIC cxx_std_20)

# Source/module analysis has no Scene, renderer, Wayland or native plugin initialization.
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
add_library(prism_dsl_module STATIC
    dsl_source.cpp dsl_source_metadata.cpp dsl_source_metadata_json.cpp
    dsl_directory_source.cpp dsl_resource.cpp dsl_catalog_digest.cpp
    dsl_module_json.cpp dsl_module_index.cpp dsl_module_retention.cpp dsl_module_graph.cpp dsl_module_scope.cpp
    dsl_module_lock.cpp dsl_module_lock_json.cpp dsl_module_lock_validate.cpp)
target_link_libraries(prism_dsl_module PUBLIC prism_dsl_syntax prism_dsl_schema
    PRIVATE nlohmann_json::nlohmann_json OpenSSL::Crypto Threads::Threads)
target_compile_features(prism_dsl_module PUBLIC cxx_std_20)

# Immutable module semantics; lowering/template expansion is a separate stage.
add_library(prism_dsl_semantic STATIC dsl_typed_module.cpp dsl_typed_expression.cpp dsl_typed_node.cpp dsl_typed_content.cpp dsl_typed_extension.cpp dsl_typed_geometry.cpp dsl_typed_domain.cpp)
target_link_libraries(prism_dsl_semantic PUBLIC prism_dsl_module prism_client_dsl prism_load_plan prism_theme_domain prism_motion_domain)
target_compile_features(prism_dsl_semantic PUBLIC cxx_std_20)

# Pure typed template expansion; live Scene/resource linking is a later owner stage.
add_library(prism_dsl_expansion STATIC dsl_component_expansion.cpp dsl_component_values.cpp dsl_component_nodes.cpp)
target_link_libraries(prism_dsl_expansion PUBLIC prism_dsl_semantic)
target_compile_features(prism_dsl_expansion PUBLIC cxx_std_20)

# AST-free prepared output; no Scene, Wayland, renderer or resource owner.
add_library(prism_dsl_preparation STATIC dsl_component_preparation.cpp dsl_component_models.cpp dsl_component_slots.cpp)
target_link_libraries(prism_dsl_preparation PUBLIC prism_dsl_expansion prism_client_dsl)
target_compile_features(prism_dsl_preparation PUBLIC cxx_std_20)


add_library(prism_resource_pack STATIC resource_pack.cpp resource_pack_storage.cpp
    resource_pack_format.cpp resource_pack_json.cpp resource_pack_builder.cpp)
target_link_libraries(prism_resource_pack PUBLIC prism_dsl_module)
target_compile_features(prism_resource_pack PUBLIC cxx_std_20)
add_executable(prism-resource-pack ../src/pack/resource_main.cpp)
target_link_libraries(prism-resource-pack PRIVATE prism_resource_pack nlohmann_json::nlohmann_json)

# Unified CPU candidate boundary; production Host/author entry migration follows.
add_library(prism_frontend_compilation STATIC frontend_compilation.cpp frontend_candidate.cpp)
target_link_libraries(prism_frontend_compilation PUBLIC prism_dsl_preparation)
target_compile_features(prism_frontend_compilation PUBLIC cxx_std_20)
include("${CMAKE_SOURCE_DIR}/cmake/PrismDslIdentity.cmake")
prism_generate_dsl_identity(prism_frontend_compilation)

add_library(prism_frontend_task STATIC frontend_task.cpp frontend_composition.cpp frontend_composition_sources.cpp frontend_region.cpp)
target_link_libraries(prism_frontend_task PUBLIC prism_frontend_compilation prism_resource_pack prism_task_scheduler)
target_compile_features(prism_frontend_task PUBLIC cxx_std_20)
