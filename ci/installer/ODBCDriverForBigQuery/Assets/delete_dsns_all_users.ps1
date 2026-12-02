param (
    [switch]$RemoveDSNs,
    [string]$DriverName = "ODBC Driver for BigQuery",
    [string]$DriverDll = "",
    [string]$DriverPath = "",
    [string[]]$SystemDsnRoots = @(
        "Registry::HKEY_LOCAL_MACHINE\SOFTWARE\ODBC\ODBC.INI",
        "Registry::HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\ODBC\ODBC.INI"
    )
)

# An older MSI can invoke this script while it is being upgraded. Only the
# current MSI passes -RemoveDSNs for a standalone uninstall.
if (-not $RemoveDSNs) {
    exit 0
}

function Test-ValidDsnName {
    param (
        [AllowEmptyString()]
        [AllowNull()]
        [string]$DsnName
    )
    if ([string]::IsNullOrWhiteSpace($DsnName)) {
        return $false
    }
    if ($DsnName.Trim() -match '^\.+$') {
        return $false
    }
    if ($DsnName -eq 'ODBC Data Sources') {
        return $false
    }
    # Reject path separators, wildcard/escape characters, and control characters
    # so DSN names always map to a single literal direct child key.
    if ($DsnName -match '[\\/\*\?\[\]`\x00-\x1F\x7F]') {
        return $false
    }
    return $true
}

function Get-RegistryKeyFullName {
    param (
        [string]$LiteralPath
    )
    $key = $null
    try {
        $key = Get-Item -LiteralPath $LiteralPath -ErrorAction SilentlyContinue
        if ($key -is [Microsoft.Win32.RegistryKey]) {
            return $key.Name
        }
    } catch {
        return $null
    } finally {
        if ($null -ne $key) {
            $key.Close()
        }
    }
    return $null
}

