# Região do treinamento e histórico persistente

> Guia da ROI e de sua recuperação no firmware vigente. Revisão documental: 28/11/2026. A data dos metadados identifica a origem da região do treinamento, não uma versão obsoleta deste procedimento.

Fonte: `treinamento_vaga/dataset/train/29-10-26 - manha/originais ocupada/2026-10-29_08-35-03_647192_4bacfaaf.json`.

| Campo | Valor |
|---|---|
| x | 0.3220626 |
| y | 0.0859862 |
| largura normalizada | 0.3594998 |
| altura normalizada | 0.9140138 |
| Imagem de origem | 640 × 480 |
| Entrada da CNN | 96 × 183 |
| Pré-processamento | proporcional-v2 |

O firmware inclui essa região como **Treinamento 29/10/2026 - 96x183**.
Na primeira inicialização com o novo banco, ativa o treinamento e grava o banco
NVS. Uma ROI legada válida é importada como “Regiao anterior - migrada”, sem
depender do antigo IP. Não é possível reconstruir seleções antigas que já
foram sobrescritas; o histórico passa a acumular a partir desta versão.

Nos próximos boots, restaura a região que o usuário tiver escolhido. Uma falha
ao persistir o banco inicial é mostrada no painel; o treinamento continua ativo
na RAM. Uma falha em salvar/restaurar manualmente não substitui a escolha ativa.

No painel:

- **Restaurar região do treinamento**: reativa o recorte exato, com confirmação.
- **Regiões salvas / Restaurar selecionada**: reativa uma seleção do histórico.
- **Nome da nova região**: identifica a seleção ao usar Salvar nova região.
- A região ativa aparece como **EM USO**. Datas são mostradas em UTC−3.

O banco guarda a região fixa do treinamento e as **8 últimas regiões manuais**,
incluindo a legada quando presente. A mais antiga sai quando outra é adicionada
além dessa capacidade; a de treinamento nunca sai. Restaurar não duplica uma
entrada. Banco e seleção ativa são gravados juntos em `vaga_cnn/roi_banco`.
As antigas chaves `roi` e `camera` não são apagadas, mas deixam de ser a fonte
ativa. Não há gravação por imagem. O banco é independente do IP da câmera.

Alterações/restaurações são autenticadas, exigem confirmação e são recusadas
durante coleta automática. A restauração confere a revisão do histórico para
não restaurar outro item caso a lista tenha mudado em outro navegador. Se já
houver resolução conhecida, rejeita restaurar uma região cuja resolução de
origem seja diferente (a região legada não tem essa informação).

Aplicar uma região invalida a classificação anterior, incrementa a geração e
aguarda novas confirmações. Não altera o modelo, limiares, calibração elétrica
ou eventos Telegram já aceitos. Os intervalos de histórico podem ser parciais
na troca de contexto. A região de treinamento incorporada não pode ser editada;
uma nova seleção manual cria outra entrada.

**Coordenadas iguais não corrigem câmera movida, zoom ou enquadramento alterado.**
O JSON fornecido comprova a ROI dessa amostra; não foi feita uma auditoria de
todas as amostras do dataset. O teste automatizado compara os floats ao JSON,
confirma recorte 96×183 e exercita migração, seleção persistente, limite de
histórico e falha de escrita com NVS simulado. A confirmação física do mesmo
enquadramento continua necessária.
