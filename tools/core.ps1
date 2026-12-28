# Core Engine CLI. "core help" lists the commands.
param([Parameter(Position = 0)][string]$Command = 'help', [Parameter(ValueFromRemainingArguments = $true)][string[]]$Rest)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

function Import-VcVars {
    if ($env:CORE_VCVARS) { return }
    # Cache the MSVC environment: vcvars64.bat costs ~2 s per call
    $cache = Join-Path $root 'build\vcenv.txt'
    if (-not (Test-Path $cache)) {
        $vw = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        $vs = & $vw -latest -prerelease -all -products * -property installationPath | Select-Object -First 1
        $bat = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
        if (-not (Test-Path $bat)) { throw 'MSVC (VC++ x64 build tools) not found' }
        New-Item -ItemType Directory -Force (Join-Path $root 'build') | Out-Null
        cmd /c "`"$bat`" >nul 2>&1 && set" | Where-Object { $_ -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsInstallDir|WindowsSdkDir|WindowsSDKVersion|UCRTVersion|UniversalCRTSdkDir)=' } | Set-Content $cache
    }
    Get-Content $cache | ForEach-Object { $k, $v = $_ -split '=', 2; [Environment]::SetEnvironmentVariable($k, $v) }
    $env:PATH = (Join-Path $root 'third_party\ninja') + ';' + $env:PATH
    $env:CORE_VCVARS = '1'
}
function Invoke-Build([string[]]$targets) {
    Import-VcVars
    $b = Join-Path $root 'build\release'
    if (-not (Test-Path (Join-Path $b 'build.ninja'))) {
        & cmake -S $root -B $b -G Ninja -DCMAKE_BUILD_TYPE=Release -Wno-dev '-DCMAKE_POLICY_VERSION_MINIMUM=3.5' | Out-Host
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
    & cmake --build $b --target $targets -- -k 0 | Out-Host
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
$bin = Join-Path $root 'bin'
function Invoke-Cli([string[]]$a) { & (Join-Path $bin 'core-cli.exe') @a; exit $LASTEXITCODE }
# Existing paths become absolute, a plain name is looked up in <user>\CoreProjects
function Resolve-Arguments([string[]]$a) { foreach ($x in $a) { $p = Join-Path $HOME "CoreProjects\$x"; if ($x -like '-*') { $x } elseif (Test-Path $x) { '"' + (Resolve-Path $x).Path + '"' } elseif (Test-Path (Join-Path $p 'project.json')) { '"' + $p + '"' } else { '"' + $x + '"' } } }
switch ($Command) {
    'setup'  { & (Join-Path $PSScriptRoot 'setup.ps1') @Rest }
    'build'  { if ($Rest) { Invoke-Build $Rest } else { Invoke-Build @('all') } }
    'vcenv'  { Import-VcVars }
    'edit'   { $a = @(Resolve-Arguments $Rest); if ($a.Count) { Start-Process (Join-Path $bin 'CoreEditor.exe') -ArgumentList $a } else { Start-Process (Join-Path $bin 'CoreEditor.exe') } }
    'run'    { if (-not $Rest) { throw 'usage: core run <project>' }; $a = @(Resolve-Arguments $Rest); Start-Process (Join-Path $bin 'CorePlayer.exe') -ArgumentList $a }
    'publish' { & python (Join-Path $root 'tools/publish.py') @Rest; exit $LASTEXITCODE }
    'test'   { & python (Join-Path $root 'tests/run.py') @Rest; exit $LASTEXITCODE }
    { $_ -in 'new', 'shot', 'do', 'bench', 'code', 'package', 'ctl' } { Invoke-Cli (@($Command) + @($Rest)) }
    default  {
        Write-Host @"
Core Engine
  core setup                     download and prepare the third-party libraries (once)
  core build [target]            build the engine, editor and player
  core new <name or dir>         create a project; a plain name goes to <user>\CoreProjects
  core edit [project]            open the editor
  core run <project>             run a game
  core shot <project> [...]      render a PNG without a window
  core do <project> <json>       run remote commands without a window
  core ctl <json>                control the running editor or game
  core bench <project> [...]     measure GPU and CPU time
  core code <project>            compile the game code
  core package <project> [...]   build the finished game
  core publish 0.3.0 "news"      new version of the engine: uploads it, GitHub makes the release
  core test [name...]            run the regression tests
<project> is a folder, or the name of a project in <user>\CoreProjects. See CLAUDE.md for the details.
"@
    }
}
