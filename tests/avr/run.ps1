<#
.SYNOPSIS
Builds the AVR test programs for an ATmega1284 and runs them in simavr: run.sh, for Windows.

.DESCRIPTION
Needs avr-g++ (with avr-libc) and Python 3 on the PATH, and the htcw_io and htcw_bits
sources that the test program's build fetched, so configure tests/ first.

simavr is used from the PATH, or from WSL if it's installed there
(wsl sudo apt install simavr). Without either, the programs are only built, which still
shows compile errors and programs that have outgrown the flash.

Every program is tried, even after one fails. The exit code is 0 if they all passed,
1 if any failed, and 2 if they were built but couldn't be run.

.PARAMETER BuildDir
The test program's build folder, relative to the repository.

.PARAMETER Only
Only the programs whose names contain this: -Only image

.PARAMETER BuildOnly
Build them, but don't run them.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tests\avr\run.ps1
#>
[CmdletBinding()]
param(
    [string]$BuildDir = 'tests/build',
    [string]$Only = '',
    [switch]$BuildOnly
)
# (not Stop: Windows PowerShell would take anything a program writes to stderr as an error)
$ErrorActionPreference = 'Continue'

$here = $PSScriptRoot
$root = Split-Path -Parent (Split-Path -Parent $here)
$deps = Join-Path $root "$BuildDir/_deps"
$out = Join-Path ([IO.Path]::GetTempPath()) 'gfx3_avr_test'
New-Item -ItemType Directory -Force -Path $out | Out-Null

