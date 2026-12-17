# Builds the Windows installer: dist\SparkPlay-Setup-<version>.exe
#
# Needs Python 3.10+, Inno Setup 6, and either the Windows cores already built in build\
# (sparkcore.dll, sparkretro.dll) or MSYS2's MinGW make and gcc on PATH to build them.
# The release workflow (.github\workflows\release.yml) runs this on a GitHub Windows runner.
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
Set-Location $PSScriptRoot

$version = (Select-String -Path frontend\sparkplay\__init__.py -Pattern 'VERSION = "(.+)"').Matches[0].Groups[1].Value

$inno = @((Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source,
          "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
          "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
          "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $inno) {
    throw "Inno Setup 6 builds the installer. Install it with: winget install JRSoftware.InnoSetup"
}

# The pinned downloads and their checksums
$pins = @{}
foreach ($line in Get-Content packaging\downloads.env) {
    if ($line -match '^\s*([A-Z0-9_]+)=(.*)$') { $pins[$Matches[1]] = $Matches[2].Trim() }
}

$downloads = "$PSScriptRoot\build\downloads"
$libs = "$PSScriptRoot\build\windows-libs"
New-Item -ItemType Directory -Force -Path $downloads | Out-Null
if (Test-Path $libs) { Remove-Item -Recurse -Force $libs }
New-Item -ItemType Directory -Force -Path $libs | Out-Null

function Get-Pinned($url, $name, $sha) {
    $file = Join-Path $downloads $name
    if (-not (Test-Path $file) -or (Get-FileHash -Algorithm SHA256 $file).Hash -ne $sha.ToUpper()) {
        Write-Host "Downloading $name"
        Invoke-WebRequest -Uri $url -OutFile $file
        $got = (Get-FileHash -Algorithm SHA256 $file).Hash
        if ($got -ne $sha.ToUpper()) {
            Remove-Item $file
            throw "$name doesn't match its checksum in packaging\downloads.env (got $got)"
        }
    }
    return $file
}

function Expand-Into($zip, $name) {
    $dir = Join-Path $downloads $name
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $dir)
    return $dir
}

$az = $pins.AZAHAR_VERSION
$azUrl = "https://github.com/azahar-emu/azahar/releases/download/$az"

# SDL3, which the game windows draw and play sound with
$sdl = Get-Pinned "https://github.com/libsdl-org/SDL/releases/download/release-$($pins.SDL3_VERSION)/SDL3-$($pins.SDL3_VERSION)-win32-x64.zip" `
                  "SDL3-$($pins.SDL3_VERSION)-win32-x64.zip" $pins.SDL3_WINDOWS_SHA256
$dir = Expand-Into $sdl "sdl3"
Copy-Item (Get-ChildItem -Recurse -Path $dir -Filter SDL3.dll | Select-Object -First 1).FullName $libs

# The 3DS engine (Azahar's libretro build), which runs 3DS games in Spark Play's window
$engine = Get-Pinned "$azUrl/azahar-libretro-windows-x86_64-$az.zip" "azahar-libretro-windows-x86_64-$az.zip" `
                     $pins.AZAHAR_ENGINE_WINDOWS_SHA256
$dir = Expand-Into $engine "azahar-libretro"
Copy-Item (Join-Path $dir "azahar_libretro.dll") $libs

# Azahar's app, which only hosts and joins Play Together rooms. It needs the Visual C++ runtime,
# which the installer brings (Microsoft's own vc_redist.x64.exe) when the PC doesn't have it.
$app = Get-Pinned "$azUrl/azahar-windows-msvc-$az.zip" "azahar-windows-msvc-$az.zip" $pins.AZAHAR_APP_WINDOWS_SHA256
$dir = Expand-Into $app "azahar-app"
$exe = Get-ChildItem -Recurse -Path $dir -Filter azahar.exe | Select-Object -First 1
Copy-Item -Recurse $exe.DirectoryName (Join-Path $libs "azahar")

