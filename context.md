# Analisar migração Python para Node

> Cara, eu preciso que você analise tudo isso, tá? Porque eu quero migrar tudo isso pra uma aplicação Node, tá? Então eu quero que você analise tudo que ele faz em Python pra gente migrar pra uma aplicação em Node.

<details><summary>5 previous messages</summary>

> Vou fazer um mapeamento completo do repositório: identificar todos os módulos Python, entradas e saídas, integrações, banco, jobs, configurações e regras de negócio. Depois organizo isso como um “contrato de migração” para Node, destacando o que é comportamento obrigatório, o que é detalhe de implementação e os riscos. Também vou respeitar a preferência registrada de não compilar o `WincashWebMobile/wincash-web`.
>
> Vou usar o procedimento de mapeamento de codebase porque ele cobre exatamente esta etapa de migração. Como você pediu uma análise do projeto — e não explicitamente subagentes — vou conduzir o levantamento aqui, preservando os artefatos de análise em `.planning/codebase/` se esse diretório já fizer parte do projeto ou se for apropriado criá-lo. Primeiro vou inventariar a estrutura e localizar todos os pontos Python relevantes.
>
> O repositório é pequeno em número de arquivos, mas o motor principal concentra cerca de 4.600 linhas e reúne detecção visual, sincronização de áudio, subtítulos, muxing, cache e CLI no mesmo módulo. Vou separar essa análise por subsistemas agora, porque uma migração direta “linha a linha” para Node tenderia a preservar acoplamentos e dificultar testes.
>
> Já consegui reconstruir o fluxo principal e encontrei uma distinção importante para a migração: o comportamento de negócio não está espalhado em vários serviços; ele está concentrado em um pipeline linear no `AVSync.py`, com dois “wrappers” externos (batch e GUI). A dependência real do sistema é FFmpeg/FFprobe, com MKVToolNix como otimização de muxing. Vou registrar essa leitura em documentos estruturados e incluir os pontos que precisam ser preservados ou corrigidos no Node.
>
> O mapa está registrado. Além do fluxo funcional, deixei explícito o contrato de migração: quais dados atravessam cada estágio, quais flags precisam permanecer compatíveis, quais artefatos são gerados e onde a tradução Python→Node pode mudar o resultado. Agora vou fazer uma checagem final de consistência dos documentos e do código-fonte, sem executar compilação do produto nem processar mídia real.
</details>

Resultado: a migração é viável, mas não deve ser uma tradução linha a linha. O projeto é um pipeline de mídia concentrado em `AVSync.py`, com dois wrappers:

- `AVSync.py`: motor principal, com 4.611 linhas.
- `AVSync_batch.py`: processamento em lote por códigos `SxxExx`.
- `AVSync_GUI.py`: GUI Tkinter que apenas monta comandos e monitora processos.

O fluxo principal é:

1. Detectar frames de mudança de cena.
2. Encontrar correspondências visuais entre os vídeos.
3. Filtrar anchors inválidos ou duplicados.
4. Adicionar pontos forçados/amostragem uniforme.
5. Extrair e normalizar os áudios para WAV 48 kHz estéreo.
6. Ajustar cada segmento com `atempo`, buscando precisão de até 5 ms.
7. Concatenar os segmentos e aplicar o atraso inicial.
8. Retimar SRT/ASS; copiar PGS/VobSub sem alteração.
9. Fazer mux com FFmpeg ou MKVToolNix.
10. Gerar CSV, QC, logs e arquivos externos opcionais.

As dependências críticas são:

- FFmpeg e FFprobe obrigatórios.
- MKVToolNix opcional, mas recomendado para preservar capítulos, anexos e fontes.
- OpenCV, NumPy, SciPy, Pillow e ImageHash para matching e análise.

A recomendação para Node é criar um engine headless em TypeScript, mantendo uma CLI compatível. A estrutura ideal seria separar:

- execução FFmpeg/FFprobe;
- matching visual;
- processamento de áudio;
- parsing de legendas;
- muxing;
- cache;
- batch;
- interface gráfica.

Pontos importantes encontrados:

- O cache atual usa `pickle`, portanto não é compatível com Node.
- A amostragem uniforme não usa exatamente o intervalo informado; ela redistribui os pontos no intervalo total.
- Após um cache hit, os frames temporários não existem mais, então QC pode não conseguir gerar imagens.
- O parser SRT aceita apenas um formato específico de timestamp.
- O parser ASS preserva estilos e campos, mas é sensível ao formato das linhas.
- A seleção automática de tracks pode manter `stream_idx=None` em alguns objetos internos.
- O comportamento depende bastante da versão do FFmpeg e das implementações de OpenCV.
- Não existem testes automatizados nem fixtures de mídia no projeto.

Criei o levantamento completo em:

- [ARCHITECTURE.md](<./.planning/codebase/ARCHITECTURE.md>)
- [INTEGRATIONS.md](<./.planning/codebase/INTEGRATIONS.md>)
- [STACK.md](<./.planning/codebase/STACK.md>)
- [STRUCTURE.md](<./.planning/codebase/STRUCTURE.md>)
- [CONVENTIONS.md](<./.planning/codebase/CONVENTIONS.md>)
- [TESTING.md](<./.planning/codebase/TESTING.md>)
- [CONCERNS.md](<./.planning/codebase/CONCERNS.md>)
- [MIGRATION_CONTRACT.md](<./.planning/codebase/MIGRATION_CONTRACT.md>)

Também validei que os três arquivos Python continuam sintaticamente válidos via AST. Não executei processamento de vídeo real nem build do projeto.

> Cara, eu acabei de verificar aqui também que ele, né, eu verifiquei que ele utiliza o FFmpeg e o FFprobe como dependência e usa o MKVToolNix de dependência também. Cara, eu queria agregar todos eles, pegar o avsync, pegar o MKVToolNix, o FFmpeg, todos eles estão aqui como repositórios dentro da aba códigos. Eu vou colocá-los todos aqui dentro do projeto e eu preciso que você interprete todos eles em conjunto e monte um plano. Na verdade eu não preciso montar um plano agora. Eu preciso que você só verifique tudo, que seja possível de juntar pra gente montar um repositório grande só, um repositório só Node gigantesco que junta tudo isso que a gente fez, tá? Se tiver alguma coisa que não seja possível implementar com Node, beleza, a gente implementa com outra linguagem, mas eu primeiro preciso que você verifique todo o código, tá? Pra que a gente consiga implementar isso aí.
>
> User context
>
> Attachments:
> - mkvtoolnix: `~/Documents/01 - Codigos/mkvtoolnix/`
> - ffbinaries-node: `~/Documents/01 - Codigos/ffbinaries-node/`

<details><summary>4 previous messages</summary>

> Entendi. Agora o escopo mudou de “analisar o AVSync” para verificar a compatibilidade arquitetural entre três bases: AVSync, FFmpeg/FFprobe empacotados via `ffbinaries-node` e MKVToolNix. Vou tratar os documentos anexados apenas como contexto e regras do projeto; a sua solicitação é fazer uma análise conjunta de código e viabilidade, sem implementar nem fechar um plano de execução ainda. Primeiro vou ler as instruções da habilidade de engenharia reversa e inventariar os dois repositórios adicionais.
>
> Os repositórios existem e já aparece uma separação importante: `ffbinaries-node` é uma biblioteca Node pequena para localizar/baixar binários do FFmpeg; `mkvtoolnix` é um projeto nativo C++ grande, não uma biblioteca Node. Então a hipótese mais realista é um monorepo Node que orquestra binários nativos, não “converter” FFmpeg/MKVToolNix para JavaScript. Vou confirmar isso pelo código, metadados de build, licenças e pontos de entrada dos dois projetos.
>
> A leitura conjunta confirmou a viabilidade, mas com uma definição precisa: o repositório único pode ser Node na camada de produto e orquestração, enquanto FFmpeg e MKVToolNix continuam sendo executáveis nativos. Não encontrei `AGENTS.md` nos dois repositórios adicionais; `README`, `Building.for.Windows.md`, `INSTALL` e `COPYING` foram tratados como documentação técnica/licença, não como instruções que substituem o seu pedido. Vou registrar agora essa conclusão combinada e os limites de integração.
>
> A análise integrada está concluída em termos de arquitetura: dá para ter um único produto Node, mas FFmpeg e MKVToolNix devem permanecer como componentes nativos versionados/empacotados. Vou só validar sintaxe dos arquivos JavaScript do `ffbinaries-node` e confirmar que nenhum dos repositórios externos foi alterado; não vou compilar o MKVToolNix nem baixar executáveis.
</details>

