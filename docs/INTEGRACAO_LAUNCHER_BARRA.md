# Barra de progresso da extração no launcher (Android)

Sintoma relatado: ao extrair o jogo, a barra do launcher fica cinza (não preenche) e a porcentagem fica
em "0.0" até o fim.

Status: corrigido por leitura do código e coberto por testes; **ainda não validado no aparelho**
(ver "Como testar"). `gradlew assembleDebug` compila.

## Causa raiz

O progresso da extração do `.rar` vinha de ler a saída de texto do `libunrar.so`, e esse parse nunca
podia funcionar. Strings do binário `assets/unrar` (`\nExtracting  %-56s`, `\b\b\b\b%3d%%`,
`\b\b\b\b100%%`), o formato é:

```
Extracting  nativePC_MT/x/arquivo.arc<preenchido até 56 colunas>\b\b\b\b  0%\b\b\b\b  1% ... \b\b\b\b100%\b\b\b\b\b     OK 
```

Tudo isso é **uma linha só**: os percentuais são separados por `\b` (backspace), não por `\n`.
Em `ArchiveExtractor.extractRarNative` isso quebrava de três modos:

1. `BufferedReader.readLine()` só devolve a linha quando o arquivo termina, então nenhum progresso
   chegava durante um arquivo. O RE5 tem `.arc` de centenas de MB, e ficava parado em 0%.
2. O nome extraído da linha (`display`) ainda trazia os `\b`, os `NN%` e o preenchimento. Por isso
   `sizes.get(name)` dava `null` em todo arquivo e `done` nunca somava: a porcentagem
   `done * 1000 / total` ficava em 0 durante toda a extração, mesmo no fim de cada arquivo.
3. `LauncherActivity` recebia `permille = 0` e desenhava a barra determinada com 0 de 1000. Só
   `setProgressTintList` estava definido (a cor do preenchimento) e o trilho era o cinza do tema. O
   resultado visual é uma barra toda cinza. No modo indeterminado também não havia tint.

Mais dois defeitos encontrados no caminho:

- A porcentagem era inteira (`%d%%`), então "0%" no começo e nenhuma sensação de movimento. Agora tem uma casa.
- `L.t(" arquivos")` não achava tradução, porque a chave no JSON é `" arquivos\n"`.

O ZIP não sofria disso (conta os bytes comprimidos lidos), mas só atualizava a cada 8 MB gravados e
não tinha MB, velocidade nem tempo restante.

## Correção

| Arquivo | O que mudou |
|---|---|
| `ExtractProgress.java` (novo, Java puro) | Todo o cálculo: `Frontier` (progresso medido no disco), `Rate` (velocidade e ETA suavizados), `Throttle`, formatação (`12,3%`, `1,2 / 14,5 GB`, `45 MB/s`, `4 min 20 s`). |
| `ArchiveExtractor.java` | RAR: o progresso vem do disco. A thread principal só escoa a saída do unrar (para ele não travar no pipe e guardar as últimas linhas para o erro), e uma thread `re5-extract-progress` lê o disco 3x/s. Callback ganhou `onBytes(done, total)`. Cópia para o cache e ZIP também informam bytes, a cada 300 ms. |
| `ExtractService.java` | `State.snap` (retrato imutável: bytes, %, velocidade, ETA) no lugar de `permille`. Notificação (no máximo 1x/s) com barra, `12,3% · 1,8 / 14,5 GB · 45 MB/s · 4 min 20 s restantes` e o arquivo atual. |
| `LauncherActivity.java` | `showExtraction` desenha barra, %, MB, velocidade, ETA e arquivo; só chama `setText` se o texto mudou. Barra com trilho escuro, preenchimento e modo indeterminado em vermelho, animação suave. Timer de 400 ms só enquanto a tela está visível (`onPause` remove). |
| `assets/i18n/*.json`, `scripts/android_i18n.py` | Chaves novas: `restantes`, `arquivos`, `calculando velocidade…` (en, es, zh, ru, ja). |

### Como o progresso é medido (RAR)

O unrar extrai na ordem da listagem (`unrar lt`, que o app já fazia para retomar). Então:

```
bytes feitos = arquivos que já estavam completos (retomada)
             + arquivos que a extração terminou
             + tamanho atual, em disco, do arquivo em andamento
```

