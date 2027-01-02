cmake_minimum_required(VERSION 3.20)
project(ClassicRagdolls VERSION 0.85 LANGUAGES CXX)
set(BULLET_ROOT "" CACHE PATH "Path to a Bullet Physics 3.25 checkout")
if(MINGW)
    # SSE2 is several times faster than the x87 default. The games call in with a
    # stack aligned to 4 bytes only, so every function realigns its own.
    add_compile_options(-msse2 -mfpmath=sse -mstackrealign)
    # And the heap only to 8: see src/Unaligned.h. Check a build with
    # tools/check_alignment.py, which lists every access that needs 16.
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-faligned-new=8>"
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-I${BULLET_ROOT}/src -include ${CMAKE_CURRENT_SOURCE_DIR}/src/Unaligned.h>")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT EXISTS "${BULLET_ROOT}/src/btBulletDynamicsCommon.h")
    message(FATAL_ERROR "Set BULLET_ROOT to a Bullet Physics 3.25 checkout")
endif()

set(BULLET_PHYSICS_SOURCE_DIR "${BULLET_ROOT}")
set(BULLET_VERSION 3.25)
set(INSTALL_LIBS OFF)
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
foreach(component LinearMath BulletCollision BulletDynamics)
    add_subdirectory("${BULLET_ROOT}/src/${component}" "bullet/${component}" EXCLUDE_FROM_ALL)
endforeach()

add_library(ragdoll STATIC
    src/Ragdoll.cpp
    src/Euphoria.cpp
    src/LiveReaction.cpp
    src/ShotResponse.cpp
    src/SkinPose.cpp
    src/PredictiveBalance.cpp
    src/Gore.cpp
    src/RwGeometry.cpp
    src/CorpseHits.cpp
    src/WoundSurface.cpp
    src/CutSurface.cpp
    src/MeshRims.cpp
    src/WoundAtlas.cpp
    src/BallisticWounds.cpp
    src/LiquidBlood.cpp
    src/FluidBlood.cpp
    src/PlayerWoundSkin.cpp
    src/BloodArt.cpp
    src/WorldBlood.cpp
    src/BloodFlow.cpp
    src/PlayerDeath.cpp
    src/PlayerStunts.cpp
)
target_include_directories(ragdoll PUBLIC "${BULLET_ROOT}/src" src)
target_link_libraries(ragdoll PUBLIC BulletDynamics BulletCollision LinearMath)

if(WIN32)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
        message(FATAL_ERROR "The classic games require a 32-bit Windows build. Use -A Win32 with Visual Studio.")
    endif()
    enable_language(C)
    set(MINHOOK_ROOT "" CACHE PATH "Path to a MinHook v1.3.4 checkout")
    if(NOT EXISTS "${MINHOOK_ROOT}/include/MinHook.h")
        message(FATAL_ERROR "Set MINHOOK_ROOT to a MinHook v1.3.4 checkout")
    endif()
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    add_subdirectory("${MINHOOK_ROOT}" minhook EXCLUDE_FROM_ALL)

    foreach(plugin ViceCityRagdoll GTAIIIRagdoll)
        add_library(${plugin} MODULE src/ClassicGame.cpp)
        target_link_libraries(${plugin} PRIVATE ragdoll minhook user32)
        target_compile_definitions(${plugin} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        set_target_properties(${plugin} PROPERTIES PREFIX "" SUFFIX ".asi")
        if(MINGW)
            target_link_options(${plugin} PRIVATE
                -static -static-libgcc -static-libstdc++ -Wl,--exclude-all-symbols)
        endif()
    endforeach()
    target_compile_definitions(GTAIIIRagdoll PRIVATE CLASSIC_GTA3)
else()
    enable_testing()
    add_subdirectory(tests)
    foreach(bench bench_distant death_cost_bench)
        add_executable(${bench} EXCLUDE_FROM_ALL tools/${bench}.cpp)
        target_link_libraries(${bench} PRIVATE ragdoll)
        target_include_directories(${bench} PRIVATE tests)
    endforeach()
    add_executable(blood_preview EXCLUDE_FROM_ALL tools/blood_preview.cpp)
    target_link_libraries(blood_preview PRIVATE ragdoll)
endif()
