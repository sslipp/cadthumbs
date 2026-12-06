cmake_minimum_required(VERSION 3.20)

project(cadthumbs VERSION 1.0.0 LANGUAGES C CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "CadThumbs is a Windows shell extension and only builds for Windows.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Only 64-bit builds are supported: Explorer loads the DLL, and Explorer is 64-bit.")
endif()

option(CADTHUMBS_WITH_OCCT "STEP, IGES and BREP support (needs a static OpenCascade build)" ON)
option(CADTHUMBS_BUILD_TESTS "Build the tests and the render_cli helper" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_definitions(UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-ffunction-sections -fdata-sections)
    # The DLL lives inside Explorer's thumbnail host, the less it drags in the
    # better: no runtime DLLs next to it, and no unused OpenCascade code.
    add_link_options(-static -Wl,--gc-sections)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_link_options(-s)
    endif()
    set(CADTHUMBS_WARNINGS -Wall -Wextra)
elseif(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(CADTHUMBS_WARNINGS /W4 /utf-8)
endif()

# --- miniz (zip reading for 3MF, PNG writing)
add_library(miniz STATIC third_party/miniz/miniz.c)
target_include_directories(miniz PUBLIC third_party/miniz)
target_compile_definitions(miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_STDIO)

# --- loaders and renderer
add_library(cadthumbs_core STATIC
    src/core/detect.cpp
    src/core/load_3mf.cpp
    src/core/load_obj.cpp
    src/core/load_ply.cpp
    src/core/load_stl.cpp
    src/core/mesh.cpp
    src/core/render.cpp
    src/core/thumbnail.cpp
)
target_include_directories(cadthumbs_core PUBLIC include src src/core)
target_compile_definitions(cadthumbs_core PUBLIC CADTHUMBS_BUILD)
target_compile_options(cadthumbs_core PRIVATE ${CADTHUMBS_WARNINGS})
target_link_libraries(cadthumbs_core PUBLIC miniz)

if(CADTHUMBS_WITH_OCCT)
    find_package(OpenCASCADE CONFIG REQUIRED)
    # The package config pushes its own _WIN32_WINNT (Windows 7) onto every
    # target in the directory, which clashes with the one set above.
    get_directory_property(definitions COMPILE_DEFINITIONS)
    list(FILTER definitions EXCLUDE REGEX "_WIN32_WINNT=0x0601")
    set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${definitions}")
    message(STATUS "OpenCascade ${OpenCASCADE_VERSION} in ${OpenCASCADE_INSTALL_PREFIX}")
    target_sources(cadthumbs_core PRIVATE src/core/load_cad.cpp)
    target_include_directories(cadthumbs_core SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    # _USE_MATH_DEFINES: the OpenCascade headers expect M_PI from <cmath>
    target_compile_definitions(cadthumbs_core PRIVATE OCCT_STATIC_BUILD _USE_MATH_DEFINES)
    target_link_libraries(cadthumbs_core PUBLIC TKDESTEP TKDEIGES TKXCAF TKLCAF TKMesh TKBRep TKG3d TKMath TKernel)
else()
    target_sources(cadthumbs_core PRIVATE src/core/load_cad_stub.cpp)
endif()

# --- the shell extension
add_library(cadthumbs SHARED
    src/shell/api.cpp
    src/shell/provider.cpp
    src/shell/registration.cpp
    src/shell/cadthumbs.def
    src/shell/cadthumbs.rc
)
set_target_properties(cadthumbs PROPERTIES PREFIX "" OUTPUT_NAME cadthumbs)
target_compile_options(cadthumbs PRIVATE ${CADTHUMBS_WARNINGS})
target_link_libraries(cadthumbs PRIVATE cadthumbs_core ole32 shell32 shlwapi advapi32 uuid)

# --- the settings program
add_executable(cadthumbs_app WIN32
    src/app/main.cpp
    src/app/sample.cpp
    src/app/window.cpp
    src/app/app.rc
)
set_target_properties(cadthumbs_app PROPERTIES OUTPUT_NAME CadThumbs)
target_include_directories(cadthumbs_app PRIVATE include src)
target_compile_options(cadthumbs_app PRIVATE ${CADTHUMBS_WARNINGS})
target_link_libraries(cadthumbs_app PRIVATE cadthumbs comctl32 comdlg32 shell32 gdi32 advapi32)
if(MINGW)
    target_link_options(cadthumbs_app PRIVATE -municode)
endif()

foreach(target cadthumbs cadthumbs_app)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endforeach()

if(CADTHUMBS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS cadthumbs cadthumbs_app RUNTIME DESTINATION .)
install(FILES LICENSE THIRD-PARTY-NOTICES.md README.md DESTINATION .)
