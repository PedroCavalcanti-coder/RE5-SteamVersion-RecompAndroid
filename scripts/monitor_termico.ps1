# Registra temperatura e clocks do PC durante um benchmark (para saber se a medida de fps é comparável).
# Uso: powershell -ExecutionPolicy Bypass -File scripts\monitor_termico.ps1 -Saida work\bench\termico_X.csv [-Segundos 150]
# Colunas: tempo, GPU (temp, clock SM, utilização, potência, motivos de limitação), CPU (temp da zona térmica, % de desempenho = clock relativo
# ao máximo, % de utilização). Não precisa de administrador. Termina sozinho ou com Ctrl+C; imprime o resumo no fim.
param([Parameter(Mandatory)][string]$Saida, [int]$Segundos = 150, [double]$Intervalo = 1.0, [string]$AteFechar = '')
$ErrorActionPreference = 'SilentlyContinue'
$rows = New-Object System.Collections.Generic.List[object]
$t0 = Get-Date
function Amostra {
    $g = (& nvidia-smi --query-gpu=temperature.gpu,clocks.sm,utilization.gpu,power.draw,clocks_throttle_reasons.hw_thermal_slowdown,clocks_throttle_reasons.sw_thermal_slowdown,clocks_throttle_reasons.sw_power_cap,clocks_throttle_reasons.hw_slowdown --format=csv,noheader,nounits) -split ',\s*'
    $c = Get-CimInstance Win32_PerfFormattedData_Counters_ProcessorInformation -Filter "Name='_Total'"
    $z = Get-CimInstance Win32_PerfFormattedData_Counters_ThermalZoneInformation | Select-Object -First 1
    [pscustomobject]@{
        t = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
        gpu_temp = [double]$g[0]; gpu_mhz = [double]$g[1]; gpu_util = [double]$g[2]; gpu_w = [double]$g[3]
        gpu_hw_therm = $g[4]; gpu_sw_therm = $g[5]; gpu_pwr_cap = $g[6]; gpu_hw_slow = $g[7]
        cpu_zona_c = if ($z) { [math]::Round($z.Temperature - 273.15, 1) } else { $null }
        cpu_perf_pct = $c.PercentProcessorPerformance; cpu_util_pct = $c.PercentProcessorUtility
    }
}
try {
    while (((Get-Date) - $t0).TotalSeconds -lt $Segundos) {
        $rows.Add((Amostra)); Start-Sleep -Milliseconds ([int]($Intervalo * 1000))
        if ($AteFechar) { if (Get-Process $AteFechar) { $visto = $true } elseif ($visto) { break } }
    }
} finally {
    $rows | Export-Csv -Path $Saida -NoTypeInformation -Encoding UTF8
    function M($n) { ($rows | Measure-Object $n -Average -Maximum -Minimum) }
    "--- resumo ($($rows.Count) amostras) -> $Saida"
    foreach ($n in 'gpu_temp','gpu_mhz','gpu_util','gpu_w','cpu_zona_c','cpu_perf_pct','cpu_util_pct') {
        $m = M $n; "{0,-13} média {1,7:N1}  mín {2,7:N1}  máx {3,7:N1}" -f $n, $m.Average, $m.Minimum, $m.Maximum
    }
    foreach ($n in 'gpu_hw_therm','gpu_sw_therm','gpu_pwr_cap','gpu_hw_slow') {
        $a = @($rows | Where-Object { $_.$n -match 'Active' -and $_.$n -notmatch 'Not' }).Count
        "{0,-13} ativo em {1} de {2} amostras ({3:N0}%)" -f $n, $a, $rows.Count, (100.0 * $a / [math]::Max(1, $rows.Count))
    }
}
