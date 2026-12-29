cmake_minimum_required(VERSION 3.21)
if(POLICY CMP0177)
    cmake_policy(SET CMP0177 NEW) # tidy install paths ("./models" is "models")
endif()

project(VMagicAllBody
    VERSION 0.4.0
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS
    Widgets
    Multimedia
    Network
    OpenGL
    OpenGLWidgets
    WebSockets
    LinguistTools
)

qt_standard_project_setup(REQUIRES 6.8)

# Prebuilt ONNX Runtime (DirectML execution provider) fetched by tools/fetch_deps.ps1.
set(VMAB_ORT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime-directml")
set(VMAB_DML_DLL "${CMAKE_CURRENT_SOURCE_DIR}/third_party/directml/bin/x64-win/DirectML.dll")
if(NOT EXISTS "${VMAB_ORT_ROOT}/build/native/include/onnxruntime_cxx_api.h")
    message(FATAL_ERROR "ONNX Runtime not found. Run: powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1")
endif()

add_library(onnxruntime::onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime::onnxruntime PROPERTIES
    IMPORTED_LOCATION "${VMAB_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.dll"
    IMPORTED_IMPLIB "${VMAB_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${VMAB_ORT_ROOT}/build/native/include"
)

# miniz (also from fetch_deps.ps1) reads extension packages. Only its zip reader is built.
set(VMAB_MINIZ_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz")
if(NOT EXISTS "${VMAB_MINIZ_ROOT}/miniz.c")
    message(FATAL_ERROR "miniz not found. Run: powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1")
endif()
add_library(vmab_miniz STATIC "${VMAB_MINIZ_ROOT}/miniz.c")
target_include_directories(vmab_miniz SYSTEM PUBLIC "${VMAB_MINIZ_ROOT}")
target_compile_definitions(vmab_miniz
    PUBLIC
        MINIZ_NO_STDIO
        MINIZ_NO_TIME
        MINIZ_NO_DEFLATE_APIS
        MINIZ_NO_ARCHIVE_WRITING_APIS
        MINIZ_NO_ZLIB_APIS
)

# Everything but main.cpp is a library, so that the unit tests (tests/unit) run the same code as the app.
qt_add_library(vmab_core STATIC
    src/app/Accessibility.cpp
    src/app/Accessibility.h
    src/app/AppControl.cpp
    src/app/AppControl.h
    src/app/AppearanceDialog.cpp
    src/app/AppearanceDialog.h
    src/app/AvatarView.cpp
    src/app/AvatarView.h
    src/app/AvatarWindow.cpp
    src/app/AvatarWindow.h
    src/app/Backdrop.cpp
    src/app/Backdrop.h
    src/app/CameraPreview.cpp
    src/app/CameraPreview.h
    src/app/Diagnostics.cpp
    src/app/Diagnostics.h
    src/app/DropDown.cpp
    src/app/DropDown.h
    src/app/FlowLayout.cpp
    src/app/FlowLayout.h
    src/app/Language.cpp
    src/app/Language.h
    src/app/LookIcon.cpp
    src/app/LookIcon.h
    src/app/LookPainter.cpp
    src/app/LookPainter.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/MainWindowRequests.cpp
    src/app/ModernStyle.cpp
    src/app/ModernStyle.h
    src/app/RemoteControl.cpp
    src/app/RemoteControl.h
    src/app/SelfTest.cpp
    src/app/SelfTest.h
    src/app/SingleInstance.cpp
    src/app/SingleInstance.h
    src/app/SkeletonView.cpp
    src/app/SkeletonView.h
    src/app/Theme.cpp
    src/app/Theme.h
    src/app/ThemeLook.h
    src/app/ToggleSwitch.cpp
    src/app/ToggleSwitch.h
    src/app/TrackingWorker.cpp
    src/app/TrackingWorker.h
    src/app/VowelCalibrationDialog.cpp
    src/app/VowelCalibrationDialog.h
    src/audio/MicrophoneInput.cpp
    src/audio/MicrophoneInput.h
    src/audio/VoiceAnalyzer.cpp
    src/audio/VoiceAnalyzer.h
    src/avatar/AvatarRenderer.cpp
    src/avatar/AvatarRenderer.h
    src/avatar/GltfModel.cpp
    src/avatar/GltfModel.h
    src/avatar/SpringBones.cpp
    src/avatar/SpringBones.h
    src/avatar/VrmAvatar.cpp
    src/avatar/VrmAvatar.h
    src/extensions/ExtensionGuide.cpp
    src/extensions/ExtensionGuide.h
    src/extensions/ExtensionHub.cpp
    src/extensions/ExtensionHub.h
    src/extensions/ExtensionLayer.cpp
    src/extensions/ExtensionLayer.h
    src/extensions/ExtensionManifest.cpp
    src/extensions/ExtensionManifest.h
    src/extensions/ExtensionManager.cpp
    src/extensions/ExtensionManager.h
    src/extensions/ExtensionPackage.cpp
    src/extensions/ExtensionPackage.h
    src/extensions/ExtensionProcess.cpp
    src/extensions/ExtensionProcess.h
    src/extensions/ExtensionServer.cpp
    src/extensions/ExtensionServer.h
    src/extensions/ExtensionsPage.cpp
    src/extensions/ExtensionsPage.h
    src/extensions/GuideDialog.cpp
    src/extensions/GuideDialog.h
    src/extensions/ManifestFields.cpp
    src/extensions/ManifestFields.h
    src/extensions/StoreDialog.cpp
    src/extensions/StoreDialog.h
    src/extensions/ThemeFile.cpp
    src/extensions/ThemeFile.h
    src/extensions/ThemeGallery.cpp
    src/extensions/ThemeGallery.h
    src/output/VmcSender.cpp
    src/output/VmcSender.h
    src/solver/AvatarSolver.cpp
    src/solver/AvatarSolver.h
    src/solver/EyeTracker.cpp
    src/solver/EyeTracker.h
    src/solver/HumanoidRig.cpp
    src/solver/HumanoidRig.h
    src/solver/IdleAnimator.cpp
    src/solver/IdleAnimator.h
    src/solver/OneEuro.h
    src/tracking/FaceTracker.cpp
    src/tracking/FaceTracker.h
    src/tracking/HandTracker.cpp
    src/tracking/HandTracker.h
    src/tracking/ImageCrop.cpp
    src/tracking/ImageCrop.h
    src/tracking/InferenceContext.cpp
    src/tracking/InferenceContext.h
    src/tracking/LandmarkStage.cpp
    src/tracking/LandmarkStage.h
    src/tracking/PalmDetector.cpp
    src/tracking/PalmDetector.h
    src/tracking/PoseTracker.cpp
    src/tracking/PoseTracker.h
    src/tracking/TrackingPipeline.cpp
    src/tracking/TrackingPipeline.h
    src/tracking/TrackingTypes.h
)

qt_add_executable(VMagicAllBody
    src/main.cpp
)
target_link_libraries(VMagicAllBody
    PRIVATE
        vmab_core
)

# A windowed app: no terminal opens with it. The command-line checks still print to the terminal they
# are started from (see attachParentConsole in main.cpp).
set_target_properties(VMagicAllBody PROPERTIES WIN32_EXECUTABLE TRUE)

if(WIN32)
    configure_file(resources/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
    target_sources(VMagicAllBody PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
    # A new icon alone does not rebuild the resource by itself.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/app.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/app_icon.ico")
endif()

# Window icon (title bars, taskbar, Alt+Tab); the .ico above is the executable's own icon.
qt_add_resources(vmab_core "icons"
    PREFIX "/icons"
    BASE "resources"
    FILES
        resources/app_icon_16.png
        resources/app_icon_32.png
        resources/app_icon_48.png
        resources/app_icon_256.png
)

qt_add_resources(vmab_core "shaders"
    PREFIX "/shaders"
    BASE "src/avatar/shaders"
    FILES
        src/avatar/shaders/mtoon.vert
        src/avatar/shaders/mtoon.frag
)

target_include_directories(vmab_core
    PUBLIC
        src
)

# Interface translations (English is the source language). The .qm files are compiled into the
# executable under :/i18n. Refresh the .ts files after changing strings with:
#   cmake --build <build dir> --target update_translations
qt_add_translations(
    TARGETS vmab_core
    SOURCE_TARGETS vmab_core VMagicAllBody
    TS_FILES
        translations/vmagicallbody_pt_BR.ts
        translations/vmagicallbody_es.ts
        translations/vmagicallbody_fr.ts
        translations/vmagicallbody_ja.ts
        translations/vmagicallbody_zh_CN.ts
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -no-obsolete -locations none
)
# Qt's own translations (file and colour dialogs, standard buttons) for the same languages.
qt_add_resources(vmab_core "qt_translations"
    PREFIX "/i18n"
    BASE "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}"
    FILES
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_pt_BR.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_es.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_fr.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_ja.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_zh_CN.qm"
)

target_link_libraries(vmab_core
    PUBLIC
        Qt6::Widgets
        Qt6::Multimedia
        Qt6::Network
        Qt6::OpenGL
        Qt6::OpenGLWidgets
        Qt6::WebSockets
        onnxruntime::onnxruntime
        dbghelp
        dwmapi
    PRIVATE
        vmab_miniz
)

target_compile_definitions(vmab_core
    PUBLIC
        VMAB_VERSION="${PROJECT_VERSION}"
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

# 8 MB main-thread stack (Windows' default is 1 MB). The self-test's one long function keeps many
# solvers on the stack and overflowed 1 MB; the memory is only reserved, not committed up front.
target_link_options(VMagicAllBody
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/STACK:8388608>
)

# Release builds also produce a .pdb: it stays out of the package, and turns a crash report into a
# readable call stack. /OPT keeps the exe as small as it is without debug information.
if(MSVC)
    target_compile_options(vmab_core PUBLIC $<$<CONFIG:Release>:/Zi>)
    target_link_options(VMagicAllBody PRIVATE "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")
    # Only the name of the .pdb goes into the exe, not the folder it was built in.
    target_link_options(VMagicAllBody PRIVATE "$<$<CONFIG:Release>:/PDBALTPATH:%_PDB%>")
endif()

# Measuring test coverage (tools/coverage.ps1, which also turns optimisation off, so that every line keeps
# its own instructions): linked so that the coverage tool can instrument it.
option(VMAB_COVERAGE "Build for measuring test coverage" OFF)
if(VMAB_COVERAGE AND MSVC)
    target_link_options(vmab_core PUBLIC /PROFILE)
endif()

# Unit tests (Qt Test, run by ctest); off by default to keep the everyday build quick.
option(VMAB_BUILD_TESTS "Build the unit tests in tests/unit" ${VMAB_COVERAGE})
if(VMAB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/unit)
endif()

# Runtime files the executable loads from its own directory: ONNX Runtime, DirectML and the models.
set(VMAB_MODELS
    "${CMAKE_CURRENT_SOURCE_DIR}/models/pose_detector.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/pose_landmarks_lite.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/pose_landmarks_full.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/pose_landmarks_heavy.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/hand_landmarks.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/palm_detector.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/face_landmarks.onnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/models/face_blendshapes.onnx"
)
# The store inside the app: packages that can be installed from there. Theme installer has only files.
file(GLOB_RECURSE VMAB_THEME_INSTALLER_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/store/theme-installer/*")
set(VMAB_THEME_INSTALLER "${CMAKE_CURRENT_BINARY_DIR}/store/theme-installer.vmabext")
add_custom_command(OUTPUT "${VMAB_THEME_INSTALLER}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/store"
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${VMAB_THEME_INSTALLER}" --format=zip manifest.json icon.png themes
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/store/theme-installer"
    DEPENDS ${VMAB_THEME_INSTALLER_FILES}
    VERBATIM
)
# AI control is a program: extensions/mcp-server, made with the C# compiler that comes with Windows.
set(VMAB_CSC "$ENV{SystemRoot}/Microsoft.NET/Framework64/v4.0.30319/csc.exe")
cmake_path(NORMAL_PATH VMAB_CSC)
if(NOT EXISTS "${VMAB_CSC}")
    message(FATAL_ERROR "The C# compiler of .NET Framework 4 was not found: ${VMAB_CSC}")
endif()
set(VMAB_MCP_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/extensions/mcp-server")
file(GLOB VMAB_MCP_FILES CONFIGURE_DEPENDS "${VMAB_MCP_SOURCE}/src/*.cs" "${VMAB_MCP_SOURCE}/src/*.json")
set(VMAB_MCP_CODE ${VMAB_MCP_FILES})
list(FILTER VMAB_MCP_CODE INCLUDE REGEX "\\.cs$")
list(TRANSFORM VMAB_MCP_CODE REPLACE "/" "\\\\")
set(VMAB_MCP_STAGE "${CMAKE_CURRENT_BINARY_DIR}/mcp-server")
set(VMAB_MCP_SERVER "${CMAKE_CURRENT_BINARY_DIR}/store/mcp-server.vmabext")
add_custom_command(OUTPUT "${VMAB_MCP_SERVER}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${VMAB_MCP_STAGE}" "${CMAKE_CURRENT_BINARY_DIR}/store"
    COMMAND "${VMAB_CSC}" /nologo /codepage:65001 /optimize+ /warnaserror+ /target:exe /platform:anycpu
        /reference:System.Web.Extensions.dll /reference:System.Security.dll
        "/resource:${VMAB_MCP_SOURCE}/src/tools.json,tools.json" "/resource:${VMAB_MCP_SOURCE}/src/texts.json,texts.json"
        "/out:${VMAB_MCP_STAGE}/vmab_mcp.exe" ${VMAB_MCP_CODE}
    COMMAND "${CMAKE_COMMAND}" -E copy "${VMAB_MCP_SOURCE}/manifest.json" "${VMAB_MCP_SOURCE}/icon.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/extensions/LICENSE" "${VMAB_MCP_STAGE}"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${VMAB_MCP_STAGE}"
        "${CMAKE_COMMAND}" -E tar cf "${VMAB_MCP_SERVER}" --format=zip manifest.json icon.png LICENSE vmab_mcp.exe
    DEPENDS ${VMAB_MCP_FILES} "${VMAB_MCP_SOURCE}/manifest.json" "${VMAB_MCP_SOURCE}/icon.png" "${CMAKE_CURRENT_SOURCE_DIR}/extensions/LICENSE"
    VERBATIM
)
add_custom_target(vmab_store ALL DEPENDS "${VMAB_THEME_INSTALLER}" "${VMAB_MCP_SERVER}")
add_dependencies(VMagicAllBody vmab_store)

add_custom_command(TARGET VMagicAllBody POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:onnxruntime::onnxruntime>"
        "${VMAB_DML_DLL}"
        "$<TARGET_FILE_DIR:VMagicAllBody>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:VMagicAllBody>/models"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        ${VMAB_MODELS}
        "$<TARGET_FILE_DIR:VMagicAllBody>/models"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/licenses"
        "$<TARGET_FILE_DIR:VMagicAllBody>/licenses"
    VERBATIM
)

# Deployment: `cmake --install <build> --prefix <dir>` produces a self-contained folder (see tools/package.ps1).
install(TARGETS VMagicAllBody
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
# Non-Qt runtime files, which windeployqt does not know about.
install(IMPORTED_RUNTIME_ARTIFACTS onnxruntime::onnxruntime
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES "${VMAB_DML_DLL}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES ${VMAB_MODELS}
    DESTINATION ${CMAKE_INSTALL_BINDIR}/models
)
install(FILES "${VMAB_THEME_INSTALLER}" "${VMAB_MCP_SERVER}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/store
)
# License texts of everything shipped in the folder.
install(DIRECTORY licenses/
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
)
install(FILES "${VMAB_ORT_ROOT}/LICENSE"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
    RENAME ONNXRuntime-LICENSE.txt
)
install(FILES "${VMAB_ORT_ROOT}/ThirdPartyNotices.txt"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
    RENAME ONNXRuntime-ThirdPartyNotices.txt
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/directml/LICENSE.txt"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
    RENAME DirectML-LICENSE.txt
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/directml/ThirdPartyNotices.txt"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
    RENAME DirectML-ThirdPartyNotices.txt
)
install(FILES "${VMAB_MINIZ_ROOT}/LICENSE"
    DESTINATION ${CMAKE_INSTALL_BINDIR}/licenses
    RENAME miniz-LICENSE.txt
)
if(MSVC)
    # The MSVC runtime DLLs go next to the exe (app-local), so the folder runs on a PC without the
    # Visual C++ Redistributable; windeployqt would ship the vc_redist installer instead.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()
qt_generate_deploy_app_script(
    TARGET VMagicAllBody
    OUTPUT_SCRIPT deploy_script
    NO_TRANSLATIONS
    NO_COMPILER_RUNTIME
)
install(SCRIPT ${deploy_script})
