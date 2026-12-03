$build = [Environment]::OSVersion.Version.Build
$ok = $build -ge 22000
Write-Output "Windows build $build"
foreach ($name in 'FrameServer', 'FrameServerMonitor') {
    $service = Get-Service -Name $name -ErrorAction SilentlyContinue
    if (-not $service) {
        Write-Output "$name missing"
        $ok = $false
        continue
    }
    Write-Output "$name $($service.Status) $($service.StartType)"
    if ($service.StartType -eq 'Disabled') { $ok = $false }
}
if ($ok) { Write-Output 'PASS'; exit 0 }
Write-Output 'FAIL'
exit 1
