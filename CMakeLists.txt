cmake_minimum_required(VERSION 3.22)
project(MR18Daw VERSION 0.9.10)

if (APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Para rodar nativo no Apple Silicon E no Intel, descomente:
# set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 7.0.12
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# QR Code automático para acesso remoto do Modo Show.
FetchContent_Declare(
    qrcodegen
    GIT_REPOSITORY https://github.com/nayuki/QR-Code-generator.git
    GIT_TAG v1.8.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(qrcodegen)

FetchContent_GetProperties(qrcodegen)
add_library(qrcodegen STATIC ${qrcodegen_SOURCE_DIR}/cpp/qrcodegen.cpp)
target_include_directories(qrcodegen PUBLIC ${qrcodegen_SOURCE_DIR}/cpp)

juce_add_gui_app(MR18Daw
    PRODUCT_NAME "MR18 DAW"
    BUNDLE_ID com.meuprojeto.mr18daw
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Source/Icons/MR18Daw.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Source/Icons/MR18Daw.png"
    # Sem isso o macOS entrega silêncio nas entradas de áudio:
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Este app precisa acessar as entradas de áudio da MR18 para gravar.")

# Mixer visual M AIR: HTML embutido no app (BinaryData::interface_html).
juce_add_binary_data(MR18MixerHtml SOURCES Source/interface.html)

target_sources(MR18Daw PRIVATE
    Source/Main.cpp
    Source/Session.h
    Source/XAirParams.h
    Source/AppSettings.h
    Source/Translations.h
    Source/DryRecorder.h
    Source/MR18Osc.h
    Source/ConsoleProfile.h
    Source/ConsoleDiscovery.h
    Source/Player.h
    Source/TrackList.h
    Source/MixerPanel.h
    Source/MixerTheme.h
    Source/MixerWidgets.h
    Source/MixerInspector.h
    Source/PluginScenes.h
    Source/LatencyTools.h
    Source/LatencyBar.h
    Source/LoopbackDialog.h
    Source/UpdateDialog.h
    Source/MixerWebPanel.h
    Source/ChannelPanel.h
    Source/PluginsPanel.h
    Source/SettingsPanel.h
    Source/MacStatusItem.h
    Source/UpdateChecker.h
    Source/RemoteShowServer.h
    Source/WindowWiring.h
    Source/ShortcutsWindow.h
    Source/RemoteConnectWindow.h
    Source/CleanFolderWindow.h
    Source/Utf8Trans.h
    Source/MuteGroup.h
    Source/XAirProtocol.h
    Source/TempoDetector.h
    Source/BeatThisTempo.h
    Source/BeatThisTempo.cpp
    Source/LocalStems.h
    Source/AudioImport.h
    Source/ReaperImport.h
    Source/RppConverter.h
    Source/Project.h
    Source/MidiRender.h
    Source/MidiRouter.h
    Source/MidiEventEditor.h
    Source/MidiPianoRollEditor.h
    Source/MidiCcCurveEditor.h
    Source/TimelinePanel.h
    Source/TimelineSource.h
    Source/ArrangeView.h
    Source/AutoEqModel.h
    Source/AutoEqModel.cpp
    Source/PinkNoise.h
    Source/PinkNoise.cpp
    Source/AutoEqEngine.h
    Source/AutoEqEngine.cpp
    Source/AutoEqWindow.h
    Source/AutoEqWindow.cpp)

if (APPLE)
    target_sources(MR18Daw PRIVATE Source/MacAlias.mm Source/MacStatusItem.mm Source/LocalStems.cpp)
endif()

target_compile_definitions(MR18Daw PRIVATE
    MR18_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1)

target_include_directories(MR18Daw PRIVATE third_party/pocketfft)

target_link_libraries(MR18Daw PRIVATE
    juce::juce_audio_utils   # dispositivos, formatos, hosting de plugins, GUI
    juce::juce_osc           # controle da MR18 pela rede
    juce::juce_gui_extra     # WebBrowserComponent (mixer M AIR embutido)
    MR18MixerHtml           # BinaryData::interface_html
    qrcodegen
    juce::juce_cryptography # SHA-256 do updater
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Separação local (offline): ONNX Runtime 1.19.2 universal2 (macOS 11+)
# + modelo HT-Demucs 6s ONNX fp16 embutido (136 MB, baixado uma vez no
# configure se não estiver em Source/Models/). Tudo MIT — ver
# Source/THIRD-PARTY-NOTICES.txt.
if (APPLE)
    FetchContent_Declare(
        onnxruntime
        URL https://github.com/microsoft/onnxruntime/releases/download/v1.19.2/onnxruntime-osx-universal2-1.19.2.tgz
        URL_HASH SHA256=b0289ddbc32f76e5d385abc7b74cc7c2c51cdf2285b7d118bf9d71206e5aee3a)
    FetchContent_MakeAvailable(onnxruntime)

    file(GLOB_RECURSE MR18_ORT_DYLIB "${onnxruntime_SOURCE_DIR}/libonnxruntime.1.19.2.dylib")
    if (NOT MR18_ORT_DYLIB)
        message(FATAL_ERROR "libonnxruntime.1.19.2.dylib não encontrada após o download do ONNX Runtime.")
    endif()
    list(GET MR18_ORT_DYLIB 0 MR18_ORT_DYLIB)
    get_filename_component(MR18_ORT_LIB_DIR "${MR18_ORT_DYLIB}" DIRECTORY)
    get_filename_component(MR18_ORT_ROOT "${MR18_ORT_LIB_DIR}" DIRECTORY)

    add_library(onnxruntime_1_19_2 SHARED IMPORTED GLOBAL)
    set_target_properties(onnxruntime_1_19_2 PROPERTIES
        IMPORTED_LOCATION "${MR18_ORT_DYLIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${MR18_ORT_ROOT}/include")

    set(MR18_MODEL_FILE "${CMAKE_CURRENT_SOURCE_DIR}/Source/Models/htdemucs_6s_fp16weights.onnx")
    if (NOT EXISTS "${MR18_MODEL_FILE}")
        message(STATUS "Baixando o modelo HT-Demucs 6s (136 MB, uma vez)...")
        file(DOWNLOAD
            "https://huggingface.co/StemSplitio/htdemucs-6s-onnx/resolve/main/htdemucs_6s_fp16weights.onnx"
            "${MR18_MODEL_FILE}"
            EXPECTED_HASH SHA256=7ce55792e2231c93fbf92de95f5fd5b3a5e6c89f7db690dfd693e8f1dce56869
            SHOW_PROGRESS)
    endif()
    if (NOT EXISTS "${MR18_MODEL_FILE}")
        message(FATAL_ERROR "Modelo HT-Demucs 6s não encontrado em Source/Models/.")
    endif()

    # Beat This! tempo tracker: C++20 library, MIT. The app target stays C++17;
    # only raw audio + plain result structs cross this interface.
    add_library(beat_this_core STATIC
        third_party/beat_this/MelSpectrogram.cpp
        third_party/beat_this/InferenceProcessor.cpp
        third_party/beat_this/DBNPostprocessor.cpp)
    target_compile_features(beat_this_core PRIVATE cxx_std_20)
    target_include_directories(beat_this_core
        PUBLIC third_party/beat_this
        PRIVATE third_party/pocketfft)
    target_link_libraries(beat_this_core PUBLIC onnxruntime_1_19_2)
    set_target_properties(beat_this_core PROPERTIES
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)

    target_link_libraries(MR18Daw PRIVATE onnxruntime_1_19_2 beat_this_core)
    set_target_properties(MR18Daw PROPERTIES
        BUILD_RPATH "@loader_path/../Frameworks"
        INSTALL_RPATH "@loader_path/../Frameworks")
endif()

# macOS: assinar (adhoc) com requisito designado estável pelo bundle ID.
# Sem assinatura o macOS não atribui identidade ao app: não concede a
# permissão de microfone e entrega SILÊNCIO nas entradas de áudio.
# O requisito por identifier mantém a mesma identidade TCC entre rebuilds
# (o padrão, cdhash, muda a cada build e perderia a permissão concedida).
if (APPLE)
    set (MR18_DR_FILE "${CMAKE_BINARY_DIR}/mr18-designated-requirement.txt")
    file (WRITE "${MR18_DR_FILE}" "designated => identifier \"com.meuprojeto.mr18daw\"")

    # O beat_this.onnx (83 MB) não vai no repositório (gitignore): quando
    # ausente (ex.: CI), o app compila sem o modelo e cai no fallback de BPM
    # local (BeatThisTempo::modelAvailable). A cópia fica antes da assinatura.
    set (MR18_BEAT_THIS_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/Source/Models/beat_this.onnx")
    set (MR18_BEAT_THIS_COPY)
    if (EXISTS "${MR18_BEAT_THIS_MODEL}")
        set (MR18_BEAT_THIS_COPY COMMAND cmake -E copy_if_different "${MR18_BEAT_THIS_MODEL}"
                                "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Resources/Models/beat_this.onnx")
    else()
        message (STATUS "Source/Models/beat_this.onnx ausente: pacote sem o modelo Beat This! (fallback de BPM local).")
    endif()

    add_custom_command (TARGET MR18Daw POST_BUILD
        COMMAND cmake -E make_directory "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Frameworks"
        COMMAND cmake -E copy_if_different "${MR18_ORT_DYLIB}"
                "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Frameworks/libonnxruntime.1.19.2.dylib"
        COMMAND cmake -E make_directory "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Resources/Models"
        COMMAND cmake -E copy_if_different "${MR18_MODEL_FILE}"
                "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Resources/Models/htdemucs_6s_fp16weights.onnx"
        ${MR18_BEAT_THIS_COPY}
        COMMAND cmake -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/Source/THIRD-PARTY-NOTICES.txt"
                "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Resources/THIRD-PARTY-NOTICES.txt"
        COMMAND codesign --force -s - "$<TARGET_BUNDLE_DIR:MR18Daw>/Contents/Frameworks/libonnxruntime.1.19.2.dylib"
        COMMAND codesign --force --deep -s - -i com.meuprojeto.mr18daw
                -r "${MR18_DR_FILE}" "$<TARGET_BUNDLE_DIR:MR18Daw>"
        COMMENT "MR18 DAW: ONNX Runtime + modelo local; assinatura adhoc..." VERBATIM)
endif()
option (MR18_BUILD_TESTS "Build MR18 DAW tests" OFF)

if (MR18_BUILD_TESTS)
    enable_testing()
    add_executable(AtomicFileTests tests/AtomicFileTests.cpp)
    target_include_directories(AtomicFileTests PRIVATE Source)
    target_link_libraries(AtomicFileTests PRIVATE juce::juce_core)
    add_test(NAME AtomicFileTests COMMAND AtomicFileTests)

    add_executable(MidiRenderTests tests/MidiRenderTests.cpp)
    target_include_directories(MidiRenderTests PRIVATE Source)
    target_link_libraries(MidiRenderTests PRIVATE juce::juce_audio_basics)
    add_test(NAME MidiRenderTests COMMAND MidiRenderTests)

    add_executable(MixRenderTests tests/MixRenderTests.cpp)
    target_include_directories(MixRenderTests PRIVATE Source)
    target_link_libraries(MixRenderTests PRIVATE juce::juce_audio_formats juce::juce_audio_basics juce::juce_core)
    add_test(NAME MixRenderTests COMMAND MixRenderTests)

    add_executable(ProjectExportRegressionTests tests/ProjectExportRegressionTests.cpp)
    target_include_directories(ProjectExportRegressionTests PRIVATE Source)
    target_compile_definitions(ProjectExportRegressionTests PRIVATE MR18_VERSION="${PROJECT_VERSION}")
    target_link_libraries(ProjectExportRegressionTests PRIVATE juce::juce_audio_formats juce::juce_audio_basics juce::juce_core juce::juce_gui_basics)
    add_test(NAME ProjectExportRegressionTests COMMAND ProjectExportRegressionTests)

    add_executable(UpdateCheckerTests tests/UpdateCheckerTests.cpp)
    target_include_directories(UpdateCheckerTests PRIVATE Source)
    target_link_libraries(UpdateCheckerTests PRIVATE juce::juce_events juce::juce_cryptography)
    target_compile_definitions(UpdateCheckerTests PRIVATE MR18_VERSION="${PROJECT_VERSION}")
    add_test(NAME UpdateCheckerTests COMMAND UpdateCheckerTests)

    add_executable(MidiRecorderTests tests/MidiRecorderTests.cpp)
    target_include_directories(MidiRecorderTests PRIVATE Source)
    target_link_libraries(MidiRecorderTests PRIVATE juce::juce_audio_basics)
    add_test(NAME MidiRecorderTests COMMAND MidiRecorderTests)

    add_executable(MidiPianoRollTests tests/MidiPianoRollTests.cpp)
    target_include_directories(MidiPianoRollTests PRIVATE Source)
    target_link_libraries(MidiPianoRollTests PRIVATE juce::juce_gui_basics)
    add_test(NAME MidiPianoRollTests COMMAND MidiPianoRollTests)

    add_executable(MidiInstrumentRenderTests tests/MidiInstrumentRenderTests.cpp)
    target_include_directories(MidiInstrumentRenderTests PRIVATE Source)
    target_compile_definitions(MidiInstrumentRenderTests PRIVATE JUCE_PLUGINHOST_VST3=1)
    target_link_libraries(MidiInstrumentRenderTests PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_audio_basics juce::juce_core juce::juce_gui_basics)
    add_test(NAME MidiInstrumentRenderTests COMMAND MidiInstrumentRenderTests)

    add_executable(MixerMathTests tests/MixerMathTests.cpp)
    target_include_directories(MixerMathTests PRIVATE Source)
    target_link_libraries(MixerMathTests PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_gui_basics)
    add_test(NAME MixerMathTests COMMAND MixerMathTests)

    add_executable(PluginSceneTests tests/PluginSceneTests.cpp)
    target_include_directories(PluginSceneTests PRIVATE Source)
    target_link_libraries(PluginSceneTests PRIVATE juce::juce_core)
    add_test(NAME PluginSceneTests COMMAND PluginSceneTests)

    add_executable(LatencyToolsTests tests/LatencyToolsTests.cpp)
    target_include_directories(LatencyToolsTests PRIVATE Source)
    target_link_libraries(LatencyToolsTests PRIVATE juce::juce_core)
    add_test(NAME LatencyToolsTests COMMAND LatencyToolsTests)

    add_executable(XAirRoutingTests tests/XAirRoutingTests.cpp)
    target_include_directories(XAirRoutingTests PRIVATE Source)
    target_link_libraries(XAirRoutingTests PRIVATE juce::juce_core)
    add_test(NAME XAirRoutingTests COMMAND XAirRoutingTests)

    add_executable(ConsoleDiscoveryTests tests/ConsoleDiscoveryTests.cpp)
    target_include_directories(ConsoleDiscoveryTests PRIVATE Source)
    target_link_libraries(ConsoleDiscoveryTests PRIVATE juce::juce_core juce::juce_osc)
    add_test(NAME ConsoleDiscoveryTests COMMAND ConsoleDiscoveryTests)

    add_executable(RemoteShowServerTests tests/RemoteShowServerTests.cpp)
    target_include_directories(RemoteShowServerTests PRIVATE Source)
    target_link_libraries(RemoteShowServerTests PRIVATE juce::juce_core juce::juce_events)
    add_test(NAME RemoteShowServerTests COMMAND RemoteShowServerTests)

    add_executable(WindowWiringTests tests/WindowWiringTests.cpp)
    target_include_directories(WindowWiringTests PRIVATE Source)
    target_link_libraries(WindowWiringTests PRIVATE juce::juce_gui_basics)
    add_test(NAME WindowWiringTests COMMAND WindowWiringTests)

    add_executable(AutoEqTests tests/AutoEqTests.cpp Source/AutoEqModel.cpp Source/PinkNoise.cpp Source/AutoEqEngine.cpp)
    target_include_directories(AutoEqTests PRIVATE Source third_party/pocketfft)
    target_link_libraries(AutoEqTests PRIVATE juce::juce_core juce::juce_events)
    add_test(NAME AutoEqTests COMMAND AutoEqTests)
endif()
