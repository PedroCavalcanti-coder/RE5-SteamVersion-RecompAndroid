# Prompt 5 — Original contra porte, na mesma DXVK 2.6.2 (quanto a CPU perde por ser recompilado)

Cole este texto numa sessão nova no repositório `re5-recompiled`. Leia antes `CLAUDE.md`, `docs/STATUS.md` (fim do arquivo) e
`docs/CHECKLIST_VK2_E_JOGO.md`. Português em tudo.

## Objetivo

Medir **quanto desempenho de CPU o porte perde em relação ao jogo original**, com tudo o mais igual: **mesma DXVK 2.6.2**, mesma GPU, mesma
cena, mesma qualidade e resolução. O resultado decide se o gargalo do celular está na camada gráfica (vk2/DXVK) ou no código recompilado e
nos thunks do sistema (`kernel32`, sincronização, `d3d9.c`). Não é para otimizar nada nesta tarefa: só medir e relatar.

## Regras do teste (não negociáveis)

1. **DXVK 2.6.2 nos dois.** Original: `re5dx9.exe` (ou `bin_input/re5dx9.clean.exe`, se o original da Steam não abrir) rodando no Windows com
   o `d3d9.dll` de `build/dxvk/2.6.2/` ao lado do executável, numa **cópia** da pasta do jogo (não altere `bin_input/game`).
   Porte: `build/windows-x64` ou `build/host-tests/re5.exe` com `RE5_GFX=dxvk RE5_DXVK=2.6.2`. Confira nos logs de cada um qual DXVK e qual
   GPU entraram (`DXVK_LOG_LEVEL=info` e o log do runtime) e **recuse a rodada** se a versão for outra.
2. **O usuário controla o jogo.** Você abre, fica medindo, e fecha depois de **3 minutos** cravados por rodada. Não use roteiro de teclas
   (`RE5_INPUT_SCRIPT`) nesta comparação: o usuário joga o mesmo trecho nas duas rodadas, pelo caminho que ele combinar antes. Peça a ele para
   dizer "começou" no início do trecho e conte os 180 s dali.
3. **Condições idênticas.** Mesmo notebook, ventoinhas no máximo, resolução baixa (sem GPU como limite), qualidade baixa, sem vsync e **sem
   limite de fps**: no porte, o teto de 120 do jogo já é removido (`RE5_GAME_FPS_CAP`); no original, o teto de 120 existe, então peça ao
   usuário um ajuste que o remova nas duas rodadas, ou **meça o original com o teto e diga isso**: uma comparação só vale abaixo do teto.
   Anote a resolução, a qualidade e o plano de energia de cada rodada.
4. **Ordem e esfriamento.** Original, 3 min de pausa com o jogo fechado, porte, 3 min de pausa. Repita a dupla **duas vezes** (4 rodadas) e
   use a mediana entre as repetições. Se a segunda repetição diferir mais de 5% da primeira, diga isso e não esconda.
5. **Observador mínimo.** O medidor não pode custar CPU relevante: amostragem a cada 1 s, sem `RE5_FPS_LOG` no porte durante a medição de
   CPU (rode o log de fps numa rodada à parte e diga quanto ele custa).
6. **Não faça nada sem avisar:** não instale nada no sistema, não mude plano de energia, não commite arquivos do jogo, `bin_input/`, `work/`
   nem `build/`. Tudo o que você gerar vai em `work/comparacao_original_porte/` (ignorado pelo git).

## O que medir

Por rodada, uma amostra por segundo, gravada em CSV, para os **processos do jogo** (original: `re5dx9.exe`; porte: `re5.exe`):

**CPU**
- Uso total do processo (% de um núcleo e % do total) e **uso por thread** (`Get-Process` com `Threads`, ou o contador
  `\Thread(*)\% Processor Time`, ou ETW com `wpr`). Identifique a thread principal do jogo, a de render/Present e as outras.
- Frequência de cada núcleo e se houve queda por temperatura (`\Processor Information(*)\% Processor Performance`).
- Contexto: trocas de contexto por segundo e esperas (`\Thread(*)\Context Switches/sec`, `\Thread(*)\Thread State`).
- Tempo no kernel contra usuário (`% Privileged Time`): o porte pode gastar mais no sistema.

**RAM**
- Working set, bytes privados e commit do processo; faltas de página por segundo (`\Process(*)\Page Faults/sec`); memória total do sistema.

**GPU (só a comunicação com a CPU)**
- Uso por motor 3D e cópia do processo (`\GPU Engine(*)\Utilization Percentage` filtrado pelo pid), memória dedicada e compartilhada do
  processo (`\GPU Process Memory(*)`). O que importa é saber se a GPU está **folgada** (esperando a CPU) ou saturada; não analise shader nem
  render.
- Da DXVK: `DXVK_HUD=fps,frametimes,drawcalls,submissions,pipelines,memory,api,compiler` (mesmo HUD nas duas rodadas) e, se existir,
  **PresentMon** para tempos de quadro idênticos nos dois (`PresentMon.exe -process_name ... -output_file`). Use o mesmo programa nos dois
  casos; se não houver PresentMon, diga e use os tempos de Present do próprio jogo.
- Do porte: `RE5_API_PROF=1` numa rodada **separada** (build Debug) só para ver quais métodos do D3D9 mais custam; não misture com a medição
  de CPU.

**Resultado do jogo**
- fps médio, mediana, p10 e p1, tempo de quadro p95/p99, por rodada, do mesmo medidor nos dois.

## Como relatar

1. Tabela por rodada: fps (média, p10), CPU da thread principal (% de um núcleo), CPU total, kernel contra usuário, RAM, GPU 3D, draws por
   quadro, nome e versão da DXVK, GPU, resolução, qualidade.
2. **Razão porte/original** para fps, CPU da thread principal e CPU total. Diga quanto da diferença vem de: (a) a thread principal estar mais
   ocupada, (b) esperas (mutex, `Sleep`, trocas de contexto), (c) tempo no kernel. Se não der para separar, diga que não deu.
3. Uma frase de decisão: o gargalo está **no código recompilado e no sistema** (razão de CPU muito acima de 1 mesmo com a DXVK igual) ou
   **na camada gráfica** (razão perto de 1, e a diferença só aparece com vk2). Marque como "medido" ou "inferido".
4. Limites: x86-64 do PC contra ARM64 do celular; DXVK 2.6.2 contra a 1.9.2b usada hoje no Android; a GPU não era limite no PC.
5. Registre em `docs/STATUS.md` uma entrada curta com os números e o caminho de `work/comparacao_original_porte/`, e ponha o script de
   coleta em `scripts/` (sem dados do jogo) para o teste ser repetível.

## Fora de escopo

Otimizar o porte, mudar o render, mexer no `vk2`, comparar vk2 contra DXVK (isso é outra rodada: depois desta, repita só o porte com
`RE5_GFX=vk2` na mesma cena para separar o custo da camada vk2 do custo do código recompilado).
