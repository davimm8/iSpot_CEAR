# Sketch unico — MonitorVagaIM1.ino

Todo o codigo da aplicacao esta em MonitorVagaIM1.ino. Os modulos antigos foram retirados da pasta de compilacao e preservados em ../backup_multiarquivo. Nao os copie de volta para o sketch.

## Preparar a Arduino IDE

1. Use esp32 by Espressif Systems 3.3.0, ja instalado.
2. No Gerenciador de Bibliotecas, instale **JPEGDEC**, de **Larry Bank** (API conferida na versao 1.8.4). Aceite as dependencias oferecidas pelo gerenciador, incluindo bb_spi_lcd. Nao precisa de tela fisica. Biblioteca: https://github.com/bitbank2/JPEGDEC
3. Copie secrets.example.h para secrets.h e preencha Wi-Fi, IP da camera, chave ONVIF da etiqueta e senha do painel. As credenciais locais existentes foram preservadas em secrets.h, ignorado pelo Git. Abra MonitorVagaIM1.ino.
4. Selecione ESP32S3 Dev Module, Flash 8MB, QIO 80MHz, **QSPI PSRAM**, particao 8M with spiffs, **USB CDC On Boot: Enabled**, USB Mode: Hardware CDC and JTAG. Use o conector USB-UART e a mesma porta COM em que o TesteSerialS3 exibiu [TESTE UART0]. O console agora usa UART0 explicitamente, mesmo com USB CDC habilitado.
5. Compile e grave. Abra o Monitor Serial em 115200. Acesse o IP do painel informado, usuario admin e senha configurada.
6. Selecione a regiao da vaga e registre a referencia com ela vazia. **Recalibre nesta versao:** a troca de decodificador invalida a referencia anterior automaticamente.

## Organizacao

1. Bibliotecas e configuracoes: includes, credenciais, memoria, intervalos e limites. Nenhum pino externo nesta etapa.
2. Tipos e estado: configuracao persistida, imagem em processamento, filas, estados e filtros.
3. Declaracoes das funcoes.
4. setup(): memoria, NVS, Wi-Fi e tarefas.
5. loop(): manter Wi-Fi, verificar prazo, receber resultado e agendar captura.
6. Implementacoes: etapas, painel, ONVIF/HTTP, classificacao e XML. O HTML do painel fica ao final.

Sequencia: aguardar Wi-Fi → aguardar intervalo → sincronizar horario → solicitar URL → baixar JPEG → decodificar → recortar/classificar → aguardar intervalo.

O loop nao faz downloads nem decodificacao. Envia uma etapa por vez a uma tarefa FreeRTOS e consulta a fila de resultados sem esperar. Outra tarefa atende o painel. vTaskDelay(1) apenas cede um tick ao escalonador; os intervalos sao controlados com millis(), sem delay().

## Limites e falhas

- Intervalo: 5 segundos depois de concluir o ciclo.
- Timeout HTTP de socket: 6 segundos; callbacks verificam prazo total de 15 segundos. Um socket parado pode levar ate o timeout para retornar.
- Supervisor: etapa acima de 25 segundos coloca o sistema em falha, publica inconclusiva e impede novos trabalhos ate reiniciar. Nao mata tarefa dentro do driver.
- JPEGDEC: aborta pelos callbacks se a decodificacao exceder 3 segundos.
- Falhas normais retornam inconclusiva e permitem nova tentativa apos o intervalo. Perda de Wi-Fi e imagem antiga tambem invalidam o estado exibido.
- JPEG maximo 256 KiB, baseline, ate 1280x720, dimensoes pares. iM1 validada no computador: 640x480, reduzida para 320x240 em cinza.
- ONVIF continua necessario para obter uma URL nova. Nao usa /cgi-bin/snapshot.cgi.
- A classificacao compara aparencia com uma referencia, sem reconhecimento semantico de veiculos. Sensor de corrente e Telegram continuam fora desta etapa.

## Verificacao

Passaram a analise de sintaxe do .ino com headers locais ESP32 2.x e header oficial JPEGDEC, e testes nativos de funcoes extraidas do sketch: sequencia, intervalos, erros, prazo, resultado tardio e copia dos blocos JPEG. Os testes anteriores de XML e classificacao continuam disponiveis.

**Isso nao e compilacao completa com ESP32 3.3.0.** O SDK em Arduino15 nao esta acessivel neste ambiente. JPEGDEC nao foi executada na placa; o build completo precisa ser confirmado na Arduino IDE. Nao ha binario validado nesta entrega.

## Download JPEG: autenticacao Digest explicita

O sketch agora calcula a resposta ao desafio HTTP Digest para o JPEG sem depender de CONFIG_ESP_HTTP_CLIENT_ENABLE_DIGEST_AUTH. ONVIF continua com o mecanismo anterior. Suporta MD5/SHA-256 e variantes sess, qop auth ou sem qop; no maximo uma resposta por desafio. Nao tenta automaticamente outras senhas e nao segue redirecionamentos.

As linhas [HTTP JPEG] informam status inicial, suporte Digest do SDK e status apos autenticacao. Nao exibem URL, nonce, senha ou Authorization. O primeiro 401 e normal em Digest; o resultado relevante e o status da requisicao autenticada.

Verificacao local: sintaxe e oito vetores de montagem Digest (incluindo o vetor MD5 conhecido do RFC e URL com query), usando hashes de referencia calculados por Python. Esses testes nao substituem a execucao de mbedTLS e HTTP na placa.

## Validacao na placa — 29/09/2026

O usuario confirmou compilacao e gravacao na Arduino IDE, console UART0 e painel funcionando. O download registrou `desafio_digest=aceito digest_sdk=desabilitado` seguido de `autenticado=200 transporte=0`. O processamento chegou a `selecione_regiao`, aguardando configuracao da vaga. A autenticacao Digest manual e a captura/decodificacao foram exercitadas na placa; a precisao da classificacao ainda precisa ser avaliada com a vaga real. Este registro complementa as limitacoes da verificacao local acima.
