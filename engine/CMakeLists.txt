file(GLOB_RECURSE ENGINE_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(CoreEngine SHARED ${ENGINE_SRC} $<TARGET_OBJECTS:imgui>)
set_target_properties(CoreEngine PROPERTIES PDB_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin/lib)
target_compile_definitions(CoreEngine PRIVATE CORE_ENGINE_BUILD "IMGUI_API=__declspec(dllexport)" PUBLIC IMGUI_DEFINE_MATH_OPERATORS IMGUI_DISABLE_OBSOLETE_FUNCTIONS NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
target_compile_options(CoreEngine PUBLIC /arch:AVX2 /fp:fast /utf-8 /MP PRIVATE /W3 /wd4251 /wd4275 /wd4244 /wd4267 /wd4018 /Zi /O2 /Ob3 /GS- /Gy /EHsc /Zc:preprocessor)
target_include_directories(CoreEngine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} SYSTEM BEFORE PUBLIC ${TP}/d3d12/build/native/include ${TP}/imgui ${TP}/imgui/backends ${GIZMO_DIR} SYSTEM BEFORE PRIVATE ${TP}/d3d12/build/native/include ${TP}/dxc/build/native/include ${TP}/dlss/include ${TP}/fsr ${CMAKE_SOURCE_DIR}/cmake/ngx_stub ${TP}/assimp/contrib/draco/src ${TP}/assimp/contrib/zlib ${CMAKE_BINARY_DIR}/tp/assimp/contrib/zlib ${CMAKE_BINARY_DIR})
target_link_libraries(CoreEngine PRIVATE core_tp assimp zlibstatic Jolt d3d12 dxgi dxguid shlwapi windowscodecs shell32 ole32 user32 gdi32 winmm advapi32 xinput imm32 cabinet ${TP}/dlss/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib)
target_link_options(CoreEngine PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll delayimp.lib /DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO)
target_precompile_headers(CoreEngine PRIVATE <mutex> <thread> base/json.h rhi/rhi.h)

# Runtime DLLs next to the executables
set(BIN ${CMAKE_SOURCE_DIR}/bin)
add_custom_command(TARGET CoreEngine POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${BIN}/D3D12
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TP}/d3d12/build/native/bin/x64/D3D12Core.dll ${TP}/d3d12/build/native/bin/x64/d3d12SDKLayers.dll ${BIN}/D3D12
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TP}/dxc/build/native/bin/x64/dxcompiler.dll ${TP}/dxc/build/native/bin/x64/dxil.dll ${TP}/dlss/lib/Windows_x86_64/rel/nvngx_dlss.dll ${TP}/dlss/lib/Windows_x86_64/rel/nvngx_dlssd.dll ${TP}/fsr/signedbin/amd_fidelityfx_loader_dx12.dll ${TP}/fsr/signedbin/amd_fidelityfx_upscaler_dx12.dll ${BIN})
