# Unit tests. Run them all, with coverage, by tools/coverage.ps1; or on their own by ctest.
find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_library(vmab_test_support STATIC
    TestSupport.cpp
    TestSupport.h
)
target_link_libraries(vmab_test_support
    PUBLIC
        vmab_core
        Qt6::Test
)
target_compile_definitions(vmab_test_support
    PUBLIC
        VMAB_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../data"
)

# Qt's DLLs are found through the PATH; everything else sits next to the app.
cmake_path(NATIVE_PATH QT6_INSTALL_PREFIX vmab_qt_bin)
set(vmab_test_environment "PATH=path_list_prepend:${vmab_qt_bin}\\bin")

function(vmab_add_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE vmab_test_support)
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" # next to onnxruntime.dll and the models
    )
    add_dependencies(${name} VMagicAllBody)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        LABELS unit
        TIMEOUT 240
        ENVIRONMENT_MODIFICATION "${vmab_test_environment}"
    )
endfunction()

vmab_add_test(tst_avatar)
vmab_add_test(tst_extension_install)
vmab_add_test(tst_extensions)
vmab_add_test(tst_mainwindow)
vmab_add_test(tst_mcp_server)
vmab_add_test(tst_services)
vmab_add_test(tst_themes)
vmab_add_test(tst_tracking)
vmab_add_test(tst_widgets)

# The program of the extensions that tst_extension_install installs. Small, as it is copied many times.
qt_add_executable(extension_probe extension_probe.cpp)
target_link_libraries(extension_probe PRIVATE Qt6::Core Qt6::Network Qt6::WebSockets)
set_target_properties(extension_probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(tst_extension_install extension_probe)

# The app's own command-line checks.
function(vmab_add_app_test name)
    add_test(NAME ${name} COMMAND VMagicAllBody ${ARGN})
    set_tests_properties(${name} PROPERTIES
        LABELS app
        TIMEOUT 240
        ENVIRONMENT_MODIFICATION "${vmab_test_environment}"
    )
endfunction()

set(vmab_test_data "${CMAKE_CURRENT_SOURCE_DIR}/../data")
vmab_add_app_test(app_selftest --selftest)
vmab_add_app_test(app_image --image "${vmab_test_data}/pose.jpg" --frames 2 --cpu)
vmab_add_app_test(app_render --render "${vmab_test_data}/VRM1_Constraint_Twist_Sample.vrm"
    --out "${CMAKE_CURRENT_BINARY_DIR}/render.png" --pose test)
vmab_add_app_test(app_rejects_bad_frames --image "${vmab_test_data}/pose.jpg" --frames 0)
set_tests_properties(app_rejects_bad_frames PROPERTIES WILL_FAIL TRUE)
