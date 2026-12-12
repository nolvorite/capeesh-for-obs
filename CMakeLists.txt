cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 COMPONENTS Widgets Core)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
  target_compile_options(
    ${CMAKE_PROJECT_NAME}
    PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
  )
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# The website the plugin talks to by default (releases: capeesh.cc; CMakeUserPresets.json sets the local test copy)
set(CAPEESH_DEFAULT_SERVER "https://capeesh.cc" CACHE STRING "Capeesh website the plugin uses by default")
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE "CAPEESH_DEFAULT_SERVER=\"${CAPEESH_DEFAULT_SERVER}\"")
# The panel's "Show Advanced" (a Server field, for testing against another copy of the website): test builds only
option(CAPEESH_SHOW_ADVANCED "Show the panel's Advanced section (Server address)" OFF)
if(CAPEESH_SHOW_ADVANCED)
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE CAPEESH_SHOW_ADVANCED)
endif()

# Web requests to capeesh.cc (libcurl: in OBS's prebuilt dependencies on Windows / macOS, the system's on Linux)
find_package(CURL REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE CURL::libcurl)

# FFmpeg (the libraries OBS ships): copying the recording's audio track out (src/recording-audio.cpp)
find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h)
find_library(AVFORMAT_LIBRARY NAMES avformat)
find_library(AVCODEC_LIBRARY NAMES avcodec)
find_library(AVUTIL_LIBRARY NAMES avutil)
if(NOT FFMPEG_INCLUDE_DIR OR NOT AVFORMAT_LIBRARY OR NOT AVCODEC_LIBRARY OR NOT AVUTIL_LIBRARY)
  message(FATAL_ERROR "FFmpeg (libavformat, libavcodec, libavutil) wasn't found")
endif()
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${FFMPEG_INCLUDE_DIR}")
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE "${AVFORMAT_LIBRARY}" "${AVCODEC_LIBRARY}" "${AVUTIL_LIBRARY}")

# The API key and secret go in the system's password store (src/credentials.cpp)
if(OS_WINDOWS)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Advapi32)
elseif(OS_MACOS)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE "$<LINK_LIBRARY:FRAMEWORK,Security.framework>"
                                                      "$<LINK_LIBRARY:FRAMEWORK,CoreFoundation.framework>")
elseif(OS_LINUX)
  find_package(PkgConfig)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(LIBSECRET IMPORTED_TARGET libsecret-1)
  endif()
  if(LIBSECRET_FOUND)
    target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE PkgConfig::LIBSECRET)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE CAPEESH_HAVE_LIBSECRET)
  endif()
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.c
    src/capeesh-plugin.cpp
    src/capeesh-dock.cpp
    src/capeesh-dock.hpp
    src/caption-frame.cpp
    src/caption-frame.hpp
    src/api-client.cpp
    src/api-client.hpp
    src/audio-inputs.cpp
    src/audio-inputs.hpp
    src/credentials.cpp
    src/credentials.hpp
    src/settings.cpp
    src/settings.hpp
    src/recording-audio.cpp
    src/recording-audio.hpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
