# Caminho das pedras: da câmera ao reconhecimento de ocupação

> Guia para coleta, treinamento e avaliação de novos modelos. Revisão documental: 28/11/2026. O firmware já inclui um modelo local treinado; este roteiro não significa que o treinamento do projeto esteja pendente.

**Formato atual:** [entrada proporcional v2](FORMATO_PROPORCIONAL.md), largura 96,
altura proporcional fixa por modelo. Atualize firmware e scripts juntos; nao misture
os PGM antigos deformados com as novas capturas.

Para coleta de campo sem supervisao, consulte [Coleta automatica](COLETA_AUTOMATICA.md):
botao no painel, intervalo configuravel e salvamento de JPEG + PGM no computador,
sem precisar informar o estado da vaga durante a captura. Rotule depois.

## 1. Escopo do treinamento

O firmware atual contém uma **CNN compacta já treinada para o recorte local**.
Este guia descreve a preparação de novos modelos e a avaliação em outras condições.
A coleta também funciona sem um modelo treinado, situação em que a classificação
permanece inconclusiva. A identificação de recarga usa sensor de corrente e não
faz parte deste treinamento visual.

Os pesos precisam ser obtidos para esta arquitetura. Não são reutilizados pesos
de mAlexNet ou MobileNet: essas redes não podem ser copiadas diretamente para
`modelo_vaga.h`. A estratégia adotada consiste em recortar cada vaga, aprender
características com uma CNN compacta e avaliar imagens independentes.

Treinamento = calcular pesos no computador. Inferência = usar esses pesos no ESP.
O ESP não aprende sozinho, não se conecta ao Colab e não precisa do computador
depois que o modelo validado está gravado. A coleta não exige sensor de corrente.

## 2. O que a rede vai aprender

- `livre` (classe 0): vaga desocupada segundo a definição do seu estudo.
- `ocupada` (classe 1): veículo ocupando a região destinada à vaga.
- `inconclusiva`: saída do firmware quando a pontuação é intermediária, faltam
  confirmações ou existe erro de captura/modelo. Não é um rótulo de treino.

Defina antes da coleta como rotular veículo parcialmente dentro da vaga,
motocicletas e passagem momentânea de pessoas. Documente essa regra. Não rotule
uma mão em frente à câmera como veículo: isso ensina uma tarefa diferente.
Imagens realmente ambíguas podem ser reservadas para ensaio de rejeição, sem
inventar um rótulo para forçar o treinamento binário.

A rede recebe uma imagem cinza de largura 96 e altura proporcional (32 a 192 pixels),
fixa por dataset/modelo. Ela pode aprender contornos/texturas, mas
não é imune a sombras, obstrução e carro de cor semelhante ao piso. Esses casos
precisam aparecer no treinamento e, em outras sessões, no teste.

## 3. Comece pela coleta no local real

1. Grave o sketch `arduino/MonitorVagaCNN/MonitorVagaCNN.ino` conforme seu LEIA-ME.
2. Fixe a câmera onde será usada. Garanta que um carro ocupe detalhe suficiente
   na imagem e que o campo de visão não mude entre sessões.
3. Abra o painel, atualize a foto, delimite **a vaga inteira**, salve e aguarde.
4. Baixe uma amostra pelo botão. `sem_modelo_treinado` só é esperado se estiver
   sendo usado um header sem pesos; não é o estado normal do modelo atualmente versionado.
5. Assegure que o recorte realmente mostra uma vaga livre ou um veículo. O arquivo
   PGM pode ser aberto pelo Pillow e pelo notebook, mesmo que o Windows não o abra.

O coletor baixa o PGM produzido pelo próprio ESP, após a mesma decodificação,
recorte e redução usados na inferência. Isso evita treinar numa imagem colorida
ou redimensionada de outro modo e aplicar a rede numa entrada diferente.

## 4. Treino, validação e teste: separe ANTES

- **train**: imagens que alteram os pesos.
- **val**: imagens que orientam escolha do modelo, parada e limiares.
- **test**: reserva final; não usar para escolher pesos ou ajustar limites.

Separe por **dias/sessões e eventos de estacionamento**, não sorteando quadros
vizinhos de uma filmagem. Um carro parado fotografado 500 vezes não representa
500 situações independentes. Sempre que possível, reserve veículos/dias novos
para o teste. O script rejeita sessão repetida entre conjuntos e duplicatas
exatas, mas não consegue descobrir sozinho sessões renomeadas ou quase duplicatas.

