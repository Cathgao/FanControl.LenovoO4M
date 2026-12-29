param(
    [string]$FanControlDir = "C:\Program Files (x86)\FanControl",
    [switch]$EmbedLpcIo,
    [switch]$Install
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Dist = Join-Path $Root "dist"
New-Item -ItemType Directory -Force -Path $Dist | Out-Null

$PluginRef = Join-Path $FanControlDir "FanControl.Plugins.dll"
if (-not (Test-Path $PluginRef)) {
    throw "FanControl.Plugins.dll not found at: $PluginRef (pass -FanControlDir <path>)"
}

$LpcIoPath = Join-Path $Root "libs\LpcIO.bin"
if ($EmbedLpcIo -and -not (Test-Path $LpcIoPath)) {
    $LhmDll = Join-Path $FanControlDir "LibreHardwareMonitorLib.dll"
    if (-not (Test-Path $LhmDll)) {
        throw "LibreHardwareMonitorLib.dll not found at $LhmDll, cannot extract LpcIO.bin"
    }
    New-Item -ItemType Directory -Force -Path (Split-Path $LpcIoPath -Parent) | Out-Null
    $asm = [System.Reflection.Assembly]::LoadFile($LhmDll)
    $s = $asm.GetManifestResourceStream("LibreHardwareMonitor.Resources.PawnIo.LpcIO.bin")
    if ($null -eq $s) { throw "LpcIO.bin resource not found in $LhmDll" }
    $fs = [System.IO.File]::Create($LpcIoPath)
    $s.CopyTo($fs)
    $fs.Close(); $s.Close()
    Write-Host "Extracted signed LpcIO.bin from LibreHardwareMonitorLib.dll -> $LpcIoPath"
}

$OutDll = Join-Path $Dist "FanControl.LenovoO4M.dll"
$Sources = @(
    (Join-Path $Root "src\AssemblyInfo.cs"),
    (Join-Path $Root "src\PawnIONative.cs"),
    (Join-Path $Root "src\IT8638EHardware.cs"),
    (Join-Path $Root "src\LenovoO4MPlugin.cs")
)

$Csc = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$NetStandard = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\netstandard.dll"

if (Test-Path $Csc) {
    $Args = @(
        "/nologo",
        "/target:library",
        "/platform:x64",
        "/optimize+",
        "/reference:$NetStandard",
        "/reference:$PluginRef",
        "/out:$OutDll"
    )
    if ($EmbedLpcIo -and (Test-Path $LpcIoPath)) {
        $Args += "/resource:$LpcIoPath,LpcIO.bin"
    }
    $Args += $Sources

    & $Csc @Args
    if ($LASTEXITCODE -ne 0) { throw "csc.exe failed with exit code $LASTEXITCODE" }
}
elseif (Get-Command dotnet -ErrorAction SilentlyContinue) {
    & dotnet build (Join-Path $Root "FanControl.LenovoO4M.csproj") -c Release -p:FanControlDir="$FanControlDir" -o $Dist
    if ($LASTEXITCODE -ne 0) { throw "dotnet build failed with exit code $LASTEXITCODE" }
}
else {
    throw "Neither .NET Framework csc.exe nor dotnet SDK was found."
}

Write-Host "Built: $OutDll ($((Get-Item $OutDll).Length) bytes)"

if ($Install) {
    $PluginsDir = Join-Path $FanControlDir "Plugins"
    New-Item -ItemType Directory -Force -Path $PluginsDir | Out-Null
    Copy-Item -Force $OutDll (Join-Path $PluginsDir "FanControl.LenovoO4M.dll")
    Write-Host "Installed to: $(Join-Path $PluginsDir 'FanControl.LenovoO4M.dll')"
}
