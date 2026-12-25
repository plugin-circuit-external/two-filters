# Two Filters as a WCLAP, see circuit-forge/cmake/circuit-forge.cmake for the two configurations. The original's CMake files
# aren't used: they build native formats with clap-wrapper. Needs the submodules listed in .github/workflows/wclap.yml.
cmake_minimum_required(VERSION 3.25)
project(two-filters-wclap VERSION 1.0.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CIRCUIT_FORGE "${CMAKE_CURRENT_LIST_DIR}/../../circuit-forge" CACHE PATH "circuit-forge checkout")
get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(CIRCUIT_FORGE_CLAP "${ROOT}/libs/clap-libs/clap/include" CACHE PATH "CLAP include directory")
set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="Two Filters" JucePlugin_Desc="Two Filters" JucePlugin_Manufacturer="BaconPaul"
    JucePlugin_VersionString="${PROJECT_VERSION}" JucePlugin_IsSynth=0 JucePlugin_WantsMidiInput=0
    JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=0)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")

set(SRC "${ROOT}/src")
set(SST "${ROOT}/libs/sst")
set(INFRA "${SST}/sst-plugininfra/libs")
set(BUNDLE "${CMAKE_BINARY_DIR}/two-filters.wclap")

include("${ROOT}/cmake/CmakeRC.cmake")
file(GLOB_RECURSE PATCHES "${ROOT}/resources/factory_patches/*.twofl")
cmrc_add_resource_library(two-filters-patches NAMESPACE twofilters_patches WHENCE "${ROOT}" ${PATCHES})
target_compile_options(two-filters-patches PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS})

add_library(two_filters_engine OBJECT plugininfra.cpp
    "${SRC}/engine/engine.cpp" "${SRC}/engine/patch.cpp" "${SRC}/presets/preset-manager.cpp"
    "${INFRA}/tinyxml/src/tinystr.cpp" "${INFRA}/tinyxml/src/tinyxml.cpp" "${INFRA}/tinyxml/src/tinyxmlerror.cpp"
    "${INFRA}/tinyxml/src/tinyxmlparser.cpp" "${INFRA}/strnatcmp/strnatcmp.cpp")
target_include_directories(two_filters_engine PUBLIC "${CMAKE_CURRENT_LIST_DIR}" "${CMAKE_CURRENT_LIST_DIR}/shim" "${SRC}"
    "${SST}/sst-basic-blocks/include" "${SST}/sst-cpputils/include" "${SST}/sst-filters/include"
    "${SST}/sst-filters/include-extras" "${SST}/sst-plugininfra/include"
    "${SST}/sst-jucegui/include" "${SST}/sst-jucegui/src" "${SST}/sst-clap-helpers/include"
    "${INFRA}/tinyxml/include" "${INFRA}/tinyxml/include/tinyxml" "${INFRA}/strnatcmp"
    "${ROOT}/libs/clap-libs/clap-helpers/include" "${ROOT}/libs/clap-libs/clap-wrapper/include"
    "${ROOT}/libs/fmt/include" "${ROOT}/libs/simde")
# The commit is the original's, of the release
target_compile_definitions(two_filters_engine PUBLIC
    PRODUCT_NAME="Two Filters" PATCH_EXTENSION=".twofl" TWOFILTERS_VERSION="${PROJECT_VERSION}" TWOFILTERS_COMMIT="b6d9bd3"
    TWOFILTERS_COMPILER="Clang ${CMAKE_CXX_COMPILER_VERSION}"
    TWOFILTERS_WEB_EDITOR=1 TWOFILTERS_NO_THREADS=1 FMT_HEADER_ONLY=1 SIMDE_FLOAT16_API=SIMDE_FLOAT16_API_PORTABLE
    SST_PLUGININFRA_HAS_VERSION_INFORMATION=1 SST_PLUGININFRA_PATCHBASE=1 TIXML_USE_STL=1 SST_COMMAND_CTRL_SAME_KEY=1
    $<$<NOT:$<STREQUAL:${CIRCUIT_FORGE_VARIANT},editor>>:TWOFILTERS_NO_LOG=1>)
target_compile_options(two_filters_engine PUBLIC $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t> PRIVATE -w)
target_link_libraries(two_filters_engine PUBLIC circuit_forge_juce two-filters-patches)

if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    file(GLOB GLYPHS "${SST}/sst-jucegui/res/glyphs/*.svg")
    cmrc_add_resource_library(two-filters-assets NAMESPACE twofilters_assets WHENCE "${ROOT}"
        "${ROOT}/resources/TwoFiltersIcon.png" "${ROOT}/doc/ack.md")
    cmrc_add_resource_library(sst-jucegui-resources NAMESPACE sst::jucegui::resources WHENCE "${SST}/sst-jucegui" ${GLYPHS})
    foreach(target two-filters-assets sst-jucegui-resources)
        target_compile_options(${target} PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS})
    endforeach()

    set(FONTS "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans.ttf" "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans-Bold.ttf")
    circuit_forge_binary_data(WEB_FONTS WebFonts ${FONTS})
    file(GLOB UI "${SRC}/ui/*.cpp")
    file(GLOB_RECURSE JUCEGUI "${SST}/sst-jucegui/src/*.cpp")
    add_executable(two_filters_editor editor.cpp ${UI} ${JUCEGUI} ${WEB_FONTS}
        "${SST}/sst-clap-helpers/src/sst/clap_juce_shim/menu_helper.cpp")
    target_include_directories(two_filters_editor PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_options(two_filters_editor PRIVATE -w
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdlib>") # sst-jucegui uses std::atof without its header
    target_link_libraries(two_filters_editor PRIVATE two_filters_engine two-filters-assets sst-jucegui-resources)
    circuit_forge_editor(two_filters_editor BUNDLE "${BUNDLE}" PAGE "${CMAKE_CURRENT_LIST_DIR}/index.html")
else()
    add_executable(two_filters_module "${SRC}/clap/plugin-clap.cpp" "${SRC}/clap/plugin-clap-entry-impl.cpp"
        "${SRC}/clap/plugin-clap-entry.cpp")
    target_compile_options(two_filters_module PRIVATE -w)
    target_link_libraries(two_filters_module PRIVATE two_filters_engine)
    circuit_forge_module(two_filters_module BUNDLE "${BUNDLE}")
endif()
