# Câmera, CNN, corrente e Telegram em uma ESP32-S3

> Guia do sensor integrado ao MonitorVagaCNN. Revisão documental: 28/11/2026. Trechos datados registram a evolução da aquisição. Para o envio vigente, usar [FILA_TELEGRAM.md](FILA_TELEGRAM.md).

## Marco anterior

Commit **2895916**, tag **marco-cnn-telegram-antes-corrente-20261103**: câmera,
CNN treinada, coleta e Telegram antes desta integração. Credenciais e imagens
de campo não foram incluídas. Cópia adicional: MonitorVagaCNN_antes_corrente.txt.
O ensaio isolado disponível no repositório está em [ESP32S3_Corrente_WiFi](../ESP32S3_Corrente_WiFi/LEIA-ME.md).

## Ligação e configuração

O sketch de origem foi desenvolvido para ESP32-WROOM, com entrada no GPIO32.
No **ESP32-S3 N8R2/N16R8**, a entrada adotada é **GPIO16 (ADC2_CH5)**.
Conecte a saída analógica do sensor a GPIO16 e o GND do sensor ao GND da ESP.
O ADC2 também é usado pelo Wi-Fi; a leitura oneshot possui proteção no driver,
mas a taxa e a validade das amostras devem ser verificadas com Wi-Fi e câmera
ativos. Referência: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/adc/adc_oneshot.html
Preservada a hipótese do sketch de origem: **HSTS023R de 200 A, saída
2,5 V ± 625 mV, uma passagem do condutor, sem divisor**. Confirme a variante
e mantenha a alimentação correta do sensor conforme seu datasheet.
Não conecte rede de 220 V ao GPIO ou GND da placa; a entrada recebe somente
o sinal analógico isolado do sensor. A instalação no quadro deve ser feita
por pessoa qualificada.

GPIO32 não é uma entrada ADC equivalente no S3. ADC1 evita o compartilhamento
do ADC2 com o Wi-Fi. Referência: [documentação da Espressif sobre ADC no S3](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32s3/api-reference/peripherals/adc.html).
A faixa útil do ADC e a margem de saturação do firmware limitam a medição;
**não se promete medir toda a faixa nominal de 200 A sem condicionamento**.
O firmware rejeita amostras abaixo de 200 mV ou acima de 3000 mV, como no
sketch de origem. Uma saída fora dessa faixa não é interpretada como corrente zero.

1. Abra MonitorVagaCNN.ino na Arduino IDE, com o mesmo modelo_vaga.h
   e secrets.h; use as opções N8R2 ou N16R8 e bibliotecas descritas no [LEIA-ME](LEIA-ME.md).
2. Grave a ESP. Abra seu IP no roteador, com a mesma senha do painel.
3. Na seção **Sensor de corrente**, deixe **AC RMS** para a entrada do
   carregador. DC é apenas uma opção para ensaios de bancada.
4. Após estabilizar o sensor, com **corrente realmente zero**, clique em
   **Calibrar SEM corrente**. Aguarde ao menos cinco segundos
   (três segundos de espera mais 2.000 amostras).
   O comando z no Serial0, a 115200 baud, faz a mesma calibração.
5. Ajuste o limiar comparando espera/recarga com um instrumento de referência.
   O valor inicial de 1 A é uma configuração de partida, não uma calibração
   validada para este sensor/carregador.

Modo, limiar e a **última calibração válida (zero e residual)** persistem em NVS.
Na primeira gravação desta versão será necessário calibrar uma vez, pois versões
anteriores não salvavam o zero. Depois disso, reiniciar não exige recalibração.
O botão e o comando `z` continuam disponíveis para recalibrar sem corrente.
A restauração verifica versão, GPIO, sensibilidade, valores e CRC. Se os dados
forem incompatíveis ou corrompidos, a calibração será solicitada novamente.
A corrente não é restaurada: o sistema aguarda uma janela nova de amostras.
Uma calibração rejeitada não sobrescreve a última válida armazenada. Uma falha
de gravação é sinalizada no painel/Serial; nessa situação, a calibração nova
vale apenas no boot atual. Há uma tentativa de gravação por calibração concluída,
nunca por amostra. Para repetir uma tentativa de gravação, recalibre.
Recalibre se mudar sensor, alimentação, condicionamento ou observar desvio do zero.
Calibrar com corrente pode absorver corrente DC no zero ou elevar o residual
AC e mascarar atividade; o programa não consegue garantir que o circuito esteja
sem corrente só a partir da média da tensão.

## Funcionamento

