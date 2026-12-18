add_executable(prism_lumen_compiler_test lumen_compiler_and_apps_test.cpp)
target_link_libraries(prism_lumen_compiler_test PRIVATE prism_lumen prism_launch)
target_compile_definitions(prism_lumen_compiler_test PRIVATE
    PRISM_WORKSPACE_ROOT="${CMAKE_SOURCE_DIR}"
)
add_test(NAME prism_lumen_compiler_test COMMAND prism_lumen_compiler_test)

add_executable(prism_lumen_runtime_test lumen_runtime_and_scene_test.cpp)
target_link_libraries(prism_lumen_runtime_test PRIVATE prism_lumen_runtime prism_client_scene
                                                       prism_theme_compiler)
target_compile_definitions(prism_lumen_runtime_test PRIVATE
    PRISM_WORKSPACE_ROOT="${CMAKE_SOURCE_DIR}"
)
add_test(NAME prism_lumen_runtime_test COMMAND prism_lumen_runtime_test)

add_executable(prism_backend_svc_test backend_svc_and_sdk_test.cpp)
target_include_directories(prism_backend_svc_test PRIVATE "${CMAKE_SOURCE_DIR}/prism/svc")
target_link_libraries(prism_backend_svc_test PRIVATE prism_backend_sdk prism_svc)
target_compile_definitions(prism_backend_svc_test PRIVATE
    PRISM_WORKSPACE_ROOT="${CMAKE_SOURCE_DIR}"
)
add_test(NAME prism_backend_svc_test COMMAND prism_backend_svc_test)

add_executable(prism_app_modules_abi_test app_modules_abi_test.cpp)
target_link_libraries(prism_app_modules_abi_test PRIVATE prism_lumen_runtime prism_launch ${CMAKE_DL_LIBS})
target_compile_definitions(prism_app_modules_abi_test PRIVATE
    PRISM_APPS_BUILD_DIR="${CMAKE_BINARY_DIR}/share/prism/apps"
)
add_test(NAME prism_app_modules_abi_test COMMAND prism_app_modules_abi_test)
