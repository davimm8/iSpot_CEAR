# Quando o firmware envia ao Telegram

> REGISTRO HISTÓRICO — auditoria de 11/11/2026, commit 740c00d. Os diagramas desta pasta descrevem aquela versão. A fila e o envio manual posteriores estão em [FILA_TELEGRAM.md](../../arduino/MonitorVagaCNN/FILA_TELEGRAM.md).

**Auditoria histórica:** estes fluxogramas representam o commit 740c00d.
A implementação posterior passou a preservar eventos em FIFO e adicionou envio
manual. Consulte `arduino/MonitorVagaCNN/FILA_TELEGRAM.md` para o funcionamento
atual. Não use estes diagramas antigos como descrição da nova fila.

Auditoria de 11/11/2026 do arquivo `arduino/MonitorVagaCNN/MonitorVagaCNN.ino`.
Base Git: `740c00d`. SHA-256 do arquivo analisado:
`2F3C676BFCC2D591FADC2DD99835EE797EE338224CBCA4552D03186A0B432856`.

Este documento descreve o comportamento implementado, inclusive limitações,
e não uma proposta de funcionamento. Não comprova qual versão foi gravada na
placa, suas configurações NVS ou a entrega real de uma mensagem.
O firmware não foi alterado nesta tarefa.

## Arquivos editáveis

- **Fluxo_Telegram.drawio**: abrir no diagrams.net/draw.io. São três páginas com
  caixas e conexões nativas, individualmente editáveis.
- **01_decisao.mmd**, **02_preparacao.mmd**, **03_transporte.mmd**: os mesmos
  grafos como texto Mermaid, editável em editores compatíveis.
- **gerar_fluxogramas.py**: fonte comum que gera os quatro arquivos.

Leia as páginas nesta ordem: **decidir → preparar → transmitir**. Uma saída
“não cria” termina somente a passagem atual do loop, salvo bloqueio permanente.
As verificações voltam a executar; isso não significa que uma revisão concluída
ganhe automaticamente outra tentativa.

## 1. Pré-requisitos e estado visual

O loop chama `atualizarTelegramCNN()` somente se `pronto=true`, após a
inicialização geral. Falhas fatais de configuração, memória, rede ou criação
da tarefa de câmera no setup podem impedir essa condição.

Para avaliar um aviso, são necessárias simultaneamente:

1. `tgPronto=true`: token com mais de 10 caracteres, grupo com mais de 1,
   nenhum começando com `PREENCHA`, fila e tarefa Telegram criadas. Essa
   checagem não prova token, grupo ou permissões corretos no servidor.
2. `tgBloqueado=false`.
3. `modeloOK=true` e `LIBERAR_CLASSIFICACAO=true` — **inclusive no modo Teste**.
4. Acesso imediato ao mutex para copiar a situação; se ocupado, tenta em
   outra passagem do loop, sem esperar nessa chamada.

O código define `visual` pela conjunção exata:

```
amostraValida
E quadro != 0
E idade desde recebidoEm <= 30.000 ms
E idade desde diferenteEm <= 30.000 ms
E Wi-Fi conectado
```

`diferenteEm` é atualizado quando o hash do JPEG muda. Não é identificação de
um novo veículo. Sem `visual`, o estado efetivo usado pelo Telegram é
**inconclusiva**, mesmo que a última classificação tenha sido ocupada.

Para uma classificação conclusiva, a aquisição precisa produzir recorte
válido, modelo treinado/autoteste aprovado, dimensões compatíveis e inferência
bem-sucedida. A pontuação passa pelos limiares ativos e pelo filtro de **três
quadros novos consecutivos com o mesmo candidato**. JPEG repetido não conta
como confirmação adicional. Pontuação ambígua reinicia o filtro. A fase
`confirmando_quadros`, quando `visual=true`, **não gera aviso em nenhum modo**.

Limiares são configuráveis na interface/NVS. Livre: `p < livre`; ocupada:
`p >= ocupada`; entre ambos: inconclusiva. Limites iguais removem a faixa
ambígua, não as inconclusivas por falha ou confirmação temporal.

| Regra | Padrão | Teste |
|---|---|---|
| Livre confirmada | Permitida, depois de 60 s | Permitida, depois de 60 s |
| Ocupada confirmada | Permitida, depois de 10 s | Permitida, depois de 10 s |
| Inconclusiva efetiva | Nunca cria aviso | Permitida depois de 120 s |
| `visual=true` e `confirmando_quadros` | Não cria | Não cria |
| Sem visual válido | Não cria | Pode criar aviso inconclusivo sem foto |
| Imagem válida mas pontuação ambígua | Não cria | Pode criar inconclusiva com foto |

Os tempos são **adicionais ao filtro visual**, não o tempo desde a chegada física
do veículo. Não há reconhecimento de identidade do carro: se A sair e B entrar
sem uma transição de ocupação relevante ser observada, não existe gatilho “carro B”.

## 2. Estabilidade, novidade e revisão são critérios diferentes

### Estabilidade visual

