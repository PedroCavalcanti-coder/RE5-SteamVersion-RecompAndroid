# hibrido4 — o híbrido mais rápido com todas as novidades

Branch `hibrido4`, worktree `work/hibrido4`. APK: `work/android/hibrido4.apk` (gerado por `work/hib4_build.sh all`).

## Por quê

No A54, o `hibrido3` deu as maiores médias medidas até agora: **45 fps na área 1 e 32 na área 2** (medido pelo
usuário em 04/12/2026). Mas ele não tinha multiplayer, FSR, drivers de GPU nem o toque novo da integração. O
`hibrido4` junta as duas coisas.

## Como foi montado

- Parte do `hibrido3` (`de2eed37`) e faz merge do `hibrido2` (`4330dfad`). A árvore resultante é a do `hibrido2`:
  - `integracao-android` (multiplayer LAN/Bluetooth/servidor, toque com painel, barra da extração, drivers de GPU, FSR 1.0,
    i18n e as melhorias do release, como `-O1` no Android, IMMEDIATE no vk2, `-Bsymbolic-functions` e cache de objetos
    do D3D9);
  - **lado de CPU do híbrido**: `kernel32*.c`, `perf_hint`, `dsound`, `thread.c` e `d3d9.c`, iguais aos do `hibrido3`;
  - launcher e configurações novos: menu, mods com backup, saves, vibração e o seletor com a opção vk2.
- A comparação nativa entre `hibrido3` e `hibrido4` mostra só os recursos novos e quatro ajustes de desempenho da
  integração. Cada ajuste tem uma chave para A/B:

  | Ajuste | Como desligar |
  |---|---|
  | cache por thread do `obj_of` (D3D9) | `RE5_D9_TLCACHE=0` |
  | hash por palavras da chave de pipeline (vk2) | `RE5VK2_FNV_HASH=1` |
  | `-Bsymbolic-functions` no `libre5.so` | `-DRE5_ANDROID_BSYMBOLIC=OFF` (compilação) |
  | linhas de cache separadas do lock do HLE | (sem chave) |

- **Volta do `hibrido3`:** sem limite de FPS por padrão. A integração punha 60 quando o usuário nunca tinha
  escolhido; agora `RE5_FPS_CAP` só é definido pela escolha em Configurações > Gráficos.

## Pendências

- O fps do `hibrido4` ainda não foi medido no A54. A medida de referência é 45/32 do `hibrido3`, no mesmo trecho.
  Se der menos, comece o A/B pelas chaves da tabela.
- Com vk2, o toque continua sendo o da View Java: o toque nativo ainda não desenha no vk2.
