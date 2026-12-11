# 把大恒 Galaxy SDK 的头文件复制到本工程，并做最小兼容补丁：
#   1) GBK -> UTF-8（GCC/Clang 默认按 UTF-8 读源文件）
#   2) 修掉 MSVC 才接受的 C++ 非法写法（enum 前置声明）
# 用法：
#   pwsh -File scripts\prepare-sdk-headers.ps1
#   pwsh -File scripts\prepare-sdk-headers.ps1 -SdkRoot "D:\GalaxySDK"
param(
    [string]$SdkRoot = "C:\Program Files\Daheng Imaging\GalaxySDK",
    [string]$OutDir  = (Join-Path $PSScriptRoot "..\third_party\galaxy\inc")
)

$ErrorActionPreference = 'Stop'

$incDir = Join-Path $SdkRoot 'Development\VC SDK\inc'
if (-not (Test-Path $incDir)) {
    throw "找不到 SDK 头文件目录: $incDir"
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$headers = @(
    'GXDef.h',
    'GxIAPI.h',
    'GxIAPILegacy.h',
    'GxPixelFormat.h',
    'GXErrorList.h',
    'DxImageProc.h',
    'DxMediaProcDef.h'
)

$gbk = [System.Text.Encoding]::GetEncoding(936)
$utf8 = New-Object System.Text.UTF8Encoding($false)

# 补丁表：pattern -> replacement（按顺序应用）
$patches = @(
    @{
        Name = 'enum 前置声明（MSVC 扩展，GCC 拒绝）'
        From = 'enum GX_AUTO_CONNECTION_STATUS_ENTRY;'
        To   = '/* patched: enum GX_AUTO_CONNECTION_STATUS_ENTRY forward declaration removed for GCC */'
    },
    @{
        Name = 'typedef enum 无别名（GCC 警告）'
        From = 'typedef enum GX_IP_CONFIGURE_MODE_LIST'
        To   = 'enum GX_IP_CONFIGURE_MODE_LIST'
    }
)

foreach ($h in $headers) {
    $src = Join-Path $incDir $h
    if (-not (Test-Path $src)) {
        Write-Warning "跳过缺失的头文件: $h"
        continue
    }
    $text = $gbk.GetString([System.IO.File]::ReadAllBytes($src))
    foreach ($p in $patches) {
        if ($text.Contains($p.From)) {
            $text = $text.Replace($p.From, $p.To)
            Write-Host ("  补丁 [{0}] -> {1}" -f $h, $p.Name)
        }
    }
    $dst = Join-Path $OutDir $h
    [System.IO.File]::WriteAllText($dst, $text, $utf8)
    Write-Host ("  写出 {0}" -f $dst)
}

# 记录来源，便于排查版本差异
$note = @(
    "来源: $incDir",
    ("SDK 版本目录: " + (Split-Path $SdkRoot -Leaf)),
    ("生成时间: " + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
) -join "`r`n"
[System.IO.File]::WriteAllText((Join-Path $OutDir 'SOURCE.txt'), $note, $utf8)

Write-Host "完成：$OutDir"