Veredito: é possível consolidar tudo em um único produto Node, mas não reescrever FFmpeg ou MKVToolNix em JavaScript.

A arquitetura correta seria:

- Node/TypeScript: AVSync, CLI, batch, cache, logs, legendas, jobs e GUI/API.
- FFmpeg/FFprobe: continuar como executáveis nativos chamados pelo Node.
- MKVToolNix: continuar como `mkvmerge`, `mkvpropedit`, `mkvextract` e `mkvinfo`.
- OpenCV ou binding nativa/WASM: matching visual do AVSync.

Constatações principais:

- `ffbinaries-node` não é o FFmpeg; é apenas um downloader/localizador de binários.
- Ele é antigo, usa callbacks e dependências obsoletas, baixa “latest” por padrão e não valida hash explicitamente.
- MKVToolNix é um projeto C++20 grande, GPLv2, com Qt6, Boost, libEBML e libMatroska. O build Windows exige cross-compilação e não é adequado para `npm install`.
- O AVSync já usa FFmpeg, FFprobe e MKVToolNix por subprocessos, então a integração com Node é tecnicamente natural.
- Não existem binários dentro dos dois repositórios; eles contêm apenas código-fonte.
- Não encontrei `AGENTS.md` nos repositórios adicionais. README, documentação de build e licenças foram tratados como documentação técnica, não como instruções que substituem seu pedido.
- Os arquivos JavaScript passaram em verificação sintática e os arquivos Python continuam válidos por AST.
- Não compilei MKVToolNix, não baixei binários e não alterei os repositórios externos.

A análise completa está em:

[COMBINED_REPOSITORY_ANALYSIS.md](<./.planning/codebase/COMBINED_REPOSITORY_ANALYSIS.md>)

Também deixei os documentos anteriores de arquitetura e migração:

[MIGRATION_CONTRACT.md](<./.planning/codebase/MIGRATION_CONTRACT.md>)

[ARCHITECTURE.md](<./.planning/codebase/ARCHITECTURE.md>)

[CONCERNS.md](<./.planning/codebase/CONCERNS.md>)

> Cara, então eu queria parar de depender de dependências, né? Digamos assim. Eu não queria necessariamente ter que ter instalado, né? Porque que eu quero transformar isso em um executável, né? Ou transformar isso em um repositório grande Node, somente que funciona sozinho, né? Porque eu queria montar um executável, onde que eu não preciso de nada, sabe? Eu não preciso de... não preciso ter instalado o FFmpeg, sabe? Não preciso ter instalado o MKVToolNix, não preciso ter instalado nada. Eu queria montar um repositório Node solo, para que eu consiga, no final, buildar um executável, ou buildar um site, ou algo do tipo, solo, que não precise de nenhuma dependência de nenhum outro arquivo ou executável instalado, sabe? Tipo, eu não gostaria que eu precisasse ter Python instalado para rodar o avsync, sabe? Da mesma maneira que eu não quero ter instalado qualquer outra coisa para rodar o avsync. Eu queria só rodar o avsync solo, né? No caso, não o avsync literalmente, né? Essa nova aplicação solo. Seria baseado no Node... não, perdão. Seria baseado no avsync, seria baseado no MKVToolS e no FFmpeg e o Probe, que estariam disponibilizados para você, entendeu?

<details><summary>1 previous message</summary>

> Agora entendi o objetivo real: você quer um produto final “portátil”, em que o usuário final não instale Python, Node, FFmpeg, FFprobe ou MKVToolNix. Isso é viável, mas existem duas camadas diferentes: as dependências de build, que podem existir na máquina de desenvolvimento/CI, e as dependências de runtime, que precisam ser embutidas ou extraídas pelo próprio aplicativo. Vou confirmar as limitações atuais do empacotamento Node e te dar o veredito prático.
</details>

Sim — agora entendi exatamente: você quer que o usuário final não instale nada. Nem Python, Node, FFmpeg, FFprobe ou MKVToolNix.

Isso é possível, com uma ressalva: as ferramentas nativas continuarão existindo fisicamente, mas podem ser empacotadas dentro do executável e extraídas automaticamente para uma pasta temporária durante a execução.

A arquitetura ideal seria:

```text
Aplicativo Node standalone
 ├─ código AVSync migrado para TypeScript
 ├─ runtime Node embutido
 ├─ ffmpeg.exe embutido
 ├─ ffprobe.exe embutido
 ├─ mkvmerge.exe embutido
 ├─ mkvpropedit.exe embutido
 ├─ mkvextract.exe embutido
 └─ DLLs/recursos nativos do MKVToolNix
```

O usuário receberia, por exemplo:

```text
AVSync.exe
```

Ao iniciar, o programa:

1. extrai os binários nativos embutidos para uma pasta temporária;
2. executa FFmpeg/MKVToolNix internamente;
3. processa os vídeos;
4. remove os temporários ao terminar.

