# Validação da infraestrutura CNN — 27/10/2026

> REGISTRO HISTÓRICO — ensaio de infraestrutura de 27/10/2026, anterior ao treinamento local. As afirmações de ausência de modelo treinado se referem exclusivamente àquela etapa. O estado atual está no [README principal](../README.md); os procedimentos de novos treinamentos estão no [GUIA.md](GUIA.md). O corpo foi preservado como evidência daquele ensaio.

## O que foi verificado

- Primeiro build do sketch na Arduino IDE/CLI, core ESP32 3.3.0, ESP32-S3 N8R2:
  compilação e link aprovados. Build do modo de coleta após os ajustes de transporte:
  1.155.719 bytes de programa (34%) e 64.252 bytes de variáveis globais (19%).
  Esses números não representam as alocações dinâmicas de PSRAM ou latência na placa.
- A mesma fonte final também compilou/linkou numa cópia temporária com os pesos
  do ensaio sintético e inferência ativada: 1.178.231 bytes de programa (35%) e
  64.260 bytes de variáveis globais (19%). Esse binário é exclusivamente de teste
  de compilação; não deve ser gravado como reconhecedor de vagas. O header do
  sketch entregue não foi substituído pelos pesos sintéticos.
- Seis testes automatizados passaram: leitura e formato do dataset, rejeição de
  duplicatas, rejeição de sessões em dois conjuntos, falta de uma classe, cálculo
  de métricas com rejeição, recorte C++ equivalente ao Python e confirmação temporal.
- Treinamento sintético de duas épocas executado com TensorFlow 2.16.1 / Keras
  3.12.4 / NumPy 1.26.4. Exportou modelo, 2.734 parâmetros, relatório e vetores.
- O núcleo C++ extraído do `.ino` foi compilado no computador e comparado com
  Keras em dez entradas. Maior erro absoluto observado: aproximadamente 0,00000003;
  tolerância do teste: 0,0001 (absoluta e relativa).
- Sintaxe JavaScript do painel aprovada pelo Node; scripts Python compilados.
- Notebook tem JSON válido; pacote de Colab contém apenas scripts, sketch sem
  credenciais e imagens de teste. A execução na nuvem não foi realizada.

## O que isso NÃO demonstra

Não foi treinado um reconhecedor de vagas reais: não há dataset local rotulado
disponível para essa etapa. O teste sintético exercita o software, não mede acurácia
no estacionamento. Seus pesos ficam somente em `tmp/`, nunca no sketch entregue.

Não houve upload à placa, medição de tempo de inferência no S3, teste de PSRAM em
operação, consulta à câmera, ensaio do painel com dispositivo nem integração com
Telegram. Esses testes devem seguir o guia, usando as condições reais.

O modelo embarcado por padrão continua `TREINADO=false`; a classificação também
continua `LIBERAR_CLASSIFICACAO=false`. Um vetor de autoteste é exportado com cada
modelo real para conferir o cálculo no hardware após o treinamento.

## Ensaios a executar na placa

1. Coleta: Wi-Fi, ONVIF/Digest, JPEG, resolução informada, seleção e persistência
   de ROI, download do PGM, coleta de ambas as classes em sessões independentes.
2. Falhas: senha incorreta suspende tentativas; perda de rede e imagem antiga
   não produzem estado válido; ROI pequena informa erro; recuperar rede sem reset.
3. Modelo real: autoteste numérico no boot; comparar pontuações no ESP com as
   mesmas entradas no computador; conferir tempos e memória livre.
4. Campo: matriz de confusão, rejeição, novos veículos, sombras, piso semelhante,
   noite se aplicável, obstrução da câmera e latência do filtro de três quadros.
5. Estabilidade: operação prolongada com consultas ao painel e download de fotos,
   verificando se a memória estabiliza e se não ocorrem reinícios.
