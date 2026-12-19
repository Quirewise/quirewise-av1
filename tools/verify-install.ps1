#requires -Version 5.1
<#
.SYNOPSIS
  Build, install and consume quirewise-av1 from clean prefixes (static and
  shared), verify the SHA256SUMS manifest, and reject a tampered package.

.DESCRIPTION
  Writes only below -WorkDir (default: release-work/install-check under the
  repository root; pass -WorkDir to place it elsewhere).  The static and
  shared libraries are installed into separate clean prefixes from separate
  builds; the consumer under tests/consumer uses only the installed public
  header and installed CMake package, never the source tree or another
  Quirewise library.

  Exit code 0 means every step passed; any failure returns non-zero.
#>
param(
    [string]$SourceDir = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path,
    [string]$WorkDir = '',
    [string]$Generator = 'Ninja',
    [string]$CCompiler = 'gcc',
    [string]$BuildType = 'Release'
)

$ErrorActionPreference = 'Stop'
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$OutputEncoding = [System.Text.UTF8Encoding]::new($false)

if ([string]::IsNullOrWhiteSpace($WorkDir)) {
    $WorkDir = Join-Path $SourceDir 'release-work\install-check'
}
$WorkDir = [System.IO.Path]::GetFullPath($WorkDir)
$Python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $Python) { throw 'python was not found in PATH' }

$Summary = New-Object System.Collections.Generic.List[string]
$Failed = 0

function Invoke-Step {
    param([string]$Name, [scriptblock]$Block)
    Write-Host "== $Name"
    $global:LASTEXITCODE = 0
    try {
        & $Block
        $code = $LASTEXITCODE
    } catch {
        Write-Host "   exception: $($_.Exception.Message)"
        $code = 1
    }
    if ($null -eq $code) { $code = 0 }
    $Summary.Add(("{0}`t{1}" -f $Name, $code))
    if ($code -ne 0) { $script:Failed++ }
    Write-Host "   exit=$code"
}

if (Test-Path -LiteralPath $WorkDir) {
    Remove-Item -LiteralPath $WorkDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$staticBuild = Join-Path $WorkDir 'build-static'
Invoke-Step 'configure static build' {
    & cmake -S $SourceDir -B $staticBuild -G $Generator "-DCMAKE_BUILD_TYPE=$BuildType" "-DCMAKE_C_COMPILER=$CCompiler" -DBUILD_TESTING=ON -DQUIREWISE_AV1_BUILD_STATIC=ON -DQUIREWISE_AV1_BUILD_SHARED=OFF
}
Invoke-Step 'build static library and tests' { & cmake --build $staticBuild }
Invoke-Step 'ctest' { & ctest --test-dir $staticBuild --output-on-failure }

$sharedBuild = Join-Path $WorkDir 'build-shared'
Invoke-Step 'configure shared build' {
    & cmake -S $SourceDir -B $sharedBuild -G $Generator "-DCMAKE_BUILD_TYPE=$BuildType" "-DCMAKE_C_COMPILER=$CCompiler" -DBUILD_TESTING=OFF -DQUIREWISE_AV1_BUILD_STATIC=OFF -DQUIREWISE_AV1_BUILD_SHARED=ON
}
Invoke-Step 'build shared library' { & cmake --build $sharedBuild }

foreach ($variant in @(
    @{ Name = 'static'; Build = $staticBuild; Shared = 'OFF'; Prefix = (Join-Path $WorkDir 'prefix-static') },
    @{ Name = 'shared'; Build = $sharedBuild; Shared = 'ON'; Prefix = (Join-Path $WorkDir 'prefix-shared') }
)) {
    $prefix = $variant.Prefix
    $cname = $variant.Name
    $build = $variant.Build
    Invoke-Step "install ($cname)" {
        & cmake --install $build --prefix $prefix
    }
    Invoke-Step "sha256sums generate ($cname)" {
        & $Python (Join-Path $SourceDir 'tools\sha256sums.py') generate $prefix
    }
    Invoke-Step "sha256sums verify ($cname)" {
        & $Python (Join-Path $SourceDir 'tools\sha256sums.py') verify $prefix
    }
    $consumerBuild = Join-Path $WorkDir "consumer-$cname"
    Invoke-Step "configure consumer ($cname)" {
        & cmake -S (Join-Path $SourceDir 'tests\consumer') -B $consumerBuild -G $Generator "-DCMAKE_BUILD_TYPE=$BuildType" "-DCMAKE_C_COMPILER=$CCompiler" "-DCMAKE_PREFIX_PATH=$prefix" ("-DCONSUMER_LINK_SHARED=" + ($(if ($variant.Shared -eq 'ON') { 'ON' } else { 'OFF' })))
    }
    Invoke-Step "build consumer ($cname)" { & cmake --build $consumerBuild }
    Invoke-Step "run consumer ($cname)" {
        $exe = Join-Path $consumerBuild 'qwav1_consumer.exe'
        if (-not (Test-Path -LiteralPath $exe)) { $exe = Join-Path $consumerBuild 'qwav1_consumer' }
        $oldPath = $env:PATH
        try {
            $env:PATH = (Join-Path $prefix 'bin') + [System.IO.Path]::PathSeparator + $oldPath
            & $exe
        } finally {
            $env:PATH = $oldPath
        }
    }
}

# Each prefix must contain only its own library variant.
Invoke-Step 'prefix-static contains no DLL/SO' {
    $found = Get-ChildItem -LiteralPath (Join-Path $WorkDir 'prefix-static') -Recurse -File |
        Where-Object { $_.Extension -in '.dll', '.so', '.dylib' }
    if ($found) { throw ("unexpected shared library: " + ($found.FullName -join ', ')) }
}
Invoke-Step 'prefix-shared contains no static archive' {
    $found = Get-ChildItem -LiteralPath (Join-Path $WorkDir 'prefix-shared') -Recurse -File |
        Where-Object { $_.Name -eq 'libquirewise-av1.a' -or $_.Name -eq 'quirewise-av1.lib' }
    if ($found) { throw ("unexpected static library: " + ($found.FullName -join ', ')) }
}

# Tamper detection: modify an installed file in a copy and verify it fails.
$tamperDir = Join-Path $WorkDir 'tamper'
Copy-Item -LiteralPath (Join-Path $WorkDir 'prefix-static') -Destination $tamperDir -Recurse
$target = Get-ChildItem -LiteralPath (Join-Path $tamperDir 'include') -Recurse -File | Select-Object -First 1
Add-Content -LiteralPath $target.FullName -Value "/* tampered */"
Invoke-Step 'tampered package rejected' {
    & $Python (Join-Path $SourceDir 'tools\sha256sums.py') verify $tamperDir
    if ($LASTEXITCODE -eq 0) { throw 'tampered package was accepted' }
    $global:LASTEXITCODE = 0
}

$summaryPath = Join-Path $WorkDir 'summary.tsv'
Set-Content -LiteralPath $summaryPath -Value $Summary -Encoding UTF8
Write-Host "--- summary ($summaryPath)"
$Summary | ForEach-Object { Write-Host $_ }
if ($Failed -ne 0) {
    Write-Host "FAILED: $Failed step(s)"
    exit 1
}
Write-Host 'ALL INSTALL/CONSUME CHECKS PASSED'
exit 0
