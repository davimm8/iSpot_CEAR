// ============================================================
// 1. BIBLIOTECAS E CONFIGURACOES
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <TelegramCertificate.h>
#include <cJSON.h>
#include <atomic>
#include <time.h>
#include <cstring>

#if ARDUINO_USB_CDC_ON_BOOT
#define CONSOLE Serial0
#else
#define CONSOLE Serial
#endif

// Credenciais em arquivo local ignorado pelo Git.
// Crie secrets.h na mesma pasta, conforme exemplo abaixo.
#include "secrets.h"

constexpr uint32_t WIFI_RETRY_MS = 15000;
constexpr uint32_t INTERVALO_ENVIO_MS = 4000;
constexpr uint32_t VALIDADE_MENSAGEM_MS = 300000;
constexpr uint32_t PRAZO_HTTP_MS = 20000;
constexpr uint8_t MAX_TENTATIVAS = 3;
constexpr size_t MAX_TEXTO = 600;
constexpr size_t MAX_RESPOSTA = 4096;
constexpr uint8_t TAMANHO_FILA = 8;

// Sem pinos externos. Nesta etapa, os testes usam o Serial.

// ============================================================
// 2. TIPOS E ESTADO
// ============================================================

enum class EstadoVaga : uint8_t {
  Livre,
  Ocupada,
  Inconclusiva
};

enum class EtapaTelegram : uint8_t {
  Inicializando,
  AguardandoWifi,
  AguardandoRelogio,
  AguardandoMensagem,
  AguardandoEnvio,
  Enviando,
  Falha
};

struct Mensagem {
  char texto[MAX_TEXTO];
  uint32_t criadaEm;
};

struct RespostaHttp {
  char dados[MAX_RESPOSTA];
  size_t tamanho;
  uint32_t inicio;
};

struct ResultadoEnvio {
  bool sucesso;
  bool permanente;
  int codigo;
  uint32_t esperarMs;
};

QueueHandle_t filaTelegram = nullptr;

std::atomic<EtapaTelegram> etapaTelegram{
  EtapaTelegram::Inicializando
};

bool telegramPronto = false;
uint32_t ultimaTentativaWifi = 0;
uint32_t ultimoDiagnostico = 0;

// ============================================================
// 3. DECLARACOES DAS FUNCOES
// ============================================================

bool iniciarTelegram();
void manterWifi(uint32_t agora);
void lerEntradas();
void processarComando(char comando);
void informarDiagnostico(uint32_t agora);

const char *nomeEstado(EstadoVaga estado);
const char *nomeEtapa(EtapaTelegram etapa);

bool enfileirarMensagem(const char *texto);
bool publicarEstado(EstadoVaga estado, const char *motivo);
bool publicarAlerta(const char *descricao);

void tarefaTelegram(void *);
ResultadoEnvio enviarMensagem(const Mensagem &mensagem);
esp_err_t receberResposta(esp_http_client_event_t *evento);

// ============================================================
// 4. SETUP
// ============================================================

void setup() {
  CONSOLE.begin(115200);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  ultimaTentativaWifi = millis();

  // TLS precisa de horario valido para verificar o certificado.
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  telegramPronto = iniciarTelegram();

  CONSOLE.println("\n[TELEGRAM] Inicializacao concluida.");
  CONSOLE.println(
    "Comandos: t=teste, l=livre, o=ocupada, "
    "i=inconclusiva, a=alerta"
  );
}

// ============================================================
// 5. LOOP
// ============================================================

void loop() {
  const uint32_t agora = millis();

  manterWifi(agora);
  lerEntradas();
  informarDiagnostico(agora);

  // Cede um tick ao sistema; nao aguarda operacoes de rede.
  vTaskDelay(1);
}

// ============================================================
// 6. IMPLEMENTACAO DAS FUNCOES
// ============================================================

