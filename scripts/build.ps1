# 一键构建 camera_collect（Windows / MinGW）。
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
# 可选参数：
#   -SdkRoot  大恒 Galaxy SDK 根目录（默认自动探测）
#   -Clean    先清空 build 目录
param(
    [string]$SdkRoot = "",
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root

try {
    if (-not $SdkRoot) {
        $candidates = @(
            $env:GALAXY_SDK_ROOT,
            'C:\Program Files\Daheng Imaging\GalaxySDK',
            'C:\Program Files (x86)\Daheng Imaging\GalaxySDK'
        ) | Where-Object { $_ -and (Test-Path (Join-Path $_ 'GenTL')) }
        if (-not $candidates) {
            throw "未找到大恒 Galaxy SDK，请用 -SdkRoot 指定（形如 C:\Program Files\Daheng Imaging\GalaxySDK）"
        }
        $SdkRoot = @($candidates)[0]
    }
    Write-Host "SDK: $SdkRoot"

    # 1) 生成 UTF-8 兼容头文件副本
    Write-Host "[1/3] 准备 SDK 头文件 ..."
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'prepare-sdk-headers.ps1') -SdkRoot $SdkRoot
    if ($LASTEXITCODE -ne 0) { throw "头文件准备失败" }

    # 2) 编译
    Write-Host "[2/3] 编译 ..."
    $gxx = 'C:\msys64\ucrt64\bin\g++.exe'
    if (-not (Test-Path $gxx)) {
        $cmd = Get-Command g++ -ErrorAction SilentlyContinue
        if (-not $cmd) { throw "找不到 g++（预期 C:\msys64\ucrt64\bin\g++.exe）" }
        $gxx = $cmd.Source
    }

    if ($Clean -and (Test-Path 'build')) { Remove-Item 'build' -Recurse -Force }
    New-Item -ItemType Directory -Force -Path 'build\obj' | Out-Null

    $sources = @('src\config.cpp', 'src\frame.cpp', 'src\sdk_env.cpp', 'src\self_test.cpp', 'src\gx_camera.cpp', 'src\main.cpp')
    $objects = @()
    foreach ($s in $sources) {
        $obj = Join-Path 'build\obj' ((Split-Path $s -Leaf) -replace '\.cpp$', '.o')
        & $gxx -std=c++17 -O2 -Wall -Wextra -c $s -I third_party\galaxy\inc -o $obj
        if ($LASTEXITCODE -ne 0) { throw "编译失败: $s" }
        $objects += $obj
    }

    # 3) 链接 + 复制运行时 DLL
    Write-Host "[3/3] 链接并复制运行时依赖 ..."
    $sdkLib = Join-Path $SdkRoot 'Development\VC SDK\lib\x64\GxIAPI.lib'
    & $gxx -std=c++17 -O2 -static-libgcc -static-libstdc++ @objects $sdkLib -ladvapi32 -o build\camera_collect.exe
    if ($LASTEXITCODE -ne 0) { throw "链接失败" }

    $dllDirs = @(
        (Join-Path $SdkRoot 'APIDll\Win64'),
        (Join-Path $SdkRoot 'GenICam\bin\Win64_x64')
    )
    foreach ($d in $dllDirs) {
        if (Test-Path $d) { Copy-Item (Join-Path $d '*.dll') 'build\' -Force }
    }

    Write-Host ""
    Write-Host "构建完成: $(Join-Path $root 'build\camera_collect.exe')"
    Write-Host "试运行:"
    Write-Host "  .\build\camera_collect.exe --list"
    Write-Host "  .\build\camera_collect.exe --self-test"
    Write-Host "  .\build\camera_collect.exe --pixel-format Mono8 --dump-every 30 --frames 300"
}
finally {
    Pop-Location
}