$redist = Join-Path $downloads "vc_redist.x64.exe"
if (-not (Test-Path $redist)) {
    Write-Host "Downloading vc_redist.x64.exe"
    Invoke-WebRequest -Uri "https://aka.ms/vs/17/release/vc_redist.x64.exe" -OutFile $redist
}
$signature = Get-AuthenticodeSignature $redist
if ($signature.Status -ne "Valid" -or $signature.SignerCertificate.Subject -notmatch "O=Microsoft Corporation") {
    Remove-Item $redist
    throw "vc_redist.x64.exe isn't signed by Microsoft"
}

# Spark Play's own cores
if (-not ((Test-Path build\sparkcore.dll) -and (Test-Path build\sparkretro.dll) -and (Test-Path build\spark3ds.dll) -and (Test-Path build\spark64.dll) -and (Test-Path build\sparkgc.dll))) {
    if (-not (Get-Command make -ErrorAction SilentlyContinue)) {
        throw "Build the cores first: make, from an MSYS2 MinGW x64 shell (or make TARGET=windows CC=x86_64-w64-mingw32-gcc on Linux)"
    }
    make TARGET=windows
    if ($LASTEXITCODE -ne 0) { throw "make failed" }
}
Copy-Item build\sparkcore.dll, build\sparkretro.dll, build\spark3ds.dll, build\spark64.dll, build\sparkgc.dll $libs
# The 3DS core's own system font (SIL Open Font License; its notices go with it)
Copy-Item core\n3ds\font\sparkfont.bcfnt $libs
Copy-Item core\n3ds\font\LICENSE (Join-Path $libs sparkfont-LICENSE)
Copy-Item THIRD-PARTY.md $libs

if (-not (Test-Path .venv)) {
    python -m venv .venv
}
.venv\Scripts\python.exe -m pip install --quiet --disable-pip-version-check pyinstaller

foreach ($folder in "build\SparkPlay", "dist\Spark Play") {
    if (Test-Path $folder) {
        attrib -R $folder /S /D
        Remove-Item -Recurse -Force $folder
    }
}

# A version resource keeps antivirus heuristics from treating the unsigned exe as anonymous
$parts = @(($version -split '\.') + @("0", "0", "0", "0"))[0..3]
$fileVers = $parts -join ", "
Set-Content -Path "$PSScriptRoot\build\version_info.txt" -Encoding utf8 -Value @"
VSVersionInfo(
  ffi=FixedFileInfo(
    filevers=($fileVers),
    prodvers=($fileVers),
    mask=0x3f,
    flags=0x0,
    OS=0x40004,
    fileType=0x1,
    subtype=0x0,
    date=(0, 0)
  ),
  kids=[
    StringFileInfo(
      [
      StringTable(
        u'040904B0',
        [StringStruct(u'CompanyName', u'Wolklaw'),
        StringStruct(u'FileDescription', u'Spark Play'),
        StringStruct(u'FileVersion', u'$version.0'),
        StringStruct(u'InternalName', u'Spark Play'),
        StringStruct(u'LegalCopyright', u'Wolklaw'),
        StringStruct(u'OriginalFilename', u'Spark Play.exe'),
        StringStruct(u'ProductName', u'Spark Play'),
        StringStruct(u'ProductVersion', u'$version.0')])
      ]),
    VarFileInfo([VarStruct(u'Translation', [1033, 1200])])
  ]
)
"@

.venv\Scripts\pyinstaller.exe "$PSScriptRoot\packaging\windows\SparkPlay.spec" `
    --distpath "$PSScriptRoot\dist" `
    --workpath "$PSScriptRoot\build\SparkPlay" `
    --noconfirm `
    --clean `
    --log-level WARN
if ($LASTEXITCODE -ne 0) {
    throw "PyInstaller failed"
}

& $inno /Qp "/DAppVersion=$version" "/DRedist=$redist" "$PSScriptRoot\setup.iss"
if ($LASTEXITCODE -ne 0) {
    throw "Inno Setup failed"
}

Write-Host "Built dist\SparkPlay-Setup-$version.exe"
