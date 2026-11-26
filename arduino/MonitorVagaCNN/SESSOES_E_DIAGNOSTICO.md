# Sessões e diagnóstico — 26/11/2026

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
N16R8; não houve gravação na placa nem teste físico nesta alteração.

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