- O arquivo em andamento é o primeiro ainda não completo. Um arquivo posterior já criado prova que
  os anteriores terminaram ou foram pulados (olha só 4 à frente), então uma entrada que o unrar nunca
  cria não trava a barra.
- Sobra de uma tentativa anterior que não deu para apagar não vale como "posterior já criado".
- O arquivo em andamento nunca é contado como pronto antes da hora (parcial limitado a `tamanho - 1`)
  e o percentual só chega a 100% ao terminar (mostra no máximo 99,9% antes).
- Funciona com **um único arquivo enorme**: a barra anda conforme ele cresce, sem depender de nenhum
  formato de texto do unrar.
- O binário não tem `fallocate`/`posix_fallocate`, só `ftruncate`: ele não pré-aloca o arquivo no
  tamanho final, então o tamanho em disco é o que já foi escrito. Se uma versão futura do unrar
  pré-alocar, a barra pularia para o fim de cada arquivo. O teste `test_old_parse_*` e esta nota
  documentam a premissa.

### Velocidade e tempo restante

`Rate` guarda amostras dos últimos 12 s, calcula a média da janela (só com ≥ 1,5 s de dados) e filtra
com EMA (α = 0,35), para o número não pular a cada tique. O ETA é `restante / velocidade suavizada`.
Os bytes nunca recuam e não passam do total. Enquanto não há medida a tela mostra "calculando
velocidade…". Na retomada (arquivos já completos) o progresso já começa onde parou.

### Reabrir o app durante a extração

O serviço roda no mesmo processo e `ExtractService.state` é estático: ao reabrir, `onResume` →
`watchExtraction` religa o timer e a tela já mostra o retrato atual (inclusive velocidade e ETA, que
vivem no serviço). Se a extração terminar com a tela fora de vista, o resultado é reportado uma vez
no próximo `onResume`.

### Custo de UI

- Timer de 400 ms só com o launcher visível; nada roda em `onPause`.
- `setText` só quando o texto muda; `setProgress(…, true)` anima no próprio RenderThread.
- Disco: ≤ 5 `stat` por tique (arquivo atual + 4 de olhada). Notificação: ≤ 1 por segundo.

## Como testar

Automático (entra no `ctest` pelo `python_pipeline`; precisa de JDK, senão o teste Java é pulado):

```powershell
python -m unittest tests.python.test_extract_progress -v
```

O teste Java (`tests/android/ExtractProgressTest.java`) cobre: porcentagem e o teto de 99,9% (14,5 GB),
arquivo único enorme (a barra anda a cada passo), vários arquivos em ordem, retomada, entrada que o
unrar não cria, sobra de arquivo parcial, velocidade/ETA a 50 MB/s com queda de velocidade, bytes que
não recuam, `Throttle`, e os textos (`12,3%`, `1,2 / 14,5 GB`, `45 MB/s`, `4 min 20 s`, `1 h 05 min`).
O teste Python ainda verifica que o código não volta a depender do texto do unrar, que a barra tem
trilho/tint e que as chaves existem nos 5 idiomas.

Compilar:

```powershell
$env:JAVA_HOME = "C:\Program Files\Android\Android Studio\jbr"
$env:ANDROID_HOME = "C:\Program Files\Unity\Hub\Editor\6000.3.27f1\Editor\Data\PlaybackEngines\AndroidPlayer\SDK"
cd android; .\gradlew.bat assembleDebug --offline
```

No aparelho (a fazer; não foi feito nesta sessão): instalar o APK, "Extrair Download/game.rar"
(caminho direto, sem cópia) e conferir:

1. A barra vermelha preenche e a % tem uma casa (ex.: `3,4%`), mudando durante um mesmo arquivo grande.
2. Abaixo, `0,5 / 14,5 GB`, depois `45 MB/s · 4 min 20 s restantes`. O ETA aparece depois de ~2 s.
3. A notificação mostra a mesma linha e a barra.
4. Sair do app e voltar, e girar a tela: a barra continua de onde está, sem voltar a 0.
5. Matar a extração no meio, extrair de novo: começa em % > 0 (já extraído conta).
6. Escolher o `.rar` pelo seletor (cópia para o cache): fase "Copiando…" com MB e velocidade, depois a extração.

Pendências conhecidas: ZIP mostra o progresso em bytes **comprimidos** lidos (não os extraídos), por
isso a velocidade/ETA são da leitura do `.zip`. Não mexi em toque, multiplayer, `GpuDriverManager` nem FSR.
