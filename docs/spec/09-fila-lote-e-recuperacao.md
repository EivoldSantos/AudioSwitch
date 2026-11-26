# Fila, lote e recuperação

## Estados e transições

| Estado | Ação ou condição | Próximo estado |
|---|---|---|
| Rascunho | Validação bem-sucedida | Enfileirado |
| Enfileirado | Slot disponível e entradas ainda válidas | Analisando |
| Analisando | Revisão necessária | Aguardando revisão |
| Analisando ou aguardando revisão | Revisão aprovada/automática | Enfileirado para render |
| Enfileirado para render | Slot disponível | Renderizando |
| Renderizando | Render completo | Verificando e publicando |
| Verificando e publicando | Commit e metadados verificados | Concluído |
| Ativo | Pausa em ponto seguro | Pausado |
| Ativo ou enfileirado | Cancelamento confirmado | Cancelado |
| Ativo | Erro de processamento | Falhou |
| Ativo ao encerrar | Detectado ao reabrir | Interrompido |

Estados de pausa e cancelamento têm solicitações distintas do estado final. Restrinja pausa a checkpoints que possam ser retomados e reserve a publicação para uma seção curta com resultado observável. Jobs em revisão liberam slot. Repetição cria uma tentativa vinculada ao job e não destrói o histórico.

## Concorrência

Sugira um número de jobs com base em CPU e memória, configure um limite global e default conservador de um quando o sistema não tiver dados suficientes. Limite threads dos componentes por job e mantenha um orçamento separado para preview. Jobs com destinos equivalentes não podem publicar simultaneamente, mesmo quando caminhos diferem em capitalização ou grafia.

Falha afeta somente o item. Fila continua com os demais. Reordenação afeta trabalhos pendentes. A redução do limite impede novos starts e deixa os atuais alcançarem seus checkpoints.

## Lote

1. Valide diretórios e faça prévia dos candidatos por nome.
2. Reconheça `SxxExx` conforme a expressão e as regras de extensão e duplicata do legado caracterizado.
3. Mostre pares únicos, não pareados, ambiguidades e saídas existentes. Ambiguidade exige seleção manual. Permita corrigir par e excluir item.
4. Gere revisão da lista de jobs e destinos antes de enfileirar. Mudança de diretório após scan requer nova validação.

## Recuperação

Persista a fase concluída, configuração, fingerprints, revisão temporal e inventário dos artefatos de staging. Após reinício, confira entradas e validade dos artefatos. Mostre o que pode continuar e peça confirmação. Recuperação começa no último checkpoint verificado, ou recomeça a fase se os intermediários estiverem incompletos. Se a falha ocorreu durante publicação, reconcilie o arquivo final verificando identidade e conteúdo antes de registrar sucesso ou oferecer nova execução.

Aceite com remoção de entrada, queda durante análise ou publicação, pausa e retomada, concorrência de destinos, fila com um job inválido e lote com duplicatas.
