param([Parameter(Mandatory = $true)][string]$GameDir)

# Builds native\labyrinth-depth3.dll and runs the integration test against it.
# Needs Python 3, Visual Studio 2022 (or Build Tools) with the C++ x64 tools, and your own
# ELDEN RING NIGHTREIGN app 1.03.3 installation (the build reads nightreign.exe, it never changes it).

$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'native'
$output = Join-Path $PSScriptRoot 'build'

& python -B (Join-Path $source 'prepare_version.py') --game-dir $GameDir
if ($LASTEXITCODE -ne 0) { throw 'Version check failed.' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installation) { throw 'Visual Studio C++ x64 build tools not found.' }
$vcvars = Join-Path $installation 'VC/Auxiliary/Build/vcvars64.bat'
$dll = Join-Path $output 'labyrinth-depth3.dll'
$test = Join-Path $output 'test-depth3.exe'
$common = '/nologo /std:c++17 /O2 /W4 /WX /MT /EHsc /DUNICODE /D_UNICODE /Brepro'
$script = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cl $common /I"$output" /LD "$source/depth3.cpp" /Fo"$output/depth3.obj" /Fd"$output/depth3.pdb" /link /OUT:"$dll" /IMPLIB:"$output/depth3.lib" /DYNAMICBASE /NXCOMPAT /Brepro bcrypt.lib wtsapi32.lib
if errorlevel 1 exit /b 1
cl $common /I"$output" "$source/test_depth3.cpp" /Fo"$output/test-depth3.obj" /Fe"$test" /Fd"$output/test-depth3.pdb" /link /DYNAMICBASE /NXCOMPAT bcrypt.lib
if errorlevel 1 exit /b 1
"$test" "$dll"
exit /b %errorlevel%
"@
$batch = Join-Path $output 'compile.cmd'
Set-Content -LiteralPath $batch -Value $script -Encoding Ascii
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'DLL build or integration test failed.' }
Write-Host "Built and tested: $dll"