- Uma tarefa dedicada, prioridade 2 no core 1, amostra aproximadamente a 1 kHz.
  A câmera continua no core 0. Rede/Telegram permanecem nas rotinas existentes.
- Cada janela contém 1.000 amostras. Mantidos Welford, média/DC, AC RMS
  e RMS total do programa recebido. Não há buffer de mil floats.
- Publicação protegida por seção crítica; o painel não acessa uma janela incompleta.
- A taxa real, intervalos atrasados, maior intervalo e idade aparecem no JSON.
  A aquisição completa e publica cada janela, sem reiniciá-la ou descartá-la
  por atraso, taxa baixa ou intervalo longo. Esses tempos são diagnóstico.
  `janelas_descartadas` permanece por compatibilidade, agora sem incrementos.
  Assim como no sketch original, a calibração verifica a faixa elétrica e a
  média de 2300 a 2700 mV, sem os filtros adicionais de tempo.
  O RMS continua sendo calculado pelas amostras; uma cadência irregular pode
  alterar sua exatidão e deve ser comparada com instrumento no ensaio de campo.
  Uma leitura fora da faixa invalida aquela janela; a próxima janela saudável
  recupera a medição. Não publica saturação no meio de uma janela interrompida.
  Para decisões de consumo, leituras com quatro segundos ou mais, saturadas,
  não calibradas ou não finitas continuam inválidas e não significam corrente zero.
- AC usa o maior entre o limiar configurado e duas vezes o residual da calibração.
  DC usa o módulo da corrente média e o limiar configurado.
- Três janelas novas acima do limiar confirmam consumo_detectado.
  Três abaixo de 80% do limiar confirmam abaixo_do_limiar.
  Na faixa intermediária mantém o estado confirmado; sem estado anterior,
  permanece inconclusivo. Repetir a mesma leitura no painel não conta como janela.
- Não cria outro servidor nem outra rede Wi-Fi. Configuração Wi-Fi e autenticação
  são as do firmware principal, não as do sketch autônomo.
  O painel reaproveita o tema escuro, ilustração animada e gráfico do original,
  junto das seções de câmera e coleta. A animação acompanha a decisão da ESP;
  o gráfico guarda até 120 janelas distintas recebidas pelo navegador e é
  preservado ao perder a comunicação, sem acrescentar pontos repetidos.
  Não mantém esse gráfico na ESP.
  O LED de GPIO2 do sketch original não foi incorporado.

## Telegram

A deduplicação agora considera **vaga + consumo**. Assim, iniciar ou interromper
consumo pode gerar nova mensagem mesmo com a vaga ainda ocupada.
A estabilidade visual é de 10 s para ocupada, 60 s para livre e 120 s para
inconclusiva no formato Teste. Mudanças de consumo usam três janelas e não
reiniciam esse temporizador visual. Falhas e tentativas de entrega seguem
[FILA_TELEGRAM.md](FILA_TELEGRAM.md); TELEGRAM.md é um registro histórico.
Reiniciar permite reenviar o estado. O formato padrão omite vagas inconclusivas;
o formato teste mantém os detalhes para diagnóstico.
O valor e idade da leitura elétrica acompanham a foto. A leitura elétrica
é próxima ao instante de montar o aviso, **não sincronizada com a exposição**.

Os termos são deliberadamente consumo_detectado, abaixo_do_limiar e
inconclusivo: corrente não mede o estado da bateria. Ainda não há decisão
automática de infração, tolerância de permanência ou confirmação de carga concluída.
Falha ou falta de calibração do sensor não impede a análise da câmera:
a mensagem informa ocupação com consumo inconclusivo.

## Validação e roteiro na placa

### Diagnóstico de câmera lenta e agendamento (05/11/2026)

A fotografia do painel é uma captura manual: carrega ao abrir a página e ao
clicar em Atualizar foto. Uma foto imóvel não prova que parou a aquisição;
acompanhe o contador quadro/frame ou as linhas `[DECISAO]`.

O sensor permanece no core 1, prioridade 2, e a câmera no core 0, prioridade 1.
Telegram e histórico continuam sem afinidade fixa. Ao perder o período de 1 ms,
o sensor agora executa um bloqueio real de pelo menos um tick; não tenta recuperar
o atraso em ciclos sem espera que podem privar o loop (prioridade menor) de CPU.
Em cadência normal, continua usando delayUntil. Se ADC/rede demorarem demais, a
taxa medida poderá cair; os tempos são agora apenas diagnóstico da aquisição.
A captura é agendada antes do atendimento HTTP, evitando que um cliente lento
adie o disparo que já estava devido.

