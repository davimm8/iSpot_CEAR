# MonitorVagaIntegrado — camera, relogio e Telegram

Terceiro sketch independente. Mantem a logica em um unico `.ino`, nas seis secoes: configuracoes, tipos/estado, declaracoes, setup, loop e implementacoes. Os sketches anteriores permanecem preservados.

## Preparar e gravar

1. Arduino-ESP32 3.3.0; placa ESP32S3 Dev Module N8R2, flash 8 MB, QSPI PSRAM, particao 8M with spiffs. Mantenha as demais opcoes ja validadas no sketch da camera e a porta USB-UART (console UART0, 115200).
2. Instale JPEGDEC (Larry Bank) e UniversalTelegramBot (Brian Lough), com as dependencias oferecidas. Da segunda biblioteca usamos o certificado `TelegramCertificate.h`; o HTTP/JSON utiliza o SDK.
3. Abra `MonitorVagaIntegrado.ino`. Nesta maquina, as credenciais da camera e do Telegram foram copiadas para `secrets.h`, sem exibi-las. Wi-Fi vem do sketch da camera: confira a rede na qual a camera esta acessivel e ha acesso a internet. Em outra maquina, copie `secrets.example.h` para `secrets.h` e preencha. Nao publique secrets.h.
4. Compile, grave e abra o Serial. O painel continua no IP anunciado pelo ESP32, com usuario admin. Agora mostra data/hora e etapa do Telegram.
5. A referencia e os limites sao reaproveitados via NVS quando compativeis com a mesma camera. Confira a imagem, a regiao e a referencia no painel. Nao selecione apagar toda a flash se deseja preserva-las.

## Comportamento

- NTP sincroniza o relogio UTC em segundo plano. Apresentacao em UTC-3 (Joao Pessoa), ajustavel por `FUSO_LOCAL_SEGUNDOS`. Considera o horario valido apos callback NTP e por ate 24 horas sem nova sincronizacao. A perda momentanea de internet nao apaga imediatamente a hora.
- ONVIF mantem seu calculo separado, baseado no horario UTC informado pela camera. A variavel TZ continua UTC0; nao mude para um fuso local sem adaptar o calculo ONVIF.
- Camera e painel funcionam mesmo sem NTP/Telegram. HTTPS Telegram aguarda relogio valido. O loop gerencia Wi-Fi, observa estados, agenda camera e coleta resultados; o envio HTTPS ocorre em outra tarefa.
- O primeiro estado e cada mudanca permanecendo por 10 segundos (`ESTABILIDADE_AVISO_MS`) geram uma mensagem automatica. Esses 10 segundos sao adicionais as confirmacoes da classificacao. Mudancas apenas no motivo, mantendo o mesmo estado, nao geram notificacao.
- Estados na fila que foram superados sao descartados antes de uma nova tentativa. Um envio ja em andamento nao pode ser retirado. Ha fila de 8 itens, intervalo minimo de 4 segundos, ate 3 tentativas e validade de 5 minutos. Fila cheia retorna false; a ponte automatica tenta enfileirar novamente. Nao ha garantia de entrega: apos esgotar tentativas ha descarte; uma resposta perdida pode gerar duplicata.
- Mensagens incluem a data/hora de registro na fila. Testes gerados antes do NTP informam horario nao sincronizado. A fila e volatil e se perde ao reiniciar.
- HTTP 429 respeita retry_after; outros erros 4xx permanentes suspendem Telegram ate reiniciar. A camera continua. Falha fatal da tarefa da camera impede novas capturas, mas o loop integrado continua atendendo diagnostico e notificacao de estado inconclusivo.
- Serial: `t` teste; `l/o/i` estados simulados explicitamente marcados como teste; `a` alerta simulado de recarga. Nao alteram a classificacao da camera.
- Sensor de corrente e deteccao real de inicio/fim de recarga ainda nao estao implementados. A funcao `telegram::publicarAlerta()` esta disponivel para integra-los.

## Validacao desta integracao

### Foto da decisao no Telegram

Avisos automaticos de classificacao visual usam `sendPhoto` com legenda. Envia-se o JPEG completo que originou a analise (sem desenhar a ROI nem recomprimir na placa); a classificacao continua usando a regiao reduzida em cinza. Telegram pode recomprimir a foto na entrega. A legenda inclui quadro, horario da decisao, alteracao e coordenadas percentuais da ROI.

Foto e metadados sao conferidos e copiados sob o mutex da camera. Se o quadro/configuracao mudou, a operacao e refeita com uma observacao atual. O JPEG copiado e imutavel ate terminar as tentativas. Os avisos usam a ultima decisao visual disponivel apos o periodo de estabilidade de 10 s; nao enviam todos os quadros usados nas confirmacoes anteriores. Falhas sem evidencia visual valida geram texto, explicitamente sem imagem. Testes Serial continuam textuais.

No maximo um JPEG fica reservado para a fila/envio; a tarefa monta multipart em PSRAM, usando temporariamente outra copia. Limite adicional aproximado: 2 x 256 KiB mais legenda/cabecalhos. A memoria e liberada ao concluir, expirar, ficar obsoleto, exceder tentativas, falhar ao enfileirar ou bloquear por erro permanente. Falta de PSRAM/fila cheia adia o aviso automatico, com nova tentativa no maximo uma vez por segundo. O envio em andamento pode concluir mesmo se a vaga mudar; sua legenda identifica o quadro e horario originais.

Verificacao local de sintaxe: GCC disponivel com headers reais ESP32-S3 do SDK 2.x, header JPEGDEC e declaracao do simbolo do certificado (sem executar TLS). Isso nao substitui compilacao/link Arduino-ESP32 3.3.0, cujo diretorio Arduino15 permanece sem acesso neste ambiente.

Teste `firmware_vaga/tools/check_integrated.py`: extrai funcoes reais do sketch e verifica validade/expiracao do NTP, virada de data em UTC-3, estabilidade, supressao de repeticao, wrap de millis e estados inconclusivos por falha/rede/imagem antiga. Testes de hardware simultaneo ainda pendentes.

Na placa, verificar: data correta no Serial/painel; HTTP JPEG 200; primeira mensagem automatica; livre/ocupada com referencia real; mensagem inconclusiva por falha de camera; recuperacao da rede sem bloquear o painel. O uso simultaneo de TLS, JPEG e Wi-Fi precisa ser validado na N8R2.