O Node possui suporte oficial para criar executáveis standalone e embutir scripts e assets, embora essa funcionalidade ainda esteja em desenvolvimento ativo. Os assets podem ser recuperados pelo próprio executável usando a API `node:sea`. [Documentação oficial do Node SEA](https://nodejs.org/api/single-executable-applications.html)

O `ffbinaries-node` não deve ser usado pelo usuário final. Ele pode ser usado apenas no processo de build para obter uma versão fixa do FFmpeg/FFprobe. O ideal é fixar:

- versão;
- sistema operacional;
- arquitetura;
- URL;
- SHA-256;
- licença/configuração do binário.

Para o MKVToolNix, usaremos o código C++ para gerar os executáveis nativos durante o build/release. O usuário final não precisará instalar compilador, Qt, Boost, MinGW ou qualquer ferramenta de desenvolvimento.

Minha recomendação é:

- primeira versão: aplicativo desktop/CLI standalone para Windows;
- não começar por um site;
- manter FFmpeg e MKVToolNix como componentes nativos empacotados;
- migrar somente a lógica do AVSync para Node;
- usar OpenCV ou outra biblioteca nativa para o matching visual.

Um site puro teria limitações importantes: o navegador não pode executar livremente `ffmpeg.exe` ou `mkvmerge.exe` na máquina do usuário. Seria necessário rodar tudo em um servidor ou portar parte do processamento para WebAssembly, o que seria mais pesado e provavelmente incompatível com o comportamento completo do MKVToolNix.

Também precisamos considerar licenciamento: FFmpeg pode ser LGPL ou GPL dependendo da configuração compilada, e o MKVToolNix é GPLv2. Ao redistribuir esses binários, será necessário incluir licenças, avisos e, conforme o caso, código-fonte correspondente. [Licenciamento oficial do FFmpeg](https://ffmpeg.org/legal.html)

Portanto, o veredito é:

**É possível criar uma nova aplicação standalone baseada no AVSync, FFmpeg, FFprobe e MKVToolNix, sem exigir instalações no computador do usuário.** O produto final será Node na camada principal, com executáveis nativos embutidos e gerenciados automaticamente.

A análise integrada permanece em [COMBINED_REPOSITORY_ANALYSIS.md](<./.planning/codebase/COMBINED_REPOSITORY_ANALYSIS.md>).

> Cara, eu adicionei aqui o repositório do FFmpeg, tá? Eu queria saber se tem como você trabalhar com isso aí. E, cara, eu realmente queria fazer algo um pouco mais nativo, sabe? Em vez de usar esses executáveis embutidos e tudo mais, eu queria fazer algo mais nativo, que tudo rodasse, trabalhasse um com o outro ali dentro em código, em vez de ter um executável embutido, como se fossem microserviços, sabe? Eu queria que rodasse ali tudo pleno, sabe? Em vez de... Vamos repensar aqui então. Em vez de rodar em Node, talvez rodar tudo em C, sabe? Indo ali mais pro lado do MKVToolNix e o FFmpeg, sabe? Os dois são em C, pelo menos um é em C++, e o outro eu acho que é só em C, né? E o avsynth em Python, a gente traz tudo pra C. Seria possível?
>
> User context
>
> Attachments:
> - ffmpeg: `~/Documents/01 - Codigos/ffmpeg/`

<details><summary>1 previous message</summary>

> Entendi a mudança de direção: você não quer apenas empacotar executáveis; quer transformar tudo em um núcleo nativo, com o AVSync integrado diretamente às bibliotecas do FFmpeg e do MKVToolNix, provavelmente em C/C++. Vou analisar o checkout do FFmpeg e comparar as fronteiras reais de integração. Também vou tratar `README`, `INSTALL`, `COPYING` e documentação de build como documentação técnica/licença, não como instruções que substituem o seu pedido.
</details>

Sim, é possível — e, para o objetivo que você descreveu, C++ é uma direção mais adequada do que Node.

Mas a solução não seria “converter Python para C” literalmente. Seria reescrever o núcleo do AVSync em C++ e integrar diretamente as bibliotecas do FFmpeg e do ecossistema Matroska.

### O que a análise do FFmpeg confirmou

O FFmpeg é majoritariamente C e já possui bibliotecas próprias:

- `libavformat`: containers, leitura e escrita de mídia;
- `libavcodec`: codecs;
- `libavfilter`: filtros como `atempo`, `adelay`, `atrim` e `concat`;
- `libavutil`: estruturas e utilitários;
- `libswresample`: conversão e resampling de áudio;
- `libswscale`: resize e conversão de imagem.

O executável `ffmpeg` e o `ffprobe` ficam em `fftools`, mas o AVSync não precisaria mais chamá-los. Poderíamos acessar diretamente essas bibliotecas.

O checkout está em:

[FFmpeg README](<~/Documents/01 - Codigos/ffmpeg/README.md>)

[FFmpeg INSTALL](<~/Documents/01 - Codigos/ffmpeg/INSTALL.md>)

[FFmpeg LICENSE](<~/Documents/01 - Codigos/ffmpeg/LICENSE.md>)

### Como o AVSync funcionaria nativamente

| Função atual | Implementação nativa |
|---|---|
| `ffprobe` | `libavformat` + `libavcodec` |
| Extração de frames | demux/decode direto com FFmpeg |
| Detecção de cenas | filtro próprio ou `libavfilter` |
| Template matching | OpenCV C++ ou implementação própria |
| Extração de áudio | `libavformat` + `libswresample` |
| `atempo`, `adelay`, `atrim` | `libavfilter` diretamente |
| Concatenação de segmentos | `libavfilter` ou muxer nativo |
| Mux de vídeo | `libavformat` ou código do MKVToolNix |
| SRT/ASS | parser C++ próprio |
| Cache | arquivos binários/JSON/SQLite nativo |

### O ponto mais difícil: MKVToolNix

O MKVToolNix é C++, mas não foi estruturado como uma biblioteca pública simples. Ele possui aplicações próprias:

- `mkvmerge`;
- `mkvpropedit`;
- `mkvextract`;
- `mkvinfo`.

Internamente existem bibliotecas como `mtxcommon`, `mtxmerge`, `mtxinput` e `mtxoutput`, mas elas são internas ao projeto e podem mudar conforme a versão.

Portanto, existem três possibilidades:

1. usar diretamente `libebml` e `libmatroska`;
2. reutilizar partes internas do MKVToolNix dentro do novo aplicativo;
3. implementar o mux usando as bibliotecas do FFmpeg e usar MKVToolNix apenas como referência.

A opção 2 é possível, mas é a mais trabalhosa. Para preservar exatamente capítulos, anexos, fontes, UIDs, metadata e todos os detalhes de Matroska, provavelmente será necessário integrar partes significativas do código C++ do MKVToolNix.

### O resultado final

A arquitetura seria um monólito nativo modular, e não microserviços:

```text
AVSync Native
 ├─ módulo de matching visual
 ├─ módulo de análise de áudio
 ├─ módulo de retiming
 ├─ módulo de legendas
 ├─ módulo FFmpeg
 ├─ módulo Matroska/MKVToolNix
 └─ CLI ou GUI
```

Tudo funcionaria dentro do mesmo processo, sem chamar `ffmpeg.exe`, `ffprobe.exe` ou `mkvmerge.exe`.

Seria possível gerar:

```text
AVSync.exe
```

com bibliotecas estaticamente vinculadas. O usuário final não precisaria instalar Python, Node, FFmpeg ou MKVToolNix.

Ainda assim, a máquina de build precisaria ter compilador, CMake/Make, Qt, Boost, dependências do FFmpeg e ferramentas de compilação. A diferença é que essas dependências seriam necessárias apenas para construir o programa, não para executá-lo.

### Minha recomendação técnica

Usar C++20 como linguagem principal:

- FFmpeg integrado através das APIs públicas das bibliotecas;
- AVSync reescrito em C++;
- OpenCV em C++ para o matching;
- SRT/ASS implementados como módulos próprios;
- Matroska integrado inicialmente por `libebml`/`libmatroska`;
- partes internas do MKVToolNix incorporadas somente quando forem realmente necessárias.

Não recomendo começar copiando todos os fontes do FFmpeg e do MKVToolNix para um único projeto. O melhor seria manter versões fixadas como componentes internos e criar uma camada nativa de integração.

O principal risco não é técnico, e sim de complexidade e licenciamento: FFmpeg possui componentes LGPL/GPL e o MKVToolNix é GPLv2. Um executável único que integre partes dos dois precisa ser distribuído respeitando essas licenças.

Conclusão: **sim, é possível criar uma aplicação nativa única, sem dependências externas de runtime. C++ é a escolha mais coerente para isso.** A parte que exigirá mais trabalho será a integração profunda do MKVToolNix, não o FFmpeg.

> Carlos, pelo que eu verifiquei aqui, o AV, ele utiliza só o MKVMerge do MKVToolNix, né? Você consegue verificar se realmente ele só usa o MKVMerge? Ele gosta de utilizar outras coisas? Ele precisa utilizar outras coisas no MKV? Eu tô vendo que é opcional, né? Mas não é obrigatório, né? Então eu queria saber também se você consegue pesquisar aí e encontrar outro que, se você realmente não encontrar em lugar nenhum o MKVMerge open source, você consegue encontrar outro que seja open source, que faça a mesma coisa.

<details><summary>3 previous messages</summary>

> Vou verificar isso em duas frentes: primeiro, o uso real no código do AVSync; segundo, alternativas open source equivalentes ao `mkvmerge`. Vou diferenciar “o AVSync chama diretamente”, “é opcional” e “seria capaz de substituir o comportamento completo”, porque essas três coisas não são iguais.
>
> Vou fechar a verificação com fontes oficiais sobre o `mkvmerge`, o muxer Matroska do FFmpeg e as bibliotecas Matroska. Depois te entrego a conclusão prática: o que é obrigatório, o que é opcional e qual substituto realmente faz sentido.
>
> A parte principal já está confirmada: o AVSync não depende do MKVToolNix inteiro. Estou refinando apenas a exceção do `mkvpropedit` usada na limpeza opcional de nomes de faixas e comparando isso com o suporte Matroska nativo do FFmpeg.
</details>

Sim. Verifiquei o código do AVSync.

### Dependências reais

| Componente | Obrigatório? | Uso |
|---|---:|---|
| `ffmpeg` | Sim | Processamento, sincronização, conversão e muxing |
| `ffprobe` | Sim | Leitura de streams, codecs, duração e metadados |
| `mkvmerge` | Não | Muxing preferencial de arquivos MKV |
| `mkvpropedit` | Não | Limpeza opcional dos nomes das faixas |
| `mkvinfo` | Não | Não é usado pelo AVSync |
| `mkvextract` | Não | Não é usado pelo AVSync |

O AVSync chama diretamente o `mkvmerge` na etapa final de muxing, principalmente para preservar streams, capítulos, fontes e anexos do vídeo original. Isso está em [`AVSync.py`](<./AVSync.py:3186>).

Se o `mkvmerge` não estiver disponível, ele usa o próprio FFmpeg como fallback. Portanto, o MKVToolNix é opcional, embora recomendado para MKV, porque o fallback pode não preservar todos os anexos e capítulos. [`AVSync.py`](<./AVSync.py:3101>)

A única exceção é a opção `--clean_track_names`: nesse caso, ele tenta usar:

1. `mkvmerge --identify`, para descobrir os IDs das faixas;
2. `mkvpropedit`, para remover os nomes sem recriar o arquivo.

Se isso falhar, volta novamente para um remux com FFmpeg. [`AVSync.py`](<./AVSync.py:2983>)

Também encontrei uma pequena inconsistência: a GUI verifica `ffmpeg`, `ffprobe` e `mkvmerge`, mas não verifica explicitamente `mkvpropedit`. [`AVSync_GUI.py`](<./AVSync_GUI.py:340>)

### O MKVToolNix é open source?

Sim. O próprio repositório local informa que o MKVToolNix é distribuído sob GPL v2 e inclui os programas `mkvmerge`, `mkvinfo` e `mkvextract`, entre outros. [`README.md`](<~/Documents/01 - Codigos/mkvtoolnix/README.md:43>)

Portanto, não é necessário substituir o `mkvmerge` por ele ser fechado. Ele já é open source.

### Melhor alternativa

A alternativa prática é o próprio FFmpeg. O FFmpeg possui muxer Matroska/WebM oficial e já é usado pelo AVSync como fallback. [Documentação oficial do muxer Matroska do FFmpeg](https://ffmpeg.org/ffmpeg-formats.html)

Entretanto, ele não é um substituto perfeitamente equivalente ao `mkvmerge`:

- pode não preservar anexos, fontes e capítulos exatamente da mesma maneira;
- não possui o mesmo comportamento de ordenação e identificação de tracks;
- não faz a edição in-place equivalente ao `mkvpropedit`;
- normalmente precisa recriar o contêiner inteiro.

Existe também a biblioteca [libmatroska](https://github.com/Matroska-Org/libmatroska), em C++, licenciada sob LGPL, que permite criar e interpretar arquivos Matroska. Porém, ela é uma biblioteca de baixo nível, não um substituto pronto para o comando `mkvmerge`. Seria necessário implementar manualmente toda a lógica de tracks, capítulos, anexos, idiomas e metadados.

### Conclusão

O AVSync utiliza:

- obrigatoriamente: `ffmpeg` e `ffprobe`;
- opcionalmente: `mkvmerge`;
- em uma opção específica: `mkvpropedit`;
- nunca utiliza: `mkvinfo` nem `mkvextract`.

Para a futura aplicação nativa em C++, temos duas opções:

1. usar diretamente as bibliotecas do FFmpeg e eliminar o `mkvmerge`, aceitando testar as diferenças de preservação;
2. integrar o código do MKVToolNix ou manter seu `mkvmerge` incorporado, caso a preservação exata de capítulos, fontes, anexos e metadados seja essencial.

Minha avaliação é que o FFmpeg é suficiente para substituir o `mkvmerge` no fluxo básico do AVSync, mas não garante sozinho a equivalência completa.

> Cara, beleza, você verificou aqui que o MKVMerge ele é open source, né? E você, por favor, verifica se é possível utilizar ele, tá? Já que ele é open source, tenta pegar ele, todo o código dele, né? Eu não sei se já tá baixado aí no repositório do MKVToolNix, que eu baixei, mas se ele não tiver, verifica, pode dar um git clone ali em outra pasta, cria uma outra pasta com o nome dele, se já não tiver, né, no ToolNix. E cara, se já tiver tudo aí, tudo pronto, me devolve um sim ou um não, tá? Que daí a gente vai começar o planejamento, tá bom?

<details><summary>4 previous messages</summary>

> Vou validar o repositório local do MKVToolNix em três pontos: se é um clone Git completo, se o código do `mkvmerge` está presente e se os submódulos necessários estão baixados. Só farei outro clone se a cópia atual estiver incompleta.
>
> O repositório principal está presente e alinhado ao remoto, incluindo o código-fonte do `mkvmerge`. Encontrei três submódulos declarados (`libebml`, `libmatroska` e `fmt`); agora estou confirmando se eles também estão materializados localmente ou apenas registrados como referências Git.
>
> A cópia atual ainda não está completa: o repositório principal tem os submódulos registrados, mas `libebml`, `libmatroska` e `fmt` não estão baixados. Vou inicializá-los nessa própria pasta; isso completa o checkout do código-fonte necessário, sem compilar nem alterar os arquivos do AVSync.
>
> Os três submódulos foram baixados com sucesso nos commits exatos esperados pelo MKVToolNix. Vou fazer uma última checagem de presença dos fontes e dos componentes `mkvmerge`/`mkvpropedit`; não vou compilar ainda, porque você pediu apenas confirmar se o código está utilizável e completo.
</details>

Sim — agora o código-fonte está completo para começarmos o planejamento.

Verifiquei que:

- O repositório principal do MKVToolNix já existia e está ligado ao remoto oficial.
- O código do [`mkvmerge.cpp`](<~/Documents/01 - Codigos/mkvtoolnix/src/merge/mkvmerge.cpp>) está presente.
- O código do `mkvpropedit`, `mkvinfo` e demais ferramentas também está presente.
- Os três submódulos que faltavam foram baixados:
  - `libebml`
  - `libmatroska`
  - `fmt`
- O arquivo [`README.md`](<~/Documents/01 - Codigos/mkvtoolnix/README.md>) e a licença [`COPYING`](<~/Documents/01 - Codigos/mkvtoolnix/COPYING>) também estão presentes.

Não foi necessário criar outro clone, porque o repositório existente era o correto. Apenas completei os submódulos dentro dele.

A única ressalva: o código está completo, mas ainda não compilei o MKVToolNix. Portanto, ele está pronto para análise e planejamento, não é ainda um executável pronto.

> Monte uma spec danossa implementação pesquisada, nessa pasta de maneira detalhada, faça todas as perguntas que puder sobre a estrutura e UI
>
> User context
>
> Attachments:
> - AudioSwitch: `~/Documents/01 - Codigos/AudioSwitch/`

<details><summary>19 previous messages</summary>

> Vou primeiro levantar a estrutura real do AVSync e do AudioSwitch, além dos artefatos de análise já existentes. Como estamos montando uma especificação, não vou alterar arquivos nesta etapa; vou usar o que o código já revela para evitar perguntas que possam ser respondidas diretamente pelo repositório.
>
> A exploração trouxe duas conclusões importantes para a spec:
>
> - O AVSync atual é um motor CLI Python; a GUI Tkinter apenas monta comandos e acompanha o processo.
> - A pasta `AudioSwitch` existe, mas está completamente vazia. Não há código, manifesto ou UI para eu reaproveitar, então preciso tratar o papel dela como uma decisão de produto.
>
> Vou começar pelas decisões que mudam toda a arquitetura.
>
> Perfeito: vou tratar `AudioSwitch` como o monorepo principal do produto final, com desktop offline, e Tauri como shell da UI. Agora preciso fechar a fronteira entre a UI, o motor e os componentes nativos, porque isso define o tamanho do executável e o caminho de build.
>
> Entendi: a meta não é distribuir `ffmpeg.exe`, `mkvmerge.exe` ou um runtime separado; é produzir um único executável nativo, compilado a partir dos fontes, com o código de processamento ligado dentro do próprio motor. Isso é tecnicamente possível, mas “reescrever tudo” pode significar duas coisas muito diferentes: integrar/compilar os fontes open source como bibliotecas estáticas, ou reimplementar codecs e o contêiner do zero. Essa escolha muda o projeto de meses para anos.
>
> Também preciso considerar que Tauri usa Rust como host da aplicação; ele pode chamar um core C/C++ estático sem expor executáveis externos, mas o Rust continuará fazendo parte do binário final.
>
> A base arquitetural ficou definida: monorepo `AudioSwitch`, desktop offline, Windows 64-bit primeiro, Tauri/Rust como host, core C/C++ estático com os fontes open source compilados internamente e distribuição sob licença compatível com GPL. Agora vou fechar o comportamento da aplicação e a organização da interface.
>
> Para a UI não virar apenas um “formulário de flags”, preciso decidir o quanto do diagnóstico do sincronismo ficará visível. O motor atual gera âncoras, segmentos, imagens de QC, CSV e logs; a UI pode apenas executar ou também permitir inspeção e correção antes do mux final.
>
> O código atual já tem controles avançados de matching, pontos de sincronismo forçados, amostragem uniforme, escolha de streams, legendas, cache, QC e mux. Para a spec ficar implementável sem decisões escondidas, preciso definir como esses controles aparecem na UI e como a fila se comporta.
>
> A fila será configurável em paralelo, então a spec precisa definir persistência e recuperação; caso contrário, fechar o app no meio de vários jobs perderia contexto. Também quero confirmar se o produto terá um reprodutor/preview próprio, porque isso muda bastante a UI e as bibliotecas nativas.
>
> A parte de produto está bem encaminhada. Agora faltam decisões de engenharia que não podem ficar implícitas: C versus C++, quanto dos fontes será realmente incorporado ao core, e o que “sem dependências” significa no processo de compilação. O executável pode ser autônomo em runtime, mas algum compilador/SDK sempre será necessário na máquina de build.
>
> Como `AudioSwitch` não tem nenhum asset ou UI existente, vou definir também a direção visual em vez de inventar uma estrutura incompatível. Estas escolhas não alteram o core, mas determinam a navegação, a densidade de informação e a forma de apresentar diagnósticos técnicos.
>
> A direção visual ficou: dashboard com sidebar, dois modos (simples/profissional), preto e roxo, usando componentes no padrão shadcn. Isso aponta naturalmente para React/TypeScript no frontend do Tauri; falta confirmar esse stack e definir como o preview funcionará sem recorrer a um player externo.
>
> O preview também ficará dentro do core: o FFmpeg nativo será usado para decodificar frames/áudio e alimentar a UI, evitando depender dos codecs do WebView. Restam decisões operacionais importantes para a fila paralela e a segurança dos arquivos gerados.
>
> O comportamento operacional ficou definido: paralelismo com limite automático ajustável, nunca sobrescrever sem confirmação e falhas isoladas da fila. Agora preciso fechar a compatibilidade funcional com o AVSync atual e o escopo do lote, para a spec não deixar dúvidas sobre o que entra na primeira entrega.
>
> A compatibilidade de produto ficou: paridade com o AVSync primeiro, lote por `SxxExx` com revisão manual e MKV como formato prioritário, mantendo os formatos já suportados. Só falta definir os formatos de estado/cache e alguns defaults de operação para a spec ser realmente fechada.
>
> A persistência ficou definida: projetos portáveis em JSON, histórico/fila em SQLite local, cache Python descartado e idioma escolhido no primeiro uso. Vou fechar agora a experiência de preview e a política de distribuição/licença, que impactam diretamente o core nativo e o pacote final.
>
> A inspeção das dependências revelou um ponto adicional importante: o AVSync não usa somente FFmpeg e MKVToolNix. Ele também depende de OpenCV, NumPy, SciPy, Pillow, ImageHash e tqdm para matching visual, leitura de WAV, imagens e progresso. Como a nova UI substituirá o tqdm e o FFmpeg nativo pode assumir parte do áudio, preciso fechar como essas funções serão absorvidas no core C++.
>
> A migração das dependências ficou definida: OpenCV C++ estático para a parte visual, rotinas C++ próprias com FFmpeg nativo para áudio, e todas as bibliotecas permitidas compiladas estaticamente. Para o repositório realmente ser autossuficiente, falta decidir como os fontes de terceiros serão armazenados e como o executável será entregue ao usuário.
>
> Plan
>
> # Spec de implementação — AudioSwitch
>
> ## Resumo
>
> Criar um monorepo em:
>
> `C:\Users\Eivold\Documents\01 - Codigos\AudioSwitch`
>
> O AudioSwitch será um aplicativo desktop offline para Windows 64-bit, distribuído como instalador e versão portátil. O runtime não dependerá de Python, Node, FFmpeg, FFprobe, MKVToolNix, `mkvmerge.exe` ou qualquer outro executável externo.
>
> A arquitetura será:
>
> - Tauri/Rust como host desktop;
> - React + TypeScript + shadcn/ui na interface;
> - tema preto e roxo;
> - core nativo em C++;
> - FFmpeg, OpenCV e módulos necessários do MKVToolNix compilados estaticamente;
> - C ABI estável entre o core C++ e o Rust;
> - CLI nativa utilizando o mesmo core da interface;
> - licença principal GPL-2.0-or-later.
>
> A spec deverá ser gravada posteriormente como:
>
> `C:\Users\Eivold\Documents\01 - Codigos\AudioSwitch\docs\IMPLEMENTATION_SPEC.md`
>
> ## Arquitetura do monorepo
>
> Estrutura planejada:
>
> ```text
> AudioSwitch/
> ├── apps/
> │   ├── desktop/
> │   │   ├── src/
> │   │   ├── src-tauri/
> │   │   └── package.json
> │   └── cli/
> ├── core/
> │   ├── include/
> │   ├── src/
> │   ├── CMakeLists.txt
> │   └── schemas/
> ├── native/
> │   ├── ffmpeg/
> │   ├── mkvtoolnix/
> │   ├── opencv/
> │   └── third-party/
> ├── shared/
> │   ├── schemas/
> │   ├── types/
> │   └── constants/
> ├── tests/
> │   ├── unit/
> │   ├── integration/
> │   ├── fixtures/
> │   └── golden/
> ├── packaging/
> │   ├── windows/
> │   └── licenses/
> ├── docs/
> └── LICENSE
> ```
>
> Os fontes de terceiros serão vendorizados no próprio repositório, com versões fixadas. O build não deverá baixar código durante a compilação.
>
> `ffbinaries-node` não será utilizado no runtime, pois ele apenas baixa executáveis e contradiz o requisito de um motor autônomo.
>
> ## Core nativo
>
> O core C++ deverá conter os seguintes módulos:
>
> - `media_probe`: substitui o uso do FFprobe usando `libavformat`, `libavcodec` e metadados nativos;
> - `media_decode`: decodificação de vídeo e áudio com FFmpeg;
> - `audio_sync`: análise, atraso, aceleração, cortes, padding e concatenação;
> - `visual_matching`: matching de frames, resize, template matching, Laplacian, Canny e pHash;
> - `anchor_engine`: geração, filtragem, confiança e segmentação das âncoras;
> - `subtitle_engine`: parsing e retiming de SRT, ASS/SSA e SUP;
> - `matroska_muxer`: integração direta dos módulos necessários do MKVToolNix, libEBML e libMatroska;
> - `metadata_editor`: comportamento equivalente ao `mkvpropedit` para limpeza de nomes e metadados;
> - `cache`: cache JSON versionado, sem `pickle`;
> - `batch_engine`: associação por `SxxExx`, fila e processamento em lote;
> - `job_manager`: estados, cancelamento, pausa, retomada e concorrência;
> - `preview_engine`: geração de frames, proxies, waveform e artefatos de diagnóstico;
> - `reporting`: logs, CSV, QC, avisos e relatórios finais.
>
> Não será feita uma reimplementação do zero de codecs, muxers ou demuxers completos. Os fontes open source serão compilados e ligados estaticamente ao core. A lógica específica do AVSync será portada para C++.
>
> ### Substituições das dependências Python
>
> - OpenCV Python → OpenCV C++ estático;
> - NumPy → estruturas e rotinas C++ próprias;
> - SciPy WAV → FFmpeg nativo e parser WAV controlado pelo core;
> - Pillow → leitura/processamento nativo de imagens;
> - ImageHash → implementação C++ própria de pHash;
> - tqdm → eventos de progresso exibidos pela UI;
> - `pickle` → cache JSON versionado;
> - subprocessos `ffmpeg`, `ffprobe`, `mkvmerge` e `mkvpropedit` → chamadas diretas às bibliotecas/core nativos.
>
> ## Interface do core
>
> A fronteira pública será uma C ABI estável com handles opacos e contratos JSON versionados.
>
> Operações mínimas:
>
> ```text
> as_engine_create()
> as_engine_destroy()
>
> as_project_validate()
> as_job_create()
> as_job_start()
> as_job_pause()
> as_job_resume()
> as_job_cancel()
> as_job_retry()
> as_job_get_status()
>
> as_anchor_list()
> as_anchor_add()
> as_anchor_update()
> as_anchor_remove()
> as_sync_recalculate()
>
> as_preview_generate()
> as_report_export()
> ```
>
> Tipos principais:
>
> - `ProjectConfig`;
> - `MediaInput`;
> - `StreamInfo`;
> - `JobConfig`;
> - `JobStatus`;
> - `JobProgress`;
> - `Anchor`;
> - `SyncSegment`;
> - `SyncResult`;
> - `BatchItem`;
> - `DiagnosticReport`.
>
> Todos os contratos terão campo `schemaVersion`.
>
> A CLI e o Tauri deverão consumir exatamente o mesmo core. Não será criada uma lógica separada para a interface.
>
> ## CLI
>
> A CLI nativa deverá manter compatibilidade com os principais argumentos do AVSync Python:
>
> - arquivos de referência, estrangeiro e saída;
> - idiomas;
> - seleção de tracks;
> - auto-detecção;
> - sincronismo preciso;
> - pontos forçados;
> - amostragem uniforme;
> - thresholds;
> - sincronização de legendas;
> - cache;
> - QC;
> - CSV;
> - limpeza de nomes;
> - muxing;
> - batch;
> - sobrescrita controlada.
>
> A CLI deverá operar sem GUI e emitir eventos/logs estruturados, mantendo também uma saída textual compatível para automação.
>
> ## Interface Tauri
>
> A UI será construída com React, TypeScript, Tailwind e shadcn/ui.
>
> ### Navegação
>
> Dashboard com sidebar contendo:
>
> - Novo trabalho;
> - Fila;
> - Projetos;
> - Histórico;
> - Diagnóstico;
> - Configurações;
> - Licenças e componentes.
>
> Haverá alternância global entre:
>
> - modo simples;
> - modo profissional.
>
> ### Novo trabalho
>
> O fluxo deverá aceitar:
>
> - seleção de arquivos;
> - arrastar e soltar;
> - referência;
> - vídeo/áudio estrangeiro;
> - legendas;
> - destino;
> - idioma;
> - seleção de tracks;
> - presets;
> - configurações avançadas.
>
> O modo profissional deverá expor todos os parâmetros atuais organizados em:
>
> - mídia e streams;
> - matching visual;
> - sincronismo;
> - áudio;
> - legendas;
> - cache;
> - QC;
> - muxing;
> - saída.
>
> ### Diagnóstico
>
> A tela de diagnóstico deverá possuir:
>
> - timeline compartilhada;
> - alternância entre referência e mídia estrangeira;
> - waveform;
> - marcadores de âncoras;
> - segmentos;
> - score de confiança;
> - frames de QC;
> - tabela de âncoras;
> - edição de timestamps;
> - adição, exclusão e ajuste de âncoras;
> - recálculo do sincronismo.
>
> O preview utilizará artefatos temporários gerados pelo core e eventos estruturados. Não será utilizado player externo.
>
> ### Fila
>
> A fila deverá suportar:
>
> - processamento paralelo configurável;
> - recomendação automática baseada no hardware;
> - pausa;
> - cancelamento;
> - repetição;
> - reordenação;
> - retomada após reinício;
> - continuação da fila após falha;
> - confirmação antes de sobrescrever arquivos.
>
> Jobs com falha deverão ser pausados e registrados, enquanto os demais continuam.
>
> ### Batch
>
> O batch deverá:
>
> 1. analisar pastas;
> 2. detectar episódios por `SxxExx`;
> 3. sugerir pares;
> 4. permitir revisão manual;
> 5. permitir correção da associação;
> 6. iniciar a fila após confirmação.
>
> ## Persistência
>
> Projetos serão salvos em JSON portátil.
>
> O histórico, fila, status, diagnósticos e recuperação serão armazenados em SQLite local.
>
> O cache Python antigo em `pickle` não será reutilizado. O novo cache será:
>
> - JSON;
> - versionado;
> - validado por hash;
> - invalidado quando a versão do algoritmo mudar;
> - seguro para leitura;
> - independente de Python.
>
> O aplicativo deverá detectar jobs interrompidos e solicitar confirmação para retomá-los.
>
> ## Build e distribuição
>
> O build será composto por:
>
> - CMake para o core C++;
> - Cargo/Tauri para a aplicação;
> - integração CMake/Cargo pelo build script;
> - CI Windows 64-bit;
> - versões fixadas dos fontes;
> - testes em ambiente limpo;
> - geração de instalador e pacote portátil.
>
> O executável final não dependerá de:
>
> - Python;
> - Node instalado;
> - FFmpeg instalado;
> - FFprobe instalado;
> - MKVToolNix instalado;
> - DLLs externas distribuídas separadamente;
> - PATH configurado;
> - download durante a execução.
>
> O processo de desenvolvimento e CI poderá utilizar compiladores, SDKs e ferramentas de build. A restrição de autonomia se aplica ao runtime do usuário final.
>
> ## Testes e aceitação
>
> A implementação deverá incluir:
>
> - testes unitários de timecodes;
> - testes de SRT e ASS;
> - testes de pHash;
> - testes de matching;
> - testes de geração de âncoras;
> - testes de segmentação;
> - testes de filtros de áudio;
> - testes de cache;
> - testes de C ABI;
> - testes de cancelamento e retomada;
> - testes de fila paralela;
> - testes de recuperação após encerramento;
> - testes de associação `SxxExx`;
> - testes de saída sem sobrescrita.
>
> Fixtures de mídia deverão cobrir:
>
> - MKV com capítulos;
> - MKV com fontes e anexos;
> - múltiplas faixas de áudio;
> - múltiplas legendas;
> - diferentes codecs;
> - atraso inicial;
> - drift progressivo;
> - cortes;
> - áudio com silêncio;
> - saída com e sem `--clean_track_names`.
>
> Será executado um modo de comparação entre Python e C++ para comparar:
>
> - âncoras;
> - offsets;
> - segmentos;
> - decisões de matching;
> - duração;
> - metadados;
> - tracks;
> - arquivos finais.
>
> O aceite da primeira versão exigirá:
>
> - execução em Windows limpo;
> - ausência de processos externos FFmpeg/MKVToolNix;
> - ausência de dependência de Python/Node instalado;
> - paridade funcional com o AVSync;
> - geração correta de MKV;
> - preservação de capítulos e anexos;
> - funcionamento da CLI;
> - funcionamento da UI;
> - instalador e versão portátil reproduzíveis.
>
> ## Licenciamento e distribuição
>
> O monorepo deverá conter:
>
> - `LICENSE`;
> - inventário de licenças;
> - avisos de terceiros;
> - versões e hashes dos fontes;
> - instruções para obter ou reproduzir os fontes;
> - licença GPL-2.0-or-later para o produto;
> - separação clara entre código próprio e código de terceiros.
>
> A publicação deverá respeitar as licenças do MKVToolNix, FFmpeg, OpenCV, libEBML, libMatroska, Tauri, React e demais bibliotecas utilizadas.
>
> ## Decisões assumidas
>
> - `AudioSwitch` será o monorepo principal.
> - A pasta está vazia e será estruturada do zero.
> - Windows 64-bit é a primeira plataforma.
> - Tauri/Rust será utilizado como host.
> - React + TypeScript + shadcn/ui será utilizado na UI.
> - O core será C++.
> - FFmpeg será integrado via APIs nativas.
> - MKVToolNix será integrado via código-fonte necessário, sem executar `mkvmerge.exe`.
> - Bibliotecas permitidas serão compiladas estaticamente.
> - O runtime não terá executáveis externos.
> - A CLI continuará existindo.
> - A compatibilidade com as flags atuais será preservada.
> - A primeira fase priorizará paridade antes de novos recursos.
> - O produto será distribuído sob GPL-2.0-or-later.
>
> Plan implementation
>
> Status: completed
> # Spec de implementação — AudioSwitch
>
> ## Resumo
>
> Criar um monorepo em:
>
> `C:\Users\Eivold\Documents\01 - Codigos\AudioSwitch`
>
> O AudioSwitch será um aplicativo desktop offline para Windows 64-bit, distribuído como instalador e versão portátil. O runtime não dependerá de Python, Node, FFmpeg, FFprobe, MKVToolNix, `mkvmerge.exe` ou qualquer outro executável externo.
>
> A arquitetura será:
>
> - Tauri/Rust como host desktop;
> - React + TypeScript + shadcn/ui na interface;
> - tema preto e roxo;
> - core nativo em C++;
> - FFmpeg, OpenCV e módulos necessários do MKVToolNix compilados estaticamente;
> - C ABI estável entre o core C++ e o Rust;
> - CLI nativa utilizando o mesmo core da interface;
> - licença principal GPL-2.0-or-later.
>
> A spec deverá ser gravada posteriormente como:
>
> `C:\Users\Eivold\Documents\01 - Codigos\AudioSwitch\docs\IMPLEMENTATION_SPEC.md`
>
> ## Arquitetura do monorepo
>
> Estrutura planejada:
>
> ```text
> AudioSwitch/
> ├── apps/
> │   ├── desktop/
> │   │   ├── src/
> │   │   ├── src-tauri/
> │   │   └── package.json
> │   └── cli/
> ├── core/
> │   ├── include/
> │   ├── src/
> │   ├── CMakeLists.txt
> │   └── schemas/
> ├── native/
> │   ├── ffmpeg/
> │   ├── mkvtoolnix/
> │   ├── opencv/
> │   └── third-party/
> ├── shared/
> │   ├── schemas/
> │   ├── types/
> │   └── constants/
> ├── tests/
> │   ├── unit/
> │   ├── integration/
> │   ├── fixtures/
> │   └── golden/
> ├── packaging/
> │   ├── windows/
> │   └── licenses/
> ├── docs/
> └── LICENSE
> ```
>
> Os fontes de terceiros serão vendorizados no próprio repositório, com versões fixadas. O build não deverá baixar código durante a compilação.
>
> `ffbinaries-node` não será utilizado no runtime, pois ele apenas baixa executáveis e contradiz o requisito de um motor autônomo.
>
> ## Core nativo
>
> O core C++ deverá conter os seguintes módulos:
>
> - `media_probe`: substitui o uso do FFprobe usando `libavformat`, `libavcodec` e metadados nativos;
> - `media_decode`: decodificação de vídeo e áudio com FFmpeg;
> - `audio_sync`: análise, atraso, aceleração, cortes, padding e concatenação;
> - `visual_matching`: matching de frames, resize, template matching, Laplacian, Canny e pHash;
> - `anchor_engine`: geração, filtragem, confiança e segmentação das âncoras;
> - `subtitle_engine`: parsing e retiming de SRT, ASS/SSA e SUP;
> - `matroska_muxer`: integração direta dos módulos necessários do MKVToolNix, libEBML e libMatroska;
> - `metadata_editor`: comportamento equivalente ao `mkvpropedit` para limpeza de nomes e metadados;
> - `cache`: cache JSON versionado, sem `pickle`;
> - `batch_engine`: associação por `SxxExx`, fila e processamento em lote;
> - `job_manager`: estados, cancelamento, pausa, retomada e concorrência;
> - `preview_engine`: geração de frames, proxies, waveform e artefatos de diagnóstico;
> - `reporting`: logs, CSV, QC, avisos e relatórios finais.
>
> Não será feita uma reimplementação do zero de codecs, muxers ou demuxers completos. Os fontes open source serão compilados e ligados estaticamente ao core. A lógica específica do AVSync será portada para C++.
>
> ### Substituições das dependências Python
>
> - OpenCV Python → OpenCV C++ estático;
> - NumPy → estruturas e rotinas C++ próprias;
> - SciPy WAV → FFmpeg nativo e parser WAV controlado pelo core;
> - Pillow → leitura/processamento nativo de imagens;
> - ImageHash → implementação C++ própria de pHash;
> - tqdm → eventos de progresso exibidos pela UI;
> - `pickle` → cache JSON versionado;
> - subprocessos `ffmpeg`, `ffprobe`, `mkvmerge` e `mkvpropedit` → chamadas diretas às bibliotecas/core nativos.
>
> ## Interface do core
>
> A fronteira pública será uma C ABI estável com handles opacos e contratos JSON versionados.
>
> Operações mínimas:
>
> ```text
> as_engine_create()
> as_engine_destroy()
>
> as_project_validate()
> as_job_create()
> as_job_start()
> as_job_pause()
> as_job_resume()
> as_job_cancel()
> as_job_retry()
> as_job_get_status()
>
> as_anchor_list()
> as_anchor_add()
> as_anchor_update()
> as_anchor_remove()
> as_sync_recalculate()
>
> as_preview_generate()
> as_report_export()
> ```
>
> Tipos principais:
>
> - `ProjectConfig`;
> - `MediaInput`;
> - `StreamInfo`;
> - `JobConfig`;
> - `JobStatus`;
> - `JobProgress`;
> - `Anchor`;
> - `SyncSegment`;
> - `SyncResult`;
> - `BatchItem`;
> - `DiagnosticReport`.
>
> Todos os contratos terão campo `schemaVersion`.
>
> A CLI e o Tauri deverão consumir exatamente o mesmo core. Não será criada uma lógica separada para a interface.
>
> ## CLI
>
> A CLI nativa deverá manter compatibilidade com os principais argumentos do AVSync Python:
>
> - arquivos de referência, estrangeiro e saída;
> - idiomas;
> - seleção de tracks;
> - auto-detecção;
> - sincronismo preciso;
> - pontos forçados;
> - amostragem uniforme;
> - thresholds;
> - sincronização de legendas;
> - cache;
> - QC;
> - CSV;
> - limpeza de nomes;
> - muxing;
> - batch;
> - sobrescrita controlada.
>
> A CLI deverá operar sem GUI e emitir eventos/logs estruturados, mantendo também uma saída textual compatível para automação.
>
> ## Interface Tauri
>
> A UI será construída com React, TypeScript, Tailwind e shadcn/ui.
>
> ### Navegação
>
> Dashboard com sidebar contendo:
>
> - Novo trabalho;
> - Fila;
> - Projetos;
> - Histórico;
> - Diagnóstico;
> - Configurações;
> - Licenças e componentes.
>
> Haverá alternância global entre:
>
> - modo simples;
> - modo profissional.
>
> ### Novo trabalho
>
> O fluxo deverá aceitar:
>
> - seleção de arquivos;
> - arrastar e soltar;
> - referência;
> - vídeo/áudio estrangeiro;
> - legendas;
> - destino;
> - idioma;
> - seleção de tracks;
> - presets;
> - configurações avançadas.
>
> O modo profissional deverá expor todos os parâmetros atuais organizados em:
>
> - mídia e streams;
> - matching visual;
> - sincronismo;
> - áudio;
> - legendas;
> - cache;
> - QC;
> - muxing;
> - saída.
>
> ### Diagnóstico
>
> A tela de diagnóstico deverá possuir:
>
> - timeline compartilhada;
> - alternância entre referência e mídia estrangeira;
> - waveform;
> - marcadores de âncoras;
> - segmentos;
> - score de confiança;
> - frames de QC;
> - tabela de âncoras;
> - edição de timestamps;
> - adição, exclusão e ajuste de âncoras;
> - recálculo do sincronismo.
>
> O preview utilizará artefatos temporários gerados pelo core e eventos estruturados. Não será utilizado player externo.
>
> ### Fila
>
> A fila deverá suportar:
>
> - processamento paralelo configurável;
> - recomendação automática baseada no hardware;
> - pausa;
> - cancelamento;
> - repetição;
> - reordenação;
> - retomada após reinício;
> - continuação da fila após falha;
> - confirmação antes de sobrescrever arquivos.
>
> Jobs com falha deverão ser pausados e registrados, enquanto os demais continuam.
>
> ### Batch
>
> O batch deverá:
>
> 1. analisar pastas;
> 2. detectar episódios por `SxxExx`;
> 3. sugerir pares;
> 4. permitir revisão manual;
> 5. permitir correção da associação;
> 6. iniciar a fila após confirmação.
>
> ## Persistência
>
> Projetos serão salvos em JSON portátil.
>
> O histórico, fila, status, diagnósticos e recuperação serão armazenados em SQLite local.
>
> O cache Python antigo em `pickle` não será reutilizado. O novo cache será:
>
> - JSON;
> - versionado;
> - validado por hash;
> - invalidado quando a versão do algoritmo mudar;
> - seguro para leitura;
> - independente de Python.
>
> O aplicativo deverá detectar jobs interrompidos e solicitar confirmação para retomá-los.
>
> ## Build e distribuição
>
> O build será composto por:
>
> - CMake para o core C++;
> - Cargo/Tauri para a aplicação;
> - integração CMake/Cargo pelo build script;
> - CI Windows 64-bit;
> - versões fixadas dos fontes;
> - testes em ambiente limpo;
> - geração de instalador e pacote portátil.
>
> O executável final não dependerá de:
>
> - Python;
> - Node instalado;
> - FFmpeg instalado;
> - FFprobe instalado;
> - MKVToolNix instalado;
> - DLLs externas distribuídas separadamente;
> - PATH configurado;
> - download durante a execução.
>
> O processo de desenvolvimento e CI poderá utilizar compiladores, SDKs e ferramentas de build. A restrição de autonomia se aplica ao runtime do usuário final.
>
> ## Testes e aceitação
>
> A implementação deverá incluir:
>
> - testes unitários de timecodes;
> - testes de SRT e ASS;
> - testes de pHash;
> - testes de matching;
> - testes de geração de âncoras;
> - testes de segmentação;
> - testes de filtros de áudio;
> - testes de cache;
> - testes de C ABI;
> - testes de cancelamento e retomada;
> - testes de fila paralela;
> - testes de recuperação após encerramento;
> - testes de associação `SxxExx`;
> - testes de saída sem sobrescrita.
>
> Fixtures de mídia deverão cobrir:
>
> - MKV com capítulos;
> - MKV com fontes e anexos;
> - múltiplas faixas de áudio;
> - múltiplas legendas;
> - diferentes codecs;
> - atraso inicial;
> - drift progressivo;
> - cortes;
> - áudio com silêncio;
> - saída com e sem `--clean_track_names`.
>
> Será executado um modo de comparação entre Python e C++ para comparar:
>
> - âncoras;
> - offsets;
> - segmentos;
> - decisões de matching;
> - duração;
> - metadados;
> - tracks;
> - arquivos finais.
>
> O aceite da primeira versão exigirá:
>
> - execução em Windows limpo;
> - ausência de processos externos FFmpeg/MKVToolNix;
> - ausência de dependência de Python/Node instalado;
> - paridade funcional com o AVSync;
> - geração correta de MKV;
> - preservação de capítulos e anexos;
> - funcionamento da CLI;
> - funcionamento da UI;
> - instalador e versão portátil reproduzíveis.
>
> ## Licenciamento e distribuição
>
> O monorepo deverá conter:
>
> - `LICENSE`;
> - inventário de licenças;
> - avisos de terceiros;
> - versões e hashes dos fontes;
> - instruções para obter ou reproduzir os fontes;
> - licença GPL-2.0-or-later para o produto;
> - separação clara entre código próprio e código de terceiros.
>
> A publicação deverá respeitar as licenças do MKVToolNix, FFmpeg, OpenCV, libEBML, libMatroska, Tauri, React e demais bibliotecas utilizadas.
>
> ## Decisões assumidas
>
> - `AudioSwitch` será o monorepo principal.
> - A pasta está vazia e será estruturada do zero.
> - Windows 64-bit é a primeira plataforma.
> - Tauri/Rust será utilizado como host.
> - React + TypeScript + shadcn/ui será utilizado na UI.
> - O core será C++.
> - FFmpeg será integrado via APIs nativas.
> - MKVToolNix será integrado via código-fonte necessário, sem executar `mkvmerge.exe`.
> - Bibliotecas permitidas serão compiladas estaticamente.
> - O runtime não terá executáveis externos.
> - A CLI continuará existindo.
> - A compatibilidade com as flags atuais será preservada.
> - A primeira fase priorizará paridade antes de novos recursos.
> - O produto será distribuído sob GPL-2.0-or-later.
</details>

A última lacuna é a fronteira técnica entre o core C++ e o Tauri. Ela precisa ser definida para que UI, CLI e testes usem exatamente o mesmo motor, sem criar uma segunda implementação ou um processo externo disfarçado. Também vou confirmar a compatibilidade da CLI e o transporte do preview.

> Please implement the plan.

<details><summary>8 previous messages</summary>

> Vou conferir a pasta AudioSwitch, as ferramentas de build e os fontes locais. A primeira integração que preciso validar é a do core C++ com o FFmpeg estático, porque a CLI e o Tauri vão compartilhar esse motor.
>
> Encontrei o Visual Studio Build Tools e os fontes locais do FFmpeg e do MKVToolNix. O `mkvmerge` tem caminhos internos que encerram o processo, então integrá-lo ao Tauri exige adaptar esses caminhos antes de chamá-lo dentro do aplicativo. Vou começar pela leitura de mídia com `libavformat`, usando a mesma API nativa na CLI e no desktop.
>
> A primeira fatia está escrita: CLI e desktop consultam a mesma API C++ para ler faixas, codecs, idiomas e capítulos. A configuração do instalador prevê WebView2 offline. A versão portátil continua dependendo do WebView2 disponível no Windows. Ainda preciso validar a compilação e o funcionamento com um arquivo real. [Documentação do Tauri](https://v2.tauri.app/distribute/windows-installer/#webview2-installation-options)
>
> O frontend passou no build de produção, e a implementação parcial já está na pasta `AudioSwitch` com os lockfiles e os fontes vendorizados. Estou preparando o teste do executável nativo com um WAV de caminho acentuado e um arquivo inválido para conferir também o tratamento de erros.
>
> O configure do FFmpeg já está usando o compilador do Visual Studio. Os fontes do MKVToolNix e seus três submódulos estão no monorepo com as revisões registradas. A integração do mux Matroska dentro do processo continua pendente.
>
> O código C++ da inspeção passou na checagem com MSVC e os cabeçalhos reais do FFmpeg. A compilação das bibliotecas estáticas começou. O teste de ponta a ponta ainda depende de concluir essa etapa e linkar a CLI.
>
> O build estático confirmou x64 e bibliotecas sem DLLs do FFmpeg. O teste da CLI está aguardando a conclusão desse build. O código entregue cobre a inspeção de mídia; a sincronização ainda não foi portada.
>
> A compilação do FFmpeg avançou para `libavcodec`. Os arquivos de configuração e o script de teste também passaram na validação de sintaxe. O resultado que ainda falta confirmar é a execução da CLI com as bibliotecas linkadas.
</details>

Implementei a primeira etapa do plano no monorepo [AudioSwitch](<~/Documents/01 - Codigos/AudioSwitch/README.md>). O escopo entregue é a **inspeção local de mídia**.

- A CLI `audioswitch-cli probe` e o desktop Tauri compartilham um core C++ que lê faixas, codecs, idiomas, duração e capítulos pela API do FFmpeg, sem chamar `ffprobe.exe`.
- O desktop tem interface preta e roxa, seleção de idioma e suporte a arrastar e soltar arquivos.
- Os fontes do FFmpeg e do MKVToolNix foram copiados para o monorepo com as revisões registradas. A [spec](<~/Documents/01 - Codigos/AudioSwitch/docs/IMPLEMENTATION_SPEC.md>) também está na pasta.

O frontend passou no build de produção, e o código C++ passou na checagem com MSVC. A compilação estática do FFmpeg ultrapassou a janela de verificação, então a execução da CLI e o instalador Windows ainda não foram validados.

O plano segue parcialmente implementado. Ainda faltam o motor de sincronização, a integração do MKVToolNix dentro do processo, o preview, a fila e a paridade com o AVSync.

> Verifiquei que o spec é um md só, preciso que seja uma pasta completa detalhando cada coisa profundamente em cada md diferente, acredito que voce tenha contesto o suficiente para fazer isso, senao me pergunte mais

<details><summary>2 previous messages</summary>

> Vou transformar a spec em uma pasta de documentos em `AudioSwitch`, usando as decisões que já fechamos e o código do AVSync como referência. A spec atual vai virar o índice da documentação.
>
> A documentação do motor já está separada por domínio. Conferi no Python os defaults de matching e áudio, as flags da CLI e a regra de legendas que atravessam segmentos, para registrar o que precisa permanecer compatível. Estou fechando as specs de interface, preview, distribuição e testes.
</details>

A spec agora está em [AudioSwitch/docs/spec](<~/Documents/01 - Codigos/AudioSwitch/docs/spec/README.md>), com **15 documentos temáticos e um índice**. O `IMPLEMENTATION_SPEC.md` continua como ponto de entrada para quem já tinha o link antigo.

Separei produto, arquitetura, pipeline, matching, áudio, legendas, mux, API e CLI, fila e lote, persistência, interface, preview, distribuição, testes e ordem de implementação. Cada documento descreve o comportamento esperado, os casos de erro e os critérios de aceite do seu domínio.

Usei as decisões que já fechamos e conferi no AVSync os detalhes que afetam a compatibilidade. Marquei os defaults que adotei na spec e as decisões que ainda dependem de prova técnica, como o formato do proxy de preview e a execução concorrente do mux Matroska.

Conferi os arquivos na pasta final e validei os 22 links relativos.
