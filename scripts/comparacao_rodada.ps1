# Comparação original x porte na mesma DXVK 2.6.2 (docs/prompts/05_comparacao_original_vs_porte.md).
# RODE COMO ADMINISTRADOR (o PresentMon lê o ETW): powershell -ExecutionPolicy Bypass -File scripts\comparacao_rodada.ps1
# Alvos: original | porte (RE5_GFX=dxvk) | porte_vk2 (RE5_GFX=vk2). Ex.: -Sequencia porte_vk2
# Para cada rodada: abre o jogo, espera você chegar no trecho e apertar Enter, mede 180 s (1 amostra/s) e fecha o jogo.
# Não depende do idioma do Windows: usa CIM (Win32_PerfFormattedData_*) e propriedades do .NET, não nomes de contador.
param(
    [string[]]$Sequencia = @('porte', 'original'),
    [int]$Segundos = 120,
    [int]$PausaSeg = 90
)
$Sequencia = @($Sequencia | ForEach-Object { $_ -split ',' } | Where-Object { $_ })   # aceita -Sequencia original,porte vindo do -File (chega como uma string só)
$ErrorActionPreference = 'Stop'
$R = Split-Path -Parent $PSScriptRoot
$W = Join-Path $R 'work\comparacao_original_porte'
$O = Join-Path $W 'orig_game'
$PM = Join-Path $W 'tools\PresentMon.exe'
$Port = if (Test-Path "$R\build\host-rel-o2\re5.exe") { "$R\build\host-rel-o2\re5.exe" } else { "$R\build\host-tests\re5.exe" }   # prefere o build otimizado (RelWithDebInfo)
$cfgUser = Join-Path $env:USERPROFILE 'Documents\CAPCOM\RESIDENT EVIL 5\config.ini'
$cfgPort = Join-Path $R 'bin_input\game\user\drive_c\Users\Player\Documents\CAPCOM\RESIDENT EVIL 5\config.ini'
$cfgCmp = Join-Path $W 'config_comparacao.ini'
$cfgBak = Join-Path $W 'config_original_do_usuario.ini'

$adm = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $adm) { throw 'Rode este script num PowerShell como administrador (o PresentMon precisa).' }
foreach ($f in @($PM, $cfgCmp, $cfgBak, "$O\d3d9.dll", $Port)) { if (-not (Test-Path $f)) { throw "Falta: $f" } }

