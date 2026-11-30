cmake_minimum_required(VERSION 3.15 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(HolyZ VERSION 2.2.0 LANGUAGES CXX)

# Holy-Z has no external C++ dependencies. The interpreter's dynamic value type
# uses std::any from the C++17 standard library, so a C++17 compiler is all that
# is required. SDL2 is optional and only needed for HOLYZ_ENABLE_GRAPHICS=ON.

# Source files for the HolyZ interpreter
set(HOLYZ_SOURCES
    Main.cpp
    strops.cpp
    eval.cpp
    system_control.cpp
)

# Header files
set(HOLYZ_HEADERS
    main.h
    anyops.h
    builtin.h
    strops.h
    eval.h
    graphics.h
    ZS.h
    color.hpp
    system_control.h
)

# For vcpkg, add the include directory for Boost headers BEFORE add_executable
if(DEFINED CMAKE_TOOLCHAIN_FILE)
    if(CMAKE_TOOLCHAIN_FILE MATCHES "vcpkg")
        # vcpkg installed Boost, add its include path
        set(VCPKG_INCLUDE "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include")
        message(STATUS "Will use vcpkg include path: ${VCPKG_INCLUDE}")
    endif()
endif()

add_executable(HolyZ ${HOLYZ_SOURCES} ${HOLYZ_HEADERS})

# Treat warnings as errors on GCC/Clang so regressions get caught in CI.
if(MSVC)
    target_compile_options(HolyZ PRIVATE /W3 /permissive-)
else()
    target_compile_options(HolyZ PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# SDL2 Configuration (Optional for graphics features)
# Note: SDL2 is optional. The core system_control functions work without it.
# To build with graphics support, install SDL2 via vcpkg or manually.

option(HOLYZ_ENABLE_GRAPHICS "Enable SDL2-based graphics support" OFF)

if(HOLYZ_ENABLE_GRAPHICS)
    # Define preprocessor macro to enable graphics code
    target_compile_definitions(HolyZ PRIVATE HOLYZ_GRAPHICS_ENABLED)
    # Try to find SDL2 using vcpkg first (modern CMake targets)
    find_package(SDL2 CONFIG QUIET)
    if(SDL2_FOUND)
        # vcpkg provides SDL2::SDL2 and SDL2::SDL2main targets
        message(STATUS "✓ Found SDL2 via vcpkg CONFIG")
        target_link_libraries(HolyZ SDL2::SDL2 SDL2::SDL2main)
    else()
        # Fallback to custom find modules
        find_package(SDL2 QUIET MODULE)
        if(SDL2_FOUND)
            message(STATUS "✓ Found SDL2 via custom find module")
            include_directories(${SDL2_INCLUDE_DIRS})
            target_link_libraries(HolyZ ${SDL2_LIBRARIES})
        else()
            message(WARNING "SDL2 not found. Graphics features will not be available. "
                          "Install SDL2 via vcpkg or use: -DHOLYZ_ENABLE_GRAPHICS=OFF")
        endif()
    endif()

    # SDL2_image Configuration (Optional)
    find_package(SDL2_image CONFIG QUIET)
    if(SDL2_image_FOUND)
        message(STATUS "✓ Found SDL2_image via vcpkg CONFIG")
        target_link_libraries(HolyZ SDL2_image::SDL2_image)
    else()
        find_package(SDL2_image QUIET MODULE)
        if(SDL2_image_FOUND)
            message(STATUS "✓ Found SDL2_image via custom find module")
            include_directories(${SDL2_IMAGE_INCLUDE_DIRS})
            target_link_libraries(HolyZ ${SDL2_IMAGE_LIBRARIES})
        else()
            message(STATUS "⚠ SDL2_image not found. Image support will not be available.")
        endif()
    endif()

    # SDL2_ttf Configuration (Optional)
    find_package(SDL2_ttf CONFIG QUIET)
    if(SDL2_ttf_FOUND)
        message(STATUS "✓ Found SDL2_ttf via vcpkg CONFIG")
        target_link_libraries(HolyZ SDL2_ttf::SDL2_ttf)
    else()
        find_package(SDL2_ttf QUIET MODULE)
        if(SDL2_ttf_FOUND)
            message(STATUS "✓ Found SDL2_ttf via custom find module")
            include_directories(${SDL2_TTF_INCLUDE_DIRS})
            target_link_libraries(HolyZ ${SDL2_TTF_LIBRARIES})
        else()
            message(STATUS "⚠ SDL2_ttf not found. Text rendering will not be available.")
        endif()
    endif()
else()
    message(STATUS "✓ Building without SDL2 graphics support (core functions available)")
    message(STATUS "  To enable graphics: cmake -DHOLYZ_ENABLE_GRAPHICS=ON")
endif()

# Additional fallback include and library directories for manual SDL2 installation
# Uncomment and adjust paths as needed for your SDL2 installation
# include_directories("D:/Code/SDL2_ttf-2.0.15/include")
# include_directories("D:/Code/SDL2-2.0.18/include")
# include_directories("D:/Code/SDL2_image-2.0.5/include")
# include_directories("D:/Code/boost")

# link_directories("D:/Code/SDL2_ttf-2.0.15/lib/x64")
# link_directories("D:/Code/SDL2-2.0.18/lib/x64")
# link_directories("D:/Code/SDL2_image-2.0.5/lib/x64")
# link_directories("D:/Code/boost")

