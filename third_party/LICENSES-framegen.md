# Geração de quadros: de onde veio cada parte

- **lsfg-vk v1.0.0** (https://github.com/PancakeTAS/lsfg-vk, retirado do ar pelo autor em 08/2026): a ordem das etapas, os tamanhos, os
  formatos e as constantes da cadeia em `runtime/src/gfx/vk2/vk2_fg_graph.c` seguem o que essa versão documenta. Licença MIT, abaixo.
  A v2 em diante (GPLv3 e depois CC BY-NC-ND 4.0, que proíbe derivados) **não foi lida nem usada**, e não deve ser.
- **Lossless.dll** (Lossless Scaling, da THS): não está aqui. O port lê o arquivo da cópia que o jogador comprou. A DLL, os shaders dela e
  o SPIR-V convertido nunca entram no git, no APK, em pacote ou em relatório.
- Leitor da DLL, tradutor DXBC -> SPIR-V, correção do HUD, ritmo e ligação com o vk2: deste projeto.

## MIT License (lsfg-vk v1)

Copyright (c) 2025 lsfg-vk

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
