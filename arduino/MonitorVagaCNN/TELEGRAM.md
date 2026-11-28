# CNN com Telegram

> REGISTRO HISTÓRICO — implementação anterior à fila de eventos. Cancelamentos, expiração e demais regras descritas neste registro não devem ser aplicados à versão atual. O procedimento vigente está em [FILA_TELEGRAM.md](FILA_TELEGRAM.md).

**Documentação histórica:** a lógica de revisões abaixo foi substituída pela
fila de eventos. Consulte **[FILA_TELEGRAM.md](FILA_TELEGRAM.md)** para a versão
atual e o botão manual com confirmação. Avisos aceitos não expiram nem são
cancelados por mudanças posteriores.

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

No painel, a secao Mensagens do Telegram permite escolher:

- Padrao (inicial): foto com estado da vaga, horario e consumo; nunca envia vaga
  inconclusiva. Omite motivo, quadro, pontuacao, modelo, ROI e observacoes sobre foto.
- Teste: formato detalhado anterior, incluindo inconclusivas persistentes.

A escolha e salva em NVS. Alterar o formato nao gera, por si so, uma mensagem.
Avisos ainda na fila sao invalidados; uma requisicao ja em curso pode terminar
no formato anterior. O painel continua mostrando inconclusivas em ambos os modos.

Ocupada precisa permanecer estavel por 10 s; livre, por 60 s, apos o filtro de
tres quadros. No formato teste, inconclusiva precisa persistir por 120 s. Estes tempos sao
configuraveis nas constantes TG_ESTAVEL_MS, TG_LIVRE_MS e TG_INCONCLUSIVO_MS.
A transicao temporaria confirmando_quadros nao produz aviso.

Falha/inconclusiva nao apaga a ultima ocupacao conhecida: recuperar a camera com
o mesmo estado nao reenvia a foto. Perder calibracao do sensor tambem nao reanuncia
a ocupacao; o painel continua exibindo consumo inconclusivo. Mudancas confirmadas
entre consumo detectado e abaixo do limiar continuam gerando avisos.

O ultimo aviso e lembrado apenas em RAM durante o boot atual. Reiniciar permite
publicar novamente o primeiro estado estavel. Nao ha bloqueio de seis horas nem
leitura/gravação do historico de avisos em NVS. Registros antigos sao ignorados.
Apenas a preferencia de formato permanece salva. Nao ha lembrete periodico.

Isto acompanha ocupacao, nao identidade do veiculo: se a vaga esvaziar e outro
veiculo chegar durante uma interrupcao, o sistema pode nao observar a troca.
A supressao de repeticoes durante o funcionamento nao resolve essa falta de observacao.

No formato teste, a mensagem visual contem estado, motivo, horario da decisao, quadro, pontuacao,
modelo e ROI, junto do JPEG completo do mesmo quadro (sem desenhar a ROI na foto).
No formato teste, quando nao ha imagem atual valida, envia texto inconclusivo sem foto antiga.
O estado nao e repetido a cada captura. Alterar a ROI permite novo aviso.

Fila de um aviso e no maximo uma copia de foto pendente/em envio. Multipart e
transmitido em partes para nao duplicar o JPEG na memoria. O HTTPS roda em tarefa
separada; camera e painel continuam ativos, compartilhando memoria e rede.
Pode haver 503 no painel/coleta se uma alocacao temporaria nao couber.

Avisos pendentes expiram em 60 s e sao descartados se o estado mudar antes do envio.
Uma requisicao ja em curso pode terminar com um estado anterior: a legenda identifica
o horario (e, no formato teste, o quadro).

Se o corpo inteiro foi enviado, mas a resposta nao chegou ou nao pode ser validada,
marca entrega_incerta_sem_reenvio e NAO repete automaticamente esse aviso.
Nao incrementa telegram_ok; lembra a combinacao em RAM para suprimir duplicatas
durante esse boot. Pode haver perda de um aviso que realmente nao chegou.
Nao se promete entrega exatamente uma vez: o firmware nao consegue consultar
se uma mensagem sem confirmacao foi aceita pelo Telegram.

Ha ate tres tentativas quando o envio falhou antes de completar o corpo ou recebeu
uma rejeicao explicita recuperavel; ha espera entre tentativas, respeito ao retry_after
do HTTP 429 e espacamento minimo de 4 s apos sucesso. Ao esgotar tentativas, nao
insiste indefinidamente no mesmo aviso. Novo evento/boot permite novo aviso.
Erros permanentes de token/grupo/permissao bloqueiam Telegram ate reiniciar; a
captura continua. Sem internet/NTP o aviso pode expirar; nao ha historico de fotos.

## Duracoes de ocupacao e consumo

As legendas dos dois formatos incluem o ultimo intervalo encerrado ainda nao
comunicado, com duracao, inicio e fim UTC-3. Exemplo:

    Vaga: livre
    03/11/2026 16:00:00 UTC-3
    Consumo: Abaixo do limiar
    Ocupacao - intervalo encerrado: 1 h 23 min 00 s
    03/11 14:37:00 a 03/11 16:00:00 UTC-3
    Consumo - intervalo encerrado: 0 h 48 min 00 s
    03/11 14:40:00 a 03/11 15:28:00 UTC-3

