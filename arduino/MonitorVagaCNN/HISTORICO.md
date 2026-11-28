# Histórico persistente de 90 dias

> Guia do armazenamento vigente. Revisão documental: 28/11/2026. Sessões são preservadas durante perda de sinal; regras de versões antigas aparecem apenas na seção de interpretação dos registros legados.

## Uso no painel

Na seção **Histórico · últimos 90 dias**, escolha as datas inicial e final e
clique em **Exportar CSV**. As duas datas estão incluídas. O calendário usa
**UTC−3 fixo**, como as legendas do projeto, independentemente do fuso do navegador.
Hoje e os 89 dias anteriores formam a janela permitida.

O navegador recebe páginas pequenas e monta o CSV localmente. Ele não precisa
ficar conectado durante o monitoramento, somente durante a exportação.
Exportar não apaga registros. Cancelar ou ocorrer uma falha impede baixar um
arquivo parcial. Uma nova exportação tem uma lista de arquivos e tamanhos fixados
no início; eventos gravados depois não pertencem àquela exportação.
Há uma exportação ativa por vez; sessões abandonadas expiram em cinco minutos.

O CSV é separado por ponto e vírgula e tem UTF-8 com BOM. O painel informa espaço,
quantidade de registros, erros e perdas observadas neste boot.

## O que é gravado

**Não são armazenadas classificações inconclusivas, fotos, pontuações da CNN,
tokens ou senhas.** Os campos representam os últimos estados confirmados:

- Ocupação: livre ou ocupada.
- Circuito: abaixo do limiar ou consumo detectado.
- Campo que ainda não teve estado confirmado: vazio no CSV, ausente no registro binário.

Se apenas a vaga tiver estado confirmado, sua ocupação pode ser registrada com o consumo
vazio; o inverso também é permitido. Uma falha posterior de leitura não apaga o estado confirmado. O nome consumo é intencional: não afirma
que a bateria está recebendo energia ou que concluiu a carga.

Perda de sinal não encerra uma sessão. Preserva-se o último estado confirmado até uma mudança conclusiva. Continuidade registra esse estado preservado, não prova uma nova observação. Campo vazio significa que ainda não houve estado confirmado.

Eventos:

| Evento | Significado |
|---|---|
| reinicio | Início de um boot; sessões são recuperadas da NVS quando disponíveis |
| estado | Primeira medição conclusiva ou mudança confirmada dos campos |
| continuidade | Últimos estados confirmados, a cada cinco minutos sem outro registro de estado |
| relogio | Primeiro horário disponível ou ajuste superior a cinco segundos |
| configuracao | Mudança da região, identidade do modelo/câmera, modo ou limiar do sensor |
| perda_registros | Quantidade de eventos perdidos e ainda não registrada, quando volta a ser possível gravar |
| fim_observacao | Evento legado; não é mais gerado por perda de sinal |
| continuidade_dia | Últimos estados confirmados no primeiro ciclo do novo dia |

A coleta dos estados ocorre aproximadamente uma vez por segundo no loop.
Usa os resultados já confirmados pela câmera e pelo sensor, independentemente
do formato padrão/teste do Telegram. Não reexecuta a CNN e não grava cada JPEG
nem cada uma das mil amostras elétricas por segundo.

## Capacidade e flash

A configuração usada é **Default 8MB with spiffs**, cujo mapa reserva
**0x180000 bytes = 1,5 MiB** para arquivos. A biblioteca usada é LittleFS, montada
nessa partição; o nome da partição continua spiffs. Não foi alterado o mapa,
nem reduzido o espaço das duas aplicações OTA.

Cada registro binário tem **32 bytes**, com CRC32. O limite de dados do histórico
é **1,25 MiB**, equivalente a **40.960 registros brutos**. Metadados do sistema de
arquivos, segmentos preservados e outros arquivos podem reduzir a capacidade
efetiva. Mantém-se uma reserva de espaço livre.

Noventa dias com continuidade a cada cinco minutos representam até
25.920 desses registros, cerca de 810 KiB, antes de mudanças e eventos técnicos.
Os 90 dias são uma política de retenção, **não uma garantia de capacidade para
uma quantidade ilimitada de transições**.

