# SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
# SPDX-License-Identifier: MIT
param([Parameter(Mandatory)][string]$OutputFile)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

# 只生成 WiX 安装负载, 沿用服务注册、升级标识和安装界面.
Push-Location -LiteralPath build
try {
    cpack -G WIX -C Release
} finally {
    Pop-Location
}
$packages = @(Get-ChildItem -LiteralPath build -Filter 'deskflow-*-win-x64.msi' -File)
if ($packages.Count -ne 1) { throw 'Expected exactly one x64 MSI payload' }
$version = (Get-Item -LiteralPath 'build/bin/deskflow.exe').VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') { throw "Invalid bundle version: $version" }
$extension = 'WixToolset.BootstrapperApplications.wixext'
wix extension add --global "$extension/5.0.2"
wix build 'deploy/windows/clipboard-bundle.wxs' -arch x64 -ext $extension `
    -d "SetupVersion=$version" -d "InstallerPath=$($packages[0].FullName)" -o $OutputFile

# 在临时 Windows 运行器上从 EXE 安装, 确认服务和两个程序均可用.
$setup = Get-Item -LiteralPath $OutputFile
$process = Start-Process -FilePath $setup.FullName -WindowStyle Hidden -PassThru `
    -ArgumentList '/install','/quiet','/norestart','/log','deskflow-setup.log'
$process.WaitForExit()
if ($process.ExitCode -notin 0,3010) {
    Get-Content -LiteralPath 'deskflow-setup.log' -Tail 28 -ErrorAction SilentlyContinue
    throw "Setup exited with code $($process.ExitCode)"
}
$install = Join-Path $env:ProgramFiles 'Deskflow'
$service = Get-Service -Name Deskflow
$service.WaitForStatus('Running', [TimeSpan]::FromSeconds(30))
Write-Output "Deskflow service: $($service.Status)"
foreach ($name in 'deskflow.exe','deskflow-core.exe') {
    $exe = Get-Item -LiteralPath (Join-Path $install $name)
    if ($exe.VersionInfo.ProductVersion -ne $version) { throw "Unexpected version for $name" }
    $started = Start-Process -FilePath $exe.FullName -WindowStyle Hidden -ArgumentList '--version' -Wait -PassThru
    if ($started.ExitCode -ne 0) { throw "$name failed to start ($($started.ExitCode))" }
    Write-Output "$name $version OK"
}