function Test-DsnMatchesDll {
    param (
        [string]$DsnRoot,
        [string]$DsnName
    )
    if (-not (Test-ValidDsnName -DsnName $DsnName)) {
        return $false
    }
    if ([string]::IsNullOrEmpty($DriverDll) -and [string]::IsNullOrEmpty($DriverPath)) {
        return $true
    }

    $normalizedRoot = $DsnRoot.TrimEnd('\')
    $expectedRootName = Get-RegistryKeyFullName -LiteralPath $normalizedRoot
    if ([string]::IsNullOrEmpty($expectedRootName)) {
        return $false
    }

    $dsnRegistryPath = "$normalizedRoot\$DsnName"
    if (-not (Test-Path -LiteralPath $dsnRegistryPath)) {
        return $false
    }

    $dsnKey = $null
    try {
        $dsnKey = Get-Item -LiteralPath $dsnRegistryPath -ErrorAction SilentlyContinue
        if (-not ($dsnKey -is [Microsoft.Win32.RegistryKey])) {
            return $false
        }
        if ($dsnKey.Name -ne "$expectedRootName\$DsnName") {
            return $false
        }
        if (-not ($dsnKey.GetValueNames() -contains 'Driver')) {
            return $false
        }
        if ($dsnKey.GetValueKind('Driver') -ne [Microsoft.Win32.RegistryValueKind]::String) {
            return $false
        }
        $driverValue = $dsnKey.GetValue('Driver')
        if (-not ($driverValue -is [string]) -or [string]::IsNullOrEmpty($driverValue)) {
            return $false
        }
        if (-not [string]::IsNullOrEmpty($DriverPath)) {
            $installDir = (Split-Path -Parent $DriverPath).TrimEnd('\')
            if (-not [string]::IsNullOrEmpty($installDir)) {
                $escapedInstallDir = [System.Management.Automation.WildcardPattern]::Escape($installDir)
                if ($driverValue -like "$escapedInstallDir\*") {
                    return $true
                }
            }
            if ($driverValue -eq $DriverPath) {
                return $true
            }
        }
        if (-not [string]::IsNullOrEmpty($DriverDll)) {
            $escapedDriverDll = [System.Management.Automation.WildcardPattern]::Escape($DriverDll)
            if ($driverValue -like "*$escapedDriverDll*") {
                return $true
            }
        }
    } catch {
        return $false
    } finally {
        if ($null -ne $dsnKey) {
            $dsnKey.Close()
        }
    }
    return $false
}

function Remove-DsnEntry {
    param (
        [string]$DsnRoot,
        [string]$SourcesPath,
        [string]$DsnName
    )
    if (-not (Test-ValidDsnName -DsnName $DsnName)) {
        return
    }

    $normalizedRoot = $DsnRoot.TrimEnd('\')
    $expectedRootName = Get-RegistryKeyFullName -LiteralPath $normalizedRoot
    if ([string]::IsNullOrEmpty($expectedRootName)) {
        return
    }

    $dsnKeyPath = "$normalizedRoot\$DsnName"
    if (Test-Path -LiteralPath $dsnKeyPath) {
        $actualKeyName = Get-RegistryKeyFullName -LiteralPath $dsnKeyPath
        if ([string]::IsNullOrEmpty($actualKeyName) -or ($actualKeyName -ne "$expectedRootName\$DsnName")) {
            return
        }
        Remove-Item -LiteralPath $dsnKeyPath -Recurse -Force -ErrorAction SilentlyContinue
    }

    Remove-ItemProperty -LiteralPath $SourcesPath -Name $DsnName -ErrorAction SilentlyContinue
}

function Get-DriverDsnNames {
    param (
        [string]$SourcesPath
    )
    $matchingDsns = @()
    if (-not (Test-Path -LiteralPath $SourcesPath)) {
        return $matchingDsns
    }

    $sourcesKey = $null
    try {
        $sourcesKey = Get-Item -LiteralPath $SourcesPath -ErrorAction SilentlyContinue
        if (-not ($sourcesKey -is [Microsoft.Win32.RegistryKey])) {
            return $matchingDsns
        }

        foreach ($dsnName in $sourcesKey.GetValueNames()) {
            if (-not (Test-ValidDsnName -DsnName $dsnName)) {
                continue
            }
            try {
                if ($sourcesKey.GetValueKind($dsnName) -ne [Microsoft.Win32.RegistryValueKind]::String) {
                    continue
                }
                $driver = $sourcesKey.GetValue($dsnName)
                if (($driver -is [string]) -and ($driver -eq $DriverName)) {
                    $matchingDsns += $dsnName
                }
            } catch {
                continue
            }
        }
    } catch {
    } finally {
        if ($null -ne $sourcesKey) {
            $sourcesKey.Close()
        }
    }

    return $matchingDsns
}

function Load_UserHive {
    param (
        [string]$Sid,
        [string]$UserProfilePath
    )
    $ntuser_dat = Join-Path $UserProfilePath "NTUSER.DAT"
    if (Test-Path -LiteralPath $ntuser_dat) {
        & "$env:SystemRoot\System32\reg.exe" load "HKU\$Sid" "$ntuser_dat" | Out-Null
    }
}

function Unload_UserHive {
    param (
        [string]$Sid
    )
    & "$env:SystemRoot\System32\reg.exe" unload "HKU\$Sid" | Out-Null
}

# User DSNs (HKU)
$hku_path = "Registry::HKEY_USERS"
$sids = @(Get-ChildItem -LiteralPath $hku_path -ErrorAction SilentlyContinue | Where-Object { $_.Name -notmatch "_Classes$" })

# Supplement with user profiles
$user_profiles = @(Get-ChildItem -LiteralPath "C:\Users" -ErrorAction SilentlyContinue | Where-Object {
    Test-Path -LiteralPath (Join-Path $_.FullName "NTUSER.DAT")
})

foreach ($user in $user_profiles) {
    $user_path = $user.FullName
    $user_sid = (Get-CimInstance -Class Win32_UserAccount | Where-Object { $_.Name -eq $user.Name }).SID
    if (($user_sid -is [string]) -and -not [string]::IsNullOrEmpty($user_sid) -and -not ($sids.Name -match [regex]::Escape($user_sid))) {
        if (Load_UserHive -Sid $user_sid -UserProfilePath $user_path) {
            $loaded_hive = Get-Item -LiteralPath "Registry::HKEY_USERS\$user_sid" -ErrorAction SilentlyContinue
            if ($null -ne $loaded_hive) {
                $sids += $loaded_hive
            }
        }
    }
}

foreach ($sid in $sids) {
    $sid_name = $sid.PSChildName
    if ([string]::IsNullOrWhiteSpace($sid_name) -or ($sid_name -match '[\\/]')) {
        continue
    }
    $user_dsn_root = "Registry::HKEY_USERS\$sid_name\Software\ODBC\ODBC.INI"
    $odbc_sources_path = "$user_dsn_root\ODBC Data Sources"

    foreach ($dsn in @(Get-DriverDsnNames -SourcesPath $odbc_sources_path)) {
        if (Test-DsnMatchesDll -DsnRoot $user_dsn_root -DsnName $dsn) {
            Remove-DsnEntry -DsnRoot $user_dsn_root -SourcesPath $odbc_sources_path -DsnName $dsn
        }
    }

    if ($user_profiles.Name -contains $sid_name) {
        Unload_UserHive -Sid $sid_name
    }
}

foreach ($dsn_root in $SystemDsnRoots) {
    $normalized_dsn_root = $dsn_root.TrimEnd('\')
    $sources_path = "$normalized_dsn_root\ODBC Data Sources"

    foreach ($dsn_name in @(Get-DriverDsnNames -SourcesPath $sources_path)) {
        Remove-DsnEntry -DsnRoot $normalized_dsn_root -SourcesPath $sources_path -DsnName $dsn_name
    }
}
