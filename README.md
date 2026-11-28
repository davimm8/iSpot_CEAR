# iSpot — Monitoramento de vaga e carregamento de veículos elétricos

Sistema embarcado que combina **reconhecimento visual da ocupação de uma vaga**, **medição de corrente no circuito do carregador**, painel local e notificações com foto pelo Telegram.

**Firmware principal:** [MonitorVagaCNN.ino](arduino/MonitorVagaCNN/MonitorVagaCNN.ino).

**Página do Projeto:** [cear.ufpb.br/gpense/ispot](https://cear.ufpb.br/gpense/ispot/)

**Canal do Telegram:** [t.me/ispot_cear](https://t.me/ispot_cear)

**Marco da apresentação na FEE:** commit `59095b2`.

**Documentação revisada em:** 28/11/2026.

## 1. Introdução

Desenvolvido no contexto do CEAR/UFPB, o iSpot acompanha uma vaga destinada a veículos elétricos por duas informações independentes: a presença de um veículo na imagem e a existência de consumo no circuito monitorado. Uma câmera IP fornece fotografias à ESP32-S3; uma rede neural convolucional compacta (CNN) classifica a região da vaga. Na mesma ESP, um sensor de corrente fornece a informação elétrica. O sistema apresenta os resultados em uma página local, registra mudanças em flash e prepara avisos para o Telegram.

O objetivo é fornecer evidências para acompanhar a utilização da vaga e do carregador. **A versão atual não identifica se o veículo é elétrico, não lê placas e não determina automaticamente uma infração.** A indicação “Carregando” representa corrente acima do limiar no circuito: não mede o estado de carga da bateria nem comprova, sozinha, que energia está chegando à bateria.

O desenvolvimento começou com comparação de pixels contra referências de vaga livre. Testes em campo evidenciaram dificuldade quando veículo e piso apresentavam aparência semelhante. A implementação principal passou a usar uma CNN treinada com recortes locais. A identificação de recarga pelos LEDs foi discutida, mas **não é o método implementado**: a versão integrada usa sensor de corrente.

## 2. Explicação do sistema

### 2.1 Componentes e comunicação

```mermaid
flowchart LR
    CAM[Câmera IP Intelbras iM1] -->|JPEG pela rede local| ESP[ESP32-S3]
    SEN[Sensor de corrente] -->|Sinal analógico no GPIO16| ESP
    ESP -->|HTTP local| WEB[Painel no navegador]
    ESP -->|HTTPS: avisos e fotos| TG[Telegram]
    ESP -->|Estados e horários| FLASH[Histórico em flash]
    ESP -->|JPEG e PGM durante coleta| PC[Coletor Python no computador]
```

O computador é necessário para coleta automatizada e treinamento, mas **não executa a classificação durante o monitoramento normal**. A inferência ocorre na ESP. O painel é servido pela própria placa; não é um site hospedado externamente.

### 2.2 Obtenção das informações

**Ocupação.** O firmware consulta serviços ONVIF, obtém a URL de snapshot e baixa o JPEG com autenticação HTTP Digest. A fotografia é decodificada em cinza; a região de interesse (ROI) é recortada e redimensionada proporcionalmente. O modelo embarcado recebe **96 × 183 pixels**. A classificação não analisa semanticamente toda a fotografia: trabalha com o recorte de uma vaga.

O arquivo [modelo_vaga.h](arduino/MonitorVagaCNN/modelo_vaga.h) contém pesos treinados, identificados como `cnn_v2_183_bf9f1676f6e8629a`. A arquitetura tem três convoluções, média global e duas saídas, com 2.734 parâmetros float32. As operações de inferência estão no `.ino`; o treinamento é realizado em Python/Keras, fora da ESP.

A saída `p_ocupada` é comparada com dois limiares configuráveis no painel. Abaixo do limiar de livre, a classe é livre; a partir do limiar de ocupada, é ocupada; entre ambos, é inconclusiva. Os limiares podem coincidir para eliminar a faixa intermediária, mas isso **não elimina resultados inconclusivos causados por falhas, imagens antigas ou confirmação pendente**. As preferências são persistidas. Os valores iniciais do modelo são 0,30 e 0,85; uma placa pode ter outros valores salvos.

A decisão visual requer três JPEGs distintos consecutivos concordantes. O agendamento nominal de captura é de cinco segundos, sujeito a duração das operações e falhas de rede; não é garantia de uma nova imagem a cada cinco segundos. Os snapshots observados nos testes foram de **640 × 480**, embora o firmware aceite imagens até 1280 × 720.

**Consumo.** O sinal do sensor é lido no GPIO16 em uma tarefa dedicada, com alvo de 1.000 amostras por segundo e janelas de 1.000 amostras. O firmware calcula corrente AC eficaz (RMS), permite calibrar o zero e restaura a última calibração válida após reiniciar. Três janelas confirmam a mudança de consumo; há histerese entre entrada e saída. A calibração e o limiar precisam corresponder à montagem real. Consulte [CORRENTE.md](arduino/MonitorVagaCNN/CORRENTE.md).

### 2.3 Eventos, duração e entrega

```mermaid
flowchart TD
    A[Obter imagem e corrente] --> B[Classificar e confirmar cada informação]
    B --> C{Há mudança confirmada?}
    C -->|Não| A
    C -->|Sim| D[Atualizar sessão e registrar estado e horário]
    D --> E{Aviso atende às condições do formato?}
    E -->|Ainda não| A
    E -->|Sim| F[Aguardar estabilidade visual e espaço na fila]
    F --> G[Preservar foto e legenda do evento]
    G --> H[Tentar entrega ao Telegram]
    H --> I[Informar confirmação, espera, bloqueio ou entrega incerta]
```

Este diagrama é uma visão funcional, não uma reprodução da ordem de todas as chamadas do programa. Aquisição, histórico, painel e transporte têm rotinas próprias.

- **Telegram:** o formato padrão comunica vaga livre ou ocupada; o formato de teste também admite inconclusiva. Os tempos visuais configurados no código são 10 s para ocupada, 60 s para livre e 120 s para inconclusiva no modo de teste. Não há uma espera adicional de 120 s para estabilizar a corrente. Existe envio manual com confirmação.
- **Fila:** até quatro avisos, incluindo o que está sendo transmitido, com limite conjunto de memória para as fotos. Um aviso aceito preserva sua foto e legenda; mudanças posteriores não o cancelam. A fila fica em RAM e é perdida ao desligar. Entrega incerta não é repetida automaticamente. Veja [FILA_TELEGRAM.md](arduino/MonitorVagaCNN/FILA_TELEGRAM.md).
- **Durações:** ocupação e carregamento têm sessões independentes. Perda de sinal não encerra a sessão. A ocupação termina ao confirmar livre; o consumo, ao confirmar abaixo do limiar. O início é persistido para recuperação após reinício. Se o início real não foi observado, essa limitação acompanha a duração.
- **Histórico:** registra estados e horários, sem fotografias ou classificações inconclusivas, em uma janela móvel de 90 dias. Também há registros técnicos e de continuidade. O painel exporta CSV por período; o armazenamento tem limite de capacidade. Consulte [HISTORICO.md](arduino/MonitorVagaCNN/HISTORICO.md).

### 2.4 Hardware e conexões


<table>
  <tr>
    <td align="center">
      <img src="./imagens/hardware.jpeg" alt="ESP32-S3 conectada ao powerbank e sensor de corrente dentro da case" width="400" />
      <br />
      <sub><b>ESP32-S3, powerbank e sensor de corrente</b></sub>
    </td>
    <td align="center">
      <img src="./imagens/camera1.jpeg" alt="Câmera ligada a um powerbank num tripé" width="400" />
      <br />
      <sub><b>Câmera ligada a um powerbank num tripé</b></sub>
    </td>
    <td align="center">
      <img src="./imagens/sistema.jpeg" alt="Case próxima ao quadro da estação de recarga" width="400" />
      <br />
      <sub><b>Case próxima ao quadro da estação de recarga</b></sub>
    </td>
  </tr>
</table>


| Componente | Configuração utilizada | Função |
|---|---|---|
| Microcontrolador | ESP32-S3, atualmente N16R8; N8R2 utilizada anteriormente | CNN, corrente, painel, histórico e Telegram |
| Câmera IP | Intelbras iM1 | Snapshots JPEG pela rede local |
| Sensor de corrente | Configuração do firmware para HSTS023R de 200 A | Medição de corrente do circuito |
| Rede | Wi-Fi com acesso entre câmera, ESP e navegador; internet para Telegram e NTP | Comunicação e sincronização de horário |
| Antena Wi-Fi | Incorporada ao sistema no dia da FEE; modelo não documentado nesta revisão | Comunicação sem fio; efeito sobre a estabilidade ainda não isolado em ensaio |
| Computador | Python para coleta e treinamento; Arduino IDE para gravação | Preparação do modelo e manutenção |

A entrada analógica é **GPIO16**, com GND comum ao lado de sinal do sensor. O firmware assume uma passagem do condutor e sensibilidade de 625 mV/200 A, em torno de 2,5 V. Isso não substitui a conferência da variante do sensor e do condicionamento elétrico. O GPIO recebe o sinal do sensor, nunca a tensão da rede elétrica. A intervenção no circuito do carregador exige profissional habilitado.

Não há neste README uma lista completa de materiais, esquema elétrico final ou desenho de gabinete validado. Esses materiais precisam ser consolidados antes de servir como instrução de reprodução da montagem.

<!-- A referência a imagens/foto.jpg foi retirada: arquivo ausente. Inserir apenas uma imagem disponível. -->

### 2.5 Demonstração e resultados confirmados na FEE

<table>
  <tr>
    <td align="center">
      <img src="./imagens/vaga.jpeg" alt="Câmera posicionada para visualização da vaga" width="800" />
      <br />
      <sub><b>Câmera posicionada para visualização da vaga</b></sub>
    </td>
    <td align="center">
      <img src="./imagens/telegram.jpeg" alt="Informações enviadas ao Telegram" width="400" />
      <br />
      <sub><b>Informações enviadas ao Telegram</b></sub>
    </td>
  </tr>
</table>


Na apresentação na FEE, foram demonstradas as seguintes funções do iSpot:

| Função | Resultado observado |
|---|---|
| Ocupação da vaga | Identificação de vaga ocupada e livre |
| Carregamento | Identificação do início e da cessação do carregamento pelo sensor de corrente |
| Registro temporal | Salvamento das durações de ocupação e carregamento |
| Notificação | Envio de informações e fotografias para o canal do Telegram |

O commit `59095b2` identifica a versão apresentada na FEE. Ao longo do desenvolvimento também foram realizados seleção de ROI, coleta de JPEG/PGM, treinamento da CNN e calibração persistente do sensor.

**A integração foi demonstrada, mas a estabilidade durante operação prolongada continua pendente.** Foi observado que o sistema deixa de fornecer feedback após horas de uso. Ainda não foram identificados o instante exato da interrupção nem sua causa. Uma antena Wi-Fi foi incorporada no dia da feira; não há ensaio que permita atribuir a ela a resolução do problema ou confirmar a rede como causa.

Os resultados demonstram o funcionamento integrado nas condições da apresentação; não estabelecem uma taxa de acerto para todas as condições nem generalização para outras vagas.

## 3. Instruções

### 3.1 Preparar e gravar o firmware

1. Abra [arduino/MonitorVagaCNN/MonitorVagaCNN.ino](arduino/MonitorVagaCNN/MonitorVagaCNN.ino). Os sketches `MonitorVagaIM1` e `MonitorVagaIntegrado` são etapas anteriores, não o ponto de partida atual.
2. Utilize **Arduino-ESP32 3.3.0**, versão usada na compilação verificada. Instale **JPEGDEC** (ambiente verificado: 1.8.4) e **UniversalTelegramBot** (1.3.0), que fornece o header `TelegramCertificate.h`. O envio usa `esp_http_client`, não a classe dessa biblioteca. As demais bibliotecas principais são fornecidas pelo core ESP32.
3. Para a **N16R8**, configure:

   | Opção da Arduino IDE | Valor |
   |---|---|
   | Board | ESP32S3 Dev Module |
   | Flash Size | 16MB |
   | PSRAM | OPI PSRAM |
   | Partition Scheme | 8M with spiffs (3MB APP/1.5MB SPIFFS) |
   | CPU Frequency | 240MHz |
   | Erase All Flash Before Sketch Upload | Disabled |
   | Monitor Serial | 115200 baud, conexão USB-UART |

   Esse mapa usa os primeiros 8 MB da flash. O histórico utiliza LittleFS na partição chamada `spiffs`; a opção FATFS não é equivalente. A N8R2 usa flash de 8 MB e QSPI PSRAM. Não altere partições nem apague toda a flash para tentar resolver um erro de rede: isso pode tornar dados persistidos inacessíveis.

4. Copie [secrets.example.h](arduino/MonitorVagaCNN/secrets.example.h) para `secrets.h` na mesma pasta. Preencha rede Wi-Fi, endereço e credenciais da câmera, senha do painel, token do bot e destino do Telegram. ONVIF e snapshot têm campos de credenciais separados; confira os comentários do exemplo.
5. Para canal público, o destino pode ser `@nome_do_canal` ou seu ID numérico. O bot deve ser administrador com permissão de publicar mensagens. Para grupo, use seu ID e permita o envio pelo bot. Mudar o destino exige recompilar e gravar.
6. Preserve `modelo_vaga.h` ao usar o modelo existente. Compile e grave; abra o endereço **`http://IP-DA-ESP`** anunciado no Serial. O usuário do painel é `admin`; a senha é `PANEL_PASSWORD`. O código usa `Serial0` na conexão USB-UART.

### 3.2 Colocar em operação

O painel local reúne a configuração da região da vaga, os limiares da CNN, a calibração do sensor e o acompanhamento dos envios. As configurações exibidas devem corresponder à montagem e ao enquadramento utilizados.

<!-- Inserir aqui o print real da interface de configuração, antes do roteiro de uso.
Sugestão de arquivo: imagens/interface_configuracao.png.
Legenda: Interface local de configuração do iSpot: região da vaga, limiares de classificação e sensor de corrente.
A imagem ainda não foi adicionada; não há link ativo para arquivo inexistente. -->

1. Confira se a câmera fornece uma imagem recente e se o contador de quadros avança. O IP da câmera e o IP do painel da ESP são endereços diferentes.
2. Para a instalação do modelo atual, use a opção de restaurar a região do treinamento. Uma ROI numericamente igual não compensa câmera deslocada ou enquadramento alterado. Veja [REGIOES.md](arduino/MonitorVagaCNN/REGIOES.md).
3. Confira a calibração do sensor. Se ausente ou incompatível com a montagem, calibre com corrente realmente zero; há botão no painel e comando `z` no Serial. Não é necessário recalibrar a cada reset.
4. Ajuste os limiares no painel com base em exemplos e medições verificáveis. Observe estados conhecidos de vaga livre/ocupada e circuito com/sem consumo antes de confiar nos avisos.
5. Faça um envio manual e confira a mensagem no destino. Depois teste mudanças automáticas. “Aviso na fila” não significa “entregue”; o painel distingue tentativa, confirmação e entrega incerta.
6. Confira o histórico e exporte um CSV. Registros de outra ESP não são transferidos automaticamente para uma placa nova.

O navegador pode ser fechado durante o monitoramento. O computador só precisa permanecer ligado quando estiver executando o coletor automático.

### 3.3 Coleta e treinamento para outra instalação

O modelo atual está associado ao recorte e às condições usados no treinamento. Para outro enquadramento ou outra vaga, avalie o modelo com dados independentes e, quando necessário, retreine.

1. Defina e mantenha o enquadramento e a ROI.
2. Use o [coletor automático](treinamento_vaga/COLETA_AUTOMATICA.md) para salvar JPEG, PGM e metadados no computador. O botão de coleta na ESP precisa desse programa em execução; não armazena as fotos históricas na placa.
3. Rotule os recortes como `livre` ou `ocupada`. Separe treinamento, validação e teste por dias/sessões, evitando distribuir imagens quase idênticas do mesmo veículo entre conjuntos. Ambos os rótulos devem existir em cada conjunto.
4. Siga o [guia de treinamento](treinamento_vaga/GUIA.md) e o [notebook do Colab](treinamento_vaga/TreinarVaga.ipynb). O treinamento aprende os pesos; a ESP apenas executa a inferência.
5. Analise os relatórios e a equivalência numérica, substitua `modelo_vaga.h`, compile e valide na placa com situações não usadas no treino. O autoteste numérico não comprova acurácia em campo.

O formato proporcional da entrada está descrito em [FORMATO_PROPORCIONAL.md](treinamento_vaga/FORMATO_PROPORCIONAL.md). Não misture recortes com geometrias diferentes nem altere apenas a altura do modelo à mão.

### 3.4 Para quem dará continuidade

| Caminho | Conteúdo |
|---|---|
| `arduino/MonitorVagaCNN/` | Firmware principal, pesos e documentação funcional |
| `treinamento_vaga/` | Coleta, revisão, treinamento, exportação e testes locais |
| `arduino/ESP32S3_Corrente_WiFi/` | Sketch independente de corrente para ensaio isolado |
| `arduino/MonitorVagaIM1/` | Etapa anterior de câmera e comparação visual |
| `arduino/MonitorVagaIntegrado/` | Integração anterior à CNN |
| `arduino/TelegramVaga/` | Etapa independente de Telegram |

O `.ino` principal segue seis seções: bibliotecas/configurações; tipos/estado; declarações; `setup()`; `loop()`; implementações. Pesos e credenciais ficam em headers separados. Consulte [SESSOES_E_DIAGNOSTICO.md](arduino/MonitorVagaCNN/SESSOES_E_DIAGNOSTICO.md) para as correções recentes de duração, recuperação e transporte.

### 3.5 Organização da documentação

Os documentos são mantidos por assunto para evitar concentrar instruções de operação, treinamento e registros de desenvolvimento em um único arquivo. A indicação no início de cada guia distingue o procedimento vigente do registro histórico. Uma versão antiga pode descrever limitações já superadas e não deve ser usada como instrução para a versão atual.

| Tipo | Documento | Aplicação |
|---|---|---|
| Guia atual | [Firmware e instalação](arduino/MonitorVagaCNN/LEIA-ME.md) | Preparação da placa e modelo embarcado |
| Guia atual | [Corrente](arduino/MonitorVagaCNN/CORRENTE.md) | Ligação do sinal, calibração e interpretação |
| Guia atual | [Fila do Telegram](arduino/MonitorVagaCNN/FILA_TELEGRAM.md) | Eventos, entrega e envio manual |
| Guia atual | [Histórico](arduino/MonitorVagaCNN/HISTORICO.md) e [sessões/diagnóstico](arduino/MonitorVagaCNN/SESSOES_E_DIAGNOSTICO.md) | Persistência, duração e diagnóstico; mudanças revertidas são identificadas separadamente |
| Guia atual | [Regiões](arduino/MonitorVagaCNN/REGIOES.md) e [limiares](arduino/MonitorVagaCNN/LIMIARES.md) | Configuração da classificação |
| Guia atual | [Coleta](treinamento_vaga/COLETA_AUTOMATICA.md), [formato](treinamento_vaga/FORMATO_PROPORCIONAL.md) e [treinamento](treinamento_vaga/GUIA.md) | Preparação e avaliação de novos modelos |
| Registro histórico | [Validação de 27/10/2026](treinamento_vaga/VALIDACAO.md) | Testes de infraestrutura anteriores ao modelo local treinado |
| Registro histórico | [Correção de timeout de 28/10/2026](treinamento_vaga/CORRECAO_TIMEOUT_CAMERA.md) | Diagnóstico e correção de um problema específico de autenticação/captura |
| Registro histórico | [Telegram anterior à fila](arduino/MonitorVagaCNN/TELEGRAM.md) e [auditoria de 11/11/2026](docs/telegram/LEIA-ME.md) | Lógica substituída; não descreve o envio atual |

## 4. Problemas conhecidos e limites

- **Perda de feedback após horas de operação — principal pendência.** O sistema funcionou e enviou para o canal, mas foi observado que deixa de fornecer feedback após uso prolongado. Não foram determinados o instante, o componente que para de responder ou o mecanismo da falha. A rede permanece uma hipótese, não um diagnóstico. A antena Wi-Fi adicionada no dia da FEE ainda precisa de avaliação em operação prolongada.
- **Antecedentes de comunicação a investigar.** Relatos anteriores à confirmação da demonstração registraram falhas de captura, JPEG inválido/antigo, uploads incompletos ao Telegram e atendimento longo em `/frame.jpg`. Esses registros não comprovam a causa da perda de feedback após horas de uso. A tentativa de limitar transferências por escrita direta no socket foi revertida após relato de inacessibilidade; o código atual voltou ao transporte do WebServer. O diagnóstico adicional foi mantido, sem comprovação da causa original.
- **Avisos não são entrega garantida.** A fila é limitada e volátil; erros persistentes podem impedir seu avanço. O prazo total de envio ao Telegram continua em 20 s, verificado entre operações. Aumentar prazos, reduzir fotos e coordenar transferências foram discutidos, mas não devem ser tratados como melhorias já implantadas.
- **Eventos rápidos podem não ser detectados.** Snapshots, confirmação em três quadros e estabilidade visual podem ocultar uma troca rápida entre veículos. O sistema classifica ocupação; não identifica o veículo individual.
- **Durações após interrupção assumem continuidade.** Preservar o último estado não revela mudanças físicas ocorridas enquanto a imagem ou a leitura estava indisponível. Se o início não foi observado, a duração não representa todo o período real.
- **Não há avaliação universal do modelo.** Treinamento local e funcionamento demonstrado não garantem desempenho em outros enquadramentos, iluminação, chuva, oclusões ou veículos. Não se declara aqui uma taxa de acerto sem seu protocolo e resultados de teste.
- **Corrente exige verificação elétrica.** A hipótese de sensor, sensibilidade, alimentação e calibração deve corresponder à montagem. A medida é de corrente, não de energia em kWh nem de porcentagem da bateria.
- **90 dias é política de retenção, não capacidade ilimitada.** Excesso de eventos pode esgotar espaço; consulte os contadores e exporte os registros.
- **Reprodução do treinamento exige atenção ao pacote.** Na revisão de 28/11, `requirements.txt` e `requirements-colab.txt` existiam localmente, mas ainda não estavam rastreados no Git, embora o empacotador os utilize. Um clone não deve ser considerado suficiente para reproduzir esse ambiente até esses arquivos serem revisados e incluídos.

### Próximo ensaio de continuidade

Manter o sistema em operação por tempo suficiente para reproduzir a perda de feedback e registrar, com horário, o último funcionamento normal e a primeira falha. Acompanhar separadamente o contador/idade das imagens, as leituras de corrente, a resposta do painel e as tentativas de entrega ao Telegram, além de memória, conexão e eventuais reinícios. Preservar os registros antes de reiniciar a placa, quando possível.

O objetivo é determinar **o que para primeiro e em que condição**, antes de atribuir a falha à rede ou modificar novamente o firmware. Esse ensaio está proposto; seus resultados ainda não estão disponíveis.

Não publique `secrets.h`, tokens ou senhas. Revise imagens identificáveis e dados de treinamento antes de disponibilizá-los. O painel usa HTTP local e não deve ser exposto diretamente à internet. Um canal público torna suas fotografias e mensagens acessíveis ao público.

## 5. Versionamento

O marco **`59095b2` — versão apresentada na FEE** preserva o estado existente em 28/11/2026. Ele identifica a apresentação, sem declarar solucionadas todas as pendências técnicas.

O acompanhamento está na branch `main`. Para conferir o destino remoto e o que ainda não foi publicado:

```powershell
git remote -v
git fetch origin
git log --oneline origin/main..HEAD
git diff --stat origin/main HEAD
```

Credenciais e dados locais não entram automaticamente no push. Verifique os arquivos preparados com `git diff --cached` antes de criar novos commits.
