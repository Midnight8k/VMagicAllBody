cmake_minimum_required(VERSION 3.21)

project(VMagicAllBody
    VERSION 0.1.0
    LANGUAGES CXX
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

qt_add_executable(VMagicAllBody
    src/main.cpp
    src/app/AvatarView.cpp
    src/app/AvatarView.h
    src/app/AvatarWindow.cpp
    src/app/AvatarWindow.h
    src/app/CameraPreview.cpp
    src/app/CameraPreview.h
    src/app/Language.cpp
    src/app/Language.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/ModernStyle.cpp
    src/app/ModernStyle.h
    src/app/RemoteControl.cpp
    src/app/RemoteControl.h
    src/app/SelfTest.cpp
    src/app/SelfTest.h
    src/app/SkeletonView.cpp
    src/app/SkeletonView.h
    src/app/Theme.cpp
    src/app/Theme.h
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
    src/output/VmcSender.cpp
    src/output/VmcSender.h
    src/solver/AvatarSolver.cpp
    src/solver/AvatarSolver.h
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

if(WIN32)
    target_sources(VMagicAllBody PRIVATE resources/app_icon.rc)
endif()

# Window icon (title bars, taskbar, Alt+Tab); the .ico above is the executable's own icon.
qt_add_resources(VMagicAllBody "icons"
    PREFIX "/icons"
    BASE "resources"
    FILES
        resources/app_icon_16.png
        resources/app_icon_32.png
        resources/app_icon_48.png
        resources/app_icon_256.png
)

qt_add_resources(VMagicAllBody "shaders"
    PREFIX "/shaders"
    BASE "src/avatar/shaders"
    FILES
        src/avatar/shaders/mtoon.vert
        src/avatar/shaders/mtoon.frag
)

target_include_directories(VMagicAllBody
    PRIVATE
        src
)

# Interface translations (English is the source language). The .qm files are compiled into the
# executable under :/i18n. Refresh the .ts files after changing strings with:
#   cmake --build <build dir> --target update_translations
qt_add_translations(VMagicAllBody
    TS_FILES
        translations/vmagicallbody_pt_BR.ts
        translations/vmagicallbody_es.ts
        translations/vmagicallbody_fr.ts
        translations/vmagicallbody_ja.ts
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -no-obsolete -locations none
)
# Qt's own translations (file and colour dialogs, standard buttons) for the same languages.
qt_add_resources(VMagicAllBody "qt_translations"
    PREFIX "/i18n"
    BASE "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}"
    FILES
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_pt_BR.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_es.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_fr.qm"
        "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_ja.qm"
)

target_link_libraries(VMagicAllBody
    PRIVATE
        Qt6::Widgets
        Qt6::Multimedia
        Qt6::Network
        Qt6::OpenGL
        Qt6::OpenGLWidgets
        Qt6::WebSockets
        onnxruntime::onnxruntime
)

target_compile_definitions(VMagicAllBody
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

# 8 MB main-thread stack (Windows' default is 1 MB). The self-test's one long function keeps many
# solvers on the stack and overflowed 1 MB; the memory is only reserved, not committed up front.
target_link_options(VMagicAllBody
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/STACK:8388608>
)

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
add_custom_command(TARGET VMagicAllBody POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:onnxruntime::onnxruntime>"
        "${VMAB_DML_DLL}"
        "$<TARGET_FILE_DIR:VMagicAllBody>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:VMagicAllBody>/models"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        ${VMAB_MODELS}
        "$<TARGET_FILE_DIR:VMagicAllBody>/models"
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