O armazenamento escreve em arquivos binários diários no diretório
/historico_v1. Uma tarefa dedicada consome uma fila de 64 registros (2 KiB).
Cada evento é anexado e fechado; não se reescreve o histórico inteiro.
Um contador de boot é salvo em NVS uma vez por inicialização. O sistema não usa
a PSRAM para guardar o histórico de longo prazo.

LittleFS é montado sem formatação automática de dados existentes. Somente se
a partição inteira estiver apagada (todos os bytes 0xFF), o firmware a inicializa.
Se contiver outro sistema de arquivos ou dados que não puder montar, mostra
particao_existente_nao_montada e não os apaga. Corrija isso conscientemente antes
de exigir coleta persistente; não use Erase All Flash indiscriminadamente.

## Retenção móvel

Ao mudar o dia local, a tarefa remove arquivos com data anterior a hoje menos
89 dias. Em execução normal verifica a mudança aproximadamente a cada segundo,
podendo aguardar uma operação de arquivo em andamento. Portanto, no início do
91º dia, os arquivos do primeiro dia saem da janela.

Após um período desligado, a limpeza é feita quando houver horário válido.
A exportação valida a janela de 90 dias mesmo que a limpeza física ainda esteja
em andamento. Se um arquivo expirar durante a exportação, ela é interrompida;
inicie outra com as datas atualizadas. Exclusão de arquivos não é apagamento
seguro dos bytes residuais da flash.

## Falta de espaço e erros

**Não se apagam dias ainda dentro dos 90 dias para abrir espaço.** Se o limite
ou a reserva de espaço forem atingidos, o monitoramento continua, mas eventos
novos podem não ser salvos. O painel mostra cheio_preservando_90_dias e o
contador de perdas. Exportar, por si só, não libera espaço: a retomada ocorre
quando a expiração de dias liberar espaço.

A fila também pode perder eventos se a tarefa não acompanhar o produtor.
Quando volta a conseguir escrever, registra perda_registros. A contagem ainda
não gravada é volátil: uma queda de energia pode impedir conhecer a quantidade
exata perdida, mas o novo evento reinicio continua delimitando a interrupção.
Não se devem apresentar períodos com perdas como histórico completo.

## Reinício, relógio e integridade

No boot, a tarefa percorre o histórico, verifica CRC e recupera a sequência
mais alta entre os registros íntegros retidos. A sequência é auxiliar;
use também boot e segundos_desde_boot para ordenar e interpretar os eventos.
Se todos os arquivos antigos já desapareceram, a sequência pode recomeçar.

Uma cauda parcial ou inválida de arquivo datado é preservada em segmento
separado; as gravações seguintes usam um novo arquivo íntegro. O CSV sinaliza
registro_corrompido ou cauda_incompleta, em vez de transformar esses bytes em
uma medição. Erros em arquivo sem data não provocam apagamento automático.

Antes da sincronização, eventos necessários podem ser guardados com utc=0
e horário vazio. Quando houver relógio, esses arquivos recebem uma data de
retenção. **Essa data não é a data comprovada do evento.** O campo dia_retencao
identifica a organização do arquivo, e não deve substituir um horário ausente.
Esses registros ficam disponíveis na data em que puderam ser associados ao
calendário; sem relógio válido não é possível aplicar retenção cronológica exata.
O evento relogio fornece uma âncora UTC/tempo monotônico para o mesmo boot.
Os dias sem horário não são inventados nem atribuídos retroativamente com certeza.

O sistema depende de horário correto para excluir dias. Um grande erro do relógio
para o futuro pode expirar dados indevidamente; confirme NTP no ensaio real.
As fotografias e as tabelas de treinamento não são tocadas.

## Durações calculadas ao encerrar intervalos

O firmware calcula a duração uma única vez, quando termina um intervalo de
ocupação ou consumo. Não há contador contínuo na interface. Os eventos
`duracao_ocupacao` e `duracao_consumo` acrescentam um registro de 32 bytes por
intervalo encerrado, com início, fim e duração. O formato binário anterior é
preservado, e os arquivos antigos continuam legíveis; não há cálculo retroativo
automático para eventos gravados por versões anteriores.

