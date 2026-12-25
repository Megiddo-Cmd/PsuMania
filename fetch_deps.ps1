$ErrorActionPreference = "Stop"

$tpDir = Join-Path $PSScriptRoot "third_party"
if (-not (Test-Path $tpDir)) {
    New-Item -ItemType Directory -Path $tpDir | Out-Null
}

$files = @(
    @{
        Name = "minimp3.h"
        Url  = "https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h"
    },
    @{
        Name = "stb_vorbis.c"
        Url  = "https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c"
    }
)

foreach ($f in $files) {
    $dest = Join-Path $tpDir $f.Name
    Write-Host "Downloading $($f.Name)..."
    Invoke-WebRequest -Uri $f.Url -OutFile $dest
    Write-Host "Saved to $dest"
}

Write-Host "Done! Rebuild with PSPSDK (make clean && make) to enable MP3/OGG decoding."
