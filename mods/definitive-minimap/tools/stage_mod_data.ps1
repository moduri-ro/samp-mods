param([string]$ProjectDir)

$ProjectDir = $ProjectDir.Trim('"', "'", '\', '/')
$binDir = Join-Path $ProjectDir "bin\Release\DefinitiveMinimap"

if (!(Test-Path $binDir)) {
    New-Item -ItemType Directory -Path $binDir -Force | Out-Null
}

$assetsDir = Join-Path $ProjectDir "assets\DefinitiveMinimap"
if (Test-Path $assetsDir) {
    Copy-Item -Path "$assetsDir\*" -Destination $binDir -Recurse -Force
}