function Sample-Round($name, $pid_, $dir, $segundos) {
    # A cada 1 s, só .NET (barato, ~60 ms): CPU por thread (delta de TotalProcessorTime), estado e motivo de espera, e o processo.
    # A cada 5 s, CIM (caro: ~1,8 s): contadores do processo, memória, sistema, frequência por núcleo e GPU.
    # (A consulta CIM de threads custa ~8 s por chamada, por isso as threads vêm do .NET.)
    $proc = Get-Process -Id $pid_
    $prevT = @{}; $prevP = $null
    $nl = [Environment]::ProcessorCount
    $t0 = [Diagnostics.Stopwatch]::StartNew()
    $i = 0
    while ($t0.Elapsed.TotalSeconds -lt $segundos) {
        $ts = (Get-Date).ToString('HH:mm:ss.fff')
        $dt = if ($i -eq 0) { 1.0 } else { 1.0 }
        try {
            $proc.Refresh()
            $up = $proc.UserProcessorTime.TotalSeconds; $kp = $proc.PrivilegedProcessorTime.TotalSeconds
            [pscustomobject]@{ t = $i; hora = $ts; cpu_pct_1nucleo = if ($prevP) { [math]::Round(100 * (($up + $kp) - ($prevP.u + $prevP.k)) / ($t0.Elapsed.TotalSeconds - $prevP.t), 1) } else { 0 }
                user_pct = if ($prevP) { [math]::Round(100 * ($up - $prevP.u) / ($t0.Elapsed.TotalSeconds - $prevP.t), 1) } else { 0 }
                kernel_pct = if ($prevP) { [math]::Round(100 * ($kp - $prevP.k) / ($t0.Elapsed.TotalSeconds - $prevP.t), 1) } else { 0 }
                working_set = $proc.WorkingSet64; private_bytes = $proc.PrivateMemorySize64; paged = $proc.PagedMemorySize64; threads = $proc.Threads.Count; handles = $proc.HandleCount } | Export-Csv "$dir\proc.csv" -Append -NoTypeInformation
            $prevP = @{ u = $up; k = $kp; t = $t0.Elapsed.TotalSeconds }
            $now = $t0.Elapsed.TotalSeconds
            foreach ($th in $proc.Threads) {
                $cpu = $th.TotalProcessorTime.TotalSeconds
                $pct = 0
                if ($prevT.ContainsKey($th.Id)) { $pct = [math]::Round(100 * ($cpu - $prevT[$th.Id].c) / ($now - $prevT[$th.Id].t), 1) }
                $prevT[$th.Id] = @{ c = $cpu; t = $now }
                if ($pct -gt 0 -or $th.ThreadState -ne 'Wait') {
                    [pscustomobject]@{ t = $i; tid = $th.Id; cpu_pct = $pct; estado = $th.ThreadState; espera = if ($th.ThreadState -eq 'Wait') { $th.WaitReason } else { '' }; prioridade = $th.CurrentPriority } | Export-Csv "$dir\threads.csv" -Append -NoTypeInformation
                }
            }
            if ($i % 5 -eq 0) {
                $p = Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter "IDProcess=$pid_"
                if ($p) { [pscustomobject]@{ t = $i; page_faults_s = $p.PageFaultsPersec; io_read_b_s = $p.IOReadBytesPersec; io_write_b_s = $p.IOWriteBytesPersec; kernel_pct_cim = $p.PercentPrivilegedTime } | Export-Csv "$dir\proc_cim.csv" -Append -NoTypeInformation }
                $m = Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory
                $s = Get-CimInstance Win32_PerfFormattedData_PerfOS_System
                [pscustomobject]@{ t = $i; hora = $ts; mem_livre_mb = $m.AvailableMBytes; mem_commit_bytes = $m.CommittedBytes; mem_faltas_s = $m.PageFaultsPersec
                    mem_hardfaults_s = $m.PageReadsPersec; ctx_switches_s = $s.ContextSwitchesPersec; fila_cpu = $s.ProcessorQueueLength } | Export-Csv "$dir\sys.csv" -Append -NoTypeInformation
                Get-CimInstance Win32_PerfFormattedData_Counters_ProcessorInformation | Where-Object { $_.Name -notmatch '_Total' } | ForEach-Object {
                    [pscustomobject]@{ t = $i; nucleo = $_.Name; uso_pct = $_.PercentProcessorTime; utility_pct = $_.PercentProcessorUtility; perf_pct = $_.PercentProcessorPerformance
                        freq_mhz = $_.ProcessorFrequency; kernel_pct = $_.PercentPrivilegedTime; interrupt_pct = $_.PercentInterruptTime; dpc_pct = $_.PercentDPCTime } | Export-Csv "$dir\nucleos.csv" -Append -NoTypeInformation
                }
                Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine | Where-Object { $_.Name -like "pid_${pid_}_*" -and $_.UtilizationPercentage -gt 0 } | ForEach-Object {
                    [pscustomobject]@{ t = $i; motor = $_.Name -replace '^.*_(eng_\d+_engtype_.*)$', '$1'; util_pct = $_.UtilizationPercentage } | Export-Csv "$dir\gpu_motor.csv" -Append -NoTypeInformation
                }
                Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory | Where-Object { $_.Name -like "pid_${pid_}_*" } | ForEach-Object {
                    [pscustomobject]@{ t = $i; dedicada_b = $_.DedicatedUsage; compartilhada_b = $_.SharedUsage; total_b = $_.TotalCommitted } | Export-Csv "$dir\gpu_mem.csv" -Append -NoTypeInformation
                }
            }
        } catch { "t=$i erro: $($_.Exception.Message)" | Add-Content "$dir\erros.txt" }
        $i++
        $falta = $i - $t0.Elapsed.TotalSeconds
        if ($falta -gt 0) { Start-Sleep -Milliseconds ([int]($falta * 1000)) }
    }
    try { $proc.Refresh(); $proc.Threads | ForEach-Object { [pscustomobject]@{ tid = $_.Id; cpu_total_s = [math]::Round($_.TotalProcessorTime.TotalSeconds, 3); user_s = [math]::Round($_.UserProcessorTime.TotalSeconds, 3) } } | Export-Csv "$dir\threads_total.csv" -NoTypeInformation } catch {}
}