Dentro do mesmo boot, a duração usa tempo monotônico. Entre boots, usa UTC
persistido e aguarda sincronização. Perda de sinal e configuração não encerram
sessões: ocupação termina ao confirmar livre; consumo, ao confirmar abaixo do
limiar. São intervalos independentes. Início e estado são persistidos em NVS
nas transições e na obtenção da âncora UTC, com checksum e repetição de falhas.
Não há escrita por segundo. Após reboot, a recuperação assume continuidade
até mudança confirmada; mudanças físicas durante a interrupção são desconhecidas.

Se a primeira observação já for ativa, o início real é desconhecido e a duração
é parcial desde essa observação. As durações correspondem às decisões do sistema,
não ao instante físico exato da passagem. Registros antigos não são reconstruídos.
Veja [regras e ensaios](SESSOES_E_DIAGNOSTICO.md).

As colunas adicionais são `duracao_segundos`, `inicio_utc` e `parcial` (0/1).
O fim está em `utc` / `horario_utc_menos_3`. Essas três colunas ficam vazias em
outros eventos. UTC zero indica horário desconhecido. Um intervalo iniciado
antes do período selecionado pode aparecer inteiro no dia do encerramento;
não é um total recortado ao período exportado. Não some resumos e eventos de
estado como se fossem intervalos diferentes.

Somente para interpretar registros das versões antigas (que encerravam por perda de sinal):

1. Ordene por boot e segundos_desde_boot; use sequência para desempatar.
   Arquivos de recuperação podem fazer o CSV vir fora da ordem dos eventos.
2. Abra um intervalo quando um campo ganha uma medição conclusiva.
3. Uma mudança desse campo encerra o intervalo anterior e inicia outro.
   Um fim_observacao encerra apenas os campos indicados em detalhe.
4. continuidade confirma o estado; não inicia outra ocupação.
5. Não atravesse reinícios, perdas ou corrupção assumindo continuidade.
   A falta de energia ocorreu em algum momento após a última confirmação;
   não se conhece necessariamente seu instante exato.
6. Calcule diferenças com segundos_desde_boot dentro do mesmo boot, para que
   uma correção do relógio civil não produza duração negativa ou artificial.
7. Se o intervalo começou antes da janela exportada, seu início completo é
   desconhecido. Use apenas a parcela observada no CSV e sinalize essa limitação.

Campos do CSV:

| Campo | Conteúdo |
|---|---|
| sequencia | Ordenação auxiliar dos registros |
| utc | Segundos Unix; 0 significa horário indisponível |
| horario_utc_menos_3 | Horário legível, ou vazio |
| boot | Identificador da inicialização |
| segundos_desde_boot | Tempo monotônico em segundos, sem wrap de millis a 49 dias |
| evento | Tipo descrito acima |
| ocupacao / consumo | Apenas estados conclusivos; vazio quando ausentes |
| modo_corrente | ac ou dc nos registros de estado/configuração e duração de consumo |
| campos_validos | Bits: 1 ocupação, 2 consumo; 3 ambos |
| detalhe | duração: segundos; reinicio: motivo de reset; fim_observacao: máscara de campos encerrados; perda: quantidade; configuracao: limiar em mA; relogio: UTC anterior |
| contexto | duração: UTC inicial; demais eventos: hash da configuração; em reinicio, sequência anterior encontrada |
| dia_retencao | Dia do arquivo no calendário UTC−3 |
| duracao_segundos / inicio_utc / parcial | Resumo do intervalo, apenas nos eventos de duração |

## Validação

Testes em computador exercitam o código real de calendário, CRC, arquivos e
seleção de eventos com flash/hardware simulados. Incluem dia 91, ano bissexto,
meia-noite UTC−3, cauda parcial, capacidade, não gravar estados inconclusivos,
preservar sessões em falhas de leitura, encerramento independente, recuperação NVS e reinício.

O JavaScript real da exportação é testado com HTTP simulado: paginação, repetição
sem duplicar linhas, cancelamento, falha e intervalo inválido.

Ainda é necessário ensaio físico de coexistência: escrita na flash pode atrasar
a amostragem elétrica. Observe taxa, atrasos, memória e eventual alternância de
validade durante as gravações; os testes em computador não medem isso.
Teste também reinício durante gravação/exportação, retorno do NTP e recuperação
do histórico. Não foi realizado teste físico de 90 dias.

Mantenha a mesma partição e evite apagar a flash ao regravar, para preservar os
arquivos. Guarde CSVs fora da ESP antes de qualquer manutenção de armazenamento.
