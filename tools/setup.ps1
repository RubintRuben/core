# Core Engine - fetches pinned third-party dependencies into third_party/ and verifies them against third_party.lock
# Usage: powershell -ExecutionPolicy Bypass -File tools/setup.ps1 [-Force]
param([switch]$Force)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot
$tp = Join-Path $root 'third_party'
$lockPath = Join-Path $PSScriptRoot 'third_party.lock'
New-Item -ItemType Directory -Force $tp | Out-Null
$lock = @{}
if (Test-Path $lockPath) { Get-Content $lockPath | ForEach-Object { if ($_ -match '^([0-9A-F]{64})  (.+)$') { $lock[$Matches[2]] = $Matches[1] } } }

$jobs = New-Object System.Collections.ArrayList   # one entry per package, downloaded in parallel then installed
function Install-Archive([string]$name, [string]$url, [int]$strip = 1, [string[]]$include = @()) {
    $dir = Join-Path $tp $name; $stamp = Join-Path $dir '.stamp'
    if (-not $Force -and (Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -eq $url)) { return }
    [void]$jobs.Add(@{ Name = $name; Dir = $dir; Stamp = $stamp; Key = $url; Archive = (Join-Path $tp "_dl_$name.zip"); Strip = $strip; Include = $include; Files = @(, @($url, (Join-Path $tp "_dl_$name.zip"))) })
}
function Install-Files([string]$name, [string]$base, [string[]]$files) {
    $dir = Join-Path $tp $name; $stamp = Join-Path $dir '.stamp'
    $key = "$base|$($files -join ',')"
    if (-not $Force -and (Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -eq $key)) { return }
    $list = @(); foreach ($f in $files) { $list += , @("$base/$f", (Join-Path $dir ($f -replace '%20', ' '))) }
    [void]$jobs.Add(@{ Name = $name; Dir = $dir; Stamp = $stamp; Key = $key; Archive = $null; Files = $list })
}

$gh = 'https://github.com'; $raw = 'https://raw.githubusercontent.com'
Install-Archive 'ninja'         "$gh/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip" 0
Install-Archive 'imgui'         "$gh/ocornut/imgui/archive/refs/tags/v1.93.1-docking.zip"
Install-Archive 'imguizmo'      "$gh/CedricGuillemet/ImGuizmo/archive/refs/tags/1.10.zip"
Install-Archive 'meshoptimizer' "$gh/zeux/meshoptimizer/archive/refs/tags/v1.3.zip"
Install-Archive 'assimp'        "$gh/assimp/assimp/archive/refs/tags/v6.0.6.zip" 1 @('*/code/*','*/include/*','*/contrib/*','*/cmake-modules/*','*/CMakeLists.txt','*/revision.h.in','*/*.in','*/LICENSE')
Install-Archive 'jolt'          "$gh/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.zip"
Install-Archive 'd3d12'         'https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.d3d12/1.621.0/microsoft.direct3d.d3d12.1.621.0.nupkg' 0
Install-Archive 'dxc'           'https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.dxc/1.10.2611.19/microsoft.direct3d.dxc.1.10.2611.19.nupkg' 0
Install-Files 'ufbx'       "$raw/ufbx/ufbx/v0.25.0" @('ufbx.c','ufbx.h','LICENSE')
Install-Files 'mikktspace' "$raw/mmikk/MikkTSpace/3e895b49d05ea07e4c2133156cfa94369e19e409" @('mikktspace.c','mikktspace.h')
Install-Files 'cgltf'      "$raw/jkuhlmann/cgltf/v1.15" @('cgltf.h','LICENSE')
Install-Files 'stb'        "$raw/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7" @('stb_image.h','stb_image_write.h','stb_vorbis.c','LICENSE')
Install-Files 'tinyexr'    "$raw/syoyo/tinyexr/v1.0.12" @('tinyexr.h','deps/miniz/miniz.h','deps/miniz/miniz.c')
Install-Files 'bc7enc'     "$raw/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0" @('bc7enc.cpp','bc7enc.h','rgbcx.cpp','rgbcx.h','rgbcx_table4.h','rgbcx_table4_small.h','LICENSE')
Install-Files 'miniaudio'  "$raw/mackron/miniaudio/0.11.26" @('miniaudio.h','LICENSE')
Install-Files 'basisu'     "$raw/BinomialLLC/basis_universal/v2_50_final_snapshot" (@('basisu.h','basisu_astc_cfgs.inl','basisu_astc_hdr_core.h','basisu_astc_helpers.h','basisu_containers.h','basisu_containers_impl.h','basisu_dds_transcoder.inl','basisu_etc1_mods.inl','basisu_file_headers.h','basisu_idct.h','basisu_transcoder.cpp','basisu_transcoder.h','basisu_transcoder_internal.h','basisu_transcoder_tables_astc.inc','basisu_transcoder_tables_astc_0_255.inc','basisu_transcoder_tables_atc_55.inc','basisu_transcoder_tables_atc_56.inc','basisu_transcoder_tables_bc7_m5_alpha.inc','basisu_transcoder_tables_bc7_m5_color.inc','basisu_transcoder_tables_dxt1_5.inc','basisu_transcoder_tables_dxt1_6.inc','basisu_transcoder_tables_pvrtc2_45.inc','basisu_transcoder_tables_pvrtc2_alpha_33.inc','basisu_transcoder_uastc.h','basisu_xbc7_decoder.h','basisu_xbc7_decoder.inl' | ForEach-Object { "transcoder/$_" }) + @('zstd/zstd.h','zstd/zstd_errors.h','zstd/zstddeclib.c','LICENSE'))
# NVIDIA DLSS SDK (Super Resolution + Ray Reconstruction). Licence: third_party/dlss/LICENSE.txt
Install-Files 'dlss'       "$gh/NVIDIA/DLSS/raw/v310.9.16" (@('nvsdk_ngx.h','nvsdk_ngx_defs.h','nvsdk_ngx_defs_dlssd.h','nvsdk_ngx_defs_dlssg.h','nvsdk_ngx_helpers.h','nvsdk_ngx_helpers_d3d.h','nvsdk_ngx_helpers_dlssd.h','nvsdk_ngx_helpers_dlssd_d3d.h','nvsdk_ngx_loader.h','nvsdk_ngx_params.h','nvsdk_ngx_params_dlssd.h','nvsdk_ngx_standalone_common.h' | ForEach-Object { "include/$_" }) + @('LICENSE.txt','doc/DLSS_Programming_Guide_Release.pdf','doc/DLSS-RR%20Integration%20Guide.pdf','lib/Windows_x86_64/x64/nvsdk_ngx_d.lib','lib/Windows_x86_64/rel/nvngx_dlss.dll','lib/Windows_x86_64/rel/nvngx_dlssd.dll'))

