# MonitorVagaCNN — ESP32-S3 N8R2 / N16R8 / Arduino IDE

> Guia de operação do firmware MonitorVagaCNN. Revisão documental: 28/11/2026. O modelo versionado está treinado; o estado geral e as limitações estão no [README principal](../../README.md).

O firmware inclui o modelo local treinado `cnn_v2_183_bf9f1676f6e8629a`, com entrada
96 × 183 e classificação habilitada. A utilização em outro enquadramento exige
avaliação e, quando necessário, novo treinamento. O marcador sem pesos pertence
à etapa inicial documentada em [VALIDACAO.md](../../treinamento_vaga/VALIDACAO.md).

## Escopo

- Limiares de operação ajustados em 04/11/2026: livre se `p_ocupada < 0,30`,
  inconclusiva entre `0,30` (inclusive) e `0,85` (exclusive), ocupada se
  `p_ocupada >= 0,85`. Permanecem as três imagens de confirmação e os tempos
  de estabilidade do Telegram. O ajuste não altera os pesos nem constitui uma
  nova avaliação de acurácia. Os limiares podem ser alterados e salvos no painel; valores persistidos prevalecem sobre os iniciais do modelo. Ao substituir `modelo_vaga.h` por outro exportado
  do treinamento, confira os limiares, pois o arquivo contém esses valores.

- Histórico persistente de 90 dias e exportação CSV por período:
  [capacidade, recuperação e interpretação das durações](HISTORICO.md).
  Não armazena fotografias nem classificações inconclusivas.

- Região bloqueada por padrão: abra Configurações avançadas da região, digite
  ALTERAR para desbloquear, selecione e confirme ao salvar. Cancelar ou fechar
  essa seção restaura a região salva. A API também exige a confirmação explícita.
  Alterar o recorte exige revalidar o modelo; não apaga os pesos.
- Coleta manual: baixa o JPEG original que já está exibido, sem retângulo,
  para os downloads do navegador. Não solicita outra captura nem grava na ESP.
  O nome usa o horário UTC em que essa foto foi carregada no navegador,
  não o horário de exposição da câmera. Uma atualização de foto que falha mantém
  o quadro anterior disponível para baixar. O botão fica desabilitado sem imagem.
  Este botão salva somente JPEG; pares JPEG/PGM/JSON continuam no coletor automático.
- Formatos padrão/teste do Telegram configuráveis no painel; veja TELEGRAM.md.

- Medição HSTS023R na mesma ESP32-S3, painel e Telegram:
  [ligação, calibração e ensaio integrado](CORRENTE.md).

- Coleta automatica controlada pelo painel, com coletor Python no computador:
  [instrucoes](../../treinamento_vaga/COLETA_AUTOMATICA.md). Salva JPEG original e
  PGM do mesmo quadro, sem rotulo, para revisao posterior. Nao armazena dias de fotos na ESP.

- Câmera iM1 por ONVIF, autenticação Digest já utilizada no projeto e JPEG até HD.
- Seleção de uma ROI, persistência própria, download da entrada da CNN para coleta.
- CNN binária para ocupação, rejeição por pontuação intermediária e confirmação
  em três JPEGs consecutivos distintos (hash distinto não prova exposição distinta).
- Painel e `/api/status` com resultado, pontuação, resolução, tempos e memória.
- Erros de câmera e imagens antigas geram `inconclusiva`. Rejeição de credenciais
  suspende as tentativas até reiniciar, evitando insistir em uma chave incorreta.
- Não identifica LEDs, placas, tipo elétrico do veículo ou uso indevido.
  A corrente indica consumo no circuito, sem confirmar o estado da bateria.
  Envia estados estáveis e a foto correspondente ao Telegram quando configurado;
  veja [configuração, comportamento e teste na placa](TELEGRAM.md).
  O integrado anterior foi preservado.

## Arquivos

- `MonitorVagaCNN.ino`: toda a lógica nas seis seções solicitadas.
- `secrets.h`: somente configuração privada; ignorado pelo Git.
- `secrets.example.h`: exemplo público.
- `modelo_vaga.h`: somente dados/pesos, substituído pelo treinamento. Não adicionar
  outros `.ino` ou `.cpp` do firmware antigo nesta pasta.

## Preparar a placa

1. Arduino IDE com **Arduino-ESP32 3.3.0** (alvo usado na compilação de validação).
2. Biblioteca **JPEGDEC, Larry Bank**. Instale também **UniversalTelegramBot 1.3.0**, que fornece `TelegramCertificate.h`.
   O envio utiliza `esp_http_client`; não é necessário runtime TensorFlow, EloquentTinyML ou Expat no Arduino.
3. Placa `ESP32S3 Dev Module`; flash **8 MB**; partição `8M with spiffs`;
   **QSPI PSRAM / Enabled** para N8R2; na **N16R8**, selecione **Flash 16MB e OPI PSRAM**, mantendo a partição `8M with spiffs`. CPU 240 MHz. Console **USB-UART**.
   O código usa `Serial0`, portanto CDC habilitado não muda a saída para USB nativo.