Consumo significa atividade detectada pelo sensor. Um trecho com inicio
desconhecido ou observacao interrompida recebe a indicacao "parcial".
O resumo nao soma continuamente; e calculado no encerramento e gravado na flash.
Nao conta lacunas nem une boots. O historico CSV e a fonte para todos os intervalos.

Um encerramento completo novo pode gerar mensagem mesmo que o ultimo estado
enviado seja igual: assim uma liberacao confirmada seguida de nova ocupacao pode
comunicar a duracao anterior. Os tempos de estabilidade de 60 s livre / 10 s
ocupada permanecem. Trechos parciais, sozinhos, nao provocam novas mensagens;
acompanham a proxima notificacao elegivel. Inconclusivos continuam suprimidos no
formato padrao. A foto representa o estado atual indicado na mensagem, nao a
fotografia do inicio/fim dos intervalos anteriores.

Apenas o ultimo resumo de cada tipo fica pendente em RAM. Varias transicoes
durante indisponibilidade do Telegram podem substituir resumos pendentes; todos
os resumos gravados ficam no historico, sujeito a espaco e retencao. Reiniciar
descarta essa pendencia de envio, sem apagar os registros da flash.

## Diagnostico e ensaio na placa

No painel: telegram, telegram_ok, telegram_erros, telegram_pendente.
No Serial: [TELEGRAM CNN] HTTP=200 e completo=sim indicam resposta HTTP concluida;
telegram_ok confirma tambem o campo ok da API.

Teste vaga livre e ocupada, confira a foto recebida e a legenda; mantenha cada
estado por tempo suficiente. Confira que repetir capturas nao repete mensagens.
Teste painel e coleta simultaneos, perda/retorno da rede e memoria livre.
Teste ocupada -> falha temporaria -> ocupada: nao deve repetir foto.
Teste reinicio com mesma ROI e estado: deve publicar novamente apos estabilizar.
Teste inconclusiva no formato padrao: nao deve enviar. No teste, deve enviar apos 120 s.
Teste vaga livre por 60 s e nova ocupacao: deve publicar ambas as mudancas.
Serial agora imprime [BOOT] motivo_reset para investigar reinicios inesperados.
Compilacao e testes de software nao substituem esse ensaio de entrega real.

O teste treinamento_vaga/testar_telegram_cnn.py executa a rotina de publicacao
do proprio sketch com fila/camera simuladas. Verifica estabilidade, deduplicacao,
associacao da foto, imagem antiga, troca de quadro durante copia e falta de memoria.
Requer Python e um compilador C++17 (g++ no PATH ou caminho na variavel CXX).

Backup anterior: MonitorVagaCNN_antes_telegram.txt.

## Diagnóstico no painel

A seção Mensagens do Telegram contém uma tabela com ✓ (satisfeita) e ✕
(pendente). Os indicadores de candidato, novidade e estabilidade vêm da própria
rotina que decide o envio, sem criar outro temporizador no navegador.
A atualização acompanha `/api/status`, aproximadamente a cada dois segundos.

A tabela mostra configuração, tarefa disponível, modelo, Wi-Fi, relógio,
permissão do formato, confirmação visual, novidade, tempo de estabilidade e
liberação de tentativa. A estabilidade reinicia ao mudar ocupação ou
geração da região, nunca por mudança de corrente. Os tempos são os usados pelo firmware: 10 s ocupada,
60 s livre e 120 s inconclusiva (somente formato teste).

Depois da entrega, “Existe novidade” fica pendente até outra mudança relevante;
durante o envio, “Nova tentativa” pode ficar pendente. Isso não indica defeito.
O texto abaixo da tabela informa preparação e etapa do transporte. Uma
configuração preenchida não comprova credenciais válidas, e Wi-Fi conectado
não comprova acesso à Internet. A confirmação final é a resposta do Telegram.
Corrente inconclusiva não bloqueia, sozinha, a notificação visual.
Mudanças de consumo não cancelam avisos em transmissão. Uma mudança confirmada
de consumo pode gerar outro aviso após o envio em curso, sem reiniciar a espera
visual. O formato teste inclui a medição disponível na preparação do aviso;
se a leitura for inválida ou antiga, informam indisponibilidade, sem aguardar
estabilização do sensor e sem apresentar um número inválido como corrente atual.
Sem comunicação recente com o painel, a tabela é removida para não apresentar
indicadores antigos como atuais. Nenhuma credencial é incluída no diagnóstico.

## Formato padrão compacto

São cinco linhas: horário original da decisão, vaga, duração da ocupação,
consumo e duração do consumo. Não inclui amperagem, observações entre parênteses
nem horários de início/fim dos intervalos. O formato teste mantém os detalhes.
Uma duração encerrada ainda não comunicada tem prioridade, identificada por
“encerrada”; caso contrário, mostra o trecho ativo observado ou o último
encerrado disponível. “Parcial” identifica períodos incompletos sem parênteses.
Sem informação suficiente, mostra “indisponivel”, sem inventar duração zero.
O trecho ativo é calculado a partir dos marcos já existentes, ao preparar a
mensagem, sem novos contadores contínuos ou gravações em flash.
