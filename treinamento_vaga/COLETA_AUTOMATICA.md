# Coleta de campo pelo painel

> Guia de coleta vigente no MonitorVagaCNN. Revisão documental: 28/11/2026. A coleta ocorre no computador e pode ser utilizada para preparar novos treinamentos.

Esta coleta usa a ESP para preparar as imagens e um computador para armazenar.
Nao exige modelo treinado nem rotulo informado durante a captura. O computador
deve permanecer ligado, sem suspensao, na mesma rede da ESP e com o coletor aberto.
O navegador pode fechar; o celular pode controlar o painel, mas nao armazena as fotos.
Sem o coletor no computador, habilitar o botao nao salva arquivos.

## Preparar uma vez

1. Grave a versao atual de `arduino/MonitorVagaCNN/MonitorVagaCNN.ino`.
2. Abra o painel pelo IP mostrado no Serial. Selecione e salve a ROI.
3. No PowerShell, na raiz do projeto, prepare o ambiente (se ainda nao existir):

```powershell
python -m venv treinamento_vaga/.venv
& ./treinamento_vaga/.venv/Scripts/python.exe -m pip install requests Pillow
```

## Iniciar cada dia

Execute, substituindo o IP pelo endereco atual da ESP:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/coletar_automatico.py --esp http://192.168.3.145 --saida ./coletas_campo
```

Digite a senha do PAINEL, nao a senha da camera. Use apenas um coletor por ESP.
Abra o painel, aguarde o indicador de coletor conectado, escolha o intervalo em
segundos (120 = dois minutos; 240 = quatro) e clique **Habilitar / aplicar intervalo**.
A primeira coleta ocorre imediatamente, depois no intervalo configurado, com
resolucao de agendamento de cerca de dois segundos, acrescida de atrasos de rede.
Nao e um sistema de captura em tempo real. Ele salva o quadro recente disponivel;
nao comanda a exposicao da camera naquele exato instante.

Confirme o primeiro par no computador e o retorno de salvamento no painel.
**Desabilitar coleta** impede novas solicitacoes; um download/gravação ja iniciado
pode terminar. Ctrl+C encerra o processo no computador. Reiniciar a ESP desabilita
a coleta e restaura o intervalo padrao de 240 s. Reiniciar somente o coletor, com
coleta ainda habilitada na ESP, retoma com uma captura imediata.

O processo consulta o controle a cada dois segundos. Sem rede, tenta reconectar;
nao cria uma fila para recuperar horarios perdidos. Sem quadro recente/ROI valida,
com erro de disco ou par invalido, informa falha em vez de confirmar salvamento.
Uma falha na confirmacao HTTP pode deixar o arquivo salvo no PC mesmo sem atualizar
o painel: a pasta local e a fonte de verificacao. A ESP nao guarda uma copia historica.
O indicador conectado informa contato recente, nao garante que o disco esteja funcionando.

## Painel e coletor ao mesmo tempo

O firmware corrigido reutiliza o desafio Digest durante cada boot. Isso evita que
um login no navegador invalide a autenticacao do coletor (o WebServer do core 3.3.0
original troca o desafio global a cada pedido de login). A senha e o token de escrita
continuam obrigatorios; a biblioteca Arduino instalada nao precisa ser modificada.
Depois de atualizar a placa, recarregue a pagina e reinicie o coletor caso ele tenha
encerrado com erro 401. A reinicializacao da ESP desabilita a coleta: habilite novamente.
Os mesmos arquivos Python podem continuar sendo usados no outro computador.

## Arquivos

```text
coletas_campo/
  2026-10-28/
    2026-10-28_08-30-00_123456_a1b2c3d4.jpg
    2026-10-28_08-30-00_123456_a1b2c3d4.json
    2026-10-28_08-30-00_123456_a1b2c3d4.pgm
```

Os tres arquivos ficam soltos na pasta do dia, com nome-base identico. Ordene por
Nome no Explorador para agrupar cada trio. O nome usa data e hora LOCAL do computador,
com microssegundos e um identificador para evitar colisoes. Confira o fuso horario
do computador coletor. Isso permite selecionar periodos como manha, tarde e noite.

O `.jpg` e o JPEG recebido da camera, sem recompressao (nao e RAW do sensor).
O `.pgm` e o recorte cinza de largura 96 e altura proporcional (32..192)
daquele mesmo quadro, sem margens nem deformacao. A copia dos dois na
ESP ocorre sob o mesmo mutex. Os metadados incluem ROI, resolucao, numero do quadro,
idade do quadro no envio, intervalo, hashes e horario de recebimento do computador.
Mantenha o relogio do computador correto; esse horario nao e a exposicao exata da camera.
Os numeros de quadro podem reiniciar com a ESP; os nomes de arquivos sao independentes.

Os arquivos sao gravados com sufixo temporario `.part` e publicados individualmente;
o JSON e publicado por ultimo, apos as duas imagens. Nao existe atomicidade conjunta
para tres arquivos soltos. Em queda abrupta, arquivos `.part` ou imagens sem JSON
podem indicar uma captura incompleta e devem ser inspecionados. Falhas normais de
gravacao removem somente os arquivos incompletos daquela tentativa. Faca backup diariamente.

O treinamento atual NAO usa o JSON: le o rotulo pela pasta livre/ocupada. Preserve
o JSON como registro da ROI, resolucao, horarios e hashes, util para auditar a coleta
ou reconstruir o recorte a partir do JPEG. Nao e necessario preencher `label`.
As capturas anteriores em subpastas nao sao movidas por esta atualizacao. Para novas
capturas, substitua somente `coletar_automatico.py` e reinicie o coletor; nao regrave a ESP.

## Rotular e selecionar depois

Os arquivos sao deliberadamente **sem rotulo** (`label: null`). A saida da CNN nao
e usada como verdade de treinamento. Revise cada captura pelo JPEG: livre, ocupada,
ou excluir da selecao quando ambiguo. Preserve os originais mesmo ao excluir uma
imagem do treinamento. Para usar os scripts de treinamento existentes, copie apenas
os PGM selecionados para a estrutura `dataset/train|val|test/sessao/livre|ocupada`
descrita no GUIA.md; a pasta bruta nao deve ser passada diretamente ao treinamento.
Mantenha um registro dos nomes das capturas selecionadas e dos rotulos atribuidos.

Separar por dia/evento evita que imagens vizinhas aparecam em treino e teste.
Nao e necessario ter exatamente o mesmo numero em cada classe. O treinamento ja
pondera as classes. Priorize diversidade de veiculos, iluminacao e eventos; reduza
redundancia somente na selecao, sem apagar o acervo. Teste deve representar o uso real,
com resultados por classe, nao apenas acuracia global.

Em 24 h, 120 s produz no maximo aproximadamente 720 pares/dia; 240 s, 360 pares/dia.
Em cinco dias sao aproximadamente 3.600 ou 1.800 pares. O teto de JPEG de 256 KiB
mais PGM de ate cerca de 18 KiB resulta em aproximadamente 0,94 GiB ou 0,47 GiB,
respectivamente, sem contar metadados e overhead do sistema de arquivos. Reserve
espaco adicional; os JPEG reais podem ser bem menores. Falhas reduzem essas quantidades.

## Validacao

`testar_coleta_automatica.py` verifica formatos, rejeicao de arquivo truncado e
resolucao incoerente, preservacao dos bytes e criacao do diretorio de um par completo.
A estabilidade de uma coleta durante dias, no Wi-Fi e armazenamento reais, precisa
ser testada em campo. A implementacao nao exige alterar credenciais da camera.