Exemplo de organização:

```text
dataset/
  train/
    dia01_manha/
      livre/*.pgm
      ocupada/*.pgm
    dia02_tarde/...
  val/
    dia03/...
  test/
    dia04/...
```

Cada conjunto deve conter as duas classes. O desenho acima é ilustrativo, não
garante cobertura suficiente. Comece com algumas centenas de recortes variados
por classe para um piloto, distribuídos em diferentes situações; aumente conforme
os erros. Não existe quantidade mínima universal que garanta funcionar.

Inclua sol, sombra, nublado, iluminação noturna se fizer parte do uso, veículos
claros/escuros, tamanhos distintos, reflexos, piso molhado e obstruções relevantes.
Não alegue funcionamento em 24 horas se só coletou durante o dia.

## 5. Preparar Python e coletar — Windows/PowerShell

Use Python **3.10 ou 3.11**, com um ambiente separado. Na raiz do projeto:

```powershell
python -m venv treinamento_vaga/.venv
& ./treinamento_vaga/.venv/Scripts/python.exe -m pip install -r treinamento_vaga/requirements.txt
```

Se quiser apenas coletar e treinar no Colab, instale inicialmente só:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe -m pip install requests==2.32.3 Pillow==10.4.0 numpy==1.26.4
```

Com a vaga livre, substitua o IP pelo IP **do ESP**, não da câmera:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/coletar.py --esp http://192.168.0.136 --saida treinamento_vaga/dataset --split train --sessao dia01_manha --rotulo livre --quantidade 30 --intervalo 10
```

O programa solicita a senha do **painel**, sem mostrá-la. Ele tenta coletar 30 vezes,
uma a cada dez segundos, ignorando quadros idênticos. Pode salvar menos de 30.
Confirme que o estado continua livre durante todo esse período.

Pare com Ctrl+C antes de mudar a cena. Com um veículo na vaga:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/coletar.py --esp http://192.168.0.136 --saida treinamento_vaga/dataset --split train --sessao dia01_manha --rotulo ocupada --quantidade 30 --intervalo 10
```

Repita em outras situações. Use `--split val --sessao dia03` e
`--split test --sessao dia04` nos dias reservados. Uma sessão pode conter ambas as
classes, mas nunca deve aparecer em mais de um conjunto. Renomear uma sessão não
torna seus quadros independentes. Revise visualmente rótulos errados antes de treinar.

Para gerar páginas PNG com miniaturas e os rótulos, que podem ser abertas no Windows:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/revisar_dados.py --dados treinamento_vaga/dataset --saida treinamento_vaga/artefatos/revisao
```

Abra as páginas criadas e confira todas as imagens. Se encontrar um rótulo errado,
mova o PGM original para a classe correta dentro da mesma sessão; não edite apenas
a página PNG. Remova do dataset arquivos corrompidos e casos sem rótulo confiável.

## 6. Dados públicos ou locais?

**Dados locais são o ponto de partida recomendado.** Eles reproduzem sua câmera, posição,
compressão, vaga e iluminação. Para um sistema restrito a esse local, isso é
mais direto que tentar generalização universal na primeira versão.

PKLot e CNRPark-EXT podem complementar o treino, especialmente para diversidade
de veículos/cenários. Use os recortes de vagas já rotulados pelos autores, observe
as condições de uso e cite o dataset. Não alimente esta rede com uma foto de um
estacionamento inteiro rotulada como se fosse uma única vaga.

