param([string]$Folder)
$ErrorActionPreference = 'Stop'
foreach ($command in 'install', 'install', 'uninstall', 'uninstall') {
    & "$Folder\BlackCamera.exe" $command
    if ($LASTEXITCODE -ne 0) { throw "$command exited $LASTEXITCODE" }
}
if (Test-Path "$env:ProgramFiles\BlackCamera") { throw 'files left behind' }
if (Test-Path 'HKLM:\Software\Classes\CLSID\{3F6B1C52-8A4E-4D7B-9C21-5E0A7D94B6F3}') { throw 'registry key left behind' }
