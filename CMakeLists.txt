cmake_minimum_required(VERSION 3.25)

project(typewriterd VERSION 0.1.0 LANGUAGES CXX OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_EXTENSIONS OFF)

option(TYPEWRITERD_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

add_library(typewriter_build_options INTERFACE)
target_compile_options(typewriter_build_options INTERFACE
    -Wall
    -Wextra
    -Wpedantic
)

if(TYPEWRITERD_ENABLE_SANITIZERS)
    target_compile_options(typewriter_build_options INTERFACE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
    )
    target_link_options(typewriter_build_options INTERFACE
        -fsanitize=address,undefined
    )
endif()

add_executable(typewriterd
    src/daemon/main.mm
)

set_source_files_properties(src/daemon/main.mm PROPERTIES
    COMPILE_FLAGS "-fobjc-arc"
)

target_compile_definitions(typewriterd PRIVATE
    TYPEWRITERD_VERSION="${PROJECT_VERSION}"
)

set(TYPEWRITERD_BUNDLE_DIR "${CMAKE_CURRENT_BINARY_DIR}/TypewriterDaemon.app")
set(TYPEWRITERD_PLIST_STAGED "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    "${TYPEWRITERD_PLIST_STAGED}"
    @ONLY
)
set(TYPEWRITERD_PKGINFO_STAGED "${CMAKE_CURRENT_BINARY_DIR}/PkgInfo")
file(WRITE "${TYPEWRITERD_PKGINFO_STAGED}" "APPL????")

set_target_properties(typewriterd PROPERTIES
    OUTPUT_NAME "typewriterd"
    RUNTIME_OUTPUT_DIRECTORY "${TYPEWRITERD_BUNDLE_DIR}/Contents/MacOS"
)

add_custom_command(TARGET typewriterd POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${TYPEWRITERD_BUNDLE_DIR}/Contents/MacOS"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${TYPEWRITERD_PLIST_STAGED}"
        "${TYPEWRITERD_BUNDLE_DIR}/Contents/Info.plist"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${TYPEWRITERD_PKGINFO_STAGED}"
        "${TYPEWRITERD_BUNDLE_DIR}/Contents/PkgInfo"
    COMMENT "Assembling TypewriterDaemon.app bundle metadata"
)

target_link_libraries(typewriterd PRIVATE
    typewriter_build_options
    "-framework CoreGraphics"
    "-framework IOKit"
    "-framework Carbon"
    "-framework Foundation"
)

add_executable(typewriterctl
    src/cli/main.cpp
)

target_compile_definitions(typewriterctl PRIVATE
    TYPEWRITERD_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(typewriterctl PRIVATE
    typewriter_build_options
)

enable_testing()
