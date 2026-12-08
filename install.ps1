# Installs ZH Access into Command & Conquer Generals Zero Hour (or takes it out with -Uninstall).
# Copies generalszh.exe and the NVDA client into the game folder and points the game's
# launcher at generalszh.exe. The original launch.txt is kept as launch.txt.before-zhaccess.
param([switch]$Uninstall, [string]$GameDir = "C:\Program Files (x86)\Steam\steamapps\common\Command & Conquer Generals - Zero Hour")
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath (Join-Path $GameDir 'Game.dat'))) { throw "Game.dat not found in $GameDir" }
if (Get-Process generalszh, generals -ErrorAction SilentlyContinue) { throw 'Close Zero Hour first.' }
$launch = Join-Path $GameDir 'launcher\launch.txt'
$saved = "$launch.before-zhaccess"
$files = 'generalszh.exe', 'nvdaControllerClient.dll', 'nvdaControllerClient-license.txt'
if ($Uninstall) {
    if (Test-Path -LiteralPath $saved) { Copy-Item -LiteralPath $saved $launch -Force; Remove-Item -LiteralPath $saved; 'Put the original launch.txt back.' }
    foreach ($f in $files) { $p = Join-Path $GameDir $f; if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p; "Removed $f" } }
    exit 0
}
foreach ($f in $files) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot "dist\$f") $GameDir -Force; "Copied $f" }
if (Test-Path -LiteralPath $launch) {
    if (-not (Test-Path -LiteralPath $saved)) { Copy-Item -LiteralPath $launch $saved; 'Saved the original launch.txt.' }
    [IO.File]::WriteAllText($launch, (Join-Path $GameDir 'generalszh.exe') + "`r`n")
    'Pointed the game launcher at generalszh.exe.'
} else {
    'No launcher\launch.txt found: start generalszh.exe from the game folder.'
}
$addon = Join-Path $PSScriptRoot 'dist\zhMenuReader-0.1.0.nvda-addon'
if (Test-Path -LiteralPath $addon) { 'Also: open zhMenuReader-0.1.0.nvda-addon in the mod folder to add the NVDA add-on (optional).' }
