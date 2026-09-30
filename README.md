# Monitoramento de vaga com ESP32-S3 e Intelbras iM1

Firmware para ESP32-S3-DevKitC-1 N8R2: solicita snapshots por ONVIF, baixa JPEG com HTTP Digest, decodifica a imagem e compara uma regiao selecionada com uma referencia de vaga livre.

## Versao atual

O terceiro sketch, [MonitorVagaIntegrado](arduino/MonitorVagaIntegrado/LEIA-ME.md), une camera, data/hora NTP e Telegram. Os sketches independentes continuam preservados. A integracao passou por verificacao local de sintaxe e testes de logica, mas ainda precisa de compilacao na Arduino IDE e validacao simultanea na placa.

O codigo principal esta em [MonitorVagaIM1.ino](arduino/MonitorVagaIM1/MonitorVagaIM1.ino), com instrucoes em [LEIA-ME.md](arduino/MonitorVagaIM1/LEIA-ME.md). Toda a logica permanece no sketch; apenas as credenciais ficam em `secrets.h`, ignorado pelo Git. Para uma nova instalacao, copie `secrets.example.h` como `secrets.h` e preencha os valores locais.

Em 29/09/2026, o usuario confirmou na placa: console UART0, painel, autenticacao Digest manual, download HTTP 200 e processamento ate a solicitacao da regiao da vaga. A classificacao real ainda precisa de calibracao e validacao. O algoritmo detecta alteracoes visuais, sem identificar semanticamente veiculos.

Sensor de corrente, temporizacao de recarga e Telegram sao etapas futuras.

## Organizacao

- `arduino/MonitorVagaIM1`: firmware atual para Arduino IDE.
- `arduino/TesteSerialS3`: diagnostico do console.
- `consultar_onvif.py` e `consultar_camera.cmd`: consulta de capacidades da camera.
- `validar_jpeg*.py` e `.cmd`: testes de captura no computador.
- `test_consultar_onvif.py`: testes da consulta.
- `firmware_vaga`: implementacao modular anterior, ferramentas e testes. O sketch Arduino e a referencia atual.

## Versionamento

Repositorio local, sem publicacao automatica. Credenciais, capturas, logs, relatorios gerados, arquivos de compilacao e materiais locais de referencia estao excluidos. Consulte `git status` e `git diff --cached` antes de cada commit. Nao force a inclusao de arquivos privados.