4. Copie `secrets.example.h` como `secrets.h` e configure Wi-Fi, câmera e painel.
   Senha do painel deve ser própria e ter ao menos oito caracteres.
5. Grave e abra Serial a **115200**. Acesse o IP anunciado usando `admin` e a
   senha do painel. PC, ESP e câmera precisam se alcançar na rede local.
6. Para o modelo existente, restaure a região do treinamento e preserve o enquadramento.
   Para uma nova coleta, delimite e salve a ROI. Ela deve conter a vaga inteira,
   com uma margem consistente e largura original mínima de 96 pixels. A altura
   proporcional da saída deve ficar entre 32 e 192; fora disso, a seleção é recusada.
7. Com a próxima captura, `/sample.pgm` baixa uma imagem cinza 96 × H proporcional.
   Exemplo: 200 × 400 vira 96 × 192. O painel mostra `sample_height` após a captura.
   Ela é a entrada EXATA do modelo e a amostra que deve ser rotulada para treinar.

O perfil `Profile000` solicita a imagem principal. Isso não força HD: confira
`width` e `height` no painel; os snapshots antigos da iM1 tinham 640 × 480.

## Escolha técnica e recursos

Entrada H × 96 × 1 / 255 → Conv 3 × 3, 8 canais, stride 2, ReLU → Conv 12 →
Conv 16 → média global → Dense 2 / softmax. Padding `valid`. São **2.734 parâmetros**
(ver `model.count_params()` no relatório de treinamento). Pesos float32.

O cálculo dessas operações está explícito no `.ino`, sem runtime genérico de ML.
Isso evita incompatibilidades de bibliotecas Arduino e permite conferir o cálculo
contra Keras. Não é mAlexNet, nem o modelo INT8 de Hongyi Mei; é uma arquitetura
menor inspirada na estratégia de CNN compacta/classificação por recorte. Não há
promessa de mesma precisão ou latência. Quantização/ESP-NN podem ser uma próxima
otimização se a medição demonstrar necessidade.

Reservas principais: dois JPEGs de 256 KiB, cinza de 1280 × 720 (~900 KiB), duas
amostras de até 18 KiB e tensores de ~212 KiB; aproximadamente 1,64 MiB incluindo XML,
antes dos demais estados/overheads. Uma resposta com o par JPEG/PGM pode usar mais
274 KiB temporários. Alocações verificadas;
captura e CNN em tarefa separada, com prazos. A classificação tem limite de 10 s.
São limites de implementação, não resultados de desempenho medidos na placa.

O JPEG é decodificado integralmente em cinza antes do recorte. A classificação
trabalha apenas com a ROI. Cinza não torna a CNN imune a iluminação: ela pode
aprender forma/textura, mas isso exige exemplos e avaliação de veículos/fundos
semelhantes. A classe `inconclusiva` é rejeição, não uma terceira classe treinada.

## Após um novo treinamento

1. Execute a verificação numérica do guia.
2. Copie o `modelo_vaga.h` exportado para esta pasta.
3. Leia o relatório de teste independente e inspecione os erros.
4. Após a avaliação, habilite `LIBERAR_CLASSIFICACAO`, compile e grave.
   Na versão atualmente distribuída, esse valor já é `true`.
5. No boot, `[MODELO] autoteste=ok` confirma equivalência em um vetor do treino;
   **não confirma acurácia real**. Se falhar, a classificação fica bloqueada.
6. A decisão requer três JPEGs distintos concordantes. Falha ou resultado ambíguo
   reinicia a confirmação. Uma foto idêntica não conta novamente.
7. Registre falsos livres, falsos ocupados, inconclusivos e tempo de resposta em
   sessões reais novas. Se não atender aos requisitos, volte ao conjunto de treino,
   mantendo outro conjunto de teste reservado.

Modelo sem pesos, não liberado, ROI inválida e erros são estados esperados e
explicados no campo `reason`. Não use os alertas para fiscalização automática.
Pontuação softmax é saída do modelo, não probabilidade calibrada de estar correto.

## Segurança operacional

O painel usa Digest e token para alterações, mas HTTP local não cifra imagens.
Não exponha o ESP à internet. Não publique `secrets.h`, capturas identificáveis ou
o dataset sem autorização. O header exportado inclui uma amostra de treino em baixa
resolução para o autoteste; revise-a antes de publicar o modelo.

## Validação

O registro [VALIDACAO.md](../../treinamento_vaga/VALIDACAO.md) descreve somente os testes de 27/10/2026, anteriores ao modelo treinado.
Os resultados da FEE e a pendência de operação prolongada estão no [README principal](../../README.md).

## Correção de sessões e diagnóstico — 26/11/2026

Veja [regras, recuperação e validação](SESSOES_E_DIAGNOSTICO.md).
