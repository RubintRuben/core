# Third-party libraries, built once as static libs. Warnings are silenced: this is not our code.
set(TP ${CMAKE_SOURCE_DIR}/third_party)

# --- Assimp: fallback importer for the long tail of formats (glTF/FBX/OBJ use dedicated importers)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
set(ASSIMP_INJECT_DEBUG_POSTFIX OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_DRACO ON CACHE BOOL "" FORCE)
set(USE_STATIC_CRT OFF CACHE BOOL "" FORCE)
add_subdirectory(${TP}/assimp ${CMAKE_BINARY_DIR}/tp/assimp EXCLUDE_FROM_ALL SYSTEM)

target_include_directories(assimp SYSTEM PRIVATE ${CMAKE_BINARY_DIR}) # generated draco_features.h

# --- Jolt physics
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(USE_AVX512 OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
add_subdirectory(${TP}/jolt/Build ${CMAKE_BINARY_DIR}/tp/jolt EXCLUDE_FROM_ALL SYSTEM)

# --- Small single-file libraries, compiled together
file(GLOB MESHOPT_SRC ${TP}/meshoptimizer/src/*.cpp)
add_library(core_tp STATIC
    ${MESHOPT_SRC}
    ${TP}/mikktspace/mikktspace.c
    ${TP}/ufbx/ufbx.c
    ${TP}/bc7enc/bc7enc.cpp
    ${TP}/bc7enc/rgbcx.cpp
    ${TP}/tinyexr/deps/miniz/miniz.c
    ${TP}/basisu/transcoder/basisu_transcoder.cpp
    ${TP}/basisu/zstd/zstddeclib.c
    ${CMAKE_SOURCE_DIR}/cmake/tp_impl.cpp)
target_include_directories(core_tp SYSTEM PUBLIC
    ${TP}/meshoptimizer/src ${TP}/mikktspace ${TP}/ufbx ${TP}/cgltf ${TP}/stb ${TP}/tinyexr
    ${TP}/tinyexr/deps/miniz ${TP}/bc7enc ${TP}/miniaudio ${TP}/basisu/transcoder)
target_compile_definitions(core_tp PUBLIC BASISD_SUPPORT_KTX2_ZSTD=1)
target_compile_options(core_tp PRIVATE /W0 /wd4244 /O2 /Ob3 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)

# --- Dear ImGui (docking) + ImGuizmo: compiled into CoreEngine.dll and exported, so editor and games share one context
file(GLOB GIZMO_CPP ${TP}/imguizmo/ImGuizmo.cpp ${TP}/imguizmo/src/ImGuizmo.cpp)
file(GLOB GIZMO_H ${TP}/imguizmo/ImGuizmo.h ${TP}/imguizmo/src/ImGuizmo.h)
get_filename_component(GIZMO_DIR ${GIZMO_H} DIRECTORY)
add_library(imgui OBJECT ${TP}/imgui/imgui.cpp ${TP}/imgui/imgui_draw.cpp ${TP}/imgui/imgui_tables.cpp ${TP}/imgui/imgui_widgets.cpp ${TP}/imgui/backends/imgui_impl_win32.cpp ${GIZMO_CPP})
target_include_directories(imgui SYSTEM PUBLIC ${TP}/imgui ${TP}/imgui/backends ${GIZMO_DIR})
target_compile_definitions(imgui PRIVATE "IMGUI_API=__declspec(dllexport)" PUBLIC IMGUI_DEFINE_MATH_OPERATORS IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(imgui PRIVATE /W0 /O2)