Para importar uma pasta contendo SOMENTE recortes livres já separados:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/importar_recortes.py --origem C:/dados/recortes_livres --saida treinamento_vaga/dataset --sessao publico_lote01 --rotulo livre
```

Repita com `ocupada`. O importador coloca imagens externas apenas no treino,
reduz por média de blocos preservando a proporção e rejeita largura original abaixo
de 96 ou altura de saída fora de 32..192. Não misture proporções diferentes no mesmo dataset. A conversão JPEG
do Pillow não é necessariamente idêntica à JPEGDEC; os dados locais PGM continuam
sendo a referência de implantação. Evite deixar um dataset público enorme dominar
os exemplos locais. Validação e teste finais devem representar a instalação real.

O script desta primeira versão carrega os recortes em RAM. Não importe o PKLot
inteiro: dez mil entradas float32 ocupam cerca de 352 MiB com altura 96 ou 703 MiB
com altura 192 só nos tensores, além
das demais cópias e do treinamento. Comece com um subconjunto selecionado e
documentado; uma base muito maior pede adaptação para leitura em lotes do disco.

Pré-treinamento público é opcional. Pode-se primeiro treinar esta MESMA arquitetura
com dados públicos e depois ajustar com dados locais usando
`--inicializar caminho/modelo.keras`. Isso não permite importar qualquer MobileNet.

## 7. Onde e como treinar

### Opção A — no próprio computador (mais direta neste projeto)

Uma GPU não é obrigatória para esta rede pequena. Execute:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/treinar.py --dados treinamento_vaga/dataset --saida treinamento_vaga/artefatos/ensaio01 --epocas 60
```

O script aprende os pesos, usa validação para parada antecipada e restaura a melhor
época. As únicas alterações sintéticas são brilho/contraste no treino; elas não
substituem diversidade real. Cada experimento deve usar uma pasta nova de saída.

Arquivos resultantes:

- `modelo.keras`: modelo completo para reutilização/ajuste.
- `modelo_vaga.h`: pesos para Arduino e um vetor de autoteste.
- `relatorio.json`: matriz de confusão, precisão, recall, cobertura e erros.
- `manifesto.json`: arquivos, sessões e hashes usados em cada conjunto.
- `historico.json`: evolução durante treinamento.
- `paridade_*.bin`: entradas e respostas para comparação numérica com C++.

### Opção B — Google Colab

O notebook atualizado instala TensorFlow 2.21.0, alinhado aos pacotes
tf-keras 2.21.0, tensorflow-text 2.21.1 e ydf-tf 2.21.0 observados no ambiente Colab utilizado nos testes,
separadamente do ambiente local (`requirements.txt`, TensorFlow 2.16.1).
Se voce ja abriu a versao antiga e recebeu "No matching distribution found",
substitua a celula de instalacao por:

```python
%pip install "tensorflow==2.21.0" "Pillow>=11,<13" "requests>=2.32,<3"
```

Nao execute novamente a instalacao antiga. Apos trocar a versao do TensorFlow,
reinicie a sessao Python e depois execute `%cd /content/vaga` antes do treinamento.
Execute `%pip check`: se houver conflitos, resolva-os antes de treinar. Confirme
`import tensorflow as tf; print(tf.__version__)`, que deve mostrar `2.21.0`.
Se essa pasta nao existir mais, repita o upload do ZIP. Nao e necessario alterar
imagens ou firmware. O novo notebook registra as versoes instaladas em
`ambiente_colab.txt` junto ao relatorio. A configuracao precisa ser validada no
ambiente Colab utilizado nos testes; execute obrigatoriamente a verificacao numerica ao final.

