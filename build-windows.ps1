# Buduje FLIPMATIK (Standalone + VST3) na Windows i kopiuje gotowe pliki do dist/windows.
#
# Build do wysylki (build/windows-release, preset windows-x64-release) ma wkompilowana licencje
# Producersources: PS_LICENSE_V2=1, PS_LICENSE_SECRET=<z env>, BUILD_TESTING=OFF (bez bypassu licencji).
# Testy (ctest) buduja sie osobno w build/windows-x64 (BUILD_TESTING=ON) i NIGDY nie trafiaja do dist.
#
# Uzycie:
#   $env:PS_LICENSE_SECRET = '...'
#   powershell -ExecutionPolicy Bypass -File .\build-windows.ps1 [-Test] [-Clean]
#     -Test   dodatkowo zbuduj i odpal ctest w osobnym katalogu build/windows-x64
#     -Clean  usun katalogi buildow przed budowaniem
param(
    [switch]$Test,
    [switch]$SkipTests,   # zachowane dla zgodnosci: testy sa teraz domyslnie wylaczone
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

function Invoke-Step([string]$what, [scriptblock]$cmd) {
    Write-Host "==> $what" -ForegroundColor Cyan
    & $cmd
    if ($LASTEXITCODE -ne 0) { throw "Blad: $what (kod $LASTEXITCODE)" }
}

# Sprawdza, czy plik binarny zawiera ASCII-owy ciag (odpowiednik `strings | grep`).
function Test-BinaryContains([string]$path, [string]$needle) {
    $text = [System.Text.Encoding]::GetEncoding(28591).GetString([System.IO.File]::ReadAllBytes($path))
    return $text.Contains($needle)
}

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw 'Nie znaleziono cmake w PATH (wymagany 3.22+).'
}

# Sekret licencji tylko ze zmiennej srodowiskowej - nie trzymamy go w repo.
$secret = $env:PS_LICENSE_SECRET
if ([string]::IsNullOrEmpty($secret)) {
    throw 'Brak PS_LICENSE_SECRET. Ustaw: $env:PS_LICENSE_SECRET = ''...'' i uruchom ponownie.'
}

$releaseDir = Join-Path $root 'build/windows-release'
$testDir    = Join-Path $root 'build/windows-x64'
if ($Clean) {
    Write-Host '==> Czyszcze katalogi build' -ForegroundColor Cyan
    foreach ($d in @($releaseDir, $testDir)) {
        if (Test-Path $d) { Remove-Item $d -Recurse -Force }
    }
}

# ---------------------------------------------------------------- build do wysylki
Write-Host '==> Konfiguracja (preset windows-x64-release: licencja V2, bez hooka testowego)' -ForegroundColor Cyan
$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'   # cmake pisze ostrzezenia na stderr
$cfgLog = & cmake --preset windows-x64-release 2>&1 | ForEach-Object { Write-Host "$_"; "$_" }
$cfgExit = $LASTEXITCODE
$ErrorActionPreference = $prevEap
if ($cfgExit -ne 0) { throw "Blad: konfiguracja (kod $cfgExit)" }

# Obie linie musza byc w outpucie configure - inaczej flagi nie dotarly do kompilatora.
$cfgText = $cfgLog -join "`n"
foreach ($line in @('license: PS_LICENSE_V2=1', 'license: no test hook (BUILD_TESTING=OFF) - shippable')) {
    if (-not $cfgText.Contains($line)) {
        throw "BLAD: brak w configure: '$line' - build niepoprawny"
    }
}

Invoke-Step 'Budowanie (Release)' { cmake --build --preset windows-x64-release }

$artefacts = Join-Path $releaseDir 'FLIPMATIK_artefacts/Release'
$exe  = Join-Path $artefacts 'Standalone/FLIPMATIK.exe'
$vst3 = Join-Path $artefacts 'VST3/FLIPMATIK.vst3'
foreach ($p in @($exe, $vst3)) {
    if (-not (Test-Path $p)) { throw "Brak pliku po buildzie: $p" }
}

# Weryfikacja binarek: domyslny sekret klienta ("test1") nie moze byc w srodku, a nasz sekret musi byc.
# VST3 moze byc pojedynczym plikiem albo bundlem (wtedy sprawdzamy wszystkie pliki .vst3 w srodku).
Write-Host '==> Weryfikacja licencji w binarkach' -ForegroundColor Cyan
$binaries = @($exe)
if ((Get-Item $vst3).PSIsContainer) {
    $binaries += @(Get-ChildItem $vst3 -Recurse -File -Filter '*.vst3' | ForEach-Object { $_.FullName })
} else {
    $binaries += $vst3
}
if ($binaries.Count -lt 2) { throw "Nie znaleziono binarki VST3 w $vst3" }
foreach ($bin in $binaries) {
    if (Test-BinaryContains $bin 'test1') {
        throw "BLAD: w $bin jest domyslny sekret 'test1' - flagi licencji nie weszly"
    }
    if (-not (Test-BinaryContains $bin $secret)) {
        throw "BLAD: w $bin nie ma sekretu z PS_LICENSE_SECRET"
    }
}

$out = Join-Path $root 'dist/windows'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Path "$out/Standalone", "$out/VST3" -Force | Out-Null

Copy-Item $exe "$out/Standalone/"
Copy-Item $vst3 "$out/VST3/" -Recurse
Copy-Item (Join-Path $root 'Assets/Fonts/*.txt') $out -ErrorAction SilentlyContinue

# ---------------------------------------------------------------- testy (opcjonalnie)
if ($Test) {
    Invoke-Step "Konfiguracja testow (preset windows-x64, BUILD_TESTING=ON)" { cmake --preset windows-x64 }
    Invoke-Step 'Budowanie testow' { cmake --build --preset windows-release }
    Invoke-Step 'Testy' { ctest --preset windows-release }
}

Write-Host ''
Write-Host "Gotowe: $out" -ForegroundColor Green
Get-ChildItem $out -Recurse -File | ForEach-Object {
    '  ' + $_.FullName.Substring($out.Length + 1)
}
