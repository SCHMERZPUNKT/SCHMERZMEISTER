cmake_minimum_required(VERSION 3.25)
project(schmerzmeister VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
set(DYNARMIC_FRONTENDS "A32" CACHE STRING "" FORCE)
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
add_subdirectory(external/dynarmic EXCLUDE_FROM_ALL)
add_library(sm_core STATIC src/mcu.cpp src/engine.cpp)
target_include_directories(sm_core PUBLIC src)
target_link_libraries(sm_core PUBLIC dynarmic merry::mcl)
target_compile_options(sm_core PRIVATE -Wall -Wextra)
add_executable(mbanktest tools/mbanktest.cpp)
target_link_libraries(mbanktest PRIVATE sm_core)
add_executable(mside tools/mside.cpp)
target_link_libraries(mside PRIVATE sm_core)
add_executable(mmute tools/mmute.cpp)
target_link_libraries(mmute PRIVATE sm_core)
add_executable(mpreset tools/mpreset.cpp)
target_link_libraries(mpreset PRIVATE sm_core)
add_executable(enginetest tools/enginetest.cpp)
target_link_libraries(enginetest PRIVATE sm_core)

# The plugin (VST3, AU, standalone). Needs JUCE, fetched by scripts/fetch-deps.sh.
if (EXISTS ${CMAKE_SOURCE_DIR}/external/JUCE/CMakeLists.txt)
    add_subdirectory(external/JUCE EXCLUDE_FROM_ALL)
    juce_add_plugin(SCHMERZMEISTER
        PRODUCT_NAME "SCHMERZMEISTER"
        COMPANY_NAME "SCHMERZPUNKT"
        COMPANY_COPYRIGHT "SCHMERZPUNKT"
        PLUGIN_MANUFACTURER_CODE Schm
        PLUGIN_CODE Scmt
        FORMATS VST3 AU Standalone
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        VST3_CATEGORIES Fx Dynamics
        AU_MAIN_TYPE kAudioUnitType_Effect
        COPY_PLUGIN_AFTER_BUILD FALSE)
    # The editor's artwork and manifest, embedded (Resources/ui; reference_preview.png is for the render test only and is not embedded).
    juce_add_binary_data(SchmUiData SOURCES
        Resources/ui/manifest.json Resources/ui/panel_print.svg Resources/ui/panel_print_2x.png
        Resources/ui/sheets/enclosure_2x.png Resources/ui/sheets/knobs_2x.png Resources/ui/sheets/vu_2x.png Resources/ui/sheets/mutes_2x.png
        Resources/ui/sheets/mode_2x.png Resources/ui/sheets/footswitches_2x.png Resources/ui/sheets/leds_2x.png)
    set(SM_EDITOR_SOURCES plugin/Processor.cpp plugin/Editor.cpp plugin/PanelView.cpp plugin/PanelPaint.cpp plugin/UiAssets.cpp)
    target_sources(SCHMERZMEISTER PRIVATE ${SM_EDITOR_SOURCES})
    target_include_directories(SCHMERZMEISTER PRIVATE plugin)
    target_compile_definitions(SCHMERZMEISTER PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 SM_VERSION="${PROJECT_VERSION}")
    target_link_libraries(SCHMERZMEISTER PRIVATE sm_core SchmUiData juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
    target_compile_options(SCHMERZMEISTER PRIVATE -Wall -Wextra)

    # Headless host that loads the built VST3 (tools/plugintest.cpp).
    juce_add_console_app(plugintest PRODUCT_NAME "plugintest")
    target_sources(plugintest PRIVATE tools/plugintest.cpp)
    target_compile_definitions(plugintest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(plugintest PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)

    # Opens the editor off screen and writes a PNG (tools/uisnapshot.cpp).
    juce_add_console_app(uisnapshot PRODUCT_NAME "uisnapshot")
    target_sources(uisnapshot PRIVATE tools/uisnapshot.cpp ${SM_EDITOR_SOURCES})
    target_include_directories(uisnapshot PRIVATE plugin)
    target_compile_definitions(uisnapshot PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="SCHMERZMEISTER" SM_VERSION="${PROJECT_VERSION}" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(uisnapshot PRIVATE sm_core SchmUiData juce::juce_audio_processors juce::juce_audio_utils juce::juce_gui_basics juce::juce_recommended_config_flags)

    # The sidechain through the plugin's processor (tools/sctest.cpp).
    juce_add_console_app(sctest PRODUCT_NAME "sctest")
    target_sources(sctest PRIVATE tools/sctest.cpp ${SM_EDITOR_SOURCES})
    target_include_directories(sctest PRIVATE plugin)
    target_compile_definitions(sctest PRIVATE JucePlugin_Name="SCHMERZMEISTER" SM_VERSION="${PROJECT_VERSION}" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(sctest PRIVATE sm_core SchmUiData juce::juce_audio_processors juce::juce_audio_utils juce::juce_gui_basics juce::juce_recommended_config_flags)

    # Renders the panel from the manifest's sample state (and a stress state) and compares it with the design's reference picture (tools/uirender.cpp).
    juce_add_console_app(uirender PRODUCT_NAME "uirender")
    target_sources(uirender PRIVATE tools/uirender.cpp plugin/PanelPaint.cpp plugin/UiAssets.cpp)
    target_include_directories(uirender PRIVATE plugin)
    target_compile_definitions(uirender PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(uirender PRIVATE SchmUiData juce::juce_gui_basics juce::juce_recommended_config_flags)
endif()
