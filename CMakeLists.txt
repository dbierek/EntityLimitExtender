cmake_minimum_required(VERSION 3.15)

project(EntityLimitExtender VERSION 1.0.2 LANGUAGES CXX)

# Find latest version at https://github.com/OrfeasZ/ZHMModSDK/releases
# Set ZHMMODSDK_DIR variable to a local directory to use a local copy of the ZHMModSDK.
set(ZHMMODSDK_VER "v4.2.1")
include(cmake/setup-zhmmodsdk.cmake)

# Set C++ standard to C++23.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(directx-headers CONFIG REQUIRED)
find_package(minhook CONFIG REQUIRED)
find_package(zydis CONFIG REQUIRED)

# Finds what to patch in the game's code. Doesn't depend on the SDK, so that the CheckGame tool can use it too.
add_library(PatchPlanner STATIC
    src/PatchPlanner.cpp
    src/PatchPlanner.h
)
target_compile_definitions(PatchPlanner PUBLIC NOMINMAX)
target_compile_options(PatchPlanner PUBLIC /utf-8)
target_include_directories(PatchPlanner PUBLIC src)
target_link_libraries(PatchPlanner PRIVATE Zydis::Zydis)

# Checks if the mod supports a game executable, without starting the game. See docs/UPDATING.md.
# Only for developers, so it is not installed, which keeps it out of the release zips.
add_executable(CheckGame tools/CheckGame.cpp)
target_link_libraries(CheckGame PRIVATE PatchPlanner)

add_library(EntityLimitExtender SHARED
    src/EntityLimitExtender.cpp
    src/EntityLimitExtender.h
    src/Gui.cpp
    src/Gui.h
)
target_link_libraries(EntityLimitExtender PRIVATE
    PatchPlanner
    ZHMModSDK
    Microsoft::DirectX-Guids
    Microsoft::DirectX-Headers
    minhook::minhook
)

# The released SDK's plugin interface uses ImPlot, so link it when the SDK package has it. A local SDK build has none.
get_target_property(ZHMMODSDK_LINK_DIRS ZHMModSDK INTERFACE_LINK_DIRECTORIES)
find_library(ZHMMODSDK_IMPLOT_LIB NAMES implot PATHS ${ZHMMODSDK_LINK_DIRS} NO_DEFAULT_PATH)

if (ZHMMODSDK_IMPLOT_LIB)
    target_link_libraries(EntityLimitExtender PRIVATE "${ZHMMODSDK_IMPLOT_LIB}")
endif ()

install(TARGETS EntityLimitExtender
    RUNTIME DESTINATION bin
)

# Install the mod to the game folder when the `GAME_INSTALL_PATH` variable is set.
zhmmodsdk_install(EntityLimitExtender)
