# Plano de teste: toque nativo (APK `work/android/app-toque-1.apk`)

Só o usuário usa o A54. Nada aqui foi rodado no aparelho pela IA.

> Atualização: painel lateral (botão voltar), opacidade 1–100%, controles sempre visíveis, analógico fixo/flutuante, VIRAR e
> botões escondíveis: ver `docs/INTEGRACAO_CONTROLES.md` (tabela de testes de aparelho na seção 5).

## Antes

1. `adb install -r` do APK (caminho do Windows). Limpe os caches (`a54-install-check-cache`).
2. Guarde o `re5_env.txt` atual. Para o teste do toque nativo ele deve ter **`RE5_LEAN=1`** (o ponto é não ter Java por cima) e **nenhuma**
   linha `RE5_TOUCH_JAVA=1` ou `RE5_NO_TOUCH=1`. Para comparar com o Java, troque por `RE5_TOUCH_JAVA=1` (e tire o `RE5_LEAN=1`).
3. O layout e as opções vêm do app (editor em Configurações > Controles): o jogo escreve `touch_layout.cfg` na pasta do jogo ao abrir.
   O log mostra `touch_ui: toque nativo ligado` e `layout de toque lido de ... (N entradas)`.

## O que olhar (1,5 min cada, mesmo trecho do benchmark)

| # | Teste | Esperado |
|---|---|---|
| 1 | fps: lean sem toque (35 de pico), lean + toque nativo, Java antigo (29) | nativo ≈ lean; 3 rodadas, pico e média, 1 de aquecimento |
| 2 | Menu principal: tocar nos itens | clique no item tocado; arrastar à direita arrasta (mapa, listas); arrastar à esquerda navega |
| 3 | Botões VOLTAR (menu) e OK (só em "menus por botões") | B / A; VOLTAR não vira clique |
| 4 | Em jogo: andar (esquerda) + câmera (direita) + atirar | os três juntos; atirar enquanto anda não solta o analógico |
| 5 | Correr / Mirar / Faca | um toque liga (anel vermelho), outro desliga; ligar um desliga os outros |
| 6 | Arma sem mirar | mira e atira depois de 150 ms; soltar volta |
| 7 | Recarregar | recarrega e volta sozinho |
| 8 | Inventário (🎒) | abre; toque escolhe; tocar no ícone de novo fecha |
| 9 | Ícones do jogo nos menus | os do controle (A, B, X, Y) |
| 10 | Controle físico: mexer nele; depois tocar na tela | botões somem com o controle; o 1º toque os traz de volta (sem "controle desconectado") |
| 11 | Girar a tela | os botões continuam nos mesmos lugares (frações da tela) |
| 12 | Segundo plano e voltar | sem botão preso; câmera não gira sozinha |
| 13 | Latência | filme a 60 fps um toque no botão de tiro e conte os quadros até o jogo reagir; compare com o Java |
| 14 | Vibração | um "tick" por toque em botão e clique de menu; desligável em Opções |

## Limite conhecido

Os botões são desenhados no back buffer do jogo (360p) e ampliados junto com o quadro; têm borda macia, mas **não ficam tão nítidos
quanto o desenho na resolução da tela** (o upscale acontece depois do Present, dentro do renderizador). Se incomodar, o passo seguinte
é desenhar depois do upscale em cada renderizador (DXVK e vk2).

## Voltar ao estado do usuário

Devolva o `re5_env.txt` e as preferências do app ao que estavam.
