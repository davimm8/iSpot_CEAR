# Limiares ajustáveis da CNN

> Guia da configuração vigente da CNN. Revisão documental: 28/11/2026. Refere-se à pontuação do modelo treinado, não à antiga comparação de pixels.

No painel, use **Limiares da classificação da vaga** e clique em **Salvar limiares**.
São percentuais da pontuação de ocupação, não percentuais de pixels alterados.

- Livre quando pontuação < limite livre.
- Ocupada quando pontuação >= limite ocupada.
- Inconclusiva entre os limites.
- Limites iguais são aceitos: 50/50 resulta em livre abaixo de 50% e ocupada
  a partir de 50%, sem faixa inconclusiva por pontuação.
- Intervalo permitido: 0 <= livre <= ocupada <= 100.

Falhas, ausência de imagem, modelo indisponível e confirmação temporal ainda
podem resultar em inconclusiva. Os pesos do modelo não são modificados.
Reduzir a faixa ambígua não garante maior acurácia; valide com exemplos locais.

Os dois limites são gravados juntos em um blob NVS `cnn_lim`, no namespace
`vaga_cnn`. Após reiniciar, o firmware restaura o par se tamanho e valores forem
válidos; caso contrário, utiliza os padrões do modelo (atualmente 30/85%).
Nenhuma gravação é feita por imagem. Salvar os valores já ativos não grava flash.
Erro de gravação é mostrado no painel e preserva os valores ativos na RAM.

Ao alterar, a geração da análise é incrementada: resultados em processamento
com limites anteriores são descartados, e novas imagens precisam confirmar o
estado. A ROI e os pesos não mudam. O temporizador visual de envio recomeça e
avisos pendentes da revisão anterior são invalidados (um envio HTTP já em curso
pode terminar). O histórico pode delimitar um trecho parcial nessa mudança.

API autenticada: POST `/api/cnn/limiares`, campos `livre` e `ocupada` em
percentual, com `X-Vaga-Token`. GET `/api/status` retorna `limiar_livre` e
`limiar_ocupada` na escala 0–1. A página mostra separadamente os valores em uso.
