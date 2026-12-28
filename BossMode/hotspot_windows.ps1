param(
  [string]$Action = 'status',
  [string]$Ssid = 'ELLIC-Arena',
  [string]$Pass = 'ellic12345'
)
# Windows Mobile Hotspot (Wi-Fi Direct) control for ELLIC Boss Mode.
# Prints machine-readable KEY=VALUE lines (ASCII keys), UTF-8 output.
$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}
function Out([string]$k, [string]$v) { Write-Output ($k + '=' + [string]$v) }
function Get-HotspotIp {
  try {
    $ad = Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'Up' -and $_.InterfaceDescription -like '*Wi-Fi Direct*' } | Select-Object -First 1
    if ($ad) {
      $ip = Get-NetIPAddress -InterfaceIndex $ad.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -notlike '169.254.*' } | Select-Object -First 1 -ExpandProperty IPAddress
      if ($ip) { return $ip }
    }
  } catch {}
  return ''
}
try {
  Add-Type -AssemblyName System.Runtime.WindowsRuntime
  $asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
  $asTaskAction = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' })[0]
  function Await($op, $type) {
    $m = $asTaskGeneric.MakeGenericMethod($type)
    $t = $m.Invoke($null, @($op))
    $t.Wait(-1) | Out-Null
    $t.Result
  }
  function AwaitAction($op) {
    $t = $asTaskAction.Invoke($null, @($op))
    $t.Wait(-1) | Out-Null
  }
  [void][Windows.Networking.Connectivity.NetworkInformation, Windows.Networking.Connectivity, ContentType=WindowsRuntime]
  [void][Windows.Networking.Connectivity.NetworkConnectivityLevel, Windows.Networking.Connectivity, ContentType=WindowsRuntime]
  [void][Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager, Windows.Networking.NetworkOperators, ContentType=WindowsRuntime]
  [void][Windows.Networking.NetworkOperators.NetworkOperatorTetheringAccessPointConfiguration, Windows.Networking.NetworkOperators, ContentType=WindowsRuntime]
  [void][Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult, Windows.Networking.NetworkOperators, ContentType=WindowsRuntime]

  $profile = [Windows.Networking.Connectivity.NetworkInformation]::GetInternetConnectionProfile()
  if ($null -eq $profile) {
    # Offline LAN: pick any connected profile (LocalAccess), not only Internet.
    try {
      foreach ($p in [Windows.Networking.Connectivity.NetworkInformation]::GetConnectionProfiles()) {
        if ($p.GetNetworkConnectivityLevel() -ne [Windows.Networking.Connectivity.NetworkConnectivityLevel]::None) {
          $profile = $p
          break
        }
      }
    } catch {}
  }
  if ($null -eq $profile) { Out 'ERR' 'NO_ACTIVE_PROFILE'; exit 2 }

  $mgr = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager]::CreateFromConnectionProfile($profile)
  $opType = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult]

  function EmitState {
    Out 'STATE' ([string]$mgr.TetheringOperationalState)
    Out 'CLIENTS' ([string]$mgr.ClientCount)
    try { Out 'MAX' ([string]$mgr.MaxClientCount) } catch {}
    try {
      $c = $mgr.GetCurrentAccessPointConfiguration()
      Out 'SSID' ([string]$c.Ssid)
      Out 'PASS' ([string]$c.Passphrase)
    } catch {}
    Out 'IP' (Get-HotspotIp)
  }

  if ($Action -eq 'status') {
    EmitState
    exit 0
  }
  if ($Action -eq 'stop') {
    if ([string]$mgr.TetheringOperationalState -eq 'On') {
      $r = Await ($mgr.StopTetheringAsync()) $opType
      Out 'STOP' ([string]$r.Status)
      if ($r.AdditionalErrorMessage) { Out 'MSG' ([string]$r.AdditionalErrorMessage) }
      Start-Sleep -Milliseconds 400
    }
    EmitState
    exit 0
  }
  if ($Action -eq 'start') {
    if ([string]::IsNullOrWhiteSpace($Ssid)) { Out 'ERR' 'SSID_EMPTY'; exit 3 }
    if ($Pass.Length -lt 8 -or $Pass.Length -gt 63) { Out 'ERR' 'PASS_LENGTH'; exit 3 }
    if ([string]$mgr.TetheringOperationalState -eq 'On') {
      try { $r0 = Await ($mgr.StopTetheringAsync()) $opType; Start-Sleep -Milliseconds 400 } catch {}
    }
    $cfg = New-Object Windows.Networking.NetworkOperators.NetworkOperatorTetheringAccessPointConfiguration
    $cfg.Ssid = $Ssid
    $cfg.Passphrase = $Pass
    try {
      AwaitAction ($mgr.ConfigureAccessPointAsync($cfg))
    } catch {
      Out 'ERR' ('CONFIG_FAILED: ' + $_.Exception.Message)
      exit 4
    }
    $r = Await ($mgr.StartTetheringAsync()) $opType
    Out 'START' ([string]$r.Status)
    if ($r.AdditionalErrorMessage) { Out 'MSG' ([string]$r.AdditionalErrorMessage) }
    Start-Sleep -Milliseconds 1200
    EmitState
    if ([string]$r.Status -ne 'Success') { exit 4 }
    exit 0
  }
  Out 'ERR' 'BAD_ACTION'
  exit 3
} catch {
  Out 'ERR' ([string]$_.Exception.Message)
  exit 1
}
