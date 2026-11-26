# Projetos, dados locais e cache

## Organização

| Dado | Onde armazena | Fonte de verdade e regra |
|---|---|---|
| Projeto | JSON portável | Entradas, seleção de streams, saídas, opções e revisão manual persistida |
| Preferências | Configuração do usuário | Idioma, último modo, limite de jobs e escolhas da UI |
| Fila e histórico | SQLite local | Estado, ordem, tentativas, checkpoint, timestamps e referências de artefatos |
| Cache de matching | JSON versionado em diretório local | Artefato reconstruível, indexado por entradas e parâmetros |
| Preview e QC | Arquivos ou diretórios por job/revisão | Conteúdo derivado. Vinculado a entradas e revisão |

## Projeto portável

Campos esperados: `schemaVersion`, identificador, nome, referências à mídia, critérios/índices de seleção, opções, destino e revisões manuais necessárias. Default de projeto: caminhos relativos ao projeto quando compartilharem uma raiz útil, com resolução explícita para caminhos ausentes. Ao mover projeto, peça relocalização de entradas e confirme identidade. Importar JSON não inicia job, não sobrescreve mídia e não executa scripts.

Gravação usa temporário e substituição após validação. Valide versão, tipo, duplicatas, campos desconhecidos obrigatórios e timestamps. Migre versões conhecidas de forma transacional. Para versões novas incompatíveis, mostre erro e mantenha o arquivo original disponível.

## SQLite

Entidades iniciais: projeto referenciado, job, tentativa, checkpoint e artefato. Identidades estáveis ligam linha de histórico à revisão do projeto. Enfileirar lote e mudar estado são transações. O core marca etapas publicáveis apenas depois de o recurso associado estar coerente. Inicialização detecta jobs ativos de sessão encerrada e converte para interrompidos.

## Cache e retenção

Chave inclui fingerprints das mídias, versão do algoritmo e opções que afetam as âncoras. Confirme identidade e integridade antes do reuse, invalide entradas ao mudar configuração ou algoritmo e trate cache inválido como miss. Ignore arquivos `pickle` do legado. Cache hit precisa permitir reconstituir QC quando solicitado; faça nova extração se os frames necessários não existirem.

Separe temporários ativos do cache descartável. Limpeza pode excluir cache inutilizado após expiração ou ação explícita, preservando saída e projetos. Logs e paths ficam locais. Relatórios exportados podem conter caminhos e metadados; a tela mostra o escopo do arquivo antes da exportação.

Aceite com migração interrompida, cache corrompido, projeto movido e limpeza durante job ativo.
