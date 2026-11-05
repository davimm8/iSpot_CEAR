# Leitor de corrente independente — ESP32-S3 N8R2

Adaptação direta de `ESP32_Corrente_WiFi/ESP32_Corrente_WiFi.ino`, feita em
05/11/2026. O original e o firmware integrado MonitorVagaCNN foram preservados.
Este sketch serve para testar o sensor isoladamente, sem câmera/CNN/Telegram.

## Alterações em relação ao WROOM

- Entrada analógica: GPIO32 -> **GPIO16 (ADC2_CH5 na S3)**.
- Console: `Serial0`, pela porta **USB-UART**, a 115200 baud.
- LED externo do GPIO2 desabilitado (`PIN_LED=-1`): o LED RGB da S3 não é
  equivalente ao LED simples do WROOM.
- Organização nas seis seções solicitadas, mantendo as funções originais.
- Indicação do pino atualizada no painel.

A tarefa de aquisição é idêntica à original: `analogReadMilliVolts`, 12 bits,
atenuação de 11 dB, período de aproximadamente 1 ms, janelas de 1000 amostras,
2000 amostras na calibração após 3 segundos de estabilização, média e variância
de Welford, AC RMS, DC e RMS total. Mantidos sensibilidade de 3,125 mV/A,
uma passagem, sem divisor, calibração de zero e limites de validade originais.
Não há correção artificial ou supressão dos valores de corrente.

O GPIO16 pertence ao ADC2. Sua leitura usa o modo oneshot do Arduino;
o ADC2 compartilha recursos com Wi-Fi. A compilação não comprova estabilidade
da aquisição: conferir taxa, tensão e resposta com o sensor real e Wi-Fi ativo.

## Gravar e usar

1. Abra `ESP32S3_Corrente_WiFi.ino` na Arduino IDE (core ESP32 3.3.0).
2. Placa: **ESP32S3 Dev Module**; Flash: **8 MB**; partição: **Default 8MB**;
   PSRAM: **QSPI PSRAM**; CPU: 240 MHz. Não é necessária biblioteca extra.
3. Conecte o cabo à porta **USB-UART**, selecione a COM correspondente e grave.
   Não é necessário apagar toda a flash. Este teste substitui o programa em
   execução na placa; para voltar ao integrado, grave novamente MonitorVagaCNN.
4. Saída analógica do sensor no **GPIO16** e GND comum. Use a alimentação
   prevista para seu sensor; o sinal é a versão 2,5 V +/- 0,625 V.
5. Abra o Monitor Serial a **115200 baud**. `i` mostra os acessos;
   `z` inicia a calibração **sem corrente**. Calibre a cada inicialização.
6. Conecte o computador/celular à rede **ESP32-Corrente**, senha **Corrente32!**.
   Abra **http://192.168.4.1**, usuário **admin**, senha **Corrente32!**.
   Pode configurar o roteador no próprio painel, como no original.
7. Aguarde estabilizar e clique **Calibrar SEM corrente**. Mantenha corrente
   zero por pelo menos cinco segundos. Só então aplique a carga para comparar.
8. Para o circuito AC do carregador, observe **AC RMS**; a média DC pode ficar
   próxima de zero mesmo com corrente alternada. O gráfico mostra leituras RMS,
   não a forma de onda de 60 Hz. Antes da calibração, o Serial já mostra mV.

Se continuar sem responder, registre a tensão em mV mostrada antes e depois
de aplicar carga, AC RMS, residual de calibração e taxa de amostragem. O sensor
deve envolver apenas um condutor do circuito medido: ida e volta juntas podem
cancelar o campo. Não altere fiação de rede energizada.

## Verificação

A geração da adaptação comparou integralmente a função `tarefaSensor` com o
original: aquisição, calibração e cálculos foram preservados sem alteração.
Validação em bancada com sensor/carga reais ainda é necessária.
