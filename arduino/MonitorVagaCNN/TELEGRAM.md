# CNN com Telegram

O mesmo sketch agora envia automaticamente o primeiro estado estavel e mudancas
posteriores ao grupo configurado. Preserva o modelo e seus limiares. A integracao
do sensor acrescenta consumo eletrico e suas transicoes; veja CORRENTE.md.
Nao confirma estado da bateria nem publica ocupacao como infracao.

## Preparacao

- Instale UniversalTelegramBot pela Arduino IDE se faltar TelegramCertificate.h.
  O firmware usa seu certificado raiz; o envio usa esp_http_client.
- Preencha TELEGRAM_BOT_TOKEN e TELEGRAM_CHAT_ID em secrets.h. Os defines da versao
  integrada local foram reaproveitados quando disponiveis; confira o grupo desejado.
- Modelo treinado, autoteste aprovado e LIBERAR_CLASSIFICACAO=true sao requisitos.
- A ESP precisa de internet e sincronizacao NTP para verificar TLS. ONVIF continua
  usando UTC, e as legendas apresentam UTC-3.
- Regrave a placa e mantenha a ROI do treinamento.

## Comportamento

Ocupada precisa permanecer estavel por 10 s; livre, por 60 s, apos o filtro de
tres quadros. Inconclusiva precisa persistir por 120 s. Estes tempos sao
configuraveis nas constantes TG_ESTAVEL_MS, TG_LIVRE_MS e TG_INCONCLUSIVO_MS.
A transicao temporaria confirmando_quadros nao produz aviso.

Falha/inconclusiva nao apaga a ultima ocupacao conhecida: recuperar a camera com
o mesmo estado nao reenvia a foto. Perder calibracao do sensor tambem nao reanuncia
a ocupacao; o painel continua exibindo consumo inconclusivo. Mudancas confirmadas
entre consumo detectado e abaixo do limiar continuam gerando avisos.

O ultimo aviso de livre/ocupada processado e guardado em NVS, sem foto ou token.
Na inicializacao, depois de sincronizar o relogio, suprime a mesma combinacao por
ate seis horas desde esse registro (TG_MEMORIA_SEG), se camera, perfil, modelo,
ROI e destino do Telegram corresponderem. O contexto e um hash, nao uma credencial.
Depois desse prazo, publica o primeiro estado estavel normalmente. Dentro do mesmo
boot, nao ha lembrete periodico. Na primeira gravacao desta versao nao existe
registro anterior: o primeiro aviso ainda e esperado.

Isto acompanha ocupacao, nao identidade do veiculo: se a vaga esvaziar e outro
veiculo chegar durante uma interrupcao, o sistema pode nao observar a troca.
Limite de seis horas reduz a duracao da memoria entre boots, mas nao resolve essa
falta de observacao. A politica prioriza reduzir repeticoes.

A mensagem visual contem estado, motivo, horario da decisao, quadro, pontuacao,
modelo e ROI, junto do JPEG completo do mesmo quadro (sem desenhar a ROI na foto).
Quando nao ha imagem atual valida, envia texto inconclusivo sem foto antiga.
O estado nao e repetido a cada captura. Alterar a ROI permite novo aviso.

Fila de um aviso e no maximo uma copia de foto pendente/em envio. Multipart e
transmitido em partes para nao duplicar o JPEG na memoria. O HTTPS roda em tarefa
separada; camera e painel continuam ativos, compartilhando memoria e rede.
Pode haver 503 no painel/coleta se uma alocacao temporaria nao couber.

Avisos pendentes expiram em 60 s e sao descartados se o estado mudar antes do envio.
Uma requisicao ja em curso pode terminar com um estado anterior: a legenda identifica
o quadro e horario.

Se o corpo inteiro foi enviado, mas a resposta nao chegou ou nao pode ser validada,
marca entrega_incerta_sem_reenvio e NAO repete automaticamente esse aviso.
Nao incrementa telegram_ok; registra a combinacao para suprimir duplicatas,
inclusive em reinicios. Pode haver perda de um aviso que realmente nao chegou.
Nao se promete entrega exatamente uma vez: o firmware nao consegue consultar
se uma mensagem sem confirmacao foi aceita pelo Telegram.

Ha ate tres tentativas quando o envio falhou antes de completar o corpo ou recebeu
uma rejeicao explicita recuperavel; ha espera entre tentativas, respeito ao retry_after
do HTTP 429 e espacamento minimo de 4 s apos sucesso. Ao esgotar tentativas, nao
insiste indefinidamente no mesmo aviso. Novo evento/boot permite novo aviso.
Erros permanentes de token/grupo/permissao bloqueiam Telegram ate reiniciar; a
captura continua. Sem internet/NTP o aviso pode expirar; nao ha historico de fotos.
Falha ao gravar a deduplicacao em NVS e informada no Serial.

## Diagnostico e ensaio na placa

No painel: telegram, telegram_ok, telegram_erros, telegram_pendente.
No Serial: [TELEGRAM CNN] HTTP=200 e completo=sim indicam resposta HTTP concluida;
telegram_ok confirma tambem o campo ok da API.

Teste vaga livre e ocupada, confira a foto recebida e a legenda; mantenha cada
estado por tempo suficiente. Confira que repetir capturas nao repete mensagens.
Teste painel e coleta simultaneos, perda/retorno da rede e memoria livre.
Teste ocupada -> falha temporaria -> ocupada: nao deve repetir foto.
Teste reinicio dentro de seis horas com mesma ROI e estado: nao deve repetir.
Teste vaga livre por 60 s e nova ocupacao: deve publicar ambas as mudancas.
Serial agora imprime [BOOT] motivo_reset para investigar reinicios inesperados.
Compilacao e testes de software nao substituem esse ensaio de entrega real.

O teste treinamento_vaga/testar_telegram_cnn.py executa a rotina de publicacao
do proprio sketch com fila/camera simuladas. Verifica estabilidade, deduplicacao,
associacao da foto, imagem antiga, troca de quadro durante copia e falta de memoria.
Requer Python e um compilador C++17 (g++ no PATH ou caminho na variavel CXX).

Backup anterior: MonitorVagaCNN_antes_telegram.txt.