O tempo começa quando surge um candidato permitido. Reinicia se:

- não havia candidato;
- o estado efetivo muda;
- `situacao.geracao` muda, por exemplo ao salvar ROI ou limiares diferentes.

Padrão inconclusivo ou `confirmando_quadros` com visual válido apagam o
candidato e, se havia candidato, incrementam a revisão. A próxima condição
permitida começa nova espera.

**Corrente não reinicia esse tempo.** Uma falha visual que continue como
inconclusiva em Teste não reinicia a espera apenas por mudar o texto do motivo.
Trocar o formato incrementa a revisão, mas não reinicia diretamente o
temporizador nem garante novidade.

### Fórmula N: existe novidade?

O código autoriza avançar quando:

```
N = existe duração completa encerrada ainda não comunicada
    OU NÃO (
       estado efetivo == último estado conclusivo comunicado
       E contexto == último contexto comunicado
       E (consumo atual inconclusivo OU consumo atual == último consumo comunicado)
    )
```

“Duração completa” significa `parcial=false` e ID diferente do ID comunicado,
para ocupação ou consumo. Uma **duração parcial não dispara sozinha** um aviso.
Ela pode acompanhar outra mensagem.

O contexto é um hash da ROI, câmera/host, perfil, ID do modelo, grupo e token.
**Os limiares CNN e o formato não fazem parte desse hash.** Salvar limiares
incrementa a geração e invalida a decisão anterior, mas, se o resultado novo
for o mesmo, isso não garante reenvio por novidade. O ID do quadro, a pontuação
variando dentro do mesmo estado, a amperagem e a duração crescente não são
novidade por si sós.

### Revisão e liberação de tentativa

Além de N e da estabilidade, exige:

- `tgConcluido != tgRevisao`: aquela revisão ainda não foi finalizada;
- `tgOcupado=false`: nenhum aviso reservado/em fila/em transmissão;
- pelo menos **2 s** desde a última tentativa de preparação;
- reserva atômica do envio bem-sucedida.

A revisão muda quando o candidato visual é criado/alterado, quando é apagado
pelas condições acima, ao mudar formato/limiares e, sem envio em andamento:

- quando um estado de consumo **conhecido** difere de `consumoCandidato`;
- quando aparece ID novo de duração completa observado pelo publicador.

As mudanças de consumo/duração não reiniciam a espera visual. Não cancelam
envio em andamento: são reavaliadas depois. Uma oscilação temporária para
consumo inconclusivo não cria revisão por esse ramo. O critério é comparado ao
candidato guardado, não é um gatilho genérico para toda oscilação.

**Nova revisão não basta: N e todas as demais condições continuam obrigatórias.**
Após revisão finalizada por falha, esperar minutos ou recuperar Wi-Fi/NTP não
libera, sozinho, outra tentativa dessa revisão.

## 3. Preparação da foto e mensagem

Se `visual=true`, a foto é obrigatória nesse caminho:

- `0 < jpegBytes <= 262144` bytes;
- alocação da cópia em PSRAM bem-sucedida;
- mutex imediato disponível;
- quadro, geração e estado iguais aos da situação copiada, com amostra válida;
- cópia concluída e entrada na fila bem-sucedida.

Falha em qualquer etapa libera os recursos/reserva. O aviso não foi entregue
nem marcado concluído; a preparação pode voltar a ser tentada, respeitando os
2 s. Não há fallback automático para texto se faltou memória para uma foto.
Com `visual=false`, o caminho permitido é Teste inconclusivo e dispensa foto.

Montar duração, detectar consumo ou manter painel aberto não é pré-requisito
adicional. Os valores/legenda são uma fotografia do momento da preparação,
não são atualizados continuamente durante as tentativas HTTPS.

## 4. Transporte: enviar não é o mesmo que confirmar entrega

O aviso tem validade de **60 s desde sua criação**, não desde o início da
estabilidade de 10/60/120 s. A tarefa só inicia nova tentativa se:

- idade < 60 s;
- revisão do aviso igual à revisão atual;
- sem bloqueio permanente;
- Wi-Fi conectado;
- `time(nullptr) >= 1700000000`;
- espera de transporte encerrada.

Wi-Fi, relógio ou espera pendentes são reavaliados a cada 250 ms. A espera é
compartilhada pela tarefa: **4 s após sucesso**; em falha, normalmente **5 s**;
HTTP 429 com resposta reconhecida usa `retry_after` positivo, limitado a
86400 s e acrescido de 1 s, ou 60 s quando ausente/inválido. Uma espera longa
pode consumir toda a validade do aviso, antes de uma segunda tentativa.

O transporte chama `sendPhoto` com foto ou `sendMessage` sem foto. Usa TLS com
certificado raiz, timeout HTTP configurado de 5 s e verificações de prazo de
20 s na escrita/leitura. O orçamento de 20 s não deve ser interpretado como
prazo rígido de cada operação interna bloqueante.

