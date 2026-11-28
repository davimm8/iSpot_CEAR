# Telegram: eventos preservados e envio manual

> Guia do envio vigente no MonitorVagaCNN. Revisão documental: 28/11/2026. Substitui a lógica histórica de cancelamento descrita em TELEGRAM.md e nos fluxogramas de docs/telegram.

## Horário da legenda

O automático registra o horário da detecção visual que inicia a estabilidade,
antes dos 10/60/120 s, e mantém esse horário na fila e nas tentativas. Para
mudança apenas do consumo, usa o instante da confirmação das três janelas;
para aviso apenas de duração encerrada, o fim do intervalo. Se vaga e consumo
mudarem juntos, prioriza a detecção visual. Não é possível conhecer o instante
físico exato entre duas capturas. A foto é a disponível quando o aviso é aceito,
podendo ser posterior ao horário de detecção. No manual, usa o horário da
última imagem válida. Sem relógio válido na detecção, informa horário não
sincronizado; não substitui depois pelo horário de envio.
O horário que o próprio aplicativo Telegram coloca fora da legenda continua
sendo o de publicação, independentemente desse registro do firmware.

Esta versão substitui o cancelamento por revisão descrito na auditoria
`docs/telegram` do commit 740c00d. Os tempos visuais continuam em 10 s ocupada,
60 s livre e 120 s inconclusiva no Teste. Corrente usa três janelas de confirmação
e não reinicia o tempo visual. Padrão continua sem enviar vaga inconclusiva.

## Avisos automáticos

Cada aviso aceito guarda sua própria cópia JPEG e legenda. A fila é FIFO: o
mais antigo é enviado primeiro. Mudanças de vaga, consumo, ROI, limiares ou
formato posteriores não cancelam nem alteram avisos já aceitos.

A deduplicação compara o estado com o último evento **aceito na fila**, não
com o último entregue. Isso permite capturar novos avisos durante uma transmissão.
No Teste, uma inconclusiva aceita também conta como estado anterior, de forma
que a volta a um estado conclusivo pode gerar outro evento. Consumo inconclusivo
sozinho continua sem gerar mudança confirmada de consumo.

Uma duração completa encerrada nova também pode gerar aviso, como antes.
Durações apenas parciais não disparam sozinhas. A passagem do tempo e variações
de amperagem sem mudança de estado não geram avisos periódicos.

Há até **4 avisos pendentes, incluindo o em transmissão**. As cópias de foto
compartilham limite de **256 KiB**, preservando pelo menos 32 KiB de PSRAM livre
na verificação anterior à alocação. Portanto, fotos grandes podem atingir o
limite antes dos quatro avisos. A fila é RAM e não sobrevive ao reset/desligamento.

Fila cheia ou memória insuficiente recusa a nova preparação, sem apagar avisos
anteriores. O contador de recusas mede tentativas recusadas, não eventos únicos.
O automático volta a tentar enquanto a condição continuar relevante; mudanças
transitórias durante uma saturação da fila podem não ser guardadas. A garantia
é preservar **avisos aceitos**, não uma quantidade ilimitada de eventos nem
transições que não cumpriram a confirmação/estabilidade visual.

## Transporte

- Não há expiração de 60 s nem comparação com a revisão atual para cancelar.
- Sem Wi-Fi ou horário sincronizado, o evento aguarda na cabeça da fila.
- Falhas temporárias são repetidas; após três falhas, a espera passa a pelo
  menos 60 s, respeitando também a espera maior determinada pelo Telegram.
- Falha permanente preserva o aviso e bloqueia a fila neste boot. É necessário
  corrigir a configuração; não há desbloqueio automático. Reiniciar perde a fila.
- Corpo enviado sem confirmação válida continua sendo **entrega incerta**:
  registra contador separado e não repete automaticamente para evitar duplicata.
  Não é possível afirmar entrega garantida ou exatamente uma vez nesse caso.
- Uma falha persistente na cabeça da fila pode impedir os avisos posteriores
  de avançar. Isso preserva a ordem e é mostrado pelo diagnóstico de transporte.

## Botão Enviar agora

1. Exibe pop-up de confirmação. Cancelar não envia nenhuma solicitação.
2. Usa a última imagem válida e recente, sem solicitar nova captura.
3. Usa o formato selecionado e os dados de consumo/duração disponíveis.
4. Dispensa novidade e temporizador automático; permite repetir manualmente
   um estado já comunicado. Não altera a deduplicação dos eventos automáticos.
5. Padrão rejeita vaga inconclusiva; Teste permite. Sem foto válida e recente,
   a solicitação manual é recusada em ambos. Telegram bloqueado também é recusado.
6. HTTP 202 significa **aceito na fila**, não entrega confirmada. O botão fica
   desabilitado durante a solicitação para evitar cliques repetidos.

Endpoint POST `/api/telegram/enviar`, com autenticação do painel,
`X-Vaga-Token` e campo `confirmacao=ENVIAR`. Erros de rede no navegador não
disparam repetição automática; conferir fila/Telegram antes de repetir.

O painel mostra pendentes/limite, entregas confirmadas, entregas incertas,
recusas de preparação e etapa do transporte. O botão não reinicia o sensor,
não apaga a calibração e não altera limites da CNN.

## Validação

`testar_fila_telegram.py` usa as funções C++ reais de publicação, preparação,
formatação e consumo da fila com HTTP/ADC/relógio simulados. Cobre FIFO, cópias
independentes de JPEG, mudanças enquanto há pendências, fila cheia, falta de
memória, falha de enfileiramento, atraso superior a 60 s, mais de três falhas,
entrega incerta, bloqueio permanente e preservação da ordem.
`testar_botao_telegram.cjs` executa o handler JavaScript real: cancelar não
chama a API; confirmar chama uma vez; clique repetido em andamento não duplica.
Esses testes não substituem o ensaio de Wi-Fi e Telegram na placa.
