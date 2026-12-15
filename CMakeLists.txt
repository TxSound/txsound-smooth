cmake_minimum_required(VERSION 3.22)

# Runtime de Visual C++ enlazado de forma estatica (no depende del Redistributable)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
cmake_policy(SET CMP0091 NEW)

project(TXSmooth VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# JUCE: carpeta local (-DJUCE_DIR=...) o descarga automatica (CI)
if(DEFINED JUCE_DIR AND EXISTS "${JUCE_DIR}/CMakeLists.txt")
    add_subdirectory(${JUCE_DIR} juce)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Piezas comunes de la suite TxSound (submodulo)
add_subdirectory(common)

juce_add_binary_data(TXSmoothData
    SOURCES
        Resources/help/es.json
        Resources/assistant/perfiles.json
        Resources/images/txsound-logo-blanco.png)

set(TXSMOOTH_DSP_SOURCES
    Source/dsp/Smooth.cpp
    Source/assistant/SmoothAssistant.cpp)

set(TXSMOOTH_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

# Edicion educativa y edicion Pro (14 dic 2026): mismo codigo; TXSOUND_PRO=1 quita la capa didactica
# (common/Source/TxEdition.h) y cambia el codigo de licencia por el de la Pro.
function(txs_add_edition target pro suffix code bundle formats)
juce_add_plugin(${target}
    COMPANY_NAME "TxSound"
    BUNDLE_ID ${bundle}
    PLUGIN_MANUFACTURER_CODE Txsd
    PLUGIN_CODE ${code}
    PRODUCT_NAME "TxSound Smooth${suffix}"
    FORMATS ${formats}
    VST3_CATEGORIES Fx EQ
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(${target} PRIVATE
    ${TXSMOOTH_DSP_SOURCES}
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/assistant/AssistantEngine.cpp
    Source/ui/SpectrumView.cpp
    Source/ui/AssistantPanel.cpp)
target_include_directories(${target} PRIVATE Source)
target_compile_definitions(${target} PUBLIC ${TXSMOOTH_DEFINITIONS})
target_link_libraries(${target}
    PRIVATE
        TXSmoothData
        txsound_common
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
target_compile_definitions(${target} PUBLIC TXSOUND_PRO=${pro})
endfunction()

txs_add_edition(TXSmooth    0 ""     Txsm com.txsound.smooth     "VST3;Standalone")
txs_add_edition(TXSmoothPro 1 " Pro" Txsp com.txsound.smooth.pro "VST3")

# ---------------------------------------------------------------------------
# Pruebas de medicion (consola, sin JUCE)
# ---------------------------------------------------------------------------
option(TXSMOOTH_BUILD_TESTS "Compilar pruebas de medicion" ON)
if(TXSMOOTH_BUILD_TESTS)
    add_executable(TXSmoothTests Source/dsp/Smooth.cpp Tests/SmoothTests.cpp)
    target_include_directories(TXSmoothTests PRIVATE Source)
    add_executable(TXSmoothAssistantTests ${TXSMOOTH_DSP_SOURCES} ${TXCOMMON_LEARN_SOURCES} Tests/AssistantTests.cpp)
    target_include_directories(TXSmoothAssistantTests PRIVATE Source common/Source)
    if(MSVC)
        target_compile_definitions(TXSmoothTests PRIVATE _USE_MATH_DEFINES)
        target_compile_definitions(TXSmoothAssistantTests PRIVATE _USE_MATH_DEFINES)
    endif()
endif()

# Captura de la interfaz para la documentacion (opcional)
option(TXSMOOTH_SNAPSHOT "Compilar la herramienta de capturas" OFF)
if(TXSMOOTH_SNAPSHOT)
    juce_add_console_app(TXSmoothSnapshot PRODUCT_NAME "TXSmoothSnapshot")
    target_sources(TXSmoothSnapshot PRIVATE Tools/Snapshot.cpp)
    target_compile_definitions(TXSmoothSnapshot PRIVATE ${TXSMOOTH_DEFINITIONS} JUCE_MODAL_LOOPS_PERMITTED=1)
    target_include_directories(TXSmoothSnapshot PRIVATE Source ${TXCOMMON_INCLUDE_DIRS})
    target_link_libraries(TXSmoothSnapshot PRIVATE TXSmooth juce::juce_audio_utils juce::juce_audio_formats)
endif()