A linha `[DIAG]` sai a cada dez segundos, se o loop estiver executando:

- `capturas`: tentativas iniciadas na tarefa da câmera, não fotos publicadas.
- `falhas`: falhas comunicadas pela captura; consulte a etapa/motivo.
- `ocupada` / `em_captura_ms`: tarefa de câmera em andamento e sua duração.
- `auth_bloqueada`: acesso interrompido após rejeição de autenticação.
- `loop_max_ms`: maior intervalo entre passagens do loop desde o boot.
- `painel_max_ms`: maior duração do atendimento HTTP desde o boot, incluindo
  eventuais preempções; não representa utilização de CPU.
- `adc_max_us`: maior duração de uma chamada de leitura ADC desde o boot.
- `cessoes_sensor`: quantidade de esperas explícitas após perder o prazo.
- `adc_leituras`: quantidade de leituras ADC efetuadas.
- `rssi`: sinal Wi-Fi em dBm.

Parte desses dados também aparece em `diagnostico` no JSON do painel.
Compare incrementos entre linhas: máximos são acumulados e um pico isolado
não prova congestionamento persistente. A condição de falta de cessão foi
reproduzida em teste de agendamento; ainda não foi comprovada como causa de
lentidão nesta placa. O GPIO16 é ADC2; afinidade de núcleo não elimina o
compartilhamento de recursos de hardware com Wi-Fi.

Para ensaio: observe o contador por um minuto com painel aberto, depois feche
o painel e acompanhe o Serial por um minuto. Se o contador cresce mas a foto
não muda, verifique Atualizar foto. Se tentativas param, verifique bloqueio de
autenticação, Wi-Fi, ocupada e atraso do loop. Tentativas crescendo com falhas
apontam para captura/transporte; os tempos e motivos indicam a próxima análise.

Desde 05/11/2026, a corrente usa `/api/corrente/status`, uma rota leve sem o
mutex da imagem, consultada uma vez por segundo, sem requisições sobrepostas.
Uma falha no status geral da câmera não limpa a corrente. Uma falha HTTP breve
na rota do sensor conserva a leitura recente com aviso. Após quatro segundos
de idade da amostra (incluindo transporte), ou em uma janela inválida, mantém
o último valor válido com a identificação **ÚLTIMA MEDIÇÃO VÁLIDA** e aviso de
que não representa leitura atual. O estado fica inconclusivo; não confirma
recarga com esse valor retido. Sem valor anterior, mostra traços.
Ajustar a escala não renova a idade. Ao recalibrar, limpa os valores anteriores.
O gráfico não adiciona pontos duplicados para uma mesma janela.

O sketch original consultava a cada segundo e não descartava janelas por
qualidade temporal. A simplificação remove esses descartes do integrado.
Mantém GPIO16, calibração persistente, RMS, três janelas de confirmação,
histerese e limiar considerando ruído. A causa de leituras fora da faixa não
foi comprovada em hardware; esta alteração não pretende ocultá-las ou corrigi-las
por software, mas elimina a interrupção adicional causada pelos descartes.

Os testes de software usam a tarefa de aquisição real com ADC/relógio simulados:
zero, sinal AC de 10 A RMS com componente DC de 2 A, cálculo RMS, confirmação
por janelas distintas, histerese, residual, saturação e amostragem irregular.
O teste do Telegram inclui mudança de consumo mantendo a ocupação.
Isso não comprova exatidão elétrica ou coexistência temporal no hardware.

Na placa, conferir:

1. Antes de calibrar: consumo inconclusivo; câmera, painel e coleta continuam.
2. Calibração sem corrente; comparar residual e taxa com sensor autônomo.
3. Cargas conhecidas, primeiro sem e depois com câmera/Telegram/coleta ativos:
   comparar corrente com instrumento, observar hz, atrasos,
   maior_intervalo_us, memória e eventuais resets.
4. Acionar/desacionar carga, conferir três janelas, histerese e mensagem.
5. Desconectar o sinal do sensor: observar comportamento; ADC flutuante
   não é diagnóstico garantido de desconexão.
6. Reiniciar: ROI, modelo e última calibração válida preservados.
7. Interromper a comunicação: último número permanece sinalizado, sem novos
   pontos no gráfico; ao retornar, cada janela válida atualiza o mostrador.

Endpoints novos: POST /api/corrente/config (modo=ac|dc, limiar)
e POST /api/corrente/calibrar, ambos protegidos pela autenticação do painel
e X-Vaga-Token. GET /api/status inclui objeto corrente.