| Resultado | Ação implementada |
|---|---|
| HTTP 200, corpo completo, JSON com `ok=true` | Incrementa entregas confirmadas e registra aviso comunicado |
| Corpo inteiro enviado, mas sem confirmação interpretável | Registra comunicado para deduplicar; etapa `entrega_incerta_sem_reenvio`; não incrementa sucesso |
| Resposta interpretável com HTTP 400–499, exceto 408/429 | Bloqueia Telegram neste boot; não há desbloqueio automático nem botão implementado |
| Outra falha e menos de 3 tentativas | Aguarda e tenta de novo se aviso continuar válido |
| Terceira falha | Finaliza a revisão, sem repetição infinita |
| Aviso com 60 s, revisão substituída ou bloqueio | Sai do ciclo e finaliza a revisão do aviso descartado |

Para considerar 429 ou erro permanente, a implementação precisa ter lido a
resposta completa e interpretado JSON com campo booleano `ok`. Sem isso, um
corpo já transmitido pode cair em “entrega incerta”, em vez do tratamento por
código HTTP. Falha antes de enviar o corpo inteiro não é marcada incerta.

Ao sair, libera foto, atribui `tgConcluido=a.revisao` e limpa `tgOcupado`.
O teste de validade/revisão ocorre entre tentativas: mudar estado ou completar
60 s **não aborta imediatamente uma chamada HTTPS já em curso**. Ela pode
terminar; a etapa pode depois ser sobrescrita por `aviso_expirado`.

## 5. O que fica lembrado e o que não precisa estar satisfeito

Sucesso **ou entrega incerta** registra os IDs de duração incluídos. Para aviso
conclusivo, registra estado/contexto e consumo conhecido; um consumo
inconclusivo no mesmo contexto preserva o consumo anteriormente comunicado.
Aviso inconclusivo não substitui o último estado conclusivo comunicado.
Por isso recuperar a mesma vaga após falha visual normalmente não reenvia foto.

Essa deduplicação e os bloqueios de envio são RAM: reiniciar permite avaliar
o primeiro estado novamente, após as confirmações. Reinício não é garantia de
mensagem imediata. Não existe trava de seis horas nessa versão.

**Não são exigências gerais para enviar a ocupação:**

- corrente estável, calibrada, válida ou indicando carregamento;
- aguardar 120 s de corrente;
- duração de ocupação/consumo conhecida ou completa;
- histórico em flash funcionando, exportação ou espaço para guardar fotografias;
- navegador, coletor ou computador abertos;
- nova foto por identidade de veículo;
- amperagem diferente ou todos os indicadores do painel verdes em todo instante.

O estado de consumo conhecido usa três janelas novas, limiar efetivo (AC: maior
entre configurado e duas vezes residual; DC: módulo da média) e histerese:
ativo em `>= limite`; inativo em `< 0,8 * limite`; na banda intermediária
preserva estado confirmado. Isso prepara o dado de consumo e suas transições,
**não condiciona o envio visual a um consumo conhecido**.

## 6. Exemplos de decisão

| Situação | Resultado esperado pelo código |
|---|---|
| Primeiro estado ocupado confirmado, modelo e transporte operantes | Após 10 s visuais, prepara; entrega depende do transporte |
| Livre confirmada por 59 s | Ainda não prepara |
| Corrente inválida, vaga ocupada estável e ainda não comunicada | Pode enviar ocupação; consumo indisponível |
| Só amperagem varia, estado de consumo permanece o mesmo | Não gera novidade por amperagem |
| Vaga já estável, consumo conhecido muda e não há envio em curso | Pode gerar aviso sem reiniciar os 10/60 s; exige novidade e revisão liberada |
| Mesma vaga/consumo/contexto, apenas tempo passando | Não envia periodicamente |
| Vaga inconclusiva no Padrão, mesmo com duração completa pendente | Não envia: filtro do formato vem antes |
| Inconclusiva no Teste por 120 s, modelo habilitado | Pode criar; ainda depende de revisão, fila, relógio e rede |
| Perde Wi-Fi e cria inconclusiva no Teste | Pode criar após estabilidade, mas não transmitir sem Wi-Fi; aviso pode expirar |
| Duração apenas parcial se encerra, sem outra mudança relevante | Não dispara sozinha |
| Todas as linhas verdes, foto não pôde ser copiada | Não entra na fila; tabela não garante entrega |
| Três falhas sem novidade de revisão depois | Mesma revisão não é repetida indefinidamente |

## Rastreabilidade

Funções auditadas: `setup`, `loop`, `capturarEAnalisar`, `confirmar`,
`contextoTelegram`, `iniciarTelegramCNN`, `atualizarTelegramCNN`,
`enviarTelegramCNN`, `tarefaTelegramCNN`, `registrarAvisoTelegram`,
`atualizarAtividadeCorrente`, `atualizarIntervalo`, `formatarTelegramPadrao`,
`anexarDuracoesTelegram`, além dos handlers de ROI, limiares e formato.
O SHA-256 acima fixa a versão: novas alterações exigem revisar estes diagramas.
