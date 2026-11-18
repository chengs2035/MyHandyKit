param(
    [int]$IfIndex = 0,
    [string]$Target = "192.168.1.1",
    [int]$TcpPort = 443,
    [int]$TimeoutMs = 1500
)

# READ-ONLY helper. It never disables, enables, or reconfigures any adapter.
# Use it to confirm interface_ifindex and probe.target before building the C++ tool.
# Example: powershell -ExecutionPolicy Bypass -File probe-check.ps1 -IfIndex 3 -Target 192.168.1.1

Write-Host "=== Local adapters ==="
Get-NetAdapter | Sort-Object ifIndex | Format-Table -AutoSize Name, ifIndex, Status, MacAddress, LinkSpeed

$nic = Get-NetAdapter -InterfaceIndex $IfIndex -ErrorAction SilentlyContinue
if ($null -eq $nic) {
    Write-Host "ERROR: no adapter with ifIndex=$IfIndex. Pass -IfIndex <correct value>."
    exit 2
}
Write-Host "Selected: ifIndex=$($nic.ifIndex) Name=$($nic.Name) Status=$($nic.Status)"
Write-Host ""

Write-Host "=== ICMP probe ==="
$icmpOk = $false
try {
    $icmpOk = [bool](Test-Connection -ComputerName $Target -Count 2 -Quiet -ErrorAction Stop)
} catch {
    $icmpOk = $false
}
Write-Host "ICMP $Target reachable: $icmpOk"

Write-Host "=== TCP probe ==="
$tcpOk = $false
$client = New-Object System.Net.Sockets.TcpClient
try {
    $async = $client.BeginConnect($Target, $TcpPort, $null, $null)
    if ($async.AsyncWaitHandle.WaitOne($TimeoutMs, $false)) {
        $client.EndConnect($async)
        $tcpOk = $true
    }
} catch {
    $tcpOk = $false
} finally {
    $client.Close()
}
Write-Host "TCP ${Target}:${TcpPort} reachable: $tcpOk"
Write-Host ""

if ($icmpOk) {
    Write-Host "Suggested config: probe.mode = link_and_icmp ; probe.target = $Target"
} elseif ($tcpOk) {
    Write-Host "Suggested config: probe.mode = link_and_tcp ; probe.target = $Target ; tcp_port = $TcpPort"
} else {
    Write-Host "Neither probe succeeded. Check firewall/ICMP policy, or use probe.mode = link only."
}
Write-Host "NOTE: this script is READ-ONLY; it never touches a NIC."