function Test-Command([string]$Name) { $null -ne (Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue) }
# gcc takes / on Windows too, and in its response files a \ would be an escape
function Get-GccPath([string]$Path) { $Path.Replace('\', '/') }

if (-not (Test-Command 'avr-g++')) { Write-Host 'avr-g++ is not on the PATH.' -ForegroundColor Red; exit 1 }
if (-not (Test-Path (Join-Path $deps 'htcw_io-src'))) {
    Write-Host "htcw_io isn't in $deps. Configure the tests first: cmake -S tests -B $BuildDir" -ForegroundColor Red
    exit 1
}

# how to simulate: here, in WSL, or not at all
$simulator = 'none'
if (-not $BuildOnly) {
    if (Test-Command 'simavr') {
        $simulator = 'native'
    } elseif (Test-Command 'wsl') {
        & wsl sh -c 'command -v simavr' 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) { $simulator = 'wsl' }
    }
    if ($simulator -eq 'none') { Write-Host "simavr isn't on the PATH or in WSL: building only." -ForegroundColor Yellow }
}

# The first program's flash was full, so each group of checks is one of its own. All: it
# links every source of gfx's. Sections: it's built without the code it doesn't use, as
# Arduino builds.
$programs = @(
    @{ Name = 'avr_test';          All = $false; Sections = $false }
    @{ Name = 'avr_test_matrix';   All = $false; Sections = $false }
    @{ Name = 'avr_test_geometry'; All = $false; Sections = $false }
    @{ Name = 'avr_test_stroke';   All = $false; Sections = $false }
    @{ Name = 'avr_test_paint';    All = $false; Sections = $true }
    @{ Name = 'avr_test_icon';     All = $false; Sections = $false }
    @{ Name = 'avr_test_font';     All = $true;  Sections = $true }
    @{ Name = 'avr_test_ttf';      All = $true;  Sections = $true }
    @{ Name = 'avr_test_dither';   All = $true;  Sections = $true }
    @{ Name = 'avr_test_shadow';   All = $true;  Sections = $true }
    @{ Name = 'avr_test_image';    All = $true;  Sections = $true }
)
if ($Only -ne '') { $programs = @($programs | Where-Object { $_.Name.Contains($Only) }) }
if ($programs.Count -eq 0) { Write-Host "No program's name contains '$Only'." -ForegroundColor Red; exit 1 }

$results = @()
foreach ($program in $programs) {
    $name = $program.Name
    Write-Host "== $name"
    $elf = Join-Path $out "$name.elf"
    Remove-Item $elf -ErrorAction SilentlyContinue

    $sources = @(Join-Path $here "$name.cpp")
    $flags = @('-std=gnu++17', '-mmcu=atmega1284', '-Os', '-Wall', '-Wextra', '-DGFX_NO_STL', '-DIO_NO_FS')
    if ($program.Sections) { $flags += '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections' }
    if ($name -eq 'avr_test_paint') { $flags += '-mrelax' }  # (its flash is full without it)
    if ($name -eq 'avr_test') {
        # a big image, linked in from assembly
        $image = Join-Path $out 'img.bin'
        $python = 'python'
        if (-not (Test-Command $python)) { $python = if (Test-Command 'py') { 'py' } else { 'python3' } }
        & $python (Join-Path $here 'make_image.py') $image
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $image)) {
            Write-Host 'make_image.py failed: is Python 3 on the PATH?' -ForegroundColor Red
            $results += [pscustomobject]@{ Program = $name; Result = 'BUILD FAILED' }
            continue
        }
        $flags += '"-DIMG_BIN=\"' + (Get-GccPath $image) + '\""'
        $sources += Join-Path $here 'img.S'
    }
    if ($program.All) {
        $sources += @(Get-ChildItem (Join-Path $root 'src/source') -Filter *.cpp | Sort-Object Name | ForEach-Object { $_.FullName })
        $sources += Join-Path $deps 'htcw_io-src/src/source/io_text_encoding.cpp'
        $sources += Join-Path $deps 'htcw_ml-src/src/source/ml_reader_fa.cpp'
    } else {
        $sources += Join-Path $root 'src/source/gfx_core.cpp'
        $sources += Join-Path $root 'src/source/gfx_draw_cache.cpp'
    }
    $includes = @((Join-Path $root 'src'), (Join-Path $deps 'htcw_io-src/src'), (Join-Path $deps 'htcw_bits-src'), (Join-Path $deps 'htcw_ml-src/src'))

    # Through a response file: PowerShell 5 and 7 quote a program's arguments differently
    $lines = @($flags)
    $lines += $includes | ForEach-Object { '"-I' + (Get-GccPath $_) + '"' }
    $lines += $sources | ForEach-Object { '"' + (Get-GccPath $_) + '"' }
    $lines += '-o', ('"' + (Get-GccPath $elf) + '"')
    $response = Join-Path $out "$name.rsp"
    [IO.File]::WriteAllLines($response, [string[]]$lines, (New-Object Text.UTF8Encoding $false))
    & avr-g++ "@$response"
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $elf)) {
        $results += [pscustomobject]@{ Program = $name; Result = 'BUILD FAILED' }
        continue
    }
    if (Test-Command 'avr-size') { & avr-size $elf }
    if ($simulator -eq 'none') {
        $results += [pscustomobject]@{ Program = $name; Result = 'built, not run' }
        continue
    }

    # the program prints its results on UART0, then sleeps with interrupts off, which ends
    # the simulation
    if ($simulator -eq 'native') {
        $raw = & simavr -m atmega1284 -f 16000000 $elf 2>&1
    } else {
        $inside = (& wsl wslpath -a (Get-GccPath $elf) | Out-String).Trim()
        $raw = & wsl simavr -m atmega1284 -f 16000000 $inside 2>&1
    }
    $escape = [char]27
    $log = @($raw | ForEach-Object { "$_" -replace "$escape\[[0-9;]*m", '' } | Where-Object { $_ -notmatch '^Loaded' })
    $log | ForEach-Object { Write-Host $_ }
    [IO.File]::WriteAllLines((Join-Path $out "$name.log"), [string[]]$log)
    $passed = @($log | Where-Object { $_ -match ' 0 failed' }).Count -gt 0
    $results += [pscustomobject]@{ Program = $name; Result = $(if ($passed) { 'passed' } else { 'FAILED' }) }
}

$results | Format-Table -AutoSize | Out-String | Write-Host
if (@($results | Where-Object { $_.Result -cmatch 'FAILED' }).Count -ne 0) { exit 1 }
if ($simulator -eq 'none' -and -not $BuildOnly) { exit 2 }
exit 0