bool iniciarTelegram() {
  filaTelegram = xQueueCreate(
    TAMANHO_FILA, sizeof(Mensagem)
  );

  if (!filaTelegram) {
    etapaTelegram.store(EtapaTelegram::Falha);
    return false;
  }

  const BaseType_t resultado = xTaskCreate(
    tarefaTelegram,
    "telegram",
    12288,
    nullptr,
    1,
    nullptr
  );

  if (resultado != pdPASS) {
    vQueueDelete(filaTelegram);
    filaTelegram = nullptr;
    etapaTelegram.store(EtapaTelegram::Falha);
    return false;
  }

  return true;
}

void manterWifi(uint32_t agora) {
  if (WiFi.status() == WL_CONNECTED) return;

  if (agora - ultimaTentativaWifi < WIFI_RETRY_MS) {
    return;
  }

  ultimaTentativaWifi = agora;
  WiFi.reconnect();
}

void lerEntradas() {
  // Limita o trabalho por passagem pelo loop.
  for (uint8_t n = 0; n < 8 && CONSOLE.available(); ++n) {
    processarComando((char)CONSOLE.read());
  }
}

void processarComando(char comando) {
  bool aceito = false;

  switch (comando) {
    case 't':
      aceito = publicarAlerta(
        "[TESTE] Comunicacao com o ESP32 funcionando."
      );
      break;

    case 'l':
      aceito = publicarEstado(
        EstadoVaga::Livre, "[TESTE] Comando pelo Serial"
      );
      break;

    case 'o':
      aceito = publicarEstado(
        EstadoVaga::Ocupada, "[TESTE] Comando pelo Serial"
      );
      break;

    case 'i':
      aceito = publicarEstado(
        EstadoVaga::Inconclusiva,
        "[TESTE] Comando pelo Serial"
      );
      break;

    case 'a':
      aceito = publicarAlerta(
        "[TESTE] Veiculo na vaga sem recarga "
        "apos o tempo de tolerancia."
      );
      break;

    default:
      return;
  }

  CONSOLE.println(
    aceito
      ? "[TELEGRAM] Mensagem aceita na fila."
      : "[TELEGRAM] Mensagem rejeitada: verifique fila e texto."
  );
}

const char *nomeEstado(EstadoVaga estado) {
  switch (estado) {
    case EstadoVaga::Livre: return "LIVRE";
    case EstadoVaga::Ocupada: return "OCUPADA";
    default: return "INCONCLUSIVA";
  }
}

const char *nomeEtapa(EtapaTelegram etapa) {
  switch (etapa) {
    case EtapaTelegram::Inicializando:
      return "inicializando";
    case EtapaTelegram::AguardandoWifi:
      return "aguardando_wifi";
    case EtapaTelegram::AguardandoRelogio:
      return "aguardando_relogio";
    case EtapaTelegram::AguardandoMensagem:
      return "aguardando_mensagem";
    case EtapaTelegram::AguardandoEnvio:
      return "aguardando_envio";
    case EtapaTelegram::Enviando:
      return "enviando";
    default:
      return "falha";
  }
}

void informarDiagnostico(uint32_t agora) {
  if (agora - ultimoDiagnostico < 5000) return;
  ultimoDiagnostico = agora;

  const unsigned pendentes = filaTelegram
    ? (unsigned)uxQueueMessagesWaiting(filaTelegram)
    : 0;

  CONSOLE.printf(
    "[TELEGRAM] etapa=%s wifi=%s fila=%u\n",
    nomeEtapa(etapaTelegram.load()),
    WiFi.status() == WL_CONNECTED ? "conectado" : "desconectado",
    pendentes
  );
}

bool enfileirarMensagem(const char *texto) {
  if (!telegramPronto || !filaTelegram || !texto) {
    return false;
  }

  const size_t tamanho = strlen(texto);
  if (tamanho == 0 || tamanho >= MAX_TEXTO) {
    return false;
  }

  Mensagem mensagem{};
  memcpy(mensagem.texto, texto, tamanho + 1);
  mensagem.criadaEm = millis();

  // Nao espera se a fila estiver cheia.
  return xQueueSend(filaTelegram, &mensagem, 0) == pdTRUE;
}

