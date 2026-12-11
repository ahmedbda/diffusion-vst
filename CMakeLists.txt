cmake_minimum_required(VERSION 3.21)
project(Diffusion VERSION 0.4.2 LANGUAGES C CXX)

include(CTest)
if(BUILD_TESTING)
  foreach(test IN ITEMS DelayModes ReverbModes)
    add_executable(${test} tests/${test}.cpp)
    target_compile_features(${test} PRIVATE cxx_std_20)
    target_include_directories(${test} PRIVATE src)
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
endif()

set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.deps/iPlug2" CACHE PATH "Pinned iPlug2 checkout")
if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
  message(FATAL_ERROR "iPlug2 is missing. Restore the pinned sources as shown in README.md.")
endif()

set(DIFFUSION_FONT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.deps/ibm-plex-sans")
foreach(asset IN ITEMS IBMPlexSans-Regular.ttf LICENSE.txt)
  if(NOT EXISTS "${DIFFUSION_FONT_DIR}/${asset}")
    message(FATAL_ERROR "IBM Plex Sans asset ${asset} is missing. Restore the fonts as shown in README.md.")
  endif()
endforeach()

set(IPLUG2_CXX_STANDARD 20)
set(IPLUG_DEPLOY_PLUGINS OFF)
set(IGRAPHICS_BACKEND NANOVG)
set(IGRAPHICS_RENDERER GL2)

include(cmake/SkipUnusedWebView.cmake)
include("${IPLUG2_DIR}/iPlug2.cmake")
find_package(iPlug2 REQUIRED)

iplug_add_plugin(Diffusion
  SOURCES
    src/Diffusion.cpp src/Diffusion.h
    src/DiffusionEditor.cpp src/DiffusionEditor.h src/DiffusionMeters.h src/DiffusionTheme.h
    src/DelayLine.h src/EffectProcessor.h src/LinearRamp.h src/Parameters.h src/Reverb.h
    config.h
  FORMATS VST3
  RC_INCLUDE_DIRS "${DIFFUSION_FONT_DIR}"
)

if(NOT TARGET Diffusion-vst3)
  message(FATAL_ERROR "The VST3 target is unavailable. Check the pinned VST3 SDK sources.")
endif()

set(DIFFUSION_RESOURCES "${CMAKE_BINARY_DIR}/out/Diffusion.vst3/Contents/Resources")
set(IGRAPHICS_DEPS "${IPLUG2_DIR}/Dependencies/IGraphics")
add_custom_command(TARGET Diffusion-vst3 POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${DIFFUSION_FONT_DIR}/LICENSE.txt"
          "${DIFFUSION_RESOURCES}/IBM-Plex-Sans-OFL.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${IPLUG2_DIR}/LICENSE.txt"
          "${DIFFUSION_RESOURCES}/iPlug2-LICENSE.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${IPLUG2_DIR}/Dependencies/IPlug/VST3_SDK/public.sdk/LICENSE.txt"
          "${DIFFUSION_RESOURCES}/VST3-SDK-MIT.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${IGRAPHICS_DEPS}/NanoVG/LICENSE.txt"
          "${DIFFUSION_RESOURCES}/NanoVG-LICENSE.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${IGRAPHICS_DEPS}/NanoSVG/LICENSE.txt"
          "${DIFFUSION_RESOURCES}/NanoSVG-LICENSE.txt"
  VERBATIM
)
