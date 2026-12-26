# Plex6 prompt reader. Build from an ordinary PowerShell session on Windows x64.
# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param(
    [switch]$Test,
    [string]$VcVars = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
)
$ErrorActionPreference='Stop'
if (!(Test-Path -LiteralPath $VcVars -PathType Leaf)) { throw 'Set -VcVars to the x64 MSVC environment batch file.' }
$previousTemp=$env:TEMP
$previousTmp=$env:TMP
Push-Location -LiteralPath $PSScriptRoot
try {
    $env:TEMP=$PSScriptRoot
    $env:TMP=$PSScriptRoot
    $flags='/nologo /std:c++20 /permissive- /Zc:__cplusplus /EHsc /MT /O2 /utf-8 /W4 /WX /external:anglebrackets /external:W0'
    $libs='windowsapp.lib d3d11.lib dxgi.lib user32.lib shell32.lib ole32.lib uuid.lib'
    $link='/link /INCREMENTAL:NO /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /OPT:REF /OPT:ICF /Brepro'
    $build='call "'+$VcVars+'" 10.0.26100.0 && cl.exe '+$flags+' /Fo:prompt.obj /Fe:Plex6Prompt.exe prompt.cpp '+$libs+' '+$link+' /SUBSYSTEM:WINDOWS'
    if ($Test) {
        $build+=' && cl.exe '+$flags+' /DPLEX6_PROMPT_TEST /Fo:prompt-test.obj /Fe:prompt-test.exe prompt.cpp '+$libs+' gdi32.lib '+$link+' /SUBSYSTEM:CONSOLE'
    }
    & $env:ComSpec /d /c $build
    if ($LASTEXITCODE -ne 0) { throw "Prompt build failed ($LASTEXITCODE)." }
    if ($Test) {
        & .\prompt-test.exe
        if ($LASTEXITCODE -ne 0) { throw "Prompt test failed ($LASTEXITCODE)." }
    }
} finally {
    $env:TEMP=$previousTemp
    $env:TMP=$previousTmp
    Pop-Location
}