bool publicarEstado(EstadoVaga estado, const char *motivo) {
  char texto[MAX_TEXTO];

  const int tamanho = snprintf(
    texto,
    sizeof(texto),
    "Vaga: %s\nMotivo: %s",
    nomeEstado(estado),
    motivo ? motivo : "nao informado"
  );

  if (tamanho < 0 || tamanho >= (int)sizeof(texto)) {
    return false;
  }

  return enfileirarMensagem(texto);
}

bool publicarAlerta(const char *descricao) {
  if (!descricao) return false;

  char texto[MAX_TEXTO];

  const int tamanho = snprintf(
    texto, sizeof(texto), "ALERTA\n%s", descricao
  );

  if (tamanho < 0 || tamanho >= (int)sizeof(texto)) {
    return false;
  }

  return enfileirarMensagem(texto);
}

esp_err_t receberResposta(esp_http_client_event_t *evento) {
  auto *resposta = static_cast<RespostaHttp *>(
    evento->user_data
  );

  if (!resposta) return ESP_FAIL;

  if (millis() - resposta->inicio > PRAZO_HTTP_MS) {
    return ESP_FAIL;
  }

  if (evento->event_id == HTTP_EVENT_ON_DATA) {
    if (evento->data_len <= 0) return ESP_OK;

    const size_t recebidos = (size_t)evento->data_len;

    if (recebidos >= MAX_RESPOSTA - resposta->tamanho) {
      return ESP_FAIL;
    }

    memcpy(
      resposta->dados + resposta->tamanho,
      evento->data,
      recebidos
    );

    resposta->tamanho += recebidos;
    resposta->dados[resposta->tamanho] = '\0';
  }

  return ESP_OK;
}

ResultadoEnvio enviarMensagem(const Mensagem &mensagem) {
  ResultadoEnvio resultado{false, false, 0, 5000};

  cJSON *pedido = cJSON_CreateObject();
  if (!pedido) return resultado;

  const bool preparado =
    cJSON_AddStringToObject(
      pedido, "chat_id", TELEGRAM_CHAT_ID
    ) &&
    cJSON_AddStringToObject(
      pedido, "text", mensagem.texto
    );

  char *corpo = preparado
    ? cJSON_PrintUnformatted(pedido)
    : nullptr;

  cJSON_Delete(pedido);
  if (!corpo) return resultado;

  const String url =
    String("https://api.telegram.org/bot") +
    TELEGRAM_BOT_TOKEN + "/sendMessage";

  RespostaHttp resposta{};
  resposta.inicio = millis();

  esp_http_client_config_t configuracao{};
  configuracao.url = url.c_str();
  configuracao.method = HTTP_METHOD_POST;
  configuracao.cert_pem = TELEGRAM_CERTIFICATE_ROOT;
  configuracao.timeout_ms = 8000;
  configuracao.disable_auto_redirect = true;
  configuracao.event_handler = receberResposta;
  configuracao.user_data = &resposta;

  esp_http_client_handle_t cliente =
    esp_http_client_init(&configuracao);

  if (!cliente) {
    cJSON_free(corpo);
    return resultado;
  }

  esp_http_client_set_header(
    cliente, "Content-Type", "application/json"
  );

  esp_http_client_set_post_field(
    cliente, corpo, strlen(corpo)
  );

  const esp_err_t transporte =
    esp_http_client_perform(cliente);

  const int http =
    esp_http_client_get_status_code(cliente);

  const bool completo =
    esp_http_client_is_complete_data_received(cliente);

  esp_http_client_cleanup(cliente);
  cJSON_free(corpo);

  resultado.codigo = http;

  CONSOLE.printf(
    "[TELEGRAM] HTTP=%d transporte=%d\n",
    http, (int)transporte
  );

  if (transporte != ESP_OK || !completo) {
    return resultado;
  }

  cJSON *json = cJSON_Parse(resposta.dados);
  if (!json) return resultado;

const cJSON *descricao =
  cJSON_GetObjectItemCaseSensitive(json, "description");

if (cJSON_IsString(descricao) && descricao->valuestring) {
  CONSOLE.printf(
    "[TELEGRAM] Descricao: %s\n",
    descricao->valuestring
  );
}



  const cJSON *ok =
    cJSON_GetObjectItemCaseSensitive(json, "ok");

  resultado.sucesso =
    http == 200 && cJSON_IsTrue(ok);

  const cJSON *erro =
    cJSON_GetObjectItemCaseSensitive(json, "error_code");

  if (cJSON_IsNumber(erro)) {
    resultado.codigo = erro->valueint;
  }

  const cJSON *parametros =
    cJSON_GetObjectItemCaseSensitive(json, "parameters");

  const cJSON *espera =
    cJSON_GetObjectItemCaseSensitive(parametros, "retry_after");

  if (resultado.codigo == 429) {
    // Respeita o intervalo solicitado pelo Telegram.
    resultado.esperarMs = 60000;

    if (cJSON_IsNumber(espera) && espera->valuedouble > 0) {
      double segundos = espera->valuedouble;
      if (segundos > 86400) segundos = 86400;
      resultado.esperarMs = (uint32_t)(segundos * 1000) + 1000;
    }
  }

  resultado.permanente =
    resultado.codigo >= 400 &&
    resultado.codigo < 500 &&
    resultado.codigo != 408 &&
    resultado.codigo != 429;

  cJSON_Delete(json);
  return resultado;
}

