param(
    [string]$BuildDir = "build-agent\msvc-release",
    [string]$QtDir = "",
    [string]$Version = "0.2.0-alpha",
    [string]$OutDir = "build-agent\release-out",
    [switch]$SkipSmoke
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

function Resolve-RepoRelativePath([string]$PathValue) {
    if ([System.IO.Path]::IsPathRooted($PathValue)) {
        return $PathValue
    }
    return (Join-Path $RepoRoot $PathValue)
}

$ResolvedBuildDir = Resolve-RepoRelativePath $BuildDir
$ResolvedOutDir = Resolve-RepoRelativePath $OutDir

if ([string]::IsNullOrWhiteSpace($QtDir)) {
    if (-not [string]::IsNullOrWhiteSpace($env:ACCIO_QT_DIR)) {
        $QtDir = $env:ACCIO_QT_DIR
    } elseif (-not [string]::IsNullOrWhiteSpace($env:QT_ROOT_DIR)) {
        $QtDir = $env:QT_ROOT_DIR
    } elseif (-not [string]::IsNullOrWhiteSpace($env:Qt6_DIR)) {
        $QtDir = $env:Qt6_DIR
    } else {
        $cmdWindeploy = Get-Command windeployqt.exe -ErrorAction SilentlyContinue
        if ($cmdWindeploy) {
            $QtDir = Split-Path (Split-Path $cmdWindeploy.Source -Parent) -Parent
        } else {
            $QtDir = "C:\Qt\6.12.0\msvc2022_64"
        }
    }
}

$SourceExe = Join-Path $ResolvedBuildDir "bin\accio.exe"
if (-not (Test-Path $SourceExe)) {
    throw "Built binary not found: $SourceExe. Build msvc-release first."
}

$WindeployqtExe = Join-Path $QtDir "bin\windeployqt.exe"
if (-not (Test-Path $WindeployqtExe)) {
    throw "windeployqt.exe not found at: $WindeployqtExe. Set -QtDir or ACCIO_QT_DIR."
}

# Resolve MSVC x64 CRT directory from VCToolsRedistDir or vswhere.exe.
function Find-MsvcCrtDir {
    $candidates = @()
    if (-not [string]::IsNullOrWhiteSpace($env:VCToolsRedistDir) -and (Test-Path $env:VCToolsRedistDir)) {
        $candidates += Get-ChildItem -Path (Join-Path $env:VCToolsRedistDir "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue
    }
    if ($candidates.Count -eq 0) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if (-not [string]::IsNullOrWhiteSpace($vsPath)) {
                $redistRoot = Join-Path $vsPath "VC\Redist\MSVC"
                if (Test-Path $redistRoot) {
                    $candidates += Get-ChildItem -Path $redistRoot -Directory -ErrorAction SilentlyContinue |
                        Where-Object { $_.Name -match '^\d' } |
                        Sort-Object Name -Descending |
                        ForEach-Object {
                            Get-ChildItem -Path (Join-Path $_.FullName "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue
                        }
                }
            }
        }
    }
    if ($candidates.Count -eq 0) {
        return $null
    }
    return ($candidates | Select-Object -First 1).FullName
}

$CrtDir = Find-MsvcCrtDir
if ([string]::IsNullOrWhiteSpace($CrtDir)) {
    throw "Could not locate x64 MSVC CRT redistributable DLLs (Microsoft.VC*.CRT)."
}

$StageDir = Join-Path $ResolvedOutDir "AccioDesk"
if (Test-Path $StageDir) {
    Remove-Item -Path $StageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

$StagedExe = Join-Path $StageDir "AccioDesk.exe"
Copy-Item -Path $SourceExe -Destination $StagedExe -Force

Write-Host "Running windeployqt from $WindeployqtExe ..."
& $WindeployqtExe --release --no-translations --no-compiler-runtime --no-opengl-sw --qmldir (Join-Path $RepoRoot "app") $StagedExe
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE."
}

Write-Host "Copying MSVC CRT runtime from $CrtDir ..."
$crtPatterns = @("msvcp140*.dll", "vcruntime140*.dll", "concrt140.dll", "vccorlib140.dll")
foreach ($pattern in $crtPatterns) {
    $files = Get-ChildItem -Path $CrtDir -Filter $pattern -File -ErrorAction SilentlyContinue
    foreach ($f in $files) {
        Copy-Item -Path $f.FullName -Destination $StageDir -Force
    }
}

# Copy license and third-party notices.
Copy-Item -Path (Join-Path $RepoRoot "LICENSE") -Destination (Join-Path $StageDir "LICENSE") -Force
Copy-Item -Path (Join-Path $RepoRoot "NOTICE") -Destination (Join-Path $StageDir "NOTICE") -Force

$LicensesDir = Join-Path $StageDir "licenses"
New-Item -ItemType Directory -Path $LicensesDir -Force | Out-Null
foreach ($licName in @("Inter-LICENSE.txt", "Vazirmatn-OFL.txt", "Phosphor-LICENSE.txt")) {
    $srcLic = Join-Path $RepoRoot "app\fonts\$licName"
    if (Test-Path $srcLic) {
        Copy-Item -Path $srcLic -Destination (Join-Path $LicensesDir $licName) -Force
    }
}
$xxHashLic = Join-Path $RepoRoot "third_party\xxhash\LICENSE"
if (Test-Path $xxHashLic) {
    Copy-Item -Path $xxHashLic -Destination (Join-Path $LicensesDir "xxHash-LICENSE.txt") -Force
}

$PortableReadme = @"
AccioDesk v$Version (Portable Windows x64)
=============================================

English
-------
AccioDesk is a lightweight, offline desktop file manager with a phone-style by-type library across your drives.
- How to run: Double-click AccioDesk.exe (no installation or administrator rights needed).
- Offline & safe: Makes zero network requests and never modifies or deletes your files during indexing.
- Local data: Settings and index files are stored in %LOCALAPPDATA%\AccioDesk (or use --data-dir <folder>).
- Project & source: https://github.com/misaq-s/AccioDesk
- License: Apache License 2.0 (see LICENSE, NOTICE, and licenses\).

فارسی
-----
اکسیودسک (AccioDesk) یک مدیر فایل سبک و کاملاً آفلاین است که فایل‌های تمام درایوها را بر اساس نوع (عکس، ویدیو، صدا، اسناد، آرشیو) دسته‌بندی و سریع جستجو می‌کند.
- اجرا: فایل AccioDesk.exe را اجرا کنید (نیازی به نصب یا دسترسی مدیر سیستم نیست).
- آفلاین و امن: برنامه هیچ اتصال اینترنتی برقرار نمی‌کند و هنگام اسکن هیچ تغییری در فایل‌های شما نمی‌دهد.
- محل ذخیره داده‌های محلی: تنظیمات و دیتابیس در %LOCALAPPDATA%\AccioDesk ذخیره می‌شود.
- مخزن و مستندات: https://github.com/misaq-s/AccioDesk
"@
[System.IO.File]::WriteAllText((Join-Path $StageDir "README.txt"), $PortableReadme, [System.Text.UTF8Encoding]::new($false))

# Verify required runtime payload.
$requiredFiles = @(
    "AccioDesk.exe",
    "Qt6Core.dll",
    "Qt6Quick.dll",
    "platforms\qwindows.dll",
    "sqldrivers\qsqlite.dll",
    "vcruntime140.dll",
    "msvcp140.dll",
    "LICENSE",
    "NOTICE"
)
foreach ($rel in $requiredFiles) {
    $full = Join-Path $StageDir $rel
    if (-not (Test-Path $full)) {
        throw "Missing required packaged file: $full"
    }
}

# Stripped-PATH verification so external Qt/MSVC installs cannot mask missing DLLs.
$psiVersion = New-Object System.Diagnostics.ProcessStartInfo
$psiVersion.FileName = $StagedExe
$psiVersion.Arguments = "--version"
$psiVersion.WorkingDirectory = $StageDir
$psiVersion.UseShellExecute = $false
$psiVersion.RedirectStandardOutput = $true
$psiVersion.RedirectStandardError = $true
$psiVersion.EnvironmentVariables["PATH"] = "$env:SystemRoot\System32;$env:SystemRoot"
$psiVersion.EnvironmentVariables.Remove("QT_PLUGIN_PATH")
$psiVersion.EnvironmentVariables.Remove("QML2_IMPORT_PATH")
$psiVersion.EnvironmentVariables.Remove("QML_IMPORT_PATH")

$procVer = [System.Diagnostics.Process]::Start($psiVersion)
$verOut = $procVer.StandardOutput.ReadToEnd()
$verErr = $procVer.StandardError.ReadToEnd()
$procVer.WaitForExit()
if ($procVer.ExitCode -ne 0) {
    throw "Stripped-PATH --version check failed (exit $($procVer.ExitCode)): $verOut $verErr"
}
Write-Host "Stripped-PATH --version OK: $($verOut.Trim())"

if (-not $SkipSmoke) {
    $tempDataDir = Join-Path ([System.IO.Path]::GetTempPath()) ("AccioDesk-PkgSmoke-" + [System.Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $tempDataDir -Force | Out-Null
    try {
        $psiSmoke = New-Object System.Diagnostics.ProcessStartInfo
        $psiSmoke.FileName = $StagedExe
        $psiSmoke.Arguments = "--smoke --lang en --data-dir `"$tempDataDir`""
        $psiSmoke.WorkingDirectory = $StageDir
        $psiSmoke.UseShellExecute = $false
        $psiSmoke.RedirectStandardOutput = $true
        $psiSmoke.RedirectStandardError = $true
        $psiSmoke.EnvironmentVariables["PATH"] = "$env:SystemRoot\System32;$env:SystemRoot"
        $psiSmoke.EnvironmentVariables.Remove("QT_PLUGIN_PATH")
        $psiSmoke.EnvironmentVariables.Remove("QML2_IMPORT_PATH")
        $psiSmoke.EnvironmentVariables.Remove("QML_IMPORT_PATH")

        $procSmoke = [System.Diagnostics.Process]::Start($psiSmoke)
        $smokeOut = $procSmoke.StandardOutput.ReadToEnd()
        $smokeErr = $procSmoke.StandardError.ReadToEnd()
        $procSmoke.WaitForExit()
        if ($procSmoke.ExitCode -ne 0) {
            throw "Stripped-PATH --smoke check failed (exit $($procSmoke.ExitCode)): $smokeOut $smokeErr"
        }
        Write-Host "Stripped-PATH --smoke OK"
    } finally {
        if (Test-Path $tempDataDir) {
            Remove-Item -Path $tempDataDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

$ZipName = "AccioDesk-$Version-win64-portable.zip"
$ZipPath = Join-Path $ResolvedOutDir $ZipName
if (Test-Path $ZipPath) {
    Remove-Item -Path $ZipPath -Force
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $StageDir,
    $ZipPath,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $true
)

$Hash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$SumsPath = Join-Path $ResolvedOutDir "SHA256SUMS.txt"
[System.IO.File]::WriteAllText($SumsPath, "$Hash  $ZipName`n", [System.Text.UTF8Encoding]::new($false))

Write-Host "Packaged successfully:"
Write-Host "  ZIP:    $ZipPath"
Write-Host "  SHA256: $Hash"
