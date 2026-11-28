# Recuperacao de timeout da camera — 28/10/2026

> REGISTRO HISTÓRICO — diagnóstico de 28/10/2026. Documenta uma correção específica, não comprova estabilidade da câmera nem resolução das falhas posteriores. Para a situação atual, consultar o [README principal](../README.md).

O log de campo mostrou um desafio inicial HTTP 401, seguido de falha de conexao
na requisicao autenticada (`transporte=28674`). O SDK conservava o status 401 anterior.
O firmware interpretava esse status como rejeicao de senha e parava de capturar.

O firmware agora limpa corpo/desafio/marcador de cabecalhos antes da segunda
requisicao e exige cabecalhos novos para interpretar o status. Erros de transporte
especificos prevalecem sobre 401/403 antigos. Falha de transporte continua como
`falha_http_camera`, sem bloqueio permanente, com espera de pelo menos 5 segundos
apos a falha antes de tentar novamente. Recusas reais de autenticacao mantem a
protecao existente contra repeticao de credenciais rejeitadas.

O desafio Digest inicial pode continuar produzindo o aviso de limite de tentativas
do SDK, pois o firmware calcula a resposta Digest manualmente. O caso esperado e
401 inicial seguido de 200 autenticado. Referencia do comportamento do SDK:
[esp_http_client_add_auth, ESP-IDF 5.5](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_http_client/esp_http_client.c).

No painel, atualizar foto nao dispara downloads sobrepostos; falhas HTTP ou de
decodificacao preservam a imagem anterior com mensagem explicita. Isso nao faz a
imagem anterior ser considerada atual pelo classificador ou coletor.

Os testes em `testar_recuperacao_http.py` executam a protecao C++ real com o codigo
28674 e um 401 antigo, desafio inicial legitimo, recusas reais, resposta parcial e
nova resposta 200. Tambem executam a funcao JavaScript real em ambiente simulado
para verificar cliques simultaneos, erro HTTP, JPEG invalido e recuperacao.

Necessario regravar a placa, recarregar o navegador e habilitar novamente a coleta.
Nao precisa alterar senhas ou arquivos do coletor. Validacao prolongada em campo
ainda e necessaria; a causa fisica do timeout (rede/carga/servidor da camera) nao
foi determinada. A correcao trata a recuperacao, sem prometer eliminar timeouts.
