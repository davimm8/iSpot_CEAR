# Sessões e diagnóstico — 26/11/2026

> Guia de sessões e diagnóstico, revisado em 28/11/2026. O transporte vigente usa WebServer; a experiência com socket direto e limite de 5 s está identificada ao final como histórica e revertida.

Perda de sinal não é mudança de estado. Ocupação termina somente ao confirmar
livre; carregamento, ao confirmar abaixo do limiar. As sessões são independentes.
Leitura inválida continua aparecendo como inválida no diagnóstico, mas não
fragmenta o histórico nem zera seu início. Não se registram estados inconclusivos.

Estado, início e último encerramento são salvos em NVS nas transições, com checksum
e repetição de falha de escrita. Não há gravação por segundo. Após reiniciar,
recuperam-se sessões e aguarda-se UTC para calcular intervalos entre boots.
Isso assume continuidade até mudança confirmada: não revela mudanças físicas
ocorridas durante uma interrupção. Histórico de outra placa não migra sozinho.

O Telegram usa a duração no horário do evento, antes de aceitar o aviso na fila.
Sessão ativa nunca apresenta duração de fragmento encerrado anterior. Quando
inativo, os rótulos são 'Última ocupação' e 'Último carregamento'. Se a primeira
observação já for ativa, informa 'início não observado', sem inventar o início
real. O simples aumento da duração não gera notificações. Dados antigos não são
corrigidos retroativamente.

## Diagnóstico em cinco etapas

1. Mudança para comunicar: ausência de novidade é situação normal.
2. Condições de envio: apresenta o bloqueio concreto e a ação necessária.
3. Confirmação: apresenta espera e contagem regressiva quando aplicável.
4. Preparação: apresenta espera por fila ou intervalo de preparação.
5. Envio: apresenta transporte e, separadamente, resultado da última tentativa.

Etapas não avaliadas ficam neutras. Entrega incerta não é sucesso. Aviso aceito
na fila segue independente de novas mudanças. O botão manual exige confirmação
e informa seu impedimento. Tempos de estabilidade, critérios de classificação e
regras de repetição não foram alterados.

## Partição da N16R8

Na Arduino IDE, core 3.3.0: ESP32S3 Dev Module, Flash Size 16MB, PSRAM OPI,
Partition Scheme **8M with spiffs (3MB APP/1.5MB SPIFFS)**. Esse mapa utiliza
somente os primeiros 8MB, mesmo na flash de 16MB. LittleFS usa a partição chamada
spiffs; **16M Flash (3MB APP/9.9MB FATFS)** não corresponde ao mapa esperado.

Mantenha Erase All Flash desabilitado. Mudar o mapa pode tornar dados antigos
inacessíveis; exporte antes quando possível. O firmware não formata automaticamente
uma partição com dados. Se indicar particao_existente_nao_montada, diagnostique
esse conteúdo antes de qualquer apagamento.

## Validação

Testes locais verificam sessões independentes, falhas sem transição, recuperação
NVS, reboot, duração, FIFO, envio manual e cinco etapas. Compilação validada para
N16R8. Esses testes locais não equivalem a ensaio de campo.
A demonstração posterior na FEE confirmou ocupação, carregamento, durações e envio;
a estabilidade após horas de operação permanece pendente, conforme o [README](../../README.md).

Na placa, conferir histórico pronto/exportação, interrupção apenas da comunicação
da câmera sem reinício da duração, encerramentos independentes, recuperação após
reboot e NTP, confirmação/cancelamento manual e diagnóstico dos bloqueios.

## Continuidade do painel

A conexão navegador–ESP aparece separadamente. Falha de consulta preserva etapas
 e resultado anterior, identificados como desatualizados; não comprova falha do
Wi-Fi da ESP nem do Telegram. O botão manual fica bloqueado até nova resposta.
A confirmação mostra segundos cumpridos/exigidos e contador com último motivo
 de reinício: imagem inválida, confirmação de quadros, mudança da vaga ou região.
Um aviso já na fila tem prioridade no resumo sobre a avaliação da próxima mudança.
Os tempos e critérios para aceitar avisos permanecem iguais.

## Diagnostico de rede e transferencias — 26/11/2026

O painel e /api/status (telegram_rede) mostram tentativa, fase HTTPS, duracao
 da tentativa, bytes do corpo transmitidos/total e ultima falha: fase, HTTP,
 codigo ESP-IDF e errno. Conexao agrupa DNS/TCP/TLS: nao identifica sozinho
 qual deles falhou. HTTP zero significa ausencia de codigo HTTP registrado,
 nao uma resposta HTTP 0. Erros anteriores permanecem visiveis em novas tentativas;
 o resultado da entrega e apresentado separadamente. Nao sao expostos token,
 senha, URL privada ou corpo da mensagem. O prazo de 20 s e verificado entre
 operacoes; uma chamada bloqueante pode excede-lo ate retornar ao firmware.

O diagnóstico inclui `painel_rota_lenta`, a última rota identificada no maior
atendimento HTTP. JPEG, PGM e pares de coleta usam `send_P` do WebServer. Não há
limite total de 5 s ativo para essas transferências. O contador
`painel_transferencias_interrompidas` foi mantido por compatibilidade e permanece
zero com esse transporte. A rota pode não atribuir com exatidão atrasos anteriores
ao processamento da requisição.

Depois de gravar, recarregue o painel e obtenha telegram_rede e diagnostico
 quando ocorrer falha. Nao e necessario Serial para obter esses campos.

## Registro histórico — experiência com socket direto e reversão em 26/11/2026

A escrita direta no socket com limite de 5 s foi retirada após o relato de que
o painel deixou de abrir imediatamente depois da atualizacao. JPEG, PGM e
pares de coleta voltam ao send_P do WebServer anteriormente utilizado. Portanto,
o limite total de 5 s experimentado nao esta mais ativo. O contador de
transferencias interrompidas por esse limite permanece zero nesta versao.
O diagnostico de HTTPS e rota lenta foi mantido. A causa da inacessibilidade
nao foi reproduzida nem confirmada; esta reversao isola a mudanca de transporte.
Validar acesso HTTP, foto, coleta e status na placa antes de concluir recuperacao.
