# vk2 em Adreno: levantamento, perfil e T-pose (24/12/2026)

Nada aqui foi medido em Adreno. "Guia" = Qualcomm 80-78185-2, mobile_best_practices (li o começo e o fim; o meio só em resumo).
Ficha = spec_sheets do mesmo guia. "Sem fonte" = conclusão minha pelo código.

## 1. O que o vk2 escolhe por causa das Mali

| Escolha | Onde | Em Adreno | Base | O que ficou |
|---|---|---|---|---|
| Religar vertex buffers a cada pipeline (Mali r38) | vk2_draw.c | neutro/ruim (trabalho de driver) | já era só ARM | no perfil, igual |
| Mips e cubos por compute | vk2_mipgen.c | provavelmente ruim | guia: preferir fragmento a compute, não alternar os dois | desligado em Adreno |
| Alvos com mips MUTABLE + STORAGE | vk2_res.c | ruim | guia: evitar MUTABLE antes da Adreno 750, piora ou desliga UBWC | some junto com o compute |
| loadOp LOAD nos mips regravados inteiros | vk2_draw.c | ruim (carrega GMEM à toa) | guia: CLEAR ou DONT_CARE | DONT_CARE em Adreno, só com cobertura provada |
| DXT -> ETC2 | vk2_res.c | necessário sem BC; ruim com BC | ficha: BC1-BC7 nas tabelas A5x/A6x, mas o driver pode não expor | já era por recurso: BC nativo se a GPU informar. Nova chave RE5VK2_BC=0 |
| Anisotropia limitada a 4x | vk2_draw.c | bom | guia (só no resumo): 16x pode custar até 16 vezes | igual |
| Render target sem par sRGB (sem MUTABLE) | vk2_res.c | bom, preserva UBWC | guia, item MUTABLE | igual |
| Texturas comuns MUTABLE com lista UNORM+sRGB | vk2_res.c | necessário (gama); custo só nas não comprimidas | guia | igual |
| Layouts ótimos por sub-recurso | vk2_layout | bom | ficha: UBWC só com "optimal layout" | igual |
| GENERAL quando lê e grava a mesma imagem | vk2_draw.c | necessário | regra do Vulkan | igual |
| Sem dependências explícitas do passe | vk2_ctx.c | bom | guia: menos dependências, mais binning concorrente | igual (RE5VK2_RP_DEPS) |
| Passada só de profundidade sem os draws com texkill | vk2_draw.c | provável neutro; correção da imagem não conferida | sem fonte | igual (RE5VK2_ZPREPASS) |
| Consultas de oclusão dentro dos passes | vk2_dev.c | ruim no modo com tiles, mas necessário (luz do jogo) | guia: 20-40% de custo de CP com tiles, 4-6% no modo direto | igual; candidato a medir |
| Vulkan 1.1 puro (RE5VK_CORE) | vk2_ctx.h | neutro | stride no pipeline | igual |
| UBYTE4/SHORT como inteiro + conversão no VS | vk2_draw.c | necessário | Flip5 (Adreno 740) não aceita *SCALED, STATUS 07/11 | igual |
| Textura de vértice com NEAREST | vk2_draw.c | neutro/bom | sem fonte | igual |
| Swapchain sem pré-rotação | vk2_ctx.c | ruim (compositor gira) | guia: "use prerotation" | não mexi: muda a projeção do Present |
| Bloco de constantes do VS com 4368 bytes | vk2_dxso.h | bom | guia: menos de 7372 bytes por shader | igual |

Não separei Turnip do driver da Qualcomm nas escolhas: não há dado que sustente. O driver é detectado e vai para o log.

## 2. T-pose no Snapdragon 865 (issue 2)

- O relato é de 11/11/2026. O vk2 entrou no repositório em 25/11 (2657eae6). Naquele APK o padrão era a DXVK e o "Vulkan próprio"
  era o re5vk antigo. **O relato não é evidência contra o vk2 atual.** O S20 FE precisa testar a versão nova.
- A textura de vértice (slot 16) é da animação facial. Os ossos do corpo vêm do banco c[] indexado por BLENDINDICES (UBYTE4).
- Matriz de osso zerada colapsa a malha; T-pose pede matriz coerente. Daí as hipóteses, em ordem:
  1. **CPU:** a pose não foi calculada. Os workers do jogo perdiam sinal no ARM (`guest_barrier` em kernel32_sync.c, corrigido
     depois do relato, correção "sinal-perdido-arm"). Explica a T-pose em qualquer renderizador. Não provado.
  2. **Índice de osso lido como 0:** toda a malha segue o osso 0. `vertex_format_dev_locked` + conversão em vk2_dxso.c. O caminho
     inteiro só rodou no Adreno 740 (re5vk). Teste: RE5VK2_VTX_INT=1 e olhar "D3DDECLTYPE 5" no log.
  3. **Indexação dinâmica do UBO no driver 6xx:** `read_const` com índice relativo. Achei relatos soltos em fórum da Qualcomm, mas as
     páginas não abriram: suspeita fraca. Teste: trocar o driver do sistema pela Turnip.
- Para fechar: log da versão atual no 865, vk2 e DXVK. T-pose nos dois = hipótese 1. Só no vk2 = 2 ou 3.

## 3. Defeitos achados

- **Corrigido:** trocar de driver no Snapdragon mantinha o manifesto de shaders, e o pré-aquecimento abortava em pipeline_create
  ("variante do VS não bate") se os drivers diferem em *SCALED. Achado por leitura, não reproduzido.
- **Corrigido, vale para Mali também:** o device guardava 8 imagens da swapchain e o contexto aceita 16 (issue 15). Com 10, o
  swapchain_adopt escrevia fora dos vetores (done[8] caía em acquired[0]). Agora os quatro vetores usam VK2_MAX_SWAP_IMAGES, com
  trava de compilação. Achado por leitura, não reproduzido.

## 4. Como testar num Snapdragon

`sh tools/gpu_passes/rodar_adreno.sh <NDK> <serial>` compara passe x compute x blit (o cabeçalho diz como ler).
No jogo, no mesmo aparelho: RE5VK2_PROFILE=mali contra o padrão.
