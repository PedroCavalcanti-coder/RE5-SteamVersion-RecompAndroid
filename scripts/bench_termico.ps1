# Abre o porte (release do PC) com o monitor térmico ligado. O jogo roda o benchmark; ao fechar o jogo o monitor para e mostra o resumo.
# Uso: powershell -ExecutionPolicy Bypass -File scripts\bench_termico.ps1 -Nome novo [-Exe build\host-rel-o2\re5.exe] [-Var RE5_D9_TLCACHE=0]
param([Parameter(Mandatory)][string]$Nome, [string]$Exe = 'build\host-rel-o2\re5.exe', [string[]]$Var = @(), [int]$Max = 400)
$R = Split-Path -Parent $PSScriptRoot
$csv = "$R\work\bench\termico_$Nome.csv"
Remove-Item Env:RE5_PROFILE, Env:RE5_PROFILE_RIPS, Env:RE5_PROFILE_HRIPS, Env:RE5_FPS_LOG, Env:RE5_LOG_FILE -ErrorAction SilentlyContinue
$env:RE5_GFX = 'vk2'; $env:RE5_DXVK = '2.6.2'
foreach ($v in $Var) { $k, $val = $v -split '=', 2; Set-Item "Env:$k" $val }
$mon = Start-Process powershell -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',"$R\scripts\monitor_termico.ps1",'-Saida',$csv,'-Segundos',$Max,'-AteFechar','re5' -PassThru -WindowStyle Hidden
$p = Start-Process "$R\$Exe" -ArgumentList '--game-dir',"$R\bin_input\game",'--exe',"$R\bin_input\re5dx9.clean.exe" -WorkingDirectory $R -PassThru
"jogo aberto (pid $($p.Id)), monitor gravando em $csv; feche o jogo ao fim do benchmark"
$p.WaitForExit(); $mon.WaitForExit(15000) | Out-Null
if (Test-Path $csv) { 'CSV pronto: ' + $csv }