O notebook `TreinarVaga.ipynb` já organiza as etapas. Abra-o em
[Google Colab](https://colab.research.google.com/) usando Arquivo → Fazer upload de
notebook. O Colab recebe imagens para treinar; ele não acessa o IP privado do ESP.

Primeiro faça a coleta no seu computador e crie o pacote mínimo:

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/empacotar_colab.py --dados treinamento_vaga/dataset --saida treinamento_vaga/pacote_colab.zip
```

O ZIP inclui imagens, scripts e o `.ino`, mas não inclui `secrets.h`. Verifique
se pode enviar essas imagens à nuvem. Execute as células em ordem e baixe os
artefatos ao final; uma sessão do Colab pode expirar e apagar seus arquivos.

## 8. Como saber se funcionou antes de gravar

Leia `relatorio.json`, especialmente `results.test`:

- **Falso livre**: havia veículo e o sistema declarou livre.
- **Falso ocupado**: vaga livre declarada ocupada.
- **Inconclusivo**: o modelo se absteve. Deve entrar na avaliação, não sumir dela.
- **Cobertura**: fração de imagens nas quais aceitou decidir.

Não aceite uma alta acurácia isolada em um teste composto quase só por vagas
livres. Examine a matriz de confusão e os erros por condição. Defina antes o
quanto de falso alerta e demora o seu uso tolera. Não há um limiar universal de
acurácia que certifique o sistema.

Os limiares iniciais são `p_ocupada <= 0.15` para livre e `>= 0.85` para ocupada;
o intervalo vira inconclusivo. Eles são **pontos de partida**, não valores
calibrados. Ajuste-os usando validação, congele-os e só então avalie o teste.
`--limiar-livre` e `--limiar-ocupada` exportam os valores escolhidos. Softmax não
é garantia de probabilidade calibrada; uma CNN pode errar com pontuação alta.

O script produz também métricas de teste por conveniência. Se olhar os resultados
e alterar o modelo/limiar para melhorá-los, esse conjunto deixou de ser teste
final: reserve novas sessões independentes. O relatório mede quadros individuais;
o filtro temporal e as falhas de rede exigem ensaio separado em sequência.

## 9. Conferir o cálculo exportado

No Colab, o notebook já chama o teste. No Windows, precisa de um compilador C++
para computador, como g++ do MinGW. Isso é para validar, não para rodar o sistema.

```powershell
& ./treinamento_vaga/.venv/Scripts/python.exe treinamento_vaga/verificar_numerica.py --artefatos treinamento_vaga/artefatos/ensaio01 --compilador "D:/Program Files/GNU Octave/Octave-10.3.0/mingw64/bin/g++.exe"
```

O caminho acima exemplifica uma instalação do compilador. Em outra instalação,
use o caminho do g++ disponível. O teste extrai a função real do `.ino`, compila
com os pesos treinados e compara com as saídas do Keras (tolerância 0,0001).
Ele comprova equivalência numérica nos vetores; não comprova reconhecimento real.

## 10. Gravar e testar no local

1. Preserve seus artefatos de treino e copie `modelo_vaga.h` de `ensaio01` para
   `arduino/MonitorVagaCNN/modelo_vaga.h`.
2. Após a validação, altere `LIBERAR_CLASSIFICACAO=false` para `true` no `.ino`.
3. Compile e grave pela Arduino IDE. Confirme `[MODELO] autoteste=ok` no Serial.
4. Mantenha câmera e ROI iguais às da coleta. Não há fotografia de referência para
   registrar; a rede usa os pesos aprendidos e as imagens atuais.
5. Verifique livre → ocupada → livre, depois casos difíceis em sessões novas.
6. Observe `inference_ms`, memória livre, falhas e tempo até decisão. Três quadros
   diferentes são necessários; o tempo total inclui download, decode e inferência.
7. Se o modelo não atende, mantenha o sistema em ensaio. Inclua falhas no treino e
   obtenha outro teste independente; não ajuste só até acertar as mesmas fotos.

Mudar câmera, ângulo, vaga, iluminação estrutural ou ROI exige nova avaliação e,
possivelmente, novo treinamento. Esta versão não tem detecção formal de dados
fora da distribuição. Uma câmera coberta pode produzir uma pontuação indevida.
Antes de uso operacional, esses cenários precisam ser avaliados explicitamente.

## 11. O que documentar no artigo

Origem e licença dos dados; regra de rotulagem; sessões independentes; distribuição
das classes; arquitetura/normalização; versões, semente e critérios de parada;
escolha dos limiares; matriz de confusão/cobertura; falhas por condição; latência,
memória e estabilidade medidas na N8R2. Identifique a nova arquitetura como tal,
sem atribuir a ela os resultados de mAlexNet ou de outro hardware.

Esta infraestrutura deixa o experimento reproduzível, mas a contribuição e a
qualidade científica dependem dos resultados e da comparação com a literatura.

## Referências que orientaram a implementação

- [Amato et al., Deep Learning for Decentralized Parking Lot Occupancy Detection](https://iris.cnr.it/handle/20.500.14243/329617): classificar recortes de vagas com CNN compacta e avaliar generalização.
- [Hongyi Mei, Smart Parking Monitor](https://github.com/hmei3-hash/smart-parking-monitor): CNN pequena no S3; o próprio autor alerta sobre divisão aleatória de quadros semelhantes. Não há reutilização desses pesos nem reprodução declarada dos resultados.
- [TensorFlow: classificação de imagens](https://www.tensorflow.org/tutorials/images/classification): treino/validação, sobreajuste e aumento de dados.
- [Keras Conv2D](https://www.tensorflow.org/api_docs/python/tf/keras/layers/Conv2D): contrato das operações conferidas no núcleo C++.
- [CNRPark-EXT e modelos](http://cnrpark.it/): fonte opcional de recortes públicos.
