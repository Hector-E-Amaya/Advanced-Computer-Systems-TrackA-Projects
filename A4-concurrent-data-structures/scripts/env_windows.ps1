# env_windows.ps1 - Windows facts that CPUID cannot give: OS edition and
# build, machine model, memory modules, power plan, AC/battery state,
# virtualization-based security, GPU.
#
# Called by scripts/capture_env.sh. Read-only: it queries and changes nothing.
# Prints "--- name" headers; a query that fails prints "ERROR: ..." and the
# script exits 1 at the end, so a failure is never silent.

$ErrorActionPreference = 'Stop'
$script:failures = 0

function Show([string]$Title, [scriptblock]$Query) {
    "--- $Title"
    try {
        $out = & $Query
        if ($null -eq $out) { "(none)" }
        else { $out | Format-List | Out-String -Width 200 }
    } catch {
        "ERROR: $($_.Exception.Message)"
        $script:failures++
    }
}

Show 'windows_edition' {
    Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' |
        Select-Object EditionID, DisplayVersion, CurrentBuild, UBR
}
Show 'os' {
    Get-CimInstance Win32_OperatingSystem |
        Select-Object Caption, Version, BuildNumber, OSArchitecture, LastBootUpTime
}
Show 'machine' {
    Get-CimInstance Win32_ComputerSystem |
        Select-Object Manufacturer, Model, TotalPhysicalMemory,
                      NumberOfProcessors, NumberOfLogicalProcessors, HypervisorPresent
}
Show 'cpu' {
    Get-CimInstance Win32_Processor |
        Select-Object Name, Manufacturer, NumberOfCores, NumberOfLogicalProcessors,
                      NumberOfEnabledCore, MaxClockSpeed, L2CacheSize, L3CacheSize,
                      VirtualizationFirmwareEnabled
}
Show 'memory_modules' {
    Get-CimInstance Win32_PhysicalMemory |
        Select-Object BankLabel, DeviceLocator, Capacity, Speed,
                      ConfiguredClockSpeed, Manufacturer, PartNumber, FormFactor
}
Show 'memory_slots' {
    Get-CimInstance Win32_PhysicalMemoryArray |
        Select-Object MemoryDevices, MaxCapacity
}
Show 'virtualization_based_security' {
    # VBS runs Windows on the hypervisor, which makes every TLB miss a
    # two-level (nested) page walk. A1's TLB results depend on this.
    Get-CimInstance -Namespace root\Microsoft\Windows\DeviceGuard -ClassName Win32_DeviceGuard |
        Select-Object VirtualizationBasedSecurityStatus, SecurityServicesConfigured,
                      SecurityServicesRunning
}
Show 'power_source' {
    # BatteryStatus 2 means on AC power. No battery prints (none).
    Get-CimInstance Win32_Battery |
        Select-Object BatteryStatus, EstimatedChargeRemaining
}
Show 'gpu' {
    Get-CimInstance Win32_VideoController |
        Select-Object Name, DriverVersion
}

Show 'vbs_registry' {
    # Configured state (what Windows is set to do at boot), as a cross-check
    # of the running state reported by Win32_DeviceGuard above.
    $dg = 'HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard'
    $hvci = "$dg\Scenarios\HypervisorEnforcedCodeIntegrity"
    [pscustomobject]@{
        EnableVirtualizationBasedSecurity = (Get-ItemProperty $dg -ErrorAction SilentlyContinue).EnableVirtualizationBasedSecurity
        MemoryIntegrity_HVCI_Enabled      = (Get-ItemProperty $hvci -ErrorAction SilentlyContinue).Enabled
    }
}
Show 'memory_now' {
    $os = Get-CimInstance Win32_OperatingSystem
    [pscustomobject]@{
        TotalVisibleMemoryKB = $os.TotalVisibleMemorySize
        FreePhysicalMemoryKB = $os.FreePhysicalMemory
        ProcessCount         = (Get-Process).Count
    }
}

"--- power_plan"
try {
    $plan = powercfg /getactivescheme
    if ($LASTEXITCODE -ne 0) { throw "powercfg exit $LASTEXITCODE" }
    $plan
    # Processor min/max state and boost mode, for the frequency/governor
    # requirement. Only the setting name and its AC/DC values are kept;
    # indexes are hex (0x00000064 = 100 percent).
    foreach ($s in 'PROCTHROTTLEMIN', 'PROCTHROTTLEMAX', 'PERFBOOSTMODE') {
        $q = powercfg /query SCHEME_CURRENT SUB_PROCESSOR $s
        if ($LASTEXITCODE -ne 0) { "${s}: not available (powercfg exit $LASTEXITCODE)"; continue }
        $keep = $q | Where-Object { $_ -match 'Power Setting GUID|Current AC Power Setting Index|Current DC Power Setting Index' } |
            ForEach-Object { $_.Trim() }
        if ($null -eq $keep) { "${s}: hidden in this power plan (powercfg printed no value)" } else { $keep }
    }
} catch {
    "ERROR: $($_.Exception.Message)"
    $script:failures++
}

"--- ps_failures"
$script:failures
if ($script:failures -gt 0) { exit 1 } else { exit 0 }
