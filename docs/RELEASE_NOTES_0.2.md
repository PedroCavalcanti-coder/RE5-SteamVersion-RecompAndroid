# RE5 Port 0.2 (alfa)

Resident Evil 5 Gold Edition rodando nativamente no Android (recompilação estática + Vulkan). **Projeto de fãs, sem ligação
com a Capcom. Não traz nenhum arquivo do jogo nem código derivado dele**: você precisa da **sua** cópia do jogo.

## O que mudou

- Renderizador **Vulkan 1.1 nativo (vk2)**: o mais rápido, com **FSR 1.0**. **Até ~2x o fps da 0.1 em alguns aparelhos** (medições do autor).
- **Multiplayer LAN** (Wi-Fi), **conquistas**, **mods** (liga/desliga, prioridade, backup), saves com pasta externa, controles na tela com editor, 6 idiomas.
- **Nova instalação**: o código do jogo é gerado **no seu PC**, do **seu** executável, e levado ao celular num zip pequeno (~35 MB).

## Arquivos desta versão

| Arquivo | Para quê | SHA-256 |
|---|---|---|
| `re5_port_0.2.apk` | o app Android (15 MB) | `02dabba846d01059454c86d7440b4833e76b114315cc79752fc7c5223a14f11b` |
| `RE5Builder_0.2_windows-x64.zip` | o gerador do código, para Windows (141 MB; já inclui o compilador) | `54029d53b4d5e8cea42b16aa9f487f1ad35e954a675cd5f92e07a9a2b6023bf4` |

## O que você precisa ter

- **Celular:** Android 10+, ARM64, GPU com Vulkan, ~12 GB livres.
- **PC:** Windows 10/11 x64, ~4 GB livres, ~15–25 minutos.
- **Do jogo (seu):** a pasta **`nativePC_MT`** e o **`re5dx9.clean.exe`**, o executável **sem a camada de proteção da Steam**, de uma cópia
  sua (build de 13/02/2023, SHA-256 `4534003f…a4036`). O projeto **não fornece nem ensina** a obtê-lo. Outras versões: aviso, sem garantia.

## Passo a passo

1. Baixe os dois arquivos acima.
2. **PC:** extraia o zip do RE5Builder (a pasta inteira), abra **`RE5Builder.exe`** (se o Windows avisar "editor desconhecido":
   *Mais informações → Executar assim mesmo*). Escolha o `re5dx9.clean.exe`, escolha onde salvar o `RE5-codigo.zip`, clique em **Gerar o código** (~15–25 min).
3. **Celular:** instale o `re5_port_0.2.apk` (permita fonte desconhecida) e abra o app.
4. **Instalar o jogo:** escolha o `.zip`/`.rar` da pasta do jogo (com `nativePC_MT`).
5. **Código do jogo:** copie o `RE5-codigo.zip` para o celular e escolha-o (`Escolher o zip do código…`). Deve aparecer **Pronto**.
6. Toque em **JOGAR**.

## Mods

**Configurações → Mods → Adicionar mod:** um `.zip`/`.rar` com a pasta `nativePC_MT` dentro. Ligue a chave; o app copia para o jogo e guarda o
backup dos originais (desligar devolve). Prioridade pelo **▲/▼** (o de cima vence). Mods que alteram o executável (DLL, .asi) não funcionam.

## Limitações conhecidas

- Driver de GPU customizado só para **Adreno**; Turnip em **Mali** não funciona (o app recusa).
- GPU **Mali** pode ficar presa em 60 fps (teste *Sincronia vertical → Mailbox*); Snapdragon + DXVK: T-pose possível com o driver de fábrica.
- Bluetooth no multiplayer: experimental, **sem teste**. Voltar do segundo plano pode dar problema em alguns aparelhos.
- APK assinado com a chave de **debug**. O RE5Builder não é assinado (aviso do Windows).
- Windows nativo não faz parte deste release.

Mais detalhes: [README](../README.md) · [STATUS](STATUS.md) · licenças de terceiros: `THIRD_PARTY_NOTICES.txt`.
