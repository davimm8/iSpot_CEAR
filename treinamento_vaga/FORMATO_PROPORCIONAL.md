# Entrada proporcional v2

> Especificação do formato de entrada vigente (v2). Revisão documental: 28/11/2026. O modelo embarcado utiliza 96 × 183; as outras dimensões exemplificam novos recortes/modelos, não entradas intercambiáveis do mesmo modelo.

A partir desta versao, selecione livremente um retangulo. A largura da entrada da
CNN sera 96; a altura sera `arredondar(altura_original * 96 / largura_original)`.
O arredondamento e para o inteiro mais proximo, com empate para cima. A largura
original precisa ser pelo menos 96. Nao ha margens, corte adicional ou achatamento.

Exemplos: 200x400 -> 96x192; 300x400 -> 96x128; 400x200 -> 96x48.
Usamos os limites inteiros do recorte em pixels, nao apenas a proporcao do arraste.

## Limites e consistencia

A altura aceita e 32..192. Este e um limite implementado de buffers/arquitetura
para o N8R2, nao uma garantia de desempenho medida na placa. Se ultrapassado,
o painel recusa a selecao com uma explicacao; nunca limita a altura deformando a imagem.
Mantenha ROI e enquadramento fixos. Desabilite a coleta para alterar a ROI.
Novas dimensoes exigem outro conjunto/ensaio: o treinamento recusa misturar alturas.

O treinamento descobre a altura no dataset e exporta `LARGURA=96`, `ALTURA=H` e
`VERSAO=2` junto dos pesos. A inferencia C++ usa essas dimensoes; recorte de altura
diferente do modelo resulta em inconclusiva, com motivo explicito.

## Dados e modelos antigos

Os novos PGM incluem o comentario `# vaga-proporcional-v2`. A coleta e o treinamento
validam esse marcador e recusam PGM antigos, mesmo se medirem 96x96. Nao basta
inserir o comentario em uma imagem antiga: isso nao recupera os detalhes perdidos.
Preserve os JPEG originais e metadados antigos. Eles permitem reconstruir recortes
posteriormente; os PGM deformados nao devem ser misturados aos novos exemplos.
Os modelos v1 precisam ser treinados/exportados novamente; nao altere somente a versao.

Atualize firmware E scripts coletores. A estrutura de pastas de classes nao muda.
O importador externo tambem preserva proporcao; datasets externos de proporcoes
variadas precisam ser selecionados/preparados para a mesma geometria do modelo,
sem simplesmente esticar para caber. O empacotador Colab inclui `formato.py`.

Os testes sinteticos verificam infraestrutura, nao qualidade do reconhecimento.

## Verificacoes em 28/10/2026

- Firmware compilado com Arduino-ESP32 3.3.0 para N8R2: 1.161.959 bytes de programa,
  64.276 bytes globais (os buffers de PSRAM sao alocados durante a execucao).
- Nove testes de dados/recorte e quatro de coleta passaram.
- Treino/exportacao sinteticos em 96x192 concluidos. Os pesos sinteticos permanecem
  em tmp e NAO substituem o modelo do firmware.
- Dez vetores comparados entre Keras e nucleo C++: erro absoluto maximo ~0,00000006.
- Sintaxe JavaScript do painel e arquivos Python verificados.
- Falta gravar e medir estabilidade, memoria e latencia na placa real.