void tarefaTelegram(void *) {
  Mensagem atual{};
  bool temMensagem = false;
  bool bloqueado = false;
  uint8_t tentativas = 0;

  uint32_t inicioEspera = millis();
  uint32_t duracaoEspera = 0;

  for (;;) {
    const uint32_t agora = millis();

    if (bloqueado) {
      etapaTelegram.store(EtapaTelegram::Falha);
    } else {
      // Mensagens antigas nao devem virar alertas atuais.
      if (temMensagem &&
          agora - atual.criadaEm >= VALIDADE_MENSAGEM_MS) {
        CONSOLE.println("[TELEGRAM] Mensagem expirada.");
        temMensagem = false;
      }

      if (WiFi.status() != WL_CONNECTED) {
        etapaTelegram.store(EtapaTelegram::AguardandoWifi);
      } else if (time(nullptr) < 1700000000) {
        etapaTelegram.store(EtapaTelegram::AguardandoRelogio);
      } else {
        if (!temMensagem) {
          temMensagem =
            xQueueReceive(filaTelegram, &atual, 0) == pdTRUE;
          tentativas = 0;
        }

        if (!temMensagem) {
          etapaTelegram.store(
            EtapaTelegram::AguardandoMensagem
          );
        } else if (
          agora - atual.criadaEm >= VALIDADE_MENSAGEM_MS
        ) {
          CONSOLE.println("[TELEGRAM] Mensagem expirada.");
          temMensagem = false;
        } else if (agora - inicioEspera < duracaoEspera) {
          etapaTelegram.store(
            EtapaTelegram::AguardandoEnvio
          );
        } else {
          etapaTelegram.store(EtapaTelegram::Enviando);

          const ResultadoEnvio resultado =
            enviarMensagem(atual);

          ++tentativas;
          inicioEspera = millis();

          if (resultado.sucesso) {
            CONSOLE.println("[TELEGRAM] Entrega confirmada.");
            temMensagem = false;
            duracaoEspera = INTERVALO_ENVIO_MS;
          } else if (resultado.permanente) {
            // Evita insistir com token, grupo ou permissao invalidos.
            CONSOLE.println(
              "[TELEGRAM] Erro permanente. "
              "Confira token, grupo e permissao; depois reinicie."
            );
            bloqueado = true;
            etapaTelegram.store(EtapaTelegram::Falha);
          } else {
            duracaoEspera = resultado.esperarMs;

            if (resultado.codigo != 429) {
              duracaoEspera =
                5000UL << (tentativas - 1);
            }

            if (tentativas >= MAX_TENTATIVAS) {
              CONSOLE.println(
                "[TELEGRAM] Limite de tentativas atingido."
              );
              temMensagem = false;
            }
          }
        }
      }
    }

    // Apenas a tarefa de comunicacao aguarda este intervalo.
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}