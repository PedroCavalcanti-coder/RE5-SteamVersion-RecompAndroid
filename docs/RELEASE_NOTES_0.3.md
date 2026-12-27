# RE5 Port 0.3 (alfa)

Resident Evil 5 Gold Edition rodando nativamente no Android. **Projeto de fãs, sem ligação com a Capcom. Não traz nenhum arquivo
do jogo nem código derivado dele**: você precisa da **sua** cópia.

## ⚠️ Leia antes de instalar

### 1. Só os arquivos do jogo não bastam: você precisa do executável limpo

O app pede **3 coisas** e só libera o **JOGAR** com as três prontas:

| Etapa | O que é |
|---|---|
| **1. Arquivos do jogo** | um `.zip`, `.rar` ou `.7z` com a pasta `nativePC_MT` |
| **2. Executável limpo** | o `re5dx9.clean.exe` da sua cópia da Steam (build de 13/02/2023), **sem a camada de proteção**. É dele que o jogo é compilado para o celular |
| **3. Pasta dos saves** | uma pasta sua; se já houver um save nela, o jogo começa por ele |

**Sem o `re5dx9.clean.exe` não dá para compilar nem jogar.** Confira se você o tem **antes** de baixar e copiar os 8 GB do jogo.
Este projeto não fornece esse arquivo e não ensina a obtê-lo.

### 2. Toda versão nova precisa compilar o jogo de novo

**Atualizou o app? Refaça a etapa 2.** As correções de erros ficam **dentro do código compilado**, não só no APK. Muitos usuários
instalaram o APK novo e continuaram usando o código compilado da versão antiga: por isso os erros já corrigidos **continuavam acontecendo**.

A partir da 0.3 o app confere isso: se o código for de outra versão, ele avisa e o JOGAR fica bloqueado até você compilar de novo.

- **No celular:** *Decompilar aqui no celular…* (pode passar de 1 hora, usa ~4 GB livres; deixe na tomada).
- **No PC:** use o **RE5Builder 0.3**. O RE5Builder antigo gera código antigo, que o app recusa.
- **Seus saves e os arquivos do jogo ficam no lugar.** Instale por cima, sem desinstalar.

## O que mudou

**Desempenho (Vulkan 1.1)**
- Efeitos e reflexos pequenos calculados por compute: no Galaxy A54, a parte mais pesada do benchmark foi de ~21 para ~49 fps (360p, baixo).
- Bem menos cópia de memória por quadro e melhor uso dos núcleos.
- Limite de FPS, sincronia vertical e taxa da tela seguem o menu do próprio jogo; sem limite quer dizer sem limite.
- Minimizado, o jogo para de gastar bateria à toa.

**Erros corrigidos**
- Fechava no fim de capítulo, com granada ou explosão (conquistas).
- Travava ao atirar no inimigo do depósito do **capítulo 2-1**.
- Fechava ao ligar o antisserrilhado no Vulkan 1.1, e ao voltar do segundo plano.
- Travava em alguns Dimensity (10 imagens na tela).
- O save sumia quando o ID do jogador mudava; agora o app usa o ID do próprio save.
- O host não conseguia aceitar o convite no Multiplayer LAN.
- Configurações copiadas do PC mandavam no celular.

**Novidades**
- Menus dentro do jogo: **IA Avançada**, **Multiplayer LAN** e **Ajustes do Port** (câmera da Sheva, mira, laser, filtro de cor).
- Botões na tela no estilo Xbox 360.
- Extração direta de `.zip`, `.rar` e **`.7z`**, sem duplicar o arquivo.
- Ao desinstalar, o Android oferece **manter os dados do app**.
- **RecompLauncher (Android):** saves na nuvem e conquistas ligadas ao launcher. As conquistas aparecem lá depois que a lista do jogo for
  aprovada no site.

## Arquivos

| Arquivo | Para quê | SHA-256 |
|---|---|---|
| `re5_port_0.3.apk` | o app Android; já compila o jogo no próprio celular (108 MB) | `2e63f6c49a5aef93123c62ff7ffed54c43b89c445f7e732410b324b3f2e9215f` |
| `RE5Builder_0.3_windows-x64.zip` | compila o jogo no PC (Windows), mais rápido; opcional (142 MB) | `ea2d2bd5dbd7eb9dfbcf4baeb580ef596a14ac2c9fbbee8067386abcef32f60a` |

## Limitações conhecidas

- O efeito de brilho (gama) do menu ainda não funciona no Vulkan 1.1, e o antisserrilhado não tem efeito nele.
- Driver de GPU customizado: só Adreno. As mudanças para Snapdragon ainda não foram medidas num aparelho.
- A compilação **no próprio celular** ainda foi pouco testada nesta versão. Se falhar, use o RE5Builder no PC.
- Bluetooth no multiplayer: experimental, sem teste.
- APK assinado com a chave de **debug**, a mesma das versões anteriores.

Mais detalhes: [README](../README.md) · licenças: `THIRD_PARTY_NOTICES.txt`.