function Run-Round($alvo, $idx) {
    $dir = Join-Path $W ("rodadas\{0:D2}_{1}" -f $idx, $alvo)
    New-Item -ItemType Directory -Force $dir | Out-Null
    $exe = if ($alvo -eq 'original') { 're5dx9' } else { 're5' }
    Get-Process re5dx9, re5, Launch -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep 2
    $env:DXVK_LOG_PATH = $dir; $env:DXVK_LOG_LEVEL = 'info'
    $env:DXVK_HUD = 'fps,drawcalls,submissions,pipelines,memory,api,compiler'
    if ($alvo -eq 'original') {
        Remove-Item Env:RE5_GFX, Env:RE5_DXVK, Env:RE5_LOG_FILE -ErrorAction SilentlyContinue
        Start-Process "$O\Launch.exe" -WorkingDirectory $O | Out-Null
    } else {
        $env:RE5_GFX = if ($alvo -eq 'porte_vk2') { 'vk2' } else { 'dxvk' }; $env:RE5_DXVK = '2.6.2'; $env:RE5_LOG_FILE = "$dir\porte.log"
        Start-Process $Port -ArgumentList '--game-dir', "$R\bin_input\game", '--exe', "$R\bin_input\re5dx9.clean.exe" -WorkingDirectory $R | Out-Null
    }
    $p = $null
    for ($k = 0; $k -lt 60 -and -not $p; $k++) { Start-Sleep 1; $p = Get-Process $exe -ErrorAction SilentlyContinue | Select-Object -First 1 }
    if (-not $p) { throw "O $alvo não abriu ($exe)." }
    Write-Host ''
    Write-Host ("=== Rodada {0}: {1} (pid {2}) ===" -f $idx, $alvo, $p.Id) -ForegroundColor Cyan
    Write-Host 'Jogue até o ponto combinado. Quando estiver no trecho, volte a esta janela e aperte ENTER: a medição (padrão 120 s) começa na hora.'
    [void](Read-Host 'ENTER para começar')
    $pmArgs = @('--process_id', $p.Id, '--output_file', "$dir\presentmon.csv", '--timed', $Segundos, '--terminate_after_timed', '--no_console_stats')
    $pmProc = Start-Process $PM -ArgumentList $pmArgs -PassThru -WindowStyle Hidden
    Start-Sleep 2   # o PresentMon leva ~1-2 s para abrir a sessão ETW
    Write-Host "Medindo $Segundos s... (continue jogando; o jogo fecha sozinho no fim)"
    @{ alvo = $alvo; rodada = $idx; pid = $p.Id; inicio = (Get-Date).ToString('o'); segundos = $Segundos; cpu = (Get-CimInstance Win32_Processor).Name; nucleos_logicos = [Environment]::ProcessorCount
       plano_energia = (powercfg /getactivescheme) } | ConvertTo-Json | Set-Content "$dir\meta.json"
    Sample-Round $alvo $p.Id $dir $Segundos
    if (-not $pmProc.HasExited) { [void]$pmProc.WaitForExit(15000) }
    Get-Process re5dx9, re5, Launch -ErrorAction SilentlyContinue | Stop-Process -Force
    Write-Host "Rodada $idx terminada. Dados em $dir" -ForegroundColor Green
}

try {
    Copy-Item $cfgCmp $cfgUser -Force
    Copy-Item $cfgCmp $cfgPort -Force
    $i = 0
    foreach ($alvo in $Sequencia) {
        $i++
        Run-Round $alvo $i
        if ($i -lt $Sequencia.Count) {
            Write-Host "Pausa de $PausaSeg s para esfriar (jogo fechado)..."
            for ($s = $PausaSeg; $s -gt 0; $s -= 10) { Write-Host "  $s s"; Start-Sleep 10 }
        }
    }
    Write-Host 'Todas as rodadas terminaram.' -ForegroundColor Green
} finally {
    Copy-Item $cfgBak $cfgUser -Force   # devolve o config.ini original do usuário
    Get-Process re5dx9, re5, Launch -ErrorAction SilentlyContinue | Stop-Process -Force
    Write-Host 'config.ini do original restaurado.'
}