# AMD FidelityFX SDK (FSR upscaling, signed libraries). Licence: third_party/fsr/docs/license.md
Install-Files 'fsr'        "$gh/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/raw/v2.4.0/Kits/FidelityFX" @('docs/license.md','api/include/ffx_api.h','api/include/ffx_api_types.h','api/include/dx12/ffx_api_dx12.h','upscalers/include/ffx_upscale.h','signedbin/amd_fidelityfx_loader_dx12.dll','signedbin/amd_fidelityfx_upscaler_dx12.dll')

if ($jobs.Count) {
    $cfg = Join-Path $tp '_dl.cfg'
    $lines = foreach ($j in $jobs) {
        Write-Host "[fetch] $($j.Name)"
        if (Test-Path $j.Dir) { Remove-Item -Recurse -Force $j.Dir }
        New-Item -ItemType Directory -Force $j.Dir | Out-Null
        foreach ($f in $j.Files) { if ((Test-Path $f[1]) -and $lock[$f[0]] -and ((Get-FileHash $f[1]).Hash -eq $lock[$f[0]])) { continue }; "url = `"$($f[0])`""; "output = `"$($f[1] -replace '\\', '/')`"" }
    }
    [IO.File]::WriteAllLines($cfg, [string[]]$lines)
    if ($lines) { & "$env:SystemRoot\System32\curl.exe" -fsSL --fail-early --retry 5 --retry-delay 2 --create-dirs --parallel --parallel-max 12 --config $cfg }
    if ($LASTEXITCODE -ne 0) { throw 'download failed' }
    foreach ($j in $jobs) {
        foreach ($f in $j.Files) {
            if (-not (Test-Path $f[1])) { throw "missing: $($f[0])" }
            $h = (Get-FileHash -Algorithm SHA256 $f[1]).Hash
            if ($lock.ContainsKey($f[0])) { if ($lock[$f[0]] -ne $h) { throw "HASH MISMATCH: $($f[0])" } } else { $lock[$f[0]] = $h }
        }
        if ($j.Archive) {
            & "$env:SystemRoot\System32\tar.exe" -xf $j.Archive -C $j.Dir --strip-components $j.Strip @($j.Include)
            if ($LASTEXITCODE -ne 0) { throw "extract failed: $($j.Name)" }
            Remove-Item $j.Archive
        }
        Set-Content $j.Stamp $j.Key
    }
    Remove-Item $cfg
}
$lock.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Value)  $($_.Name)" } | Set-Content -Encoding ascii $lockPath
Write-Host 'third_party ready.'
