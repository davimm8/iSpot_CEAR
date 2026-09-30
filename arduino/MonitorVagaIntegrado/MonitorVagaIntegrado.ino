// 1. BIBLIOTECAS E CONFIGURACOES
#include <Arduino.h>
// Saida validada pelo TesteSerialS3: ponte USB-UART (UART0).
// Com CDC habilitado, Serial aponta para o USB nativo, portanto usamos Serial0.
#if ARDUINO_USB_CDC_ON_BOOT
#define CONSOLE Serial0
#else
#define CONSOLE Serial
#endif
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <JPEGDEC.h> // Gerenciador de Bibliotecas: JPEGDEC, de Larry Bank
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <esp_http_client.h>
#include <cJSON.h>
#include <mbedtls/version.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <atomic>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <time.h>
#include <math.h>
// Configuracao local: copie secrets.example.h para secrets.h.
#include "secrets.h"

// Sem pinos externos nesta etapa: camera via Wi-Fi, configuracao no painel.
constexpr uint32_t HTTP_TIMEOUT_MS=6000, HTTP_TOTAL_MS=15000;
constexpr uint32_t STAGE_LIMIT_MS=25000, DECODE_LIMIT_MS=3000, WIFI_RETRY_MS=15000;


constexpr size_t JPEG_CAP=256*1024, GRAY_CAP=640*360;
constexpr uint32_t INTERVAL_MS=5000, STALE_MS=20000, IDENTICAL_MS=30000;
constexpr uint32_t STORE_MAGIC=0x56414734;
// mbedTLS 3 (Arduino-ESP32 3.x) removeu o sufixo _ret.
#if MBEDTLS_VERSION_MAJOR >= 3
#define vaga_sha1_starts mbedtls_sha1_starts
#define vaga_sha1_update mbedtls_sha1_update
#define vaga_sha1_finish mbedtls_sha1_finish
#define vaga_sha256 mbedtls_sha256
#else
#define vaga_sha1_starts mbedtls_sha1_starts_ret
#define vaga_sha1_update mbedtls_sha1_update_ret
#define vaga_sha1_finish mbedtls_sha1_finish_ret
#define vaga_sha256 mbedtls_sha256_ret
#endif



#include <esp_sntp.h>
#include <TelegramCertificate.h> // UniversalTelegramBot: certificado TLS
// Mantemos TZ=UTC0 para o ONVIF. Apenas a apresentacao recebe UTC-3.
constexpr int32_t FUSO_LOCAL_SEGUNDOS=-3*3600;
constexpr uint32_t ESTABILIDADE_AVISO_MS=10000;
constexpr uint32_t VALIDADE_NTP_SEGUNDOS=24UL*60*60;
namespace telegram {
constexpr uint32_t INTERVALO_ENVIO_MS=4000, VALIDADE_MENSAGEM_MS=300000;
constexpr uint32_t PRAZO_HTTP_MS=20000;
constexpr uint8_t MAX_TENTATIVAS=3, TAMANHO_FILA=8;
constexpr size_t MAX_TEXTO=600, MAX_RESPOSTA=4096;
}

// 2. TIPOS E ESTADO

// Arduino-ESP32 2.0.16 usa C++11. Os testes usam C++17 para avaliar
// a mesma logica em static_assert; nao exige flags especiais na Arduino IDE.
#if __cplusplus >= 201402L
#define VAGA_CONSTEXPR constexpr
#else
#define VAGA_CONSTEXPR
#endif

namespace vision {
constexpr unsigned GW = 32, GH = 24, N = GW * GH;
enum class State : uint8_t { Unknown, Free, Occupied };

struct Roi { float x, y, w, h; }; // Coordenadas normalizadas, entre 0 e 1.
struct Settings {
    Roi roi;
    float free_ratio, occupied_ratio;
    uint8_t pixel_delta, confirmations;
};



// Area averaging: nenhum pixel fora da ROI participa da classificacao.

struct Stats { float mean, deviation, clipped, gradient; };


struct Result { State state; float changed, mean_delta; const char *reason; };
// Heuristica de mudanca de aparencia, nao detector semantico de veiculos.

struct Filter {
    State candidate=State::Unknown;
    uint8_t count=0;
    VAGA_CONSTEXPR void reset() { candidate=State::Unknown; count=0; }
    VAGA_CONSTEXPR State update(State current, unsigned required) {
        if (current==State::Unknown) { reset(); return State::Unknown; }
        if (candidate!=current) { candidate=current; count=1; }
        else if (count<255) ++count;
        return count>=required ? current : State::Unknown;
    }
};
struct JpegInfo { uint16_t width, height; };

} // namespace vision


// Leitor limitado as respostas SOAP de horario e snapshot. Sem DTD,
// entidades externas ou biblioteca XML do SDK. Entrada limitada a 16 KiB.
namespace onvif_xml {
struct Fields {
    std::string uri;
    int year=0, month=0, day=0, hour=-1, minute=-1, second=-1;
};



} // namespace onvif_xml
class CameraClient {
public:
    bool begin();
    bool snapshotUri(String &uri);
    bool download(const String &uri,uint8_t *jpeg,size_t capacity,size_t &length);
    bool syncClock();
    const char *error() const { return error_; }
private:
    bool soap(const char *path, const char *operation, const String &parameters, bool security);
    bool request(const String &url, const String *body, const String &action,
                 uint8_t *target, size_t capacity, size_t &length);
    bool trusted(const String &url) const;
    String endpoint(const char *path) const;
    String securityHeader();
    uint8_t *xml_=nullptr;
    size_t xmlLength_=0;
    int64_t epoch_=0, clockMicros_=0;
    const char *error_="inicializando";
};
struct Stored {
    uint32_t magic, cameraSignature;
    vision::Settings settings;
    uint16_t width, height;
    uint8_t roiConfirmed, referenceValid;
    uint8_t reference[vision::N];
    uint32_t checksum;
};
struct Shared {
    Stored stored={};
    uint32_t generation=0,frameId=0,frameAt=0,resultAt=0,failures=0;
    size_t jpegSize=0;
    uint32_t decisionFrameId=0;
    time_t decisionEpoch=0;
    bool calibrate=false,persist=false;
    vision::State state=vision::State::Unknown;
    float changed=0;
    const char *reason="inicializando";
} shared;
SemaphoreHandle_t guard;
uint8_t *frameCache=nullptr;
WebServer server(80);
CameraClient camera;
Preferences preferences;
String csrf;
bool nvsReady=false;
// Etapas lentas executadas pela tarefa de trabalho; o loop apenas agenda e recebe.
enum class Etapa { INICIALIZANDO, AGUARDANDO_WIFI, AGUARDANDO_INTERVALO,
                   SINCRONIZANDO, SOLICITANDO_URL, BAIXANDO_JPEG,
                   DECODIFICANDO, CLASSIFICANDO, FALHA };
struct RespostaTrabalho { bool ok; const char *erro; };
struct CicloCaptura {
    Stored record;
    uint32_t generation=0;
    bool calibrate=false;
    uint8_t *jpeg=nullptr, *gray=nullptr;
    size_t length=0;
    String uri;
    unsigned width=0,height=0;
};
struct Decode { uint8_t *gray; unsigned width,height; size_t written; uint32_t started; };
Etapa etapa=Etapa::INICIALIZANDO;
QueueHandle_t filaTrabalho=nullptr,filaResultado=nullptr;
bool pronto=false, tarefaOcupada=false;
bool autenticacaoBloqueada=false;
std::atomic<bool> falhaFatal{false};
std::atomic<bool> estadoForcadoInconclusivo{false};
const char *diagnosticoInicial="inicializando";
uint32_t ultimoCiclo=0,inicioEtapa=0,ultimaReconexao=0;
CicloCaptura ciclo;
vision::Filter filtro;
JPEGDEC decodificador;


namespace camera_detail {
constexpr size_t XML_CAP = 16384;
const char *DEVICE_NS = "http://www.onvif.org/ver10/device/wsdl";
const char *MEDIA_NS = "http://www.onvif.org/ver10/media/wsdl";
struct Sink { uint8_t *data; size_t cap, len; bool overflow; uint32_t started; String challenge; };
struct DesafioDigest { std::string realm,nonce,opaque,algorithm,qop; };
using XmlFields = onvif_xml::Fields;

}



// Uptime em segundos: nao depende de saltos do relogio civil.
std::atomic<uint32_t> ultimaSincroniaNtpSegundos{0};
std::atomic<bool> ntpSincronizado{false};
struct ObservacaoVaga {
    vision::State estado;
    const char *motivo;
};
struct AvisoAutomatico {
    bool observado=false;
    vision::State candidato=vision::State::Unknown;
    uint32_t desde=0, revisao=1, ultimaEnfileirada=0;
} avisoAutomatico;
namespace telegram {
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
  uint32_t revisao; // zero: alerta/teste; outros: versao do estado automatico
  uint8_t *foto; // Posse transferida para a fila; liberar em todas as saidas.
  size_t fotoSize;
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

uint32_t ultimoDiagnostico = 0;


std::atomic<uint32_t> revisaoAtual{1};
std::atomic<bool> fotoReservada{false}; // No maximo um JPEG pendente/em envio.
std::atomic<bool> bloqueioPermanente{false};

}

// 3. DECLARACOES DAS FUNCOES
namespace vision {
inline const char *name(State s);
inline VAGA_CONSTEXPR Settings defaults();
inline VAGA_CONSTEXPR bool validRoi(Roi r);
inline VAGA_CONSTEXPR bool validSettings(const Settings &s);
inline VAGA_CONSTEXPR bool crop(const uint8_t *gray, unsigned width, unsigned height, Roi r, uint8_t *out);
inline VAGA_CONSTEXPR Stats stats(const uint8_t *data);
inline VAGA_CONSTEXPR bool usable(Stats s);
inline VAGA_CONSTEXPR Result classify(const uint8_t *image, const uint8_t *reference, const Settings &s);
inline VAGA_CONSTEXPR bool jpegInfo(const uint8_t *data, size_t size, JpegInfo &out);
}
namespace onvif_xml {
inline std::string local(const std::string &s);
inline bool decode(const std::string &s,std::string &out);
inline bool parse(const unsigned char *data,size_t size,Fields &f);
}
extern const char PANEL_HTML[] PROGMEM;
uint32_t hashBytes(const void *data,size_t length);
uint32_t signature();
void load();
bool save(Stored record);
void unknown(const char *reason,bool failure=true);
bool auth(bool write=false);
bool number(const char *key,float &value);
void status();
void frame();
void invalidate();
void routes();
bool configured();
namespace camera_detail {
esp_err_t receive(esp_http_client_event_t *e);
String escaped(const String &s);
String b64(const uint8_t *data,size_t length);
bool lerDesafioDigest(const std::string &header,DesafioDigest &d);
std::string hashDigest(const std::string &text,bool sha256);
std::string citarDigest(const std::string &text);
std::string autorizacaoDigest(const DesafioDigest &d,const std::string &user,const std::string &password,
                             const std::string &uri,const std::string &cnonce);
}

bool inicializarMemoria();
void informarDiagnostico(uint32_t agora);
bool iniciarTarefas();
void manterWifi(uint32_t agora);
void consumirResultado(uint32_t agora);
void agendarCaptura(uint32_t agora);
void verificarPrazo(uint32_t agora);
void enviarEtapa(Etapa proxima,uint32_t agora);
void encerrarCiclo(const char *erro,uint32_t agora);
void tarefaCamera(void *);
void tarefaPainel(void *);
bool executarEtapa(Etapa operacao);
void prepararCiclo();
bool decodificarJpeg();
int receberBlocoJpeg(JPEGDRAW *bloco);
void classificarRegiao();
bool imagemRepetida(uint32_t agora);




void aoSincronizarNtp(struct timeval *);
bool relogioValido();
void formatarDataHora(char *destino,size_t capacidade);
void acompanharRelogio(uint32_t agora);
ObservacaoVaga observarVaga(const Shared &s,uint32_t agora);
void publicarMudancas(uint32_t agora);
bool atualizarAviso(AvisoAutomatico &aviso,vision::State estado,uint32_t agora);
namespace telegram {
bool iniciarTelegram();

void lerEntradas();
void processarComando(char comando);
void informarDiagnostico(uint32_t agora);

const char *nomeEstado(EstadoVaga estado);
const char *nomeEtapa(EtapaTelegram etapa);

bool enfileirarMensagem(const char *texto, uint32_t revisao=0);
bool publicarEstado(EstadoVaga estado, const char *motivo, uint32_t revisao=0);
bool publicarAlerta(const char *descricao);

void tarefaTelegram(void *);
ResultadoEnvio enviarMensagem(const Mensagem &mensagem);
bool publicarDecisao(const Shared &decisao,const ObservacaoVaga &observacao,uint32_t revisao);
bool mesmaDecisao(const Shared &a,const Shared &b);
void liberarMensagem(Mensagem &mensagem);
char *montarCorpoFoto(const Mensagem &mensagem,String &contentType,size_t &tamanho);
esp_err_t receberResposta(esp_http_client_event_t *evento);


}

// 4. SETUP: INICIALIZACAO

void setup() {
    CONSOLE.begin(115200);
    CONSOLE.println("[VAGA] iniciando firmware / console UART0");
    esp_log_level_set("HTTP_CLIENT",ESP_LOG_NONE);
    setenv("TZ","UTC0",1); tzset();
    if(!configured()) { diagnosticoInicial="preencha_credenciais"; falhaFatal=true; etapa=Etapa::FALHA; return; }
    if(!inicializarMemoria()) { diagnosticoInicial="falha_memoria_confira_QSPI_PSRAM"; falhaFatal=true; etapa=Etapa::FALHA; return; }
    load();
    char token[33]; uint8_t random[16]; esp_fill_random(random,sizeof(random));
    for(unsigned i=0;i<16;++i) snprintf(token+2*i,3,"%02x",random[i]);
    csrf=token;
    WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID,WIFI_PASSWORD);
    if(!iniciarTarefas()) { diagnosticoInicial="falha_criacao_tarefas"; falhaFatal=true; etapa=Etapa::FALHA; return; }
    sntp_set_time_sync_notification_cb(aoSincronizarNtp);
    configTime(0,0,"pool.ntp.org","time.google.com","time.cloudflare.com");
    telegram::telegramPronto=telegram::iniciarTelegram();
    CONSOLE.println("[INTEGRADO] Serial: t=teste Telegram; l/o/i=estados simulados; a=alerta simulado");
    pronto=true;
    diagnosticoInicial="inicializado";
    etapa=Etapa::AGUARDANDO_WIFI;
    ultimoCiclo=millis()-INTERVAL_MS;
}



// 5. LOOP: SEQUENCIA DE TRABALHO

void loop() {
    informarDiagnostico(millis()); // Tambem informa falhas e espera por Wi-Fi.
    telegram::lerEntradas();
    telegram::informarDiagnostico(millis());
    acompanharRelogio(millis());
    if(!pronto) { vTaskDelay(1); return; }
    const uint32_t agora=millis();
    manterWifi(agora);             // Reconecta por tempo, sem esperar a rede.
    publicarMudancas(agora);       // Fila Telegram; nao faz HTTPS no loop.
    verificarPrazo(agora);         // Detecta trabalho que ultrapassou seu limite.
    consumirResultado(agora);      // Recebe a etapa terminada e avanca a sequencia.
    agendarCaptura(agora);         // Inicia um novo ciclo quando chega a hora.
    vTaskDelay(1);                 // Cede UM tick ao RTOS; nao define o intervalo de captura.
}



// 6. IMPLEMENTACAO DAS FUNCOES

void informarDiagnostico(uint32_t agora) {
    static uint32_t ultimaMensagem=0;
    static char mensagem[160];
    static size_t pendentes=0,enviados=0;
    // Envia blocos pequenos pela UART0, sem esperar pelo Monitor Serial.
    if(enviados<pendentes) {
        size_t quantidade=pendentes-enviados;
        if(quantidade>32) quantidade=32;
        size_t aceitos=CONSOLE.write((const uint8_t *)mensagem+enviados,quantidade);
        enviados+=aceitos>quantidade?quantidade:aceitos;
        // Descarta a mensagem se nao conseguir transmiti-la dentro do prazo.
        if(agora-ultimaMensagem>1000) pendentes=enviados=0;
        return;
    }
    if(agora-ultimaMensagem<3000) return;
    int tamanho;
    if(falhaFatal) {
        tamanho=snprintf(mensagem,sizeof(mensagem),"[VAGA] FALHA: %s\n",pronto?"prazo_etapa_excedido_reinicie":diagnosticoInicial);
    } else if(WiFi.status()!=WL_CONNECTED) {
        tamanho=snprintf(mensagem,sizeof(mensagem),"[VAGA] %s; aguardando Wi-Fi (status=%d)\n",diagnosticoInicial,(int)WiFi.status());
    } else {
        const char *motivo="ocupado";
        if(guard && xSemaphoreTake(guard,0)==pdTRUE) { motivo=shared.reason; xSemaphoreGive(guard); }
        tamanho=snprintf(mensagem,sizeof(mensagem),"[VAGA] Painel http://%s | etapa=%u | %s\n",WiFi.localIP().toString().c_str(),(unsigned)etapa,motivo);
    }
    if(tamanho>0 && (size_t)tamanho<sizeof(mensagem)) { pendentes=tamanho;enviados=0; }
    ultimaMensagem=agora;
}

bool inicializarMemoria() {
    if(!psramFound() || ESP.getPsramSize()<2*1024*1024) return false;
    guard=xSemaphoreCreateMutex();
    filaTrabalho=xQueueCreate(1,sizeof(Etapa));
    filaResultado=xQueueCreate(1,sizeof(RespostaTrabalho));
    frameCache=(uint8_t *)heap_caps_malloc(JPEG_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    ciclo.jpeg=(uint8_t *)heap_caps_malloc(JPEG_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    ciclo.gray=(uint8_t *)heap_caps_malloc(GRAY_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    return guard && filaTrabalho && filaResultado && frameCache && ciclo.jpeg && ciclo.gray && camera.begin();
}
bool iniciarTarefas() {
    if(xTaskCreatePinnedToCore(tarefaCamera,"camera",16384,nullptr,1,nullptr,0)!=pdPASS) return false;
    return xTaskCreatePinnedToCore(tarefaPainel,"painel",8192,nullptr,1,nullptr,1)==pdPASS;
}
void manterWifi(uint32_t agora) {
    static bool anunciado=false;
    if(WiFi.status()==WL_CONNECTED) {
        if(!anunciado) { CONSOLE.printf("Painel: http://%s (admin)\n",WiFi.localIP().toString().c_str()); anunciado=true; }
        if(etapa==Etapa::AGUARDANDO_WIFI) etapa=Etapa::AGUARDANDO_INTERVALO;
    } else {
        anunciado=false;
        if(!tarefaOcupada) etapa=Etapa::AGUARDANDO_WIFI;
        if(agora-ultimaReconexao>=WIFI_RETRY_MS) { ultimaReconexao=agora; WiFi.reconnect(); }
    }
}
void enviarEtapa(Etapa proxima,uint32_t agora) {
    if(tarefaOcupada || falhaFatal) return;
    if(xQueueSend(filaTrabalho,&proxima,0)!=pdTRUE) { encerrarCiclo("fila_ocupada",agora);return; }
    etapa=proxima;inicioEtapa=agora;tarefaOcupada=true;
}
void consumirResultado(uint32_t agora) {
    RespostaTrabalho resposta;
    if(!tarefaOcupada || xQueueReceive(filaResultado,&resposta,0)!=pdTRUE) return;
    tarefaOcupada=false;
    if(falhaFatal) return;
    if(!resposta.ok) {
        if(strstr(resposta.erro,"autenticacao")) autenticacaoBloqueada=true;
        encerrarCiclo(resposta.erro,agora);return;
    }
    if(WiFi.status()!=WL_CONNECTED) {encerrarCiclo("wifi_desconectado",agora);return;}
    switch(etapa) {
        case Etapa::SINCRONIZANDO: enviarEtapa(Etapa::SOLICITANDO_URL,agora);break;
        case Etapa::SOLICITANDO_URL: enviarEtapa(Etapa::BAIXANDO_JPEG,agora);break;
        case Etapa::BAIXANDO_JPEG: enviarEtapa(Etapa::DECODIFICANDO,agora);break;
        case Etapa::DECODIFICANDO: enviarEtapa(Etapa::CLASSIFICANDO,agora);break;
        case Etapa::CLASSIFICANDO: ultimoCiclo=agora;etapa=Etapa::AGUARDANDO_INTERVALO;break;
        default: encerrarCiclo("sequencia_invalida",agora);break;
    }
}
void agendarCaptura(uint32_t agora) {
    if(tarefaOcupada || falhaFatal || autenticacaoBloqueada || WiFi.status()!=WL_CONNECTED) return;
    if((etapa==Etapa::AGUARDANDO_INTERVALO || etapa==Etapa::FALHA) && agora-ultimoCiclo>=INTERVAL_MS)
        enviarEtapa(Etapa::SINCRONIZANDO,agora);
}
void encerrarCiclo(const char *erro,uint32_t agora) {
    estadoForcadoInconclusivo=true;
    // Resultado publicado sem bloquear o loop; mutex so protege copias curtas em RAM.
    if(xSemaphoreTake(guard,0)==pdTRUE) {
        shared.state=vision::State::Unknown;shared.reason=erro;shared.changed=0;++shared.failures;
        xSemaphoreGive(guard);
    }
    ultimoCiclo=agora;etapa=Etapa::FALHA;
    // O filtro e reiniciado pela tarefa no inicio do proximo ciclo com falha.
}
void verificarPrazo(uint32_t agora) {
    if(!tarefaOcupada || falhaFatal || agora-inicioEtapa<=STAGE_LIMIT_MS) return;
    // Nao mata tarefa dentro do driver TCP nem reutiliza memoria ainda em uso.
    // Trava segura: painel indica falha e novas capturas exigem reiniciar a placa.
    falhaFatal=true;encerrarCiclo("prazo_etapa_excedido_reinicie",agora);
}
void tarefaCamera(void *) {
    for(;;) {
        Etapa operacao;
        if(xQueueReceive(filaTrabalho,&operacao,portMAX_DELAY)!=pdTRUE) continue;
        bool ok=executarEtapa(operacao);
        const char *erro=operacao==Etapa::DECODIFICANDO?"jpeg_invalido_ou_limite":camera.error();
        if(!ok && !strcmp(erro,"autenticacao_camera")) {
            if(operacao==Etapa::SINCRONIZANDO) erro="autenticacao_relogio_ONVIF";
            else if(operacao==Etapa::SOLICITANDO_URL) erro="autenticacao_URL_ONVIF";
            else if(operacao==Etapa::BAIXANDO_JPEG) erro="autenticacao_download_JPEG";
        }
        if(!ok) filtro.reset();
        RespostaTrabalho resultado{ok,erro};
        xQueueOverwrite(filaResultado,&resultado);
    }
}
void tarefaPainel(void *) {
    routes();
    for(;;) {
        if(WiFi.status()==WL_CONNECTED) server.handleClient();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
bool executarEtapa(Etapa operacao) {
    switch(operacao) {
        case Etapa::SINCRONIZANDO: prepararCiclo();return camera.syncClock();
        case Etapa::SOLICITANDO_URL: return camera.snapshotUri(ciclo.uri);
        case Etapa::BAIXANDO_JPEG: return camera.download(ciclo.uri,ciclo.jpeg,JPEG_CAP,ciclo.length);
        case Etapa::DECODIFICANDO: return decodificarJpeg();
        case Etapa::CLASSIFICANDO: classificarRegiao();return true;
        default:return false;
    }
}
void prepararCiclo() {
    static uint32_t geracaoAnterior=UINT32_MAX;
    static uint32_t falhasAnteriores=0;
    bool persistir;
    if(estadoForcadoInconclusivo) filtro.reset();
    xSemaphoreTake(guard,portMAX_DELAY);
    ciclo.record=shared.stored;ciclo.generation=shared.generation;ciclo.calibrate=shared.calibrate;
    persistir=shared.persist;shared.persist=false;
    if(shared.failures!=falhasAnteriores) {filtro.reset();falhasAnteriores=shared.failures;}
    xSemaphoreGive(guard);
    if(geracaoAnterior!=ciclo.generation) {filtro.reset();geracaoAnterior=ciclo.generation;}
    if(persistir && !save(ciclo.record)) CONSOLE.println("Falha ao salvar referencia em NVS.");
}
int receberBlocoJpeg(JPEGDRAW *bloco) {
    Decode &d=*(Decode *)bloco->pUser;
    if(millis()-d.started>DECODE_LIMIT_MS || bloco->iBpp!=8 || bloco->x<0 || bloco->y<0 ||
       bloco->iWidthUsed<=0 || bloco->iWidthUsed>bloco->iWidth || bloco->iHeight<=0 ||
       (unsigned)(bloco->x+bloco->iWidthUsed)>d.width || (unsigned)(bloco->y+bloco->iHeight)>d.height) return 0;
    const uint8_t *pixels=(const uint8_t *)bloco->pPixels;
    for(int y=0;y<bloco->iHeight;++y)
        memcpy(d.gray+(bloco->y+y)*d.width+bloco->x,pixels+y*bloco->iWidth,bloco->iWidthUsed);
    d.written+=(size_t)bloco->iWidthUsed*bloco->iHeight;
    return 1;
}
bool decodificarJpeg() {
    vision::JpegInfo info{};
    if(!vision::jpegInfo(ciclo.jpeg,ciclo.length,info) || info.width>1280 || info.height>720 ||
       info.width%2 || info.height%2) return false;
    Decode destino{ciclo.gray,(unsigned)info.width/2,(unsigned)info.height/2,0,millis()};
    if((size_t)destino.width*destino.height>GRAY_CAP) return false;
    if(!decodificador.openRAM(ciclo.jpeg,(int)ciclo.length,receberBlocoJpeg)) return false;
    decodificador.setPixelType(EIGHT_BIT_GRAYSCALE);
    decodificador.setUserPointer(&destino);
    int ok=decodificador.decode(0,0,JPEG_SCALE_HALF);
    decodificador.close();
    ciclo.width=destino.width;ciclo.height=destino.height;
    return ok && destino.written==(size_t)destino.width*destino.height;
}
bool imagemRepetida(uint32_t agora) {
    static uint8_t anterior[32]={};static bool possui=false;static uint32_t mudou=0;
    uint8_t digest[32];vaga_sha256(ciclo.jpeg,ciclo.length,digest,0);
    if(!possui || memcmp(digest,anterior,32)) {memcpy(anterior,digest,32);mudou=agora;possui=true;}
    return agora-mudou>IDENTICAL_MS;
}
void classificarRegiao() {
    if(falhaFatal) return;
    uint8_t amostra[vision::N];uint32_t agora=millis();
    auto &record=ciclo.record;
    vision::Result resultado{vision::State::Unknown,0,0,"sem_referencia"};
    bool calibrada=false;
    if(!vision::crop(ciclo.gray,ciclo.width,ciclo.height,record.settings.roi,amostra)) resultado.reason="regiao_muito_pequena";
    else if(imagemRepetida(agora)) resultado.reason="imagem_identica_por_30s";
    else if(!record.roiConfirmed) resultado.reason="selecione_regiao";
    else if(ciclo.calibrate) {
        if(vision::usable(vision::stats(amostra))) {
            memcpy(record.reference,amostra,vision::N);record.width=ciclo.width;record.height=ciclo.height;
            record.referenceValid=1;calibrada=true;filtro.reset();resultado.reason="referencia_registrada";
        } else resultado.reason="calibracao_rejeitada_qualidade";
    } else if(record.referenceValid) {
        if(record.width!=ciclo.width || record.height!=ciclo.height) resultado.reason="resolucao_mudou_recalibre";
        else resultado=vision::classify(amostra,record.reference,record.settings);
    }
    auto estavel=filtro.update(resultado.state,record.settings.confirmations);
    const char *motivo=resultado.reason;
    if(resultado.state!=vision::State::Unknown && estavel==vision::State::Unknown) motivo="confirmando_estado";
    xSemaphoreTake(guard,portMAX_DELAY);
    memcpy(frameCache,ciclo.jpeg,ciclo.length);shared.jpegSize=ciclo.length;shared.frameAt=agora;++shared.frameId;
    if(ciclo.generation==shared.generation && !falhaFatal) {
        shared.state=estavel;shared.reason=motivo;shared.changed=resultado.changed;shared.resultAt=agora;
        shared.decisionFrameId=shared.frameId;
        shared.decisionEpoch=relogioValido()?time(nullptr):0;
        if(ciclo.calibrate) shared.calibrate=false;
        if(calibrada) {shared.stored=record;shared.persist=true;}
        estadoForcadoInconclusivo=false;
    } else filtro.reset();
    xSemaphoreGive(guard);
    CONSOLE.printf("{\"state\":\"%s\",\"reason\":\"%s\",\"changed\":%.4f}\n",vision::name(estavel),motivo,resultado.changed);
}

// Persistencia e painel
uint32_t hashBytes(const void *data,size_t length) {
    uint32_t h=2166136261u; const uint8_t *p=(const uint8_t *)data;
    while(length--) { h^=*p++;h*=16777619u; } return h;
}
uint32_t signature() { String s=String(CAMERA_HOST)+":"+CAMERA_HTTP_PORT+CAMERA_PROFILE+CAMERA_MEDIA_PATH;return hashBytes(s.c_str(),s.length()); }
void load() {
    shared.stored.magic=STORE_MAGIC; shared.stored.cameraSignature=signature();
    shared.stored.settings=vision::defaults();
    nvsReady=preferences.begin("vaga",false);
    Stored disk={};
    if (nvsReady && preferences.getBytesLength("reference")==sizeof(disk) &&
        preferences.getBytes("reference",&disk,sizeof(disk))==sizeof(disk) && disk.magic==STORE_MAGIC &&
        disk.cameraSignature==signature() && vision::validSettings(disk.settings) &&
        disk.checksum==hashBytes(&disk,offsetof(Stored,checksum))) shared.stored=disk;
    shared.reason=shared.stored.referenceValid?"aguardando_imagem":"sem_referencia";
}
bool save(Stored record) {
    record.checksum=hashBytes(&record,offsetof(Stored,checksum));
    return nvsReady && preferences.putBytes("reference",&record,sizeof(record))==sizeof(record);
}
void unknown(const char *reason,bool failure) {
    xSemaphoreTake(guard,portMAX_DELAY);
    shared.state=vision::State::Unknown; shared.reason=reason;shared.changed=0;shared.resultAt=millis();shared.decisionFrameId=0;
    if(failure) ++shared.failures;
    xSemaphoreGive(guard);
    CONSOLE.printf("{\"state\":\"inconclusiva\",\"reason\":\"%s\"}\n",reason);
}
bool auth(bool write) {
    if(!server.authenticate("admin",PANEL_PASSWORD)) { server.requestAuthentication(DIGEST_AUTH,"Monitor da vaga");return false; }
    if(write && server.header("X-Vaga-Token")!=csrf) { server.send(403,"text/plain","Atualize a pagina antes de salvar.");return false; }
    return true;
}
bool number(const char *key,float &value) {
    if(!server.hasArg(key)) return false;
    String text=server.arg(key);char *end=nullptr;
    value=strtof(text.c_str(),&end);
    return end!=text.c_str() && !*end && isfinite(value);
}
void status() {
    if(!auth()) return;
    Shared s;
    xSemaphoreTake(guard,portMAX_DELAY);s=shared;xSemaphoreGive(guard);
    ObservacaoVaga observacao=observarVaga(s,millis());
    cJSON *j=cJSON_CreateObject();
    if(!j) {server.send(503,"text/plain","Sem memoria");return;}
    cJSON_AddStringToObject(j,"state",vision::name(observacao.estado));
    cJSON_AddStringToObject(j,"reason",observacao.motivo);
    char data[48]; formatarDataHora(data,sizeof(data));
    cJSON_AddStringToObject(j,"date_time",data);
    cJSON_AddBoolToObject(j,"clock_valid",relogioValido());
    cJSON_AddStringToObject(j,"telegram",telegram::nomeEtapa(telegram::etapaTelegram.load()));
    cJSON_AddStringToObject(j,"token",csrf.c_str());
    cJSON_AddBoolToObject(j,"reference",s.stored.referenceValid);cJSON_AddBoolToObject(j,"calibrating",s.calibrate);
    cJSON_AddNumberToObject(j,"changed",s.changed);cJSON_AddNumberToObject(j,"frame_id",s.frameId);
    cJSON_AddNumberToObject(j,"frame_age_ms",s.frameId?(double)(millis()-s.frameAt):-1);
    cJSON_AddNumberToObject(j,"failures",s.failures);cJSON_AddNumberToObject(j,"psram_free",ESP.getFreePsram());
    auto &cfg=s.stored.settings;
    cJSON *r=cJSON_AddObjectToObject(j,"roi");
    cJSON_AddNumberToObject(r,"x",cfg.roi.x);cJSON_AddNumberToObject(r,"y",cfg.roi.y);
    cJSON_AddNumberToObject(r,"w",cfg.roi.w);cJSON_AddNumberToObject(r,"h",cfg.roi.h);
    cJSON_AddNumberToObject(j,"free",cfg.free_ratio);cJSON_AddNumberToObject(j,"occupied",cfg.occupied_ratio);
    cJSON_AddNumberToObject(j,"delta",cfg.pixel_delta);cJSON_AddNumberToObject(j,"confirmations",cfg.confirmations);
    char *text=cJSON_PrintUnformatted(j);
    server.sendHeader("Cache-Control","no-store");
    server.send(text?200:503,"application/json",text?text:"{}");free(text);cJSON_Delete(j);
}
void frame() {
    if(!auth()) return;
    uint8_t *copy=nullptr;size_t length=0;
    xSemaphoreTake(guard,portMAX_DELAY);
    if(!falhaFatal && shared.jpegSize && millis()-shared.frameAt<=STALE_MS) {
        length=shared.jpegSize;copy=(uint8_t *)heap_caps_malloc(length,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(copy) memcpy(copy,frameCache,length);
    }
    xSemaphoreGive(guard);
    if(!copy) { server.send(503,"text/plain","Sem imagem recente ou memoria.");return; }
    server.sendHeader("Cache-Control","no-store");server.setContentLength(length);server.send(200,"image/jpeg","");
    // write_P usa leitura de memoria mapeada; o ponteiro pode estar na PSRAM.
    server.sendContent_P((const char *)copy,length);free(copy);
}
void invalidate() { shared.decisionFrameId=0; ++shared.generation;shared.state=vision::State::Unknown;shared.changed=0;shared.reason="configuracao_alterada"; }
void routes() {
    const char *headers[]={"X-Vaga-Token"};server.collectHeaders(headers,1);
    server.on("/",HTTP_GET,[]{if(auth()) server.send_P(200,"text/html; charset=utf-8",PANEL_HTML);});
    server.on("/api/status",HTTP_GET,status);server.on("/frame.jpg",HTTP_GET,frame);
    server.on("/api/roi",HTTP_POST,[]{
        if(!auth(true)) return;
        vision::Roi roi;
        if(!number("x",roi.x)||!number("y",roi.y)||!number("w",roi.w)||!number("h",roi.h)||!vision::validRoi(roi)) {server.send(400,"text/plain","Regiao invalida ou muito pequena.");return;}
        xSemaphoreTake(guard,portMAX_DELAY);shared.stored.settings.roi=roi;shared.stored.roiConfirmed=1;
        shared.stored.referenceValid=0;shared.calibrate=false;shared.persist=true;invalidate();xSemaphoreGive(guard);
        server.send(200,"text/plain","Regiao salva. Registre agora a vaga livre.");
    });
    server.on("/api/calibrate",HTTP_POST,[]{
        if(!auth(true)) return;
        xSemaphoreTake(guard,portMAX_DELAY);
        bool allowed=shared.stored.roiConfirmed && shared.frameId && millis()-shared.frameAt<STALE_MS;
        if(allowed) {shared.calibrate=true;shared.stored.referenceValid=0;shared.persist=true;invalidate();shared.reason="aguardando_calibracao";}
        xSemaphoreGive(guard);server.send(allowed?202:409,"text/plain",allowed?"Referencia sera capturada no proximo ciclo.":"Salve a regiao e aguarde uma imagem recente.");
    });
    server.on("/api/clear",HTTP_POST,[]{
        if(!auth(true))return;
        xSemaphoreTake(guard,portMAX_DELAY);shared.stored.referenceValid=0;shared.calibrate=false;shared.persist=true;invalidate();xSemaphoreGive(guard);
        server.send(200,"text/plain","Referencia apagada.");
    });
    server.on("/api/settings",HTTP_POST,[]{
        if(!auth(true))return;
        float f,o,d,c;
        if(!number("free",f)||!number("occupied",o)||!number("delta",d)||!number("confirmations",c)||d<1||d>100||c<1||c>10||d!=floorf(d)||c!=floorf(c)) {server.send(400,"text/plain","Limites invalidos.");return;}
        xSemaphoreTake(guard,portMAX_DELAY);auto next=shared.stored.settings;
        next.free_ratio=f;next.occupied_ratio=o;next.pixel_delta=(uint8_t)d;next.confirmations=(uint8_t)c;
        bool ok=vision::validSettings(next);
        if(ok) {shared.stored.settings=next;shared.persist=true;invalidate();}
        xSemaphoreGive(guard);server.send(ok?200:400,"text/plain",ok?"Limites salvos.":"O limite livre deve ser menor que o limite ocupada.");
    });
    server.onNotFound([]{server.send(404,"text/plain","Nao encontrado");});server.begin();
}
bool configured() {
    return !String(WIFI_SSID).startsWith("PREENCHA") && !String(CAMERA_PASSWORD).startsWith("PREENCHA") &&
           !String(PANEL_PASSWORD).startsWith("PREENCHA") && strlen(PANEL_PASSWORD)>=8;
}

// Cliente ONVIF e HTTP

namespace camera_detail {
using onvif_xml::parse;
esp_err_t receive(esp_http_client_event_t *e) {
    Sink *s=static_cast<Sink *>(e->user_data);
    if(millis()-s->started>HTTP_TOTAL_MS) return ESP_FAIL;
    if (e->event_id==HTTP_EVENT_HEADERS_SENT) { s->len=0; s->overflow=false; s->challenge=""; }
    if(e->event_id==HTTP_EVENT_ON_HEADER && e->header_key && e->header_value &&
       !strcasecmp(e->header_key,"WWW-Authenticate")) {
        if(strlen(e->header_value)>4096) return ESP_FAIL;
        if(!strncasecmp(e->header_value,"Digest ",7)) s->challenge=e->header_value;
    }
    if (e->event_id==HTTP_EVENT_ON_DATA && esp_http_client_get_status_code(e->client)==200) {
        if (e->data_len<0 || (size_t)e->data_len>s->cap-s->len) { s->overflow=true; return ESP_FAIL; }
        memcpy(s->data+s->len,e->data,e->data_len); s->len+=e->data_len;
    }
    return ESP_OK;
}
// Digest do snapshot e calculado aqui, independente do suporte compilado no SDK.
// Faz somente uma resposta ao desafio; nenhuma tentativa com senhas alternativas.
bool lerDesafioDigest(const std::string &header,DesafioDigest &d) {
    if(header.size()>4096 || header.size()<7 || strncasecmp(header.c_str(),"Digest ",7)) return false;
    size_t p=7;d=DesafioDigest{};
    while(p<header.size()) {
        while(p<header.size() && (header[p]==',' || isspace((unsigned char)header[p]))) ++p;
        if(p==header.size()) break;
        size_t begin=p;
        while(p<header.size() && (isalnum((unsigned char)header[p]) || header[p]=='-' || header[p]=='_')) ++p;
        if(p==begin) return false;
        std::string key=header.substr(begin,p-begin),value;
        for(char &c:key) c=tolower((unsigned char)c);
        while(p<header.size() && isspace((unsigned char)header[p])) ++p;
        if(p==header.size() || header[p++]!='=') return false;
        while(p<header.size() && isspace((unsigned char)header[p])) ++p;
        if(p==header.size()) return false;
        if(header[p]=='"') {
            ++p;bool closed=false;
            while(p<header.size()) {
                char c=header[p++];
                if(c=='"') {closed=true;break;}
                if(c=='\\') {if(p==header.size())return false;c=header[p++];}
                if((unsigned char)c<32 || c==127) return false;
                value+=c;
            }
            if(!closed) return false;
        } else {
            begin=p;while(p<header.size() && header[p]!=',' && !isspace((unsigned char)header[p])) ++p;
            value=header.substr(begin,p-begin);
        }
        if(key=="realm") d.realm=value;else if(key=="nonce")d.nonce=value;
        else if(key=="opaque")d.opaque=value;else if(key=="algorithm")d.algorithm=value;
        else if(key=="qop")d.qop=value;
        else if(key=="userhash" && value=="true") return false;
        while(p<header.size() && isspace((unsigned char)header[p])) ++p;
        if(p<header.size() && header[p]!=',') return false;
    }
    if(d.nonce.empty()) return false;
    if(d.algorithm.empty())d.algorithm="MD5";
    if(d.algorithm!="MD5" && d.algorithm!="MD5-sess" && d.algorithm!="SHA-256" && d.algorithm!="SHA-256-sess")return false;
    if(!d.qop.empty()) {
        bool auth=false;size_t start=0;
        do {
            size_t end=d.qop.find(',',start);if(end==std::string::npos)end=d.qop.size();
            std::string item=d.qop.substr(start,end-start);
            size_t first=item.find_first_not_of(" \t"),last=item.find_last_not_of(" \t");
            if(first!=std::string::npos && item.substr(first,last-first+1)=="auth")auth=true;
            start=end+1;
        } while(start<d.qop.size());
        if(!auth)return false;
        d.qop="auth";
    }
    return true;
}
std::string hashDigest(const std::string &text,bool sha256) {
    unsigned char hash[32];
    const mbedtls_md_info_t *info=mbedtls_md_info_from_type(sha256?MBEDTLS_MD_SHA256:MBEDTLS_MD_MD5);
    if(!info || mbedtls_md(info,(const unsigned char *)text.data(),text.size(),hash)) return "";
    char hex[65];size_t n=sha256?32:16;
    for(size_t i=0;i<n;++i)snprintf(hex+2*i,3,"%02x",hash[i]);
    return hex;
}
std::string citarDigest(const std::string &text) {
    std::string result="\"";
    for(char c:text) {if((unsigned char)c<32 || c==127)return "";if(c=='"' || c=='\\')result+='\\';result+=c;}
    return result+'"';
}
std::string autorizacaoDigest(const DesafioDigest &d,const std::string &user,const std::string &password,
                             const std::string &uri,const std::string &cnonce) {
    bool sha=d.algorithm=="SHA-256" || d.algorithm=="SHA-256-sess";
    bool sess=d.algorithm=="MD5-sess" || d.algorithm=="SHA-256-sess";
    std::string a1=hashDigest(user+":"+d.realm+":"+password,sha);
    if(a1.empty())return "";
    if(sess)a1=hashDigest(a1+":"+d.nonce+":"+cnonce,sha);
    std::string a2=hashDigest("GET:"+uri,sha);
    if(a1.empty() || a2.empty())return "";
    std::string response=hashDigest(a1+":"+d.nonce+":"+(d.qop.empty()?"":"00000001:"+cnonce+":auth:")+a2,sha);
    if(response.empty())return "";
    std::string u=citarDigest(user),r=citarDigest(d.realm),n=citarDigest(d.nonce),path=citarDigest(uri);
    if(u.empty() || r.empty() || n.empty() || path.empty())return "";
    std::string auth="Digest username="+u+", realm="+r+", nonce="+n+", uri="+path+", algorithm="+d.algorithm+", response="+citarDigest(response);
    if(!d.qop.empty())auth+=", qop=auth, nc=00000001, cnonce="+citarDigest(cnonce);
    else if(sess)auth+=", cnonce="+citarDigest(cnonce);
    if(!d.opaque.empty())auth+=", opaque="+citarDigest(d.opaque);
    return auth;
}
String escaped(const String &s) {
    String out; out.reserve(s.length()+32);
    for (unsigned i=0;i<s.length();++i) {
        switch (s[i]) {
            case '&': out+="&amp;"; break; case '<': out+="&lt;"; break;
            case '>': out+="&gt;"; break; case '"': out+="&quot;"; break;
            case '\'': out+="&apos;"; break; default: out+=s[i];
        }
    }
    return out;
}

String b64(const uint8_t *data,size_t length) {
    unsigned char buffer[128]; size_t written=0;
    if (mbedtls_base64_encode(buffer,sizeof(buffer)-1,&written,data,length)!=0) return String();
    buffer[written]=0; return String((char *)buffer);
}
} // namespace camera_detail
using namespace camera_detail;

String CameraClient::endpoint(const char *path) const {
    return String("http://")+CAMERA_HOST+":"+CAMERA_HTTP_PORT+path;
}
bool CameraClient::trusted(const String &url) const {
    if (!url.startsWith("http://") || url.indexOf('#')>=0 || url.indexOf('\r')>=0 || url.indexOf('\n')>=0) return false;
    int slash=url.indexOf('/',7);
    String authority=url.substring(7,slash<0?url.length():slash);
    return authority==String(CAMERA_HOST)+":"+CAMERA_HTTP_PORT ||
           (CAMERA_HTTP_PORT==80 && authority==CAMERA_HOST);
}
bool CameraClient::begin() {
    if (!xml_) xml_=(uint8_t *)heap_caps_malloc(XML_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!xml_) { error_="sem_memoria_xml"; return false; }
    return true;
}
bool CameraClient::request(const String &url,const String *body,const String &action,
                           uint8_t *target,size_t capacity,size_t &length) {
    length=0;
    if (!trusted(url)) { error_="url_camera_recusada"; return false; }
    Sink sink{target,capacity,0,false,millis(),""};
    esp_http_client_config_t config={};
    config.url=url.c_str();
    config.username=body?CAMERA_USER:nullptr;
    config.password=body?CAMERA_PASSWORD:nullptr;
    // NONE com usuario/senha permite descobrir o desafio HTTP Digest do servidor.
    config.auth_type=HTTP_AUTH_TYPE_NONE;
    config.timeout_ms=HTTP_TIMEOUT_MS; config.disable_auto_redirect=true; config.max_authorization_retries=body?2:-1;
    config.buffer_size=2048; config.buffer_size_tx=4096;
    config.event_handler=receive; config.user_data=&sink;
    config.method=body?HTTP_METHOD_POST:HTTP_METHOD_GET;
    auto client=esp_http_client_init(&config);
    if (!client) { error_="sem_memoria_http"; return false; }
    if (body) {
        String type=String("application/soap+xml; charset=utf-8; action=\"")+action+"\"";
        esp_http_client_set_header(client,"Content-Type",type.c_str());
        esp_http_client_set_post_field(client,body->c_str(),body->length());
    } else {
        esp_http_client_set_header(client,"Accept","image/jpeg");
        esp_http_client_set_header(client,"Cache-Control","no-cache");
    }
    esp_err_t result=esp_http_client_perform(client);
    int status=esp_http_client_get_status_code(client);
    if(!body && status==401) {
        DesafioDigest desafio;
        bool desafioOk=lerDesafioDigest(sink.challenge.c_str(),desafio);
#if defined(CONFIG_ESP_HTTP_CLIENT_ENABLE_DIGEST_AUTH) && CONFIG_ESP_HTTP_CLIENT_ENABLE_DIGEST_AUTH
        const char *digestSdk="habilitado";
#else
        const char *digestSdk="desabilitado";
#endif
        CONSOLE.printf("[HTTP JPEG] inicial=%d desafio_digest=%s digest_sdk=%s\n",status,desafioOk?"aceito":"ausente_ou_nao_suportado",digestSdk);
        if(!desafioOk) {
            esp_http_client_cleanup(client);error_="autenticacao_desafio_HTTP_nao_suportado";return false;
        }
        int slash=url.indexOf('/',7);
        String uri=slash<0?String("/"):url.substring(slash); // Inclui query exatamente como na requisicao.
        char cnonce[33];uint8_t random[16];esp_fill_random(random,sizeof(random));
        for(unsigned i=0;i<16;++i)snprintf(cnonce+2*i,3,"%02x",random[i]);
        std::string authorization=autorizacaoDigest(desafio,SNAPSHOT_USER,SNAPSHOT_PASSWORD,uri.c_str(),cnonce);
        if(authorization.empty()) {
            esp_http_client_cleanup(client);error_="autenticacao_digest_nao_calculado";return false;
        }
        esp_http_client_close(client);
        esp_http_client_set_header(client,"Authorization",authorization.c_str());
        result=esp_http_client_perform(client);
        status=esp_http_client_get_status_code(client);
        CONSOLE.printf("[HTTP JPEG] autenticado=%d transporte=%d\n",status,(int)result);
    }
    bool complete=esp_http_client_is_complete_data_received(client);
    esp_http_client_cleanup(client);
    if (status==401 || status==403) { epoch_=0; error_="autenticacao_camera"; return false; }
    if (sink.overflow) { error_="resposta_excede_limite"; return false; }
    if (result!=ESP_OK || status!=200 || !complete || !sink.len) { error_="falha_http_camera"; return false; }
    length=sink.len; return true;
}
String CameraClient::securityHeader() {
    uint8_t nonce[20],digest[20]; esp_fill_random(nonce,sizeof(nonce));
    time_t now=(time_t)(epoch_+(esp_timer_get_time()-clockMicros_)/1000000);
    struct tm utc; gmtime_r(&now,&utc);
    char created[32]; strftime(created,sizeof(created),"%Y-%m-%dT%H:%M:%SZ",&utc);
    mbedtls_sha1_context sha; mbedtls_sha1_init(&sha); vaga_sha1_starts(&sha);
    vaga_sha1_update(&sha,nonce,sizeof(nonce));
    vaga_sha1_update(&sha,(const uint8_t *)created,strlen(created));
    vaga_sha1_update(&sha,(const uint8_t *)CAMERA_PASSWORD,strlen(CAMERA_PASSWORD));
    vaga_sha1_finish(&sha,digest); mbedtls_sha1_free(&sha);
    const String base="http://docs.oasis-open.org/wss/2004/01/";
    return String("<wsse:Security s:mustUnderstand=\"1\"><wsse:UsernameToken><wsse:Username>")+
        escaped(CAMERA_USER)+"</wsse:Username><wsse:Password Type=\""+base+
        "oasis-200401-wss-username-token-profile-1.0#PasswordDigest\">"+b64(digest,20)+
        "</wsse:Password><wsse:Nonce EncodingType=\""+base+
        "oasis-200401-wss-soap-message-security-1.0#Base64Binary\">"+b64(nonce,20)+
        "</wsse:Nonce><wsu:Created>"+created+"</wsu:Created></wsse:UsernameToken></wsse:Security>";
}
bool CameraClient::soap(const char *path,const char *operation,const String &parameters,bool security) {
    const char *ns=!strcmp(operation,"GetSnapshotUri")?MEDIA_NS:DEVICE_NS;
    String body=String("<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" xmlns:m=\"")+ns+
        "\" xmlns:wsse=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd\""
        " xmlns:wsu=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd\">"
        "<s:Header>"+(security?securityHeader():String())+"</s:Header><s:Body><m:"+operation+">"+
        parameters+"</m:"+operation+"></s:Body></s:Envelope>";
    return request(endpoint(path),&body,String(ns)+"/"+operation,xml_,XML_CAP,xmlLength_);
}
bool CameraClient::syncClock() {
    if (!soap(CAMERA_DEVICE_PATH,"GetSystemDateAndTime","",false)) return false;
    XmlFields fields;
    if (!parse(xml_,xmlLength_,fields) || fields.year<2020 || fields.year>2099 || fields.month<1 ||
        fields.month>12 || fields.day<1 || fields.day>31 || fields.hour<0 || fields.hour>23 ||
        fields.minute<0 || fields.minute>59 || fields.second<0 || fields.second>59) {
        error_="relogio_camera_invalido"; return false;
    }
    struct tm utc={}; utc.tm_year=fields.year-1900; utc.tm_mon=fields.month-1;
    utc.tm_mday=fields.day; utc.tm_hour=fields.hour; utc.tm_min=fields.minute; utc.tm_sec=fields.second;
    // setup() fixa TZ=UTC0. O relogio civil da placa nao precisa de internet.
    epoch_=mktime(&utc); clockMicros_=esp_timer_get_time(); return true;
}
bool CameraClient::snapshotUri(String &uri) {
    String parameters=String("<m:ProfileToken>")+escaped(CAMERA_PROFILE)+"</m:ProfileToken>";
    if(!soap(CAMERA_MEDIA_PATH,"GetSnapshotUri",parameters,true)) return false;
    XmlFields fields;
    if(!parse(xml_,xmlLength_,fields) || fields.uri.empty()) {error_="snapshot_uri_invalida";return false;}
    uri=fields.uri.c_str();return true;
}
bool CameraClient::download(const String &uri,uint8_t *jpeg,size_t capacity,size_t &length) {
    return request(uri,nullptr,"",jpeg,capacity,length);
}

namespace vision {
inline const char *name(State s) {
    return s == State::Free ? "livre" : s == State::Occupied ? "ocupada" : "inconclusiva";
}

inline VAGA_CONSTEXPR Settings defaults() { return {{0.15f, 0.15f, 0.70f, 0.70f}, 0.07f, 0.22f, 24, 3}; }

inline VAGA_CONSTEXPR bool validRoi(Roi r) {
    return isfinite(r.x) && isfinite(r.y) && isfinite(r.w) && isfinite(r.h) &&
        r.x >= 0 && r.y >= 0 && r.w >= .05f && r.h >= .05f &&
        r.x + r.w <= 1.00001f && r.y + r.h <= 1.00001f;
}

inline VAGA_CONSTEXPR bool validSettings(const Settings &s) {
    return validRoi(s.roi) && isfinite(s.free_ratio) && isfinite(s.occupied_ratio) &&
        s.free_ratio >= 0 && s.free_ratio < s.occupied_ratio && s.occupied_ratio <= 1 &&
        s.pixel_delta >= 1 && s.confirmations >= 1 && s.confirmations <= 10;
}

inline VAGA_CONSTEXPR bool crop(const uint8_t *gray, unsigned width, unsigned height, Roi r, uint8_t *out) {
    if (!gray || !out || !width || !height || !validRoi(r)) return false;
    unsigned x0 = (unsigned)(r.x * width), y0 = (unsigned)(r.y * height);
    unsigned x1 = (unsigned)((r.x + r.w) * width), y1 = (unsigned)((r.y + r.h) * height);
    if (x1 > width) x1 = width;
    if (y1 > height) y1 = height;
    if (x1 <= x0 || y1 <= y0 || x1-x0 < GW || y1-y0 < GH) return false;
    for (unsigned gy=0; gy<GH; ++gy) for (unsigned gx=0; gx<GW; ++gx) {
        unsigned ax=x0+gx*(x1-x0)/GW, bx=x0+(gx+1)*(x1-x0)/GW;
        unsigned ay=y0+gy*(y1-y0)/GH, by=y0+(gy+1)*(y1-y0)/GH;
        uint32_t sum=0, count=0;
        for (unsigned y=ay; y<by; ++y) for (unsigned x=ax; x<bx; ++x) { sum+=gray[y*width+x]; ++count; }
        out[gy*GW+gx]=(uint8_t)(sum/count);
    }
    return true;
}

inline VAGA_CONSTEXPR Stats stats(const uint8_t *data) {
    double sum=0, sum2=0, gradient=0;
    unsigned clipped=0;
    for (unsigned i=0; i<N; ++i) {
        sum+=data[i]; sum2+=(double)data[i]*data[i];
        if (data[i]<8 || data[i]>247) ++clipped;
        if (i%GW) gradient+=fabsf((float)data[i]-data[i-1]);
    }
    float mean=sum/N;
    return {mean, (float)sqrt(fmax(0.0,sum2/N-mean*mean)), (float)clipped/N,
            (float)(gradient/(GH*(GW-1)))};
}

inline VAGA_CONSTEXPR bool usable(Stats s) { return s.mean>=15 && s.mean<=240 && s.deviation>=5 && s.clipped<.65f; }

inline VAGA_CONSTEXPR Result classify(const uint8_t *image, const uint8_t *reference, const Settings &s) {
    Stats a=stats(image), b=stats(reference);
    if (!usable(a) || !usable(b)) return {State::Unknown,0,0,"qualidade_imagem"};
    float delta=a.mean-b.mean;
    if (fabsf(delta)>35 || a.deviation<b.deviation*.4f || a.deviation>b.deviation*2.5f ||
        (b.gradient>4 && a.gradient<b.gradient*.30f))
        return {State::Unknown,0,delta,"iluminacao_ou_obstrucao"};
    unsigned changed=0;
    for (unsigned i=0; i<N; ++i)
        if (fabsf((float)image[i]-reference[i]-delta)>s.pixel_delta) ++changed;
    float ratio=(float)changed/N;
    State state=ratio<=s.free_ratio ? State::Free : ratio>=s.occupied_ratio ? State::Occupied : State::Unknown;
    return {state,ratio,delta,state==State::Unknown ? "faixa_ambigua" : "comparacao_referencia"};
}

inline VAGA_CONSTEXPR bool jpegInfo(const uint8_t *data, size_t size, JpegInfo &out) {
    if (!data || size<4 || data[0]!=255 || data[1]!=0xd8) return false;
    size_t p=2;
    while (p<size) {
        if (data[p++]!=255) return false;
        while (p<size && data[p]==255) ++p;
        if (p>=size) return false;
        uint8_t marker=data[p++];
        if (marker==0xda || marker==0xd9) return false;
        if (marker==1 || (marker>=0xd0 && marker<=0xd8)) continue;
        if (p+2>size) return false;
        size_t len=((size_t)data[p]<<8)|data[p+1];
        if (len<2 || len>size-p) return false;
        if (marker>=0xc0 && marker<=0xcf && marker!=0xc4 && marker!=0xc8 && marker!=0xcc) {
            if (marker!=0xc0 || len<8 || data[p+2]!=8 || (data[p+7]!=1 && data[p+7]!=3)) return false;
            out.height=((uint16_t)data[p+3]<<8)|data[p+4];
            out.width=((uint16_t)data[p+5]<<8)|data[p+6];
            return out.width>0 && out.height>0;
        }
        p+=len;
    }
    return false;
}
}
namespace onvif_xml {
inline std::string local(const std::string &s) {
    size_t colon=s.find(':'); return colon==std::string::npos?s:s.substr(colon+1);
}

inline bool decode(const std::string &s,std::string &out) {
    for(size_t i=0;i<s.size();++i) {
        if(s[i]!='&') { if(!s[i]) return false; out+=s[i]; }
        else {
            size_t end=s.find(';',i+1); if(end==std::string::npos || end-i>12) return false;
            std::string e=s.substr(i+1,end-i-1); unsigned long c=0;
            if(e=="amp") c='&'; else if(e=="lt") c='<'; else if(e=="gt") c='>';
            else if(e=="quot") c='"'; else if(e=="apos") c='\'';
            else if(e.size()>1 && e[0]=='#') {
                bool hex=e.size()>2 && e[1]=='x'; const char *start=e.c_str()+(hex?2:1);
                for(const char *p=start;*p;++p) if(hex?!std::isxdigit((unsigned char)*p):!std::isdigit((unsigned char)*p)) return false;
                char *tail=nullptr; c=strtoul(start,&tail,hex?16:10);
                if(tail==start || *tail) return false;
            } else return false;
            if(!c || c>0x10ffff || (c>=0xd800 && c<=0xdfff) || (c<32 && c!=9 && c!=10 && c!=13)) return false;
            if(c<128) out+=(char)c;
            else if(c<2048) {out+=(char)(0xc0|(c>>6));out+=(char)(0x80|(c&63));}
            else if(c<65536) {out+=(char)(0xe0|(c>>12));out+=(char)(0x80|((c>>6)&63));out+=(char)(0x80|(c&63));}
            else {out+=(char)(0xf0|(c>>18));out+=(char)(0x80|((c>>12)&63));out+=(char)(0x80|((c>>6)&63));out+=(char)(0x80|(c&63));}
            i=end;
        }
        if(out.size()>2048) return false;
    }
    return true;
}

inline bool parse(const unsigned char *data,size_t size,Fields &f) {
    if(!data || !size || size>16384 || memchr(data,0,size)) return false;
    std::string xml((const char *)data,size), stack[32], field, text;
    unsigned depth=0, utc=0, capture=0; bool root=false,body=false,fault=false;
    size_t p=0;
    if(size>=3 && data[0]==0xef && data[1]==0xbb && data[2]==0xbf) p=3;
    auto finish=[&]() -> bool {
        if(field=="Uri") {
            if(!f.uri.empty()) return false;
            size_t first=text.find_first_not_of(" \t\r\n"),last=text.find_last_not_of(" \t\r\n");
            f.uri=first==std::string::npos?"":text.substr(first,last-first+1);
        }
        else {
            char *end=nullptr; long v=strtol(text.c_str(),&end,10);
            if(end==text.c_str()) return false;
            while(*end && std::isspace((unsigned char)*end)) ++end;
            if(*end || v<0 || v>9999) return false;
            if(field=="Year") f.year=v; else if(field=="Month") f.month=v;
            else if(field=="Day") f.day=v; else if(field=="Hour") f.hour=v;
            else if(field=="Minute") f.minute=v; else if(field=="Second") f.second=v;
        }
        capture=0; field.clear(); text.clear(); return true;
    };
    while(p<xml.size()) {
        if(xml[p]!='<') {
            size_t end=xml.find('<',p); if(end==std::string::npos) end=xml.size();
            if(capture && !decode(xml.substr(p,end-p),text)) return false;
            if(!depth) for(size_t i=p;i<end;++i) if(!std::isspace((unsigned char)xml[i])) return false;
            p=end; continue;
        }
        if(xml.compare(p,4,"<!--")==0) {
            size_t end=xml.find("-->",p+4);if(end==std::string::npos)return false;p=end+3;continue;
        }
        if(xml.compare(p,9,"<![CDATA[")==0) {
            size_t end=xml.find("]]>",p+9);if(end==std::string::npos || !depth)return false;
            if(capture) {text+=xml.substr(p+9,end-p-9);if(text.size()>2048)return false;}
            p=end+3;continue;
        }
        if(xml.compare(p,2,"<?")==0) {
            size_t end=xml.find("?>",p+2);if(end==std::string::npos)return false;p=end+2;continue;
        }
        if(xml.compare(p,2,"<!")==0) return false;
        ++p; bool close=p<xml.size() && xml[p]=='/'; if(close) ++p;
        size_t begin=p;
        while(p<xml.size() && (std::isalnum((unsigned char)xml[p]) || xml[p]==':' || xml[p]=='_' || xml[p]=='-' || xml[p]=='.')) ++p;
        if(p==begin || p-begin>128) return false;
        std::string name=xml.substr(begin,p-begin), tag=local(name);
        char quote=0; size_t end=p;
        for(;end<xml.size();++end) {
            char c=xml[end];
            if(quote) {if(c==quote)quote=0;}
            else if(c=='\'' || c=='"') quote=c;
            else if(c=='>') break;
            else if(c=='<') return false;
        }
        if(end==xml.size() || quote) return false;
        bool empty=end>p && xml[end-1]=='/';
        if(close) {
            for(size_t i=p;i<end;++i) if(!std::isspace((unsigned char)xml[i])) return false;
            if(!depth || stack[depth-1]!=name) return false;
            if(capture==depth && !finish()) return false;
            if(utc==depth) utc=0;
            --depth;
        } else {
            if(capture || depth==32) return false;
            if(!depth) {if(root || tag!="Envelope")return false;root=true;}
            if(tag=="Body" && depth==1) body=true;
            if(tag=="Fault") fault=true;
            if(!empty) {
                stack[depth++]=name;
                if(tag=="UTCDateTime") utc=depth;
                if(tag=="Uri" || (utc && (tag=="Year" || tag=="Month" || tag=="Day" || tag=="Hour" || tag=="Minute" || tag=="Second"))) {
                    field=tag;text.clear();capture=depth;
                }
            }
        }
        p=end+1;
    }
    return root && body && !depth && !fault;
}
}

// Relogio civil NTP e ponte entre classificacao e notificacoes.
void aoSincronizarNtp(struct timeval *) {
    ultimaSincroniaNtpSegundos.store((uint32_t)(esp_timer_get_time()/1000000));
    ntpSincronizado.store(true);
}
bool relogioValido() {
    const uint32_t ultima=ultimaSincroniaNtpSegundos.load();
    return ntpSincronizado.load() && (uint32_t)(esp_timer_get_time()/1000000)-ultima<VALIDADE_NTP_SEGUNDOS && time(nullptr)>1700000000;
}
void formatarDataHora(char *destino,size_t capacidade) {
    if(!relogioValido()) {snprintf(destino,capacidade,"horario nao sincronizado");return;}
    time_t local=time(nullptr)+FUSO_LOCAL_SEGUNDOS;
    struct tm data={}; gmtime_r(&local,&data);
    strftime(destino,capacidade,"%d/%m/%Y %H:%M:%S UTC-3",&data);
}
void acompanharRelogio(uint32_t agora) {
    static uint32_t ultimaSaida=0;
    if(agora-ultimaSaida<15000) return;
    ultimaSaida=agora;
    char data[48];formatarDataHora(data,sizeof(data));
    CONSOLE.printf("[RELOGIO] %s\n",data);
}
ObservacaoVaga observarVaga(const Shared &s,uint32_t agora) {
    if(falhaFatal) return {vision::State::Unknown,"falha_camera_reinicie"};
    if(WiFi.status()!=WL_CONNECTED) return {vision::State::Unknown,"wifi_desconectado"};
    if(estadoForcadoInconclusivo) return {vision::State::Unknown,s.reason};
    if(!s.frameId || agora-s.frameAt>STALE_MS) return {vision::State::Unknown,"imagem_ausente_ou_antiga"};
    return {s.state,s.reason};
}
bool atualizarAviso(AvisoAutomatico &aviso,vision::State estado,uint32_t agora) {
    if(!aviso.observado || aviso.candidato!=estado) {
        aviso.observado=true;aviso.candidato=estado;aviso.desde=agora;
        if(++aviso.revisao==0) ++aviso.revisao;
    }
    return agora-aviso.desde>=ESTABILIDADE_AVISO_MS && aviso.ultimaEnfileirada!=aviso.revisao;
}
void publicarMudancas(uint32_t agora) {
    // Apenas copias curtas sob o mesmo mutex usado pela camera e pelo painel.
    Shared copia;
    if(!guard || xSemaphoreTake(guard,0)!=pdTRUE) return;
    copia=shared;xSemaphoreGive(guard);
    ObservacaoVaga atual=observarVaga(copia,agora);
    bool enviar=atualizarAviso(avisoAutomatico,atual.estado,agora);
    telegram::revisaoAtual.store(avisoAutomatico.revisao);
    if(!enviar || WiFi.status()!=WL_CONNECTED || !relogioValido()) return;
    static uint32_t ultimaTentativa=0;
    if(agora-ultimaTentativa<1000) return; // Evita insistir em alocacao/fila cheia a cada tick.
    ultimaTentativa=agora;
    if(telegram::publicarDecisao(copia,atual,avisoAutomatico.revisao))
        avisoAutomatico.ultimaEnfileirada=avisoAutomatico.revisao;
}

namespace telegram {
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

bool enfileirarMensagem(const char *texto, uint32_t revisao) {
  if (!telegramPronto || bloqueioPermanente.load() || !filaTelegram || !texto) {
    return false;
  }

  const size_t tamanho = strlen(texto);
  if (tamanho == 0 || tamanho >= MAX_TEXTO) {
    return false;
  }

  Mensagem mensagem{};
  char data[48]; formatarDataHora(data,sizeof(data));
  int n=snprintf(mensagem.texto,sizeof(mensagem.texto),"%s\nRegistro: %s",texto,data);
  if(n<0 || n>=(int)sizeof(mensagem.texto)) return false;
  mensagem.revisao=revisao;
  mensagem.criadaEm = millis();

  // Nao espera se a fila estiver cheia.
  return xQueueSend(filaTelegram, &mensagem, 0) == pdTRUE;
}

bool publicarEstado(EstadoVaga estado, const char *motivo, uint32_t revisao) {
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

  return enfileirarMensagem(texto, revisao);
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


bool mesmaDecisao(const Shared &a,const Shared &b) {
  return a.decisionFrameId && a.decisionFrameId==a.frameId &&
    a.frameId==b.frameId && a.decisionFrameId==b.decisionFrameId &&
    a.generation==b.generation && a.state==b.state && a.resultAt==b.resultAt &&
    a.jpegSize==b.jpegSize;
}
void liberarMensagem(Mensagem &mensagem) {
  if(mensagem.foto) {
    free(mensagem.foto);mensagem.foto=nullptr;mensagem.fotoSize=0;
    fotoReservada.store(false);
  }
}
bool publicarDecisao(const Shared &decisao,const ObservacaoVaga &observacao,uint32_t revisao) {
  if(!telegramPronto || bloqueioPermanente.load()) return false;
  Mensagem mensagem{};
  mensagem.revisao=revisao;mensagem.criadaEm=millis();
  bool visual=decisao.decisionFrameId && decisao.decisionFrameId==decisao.frameId &&
    decisao.state==observacao.estado && !falhaFatal && !estadoForcadoInconclusivo &&
    millis()-decisao.frameAt<=STALE_MS;
  if(visual) {
    if(!decisao.jpegSize || decisao.jpegSize>JPEG_CAP) return false;
    bool livre=false;
    if(!fotoReservada.compare_exchange_strong(livre,true)) return false;
    mensagem.foto=(uint8_t *)heap_caps_malloc(decisao.jpegSize,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!mensagem.foto) {fotoReservada.store(false);return false;}
    if(xSemaphoreTake(guard,0)!=pdTRUE) {liberarMensagem(mensagem);return false;}
    // Se outra captura/configuracao entrou, tentar novamente no proximo loop.
    bool corresponde=mesmaDecisao(decisao,shared) && !falhaFatal && !estadoForcadoInconclusivo;
    if(corresponde) {
      memcpy(mensagem.foto,frameCache,decisao.jpegSize);
      mensagem.fotoSize=decisao.jpegSize;
    }
    xSemaphoreGive(guard);
    if(!corresponde) {liberarMensagem(mensagem);return false;}
  }
  char data[48];
  if(visual && decisao.decisionEpoch) {
    time_t local=decisao.decisionEpoch+FUSO_LOCAL_SEGUNDOS;struct tm tmLocal={};
    gmtime_r(&local,&tmLocal);strftime(data,sizeof(data),"%d/%m/%Y %H:%M:%S UTC-3",&tmLocal);
  } else if(visual) snprintf(data,sizeof(data),"horario nao sincronizado na decisao");
  else formatarDataHora(data,sizeof(data));
  int n;
  if(visual) {
    const auto &roi=decisao.stored.settings.roi;
    n=snprintf(mensagem.texto,sizeof(mensagem.texto),
      "Vaga: %s\nMotivo: %s\nDecisao: %s\nQuadro: %lu | Alteracao: %.1f%%\n"
      "Regiao x/y/largura/altura: %.1f/%.1f/%.1f/%.1f%%\nFoto completa usada na analise.",
      vision::name(observacao.estado),observacao.motivo,data,(unsigned long)decisao.frameId,
      decisao.changed*100,roi.x*100,roi.y*100,roi.w*100,roi.h*100);
  } else {
    n=snprintf(mensagem.texto,sizeof(mensagem.texto),"Vaga: %s\nMotivo: %s\nRegistro: %s\nSem imagem valida para esta decisao.",
      vision::name(observacao.estado),observacao.motivo,data);
  }
  if(n<0 || n>=(int)sizeof(mensagem.texto) || xQueueSend(filaTelegram,&mensagem,0)!=pdTRUE) {
    liberarMensagem(mensagem);return false;
  }
  return true; // A tarefa passa a ser dona do buffer, ate concluir/desistir.
}
char *montarCorpoFoto(const Mensagem &mensagem,String &contentType,size_t &tamanho) {
  char aleatorio[33];uint8_t bytes[16];esp_fill_random(bytes,sizeof(bytes));
  for(unsigned i=0;i<16;++i) snprintf(aleatorio+2*i,3,"%02x",bytes[i]);
  String boundary=String("----Vaga")+aleatorio;
  contentType=String("multipart/form-data; boundary=")+boundary;
  String inicio=String("--")+boundary+"\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n"+
    TELEGRAM_CHAT_ID+"\r\n--"+boundary+"\r\nContent-Disposition: form-data; name=\"caption\"\r\n\r\n"+
    mensagem.texto+"\r\n--"+boundary+"\r\nContent-Disposition: form-data; name=\"photo\"; filename=\"decisao.jpg\"\r\nContent-Type: image/jpeg\r\n\r\n";
  String fim=String("\r\n--")+boundary+"--\r\n";
  tamanho=inicio.length()+mensagem.fotoSize+fim.length();
  char *corpo=(char *)heap_caps_malloc(tamanho,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(!corpo) return nullptr;
  memcpy(corpo,inicio.c_str(),inicio.length());
  memcpy(corpo+inicio.length(),mensagem.foto,mensagem.fotoSize);
  memcpy(corpo+inicio.length()+mensagem.fotoSize,fim.c_str(),fim.length());
  return corpo;
}

ResultadoEnvio enviarMensagem(const Mensagem &mensagem) {
  ResultadoEnvio resultado{false, false, 0, 5000};

  char *corpo=nullptr;
  size_t tamanhoCorpo=0;
  String contentType="application/json";
  if(mensagem.foto) {
    corpo=montarCorpoFoto(mensagem,contentType,tamanhoCorpo);
  } else {
    cJSON *pedido=cJSON_CreateObject();
    if(!pedido) return resultado;
    if(cJSON_AddStringToObject(pedido,"chat_id",TELEGRAM_CHAT_ID) &&
       cJSON_AddStringToObject(pedido,"text",mensagem.texto)) corpo=cJSON_PrintUnformatted(pedido);
    cJSON_Delete(pedido);
    if(corpo) tamanhoCorpo=strlen(corpo);
  }
  if(!corpo) return resultado;
  const String url=String("https://api.telegram.org/bot")+TELEGRAM_BOT_TOKEN+
    (mensagem.foto?"/sendPhoto":"/sendMessage");
  CONSOLE.printf("[TELEGRAM] tipo=%s jpeg=%u bytes\n",mensagem.foto?"foto":"texto",(unsigned)mensagem.fotoSize);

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
    free(corpo);
    return resultado;
  }

  esp_http_client_set_header(
    cliente, "Content-Type", contentType.c_str()
  );

  esp_http_client_set_post_field(
    cliente, corpo, tamanhoCorpo
  );

  const esp_err_t transporte =
    esp_http_client_perform(cliente);

  const int http =
    esp_http_client_get_status_code(cliente);

  const bool completo =
    esp_http_client_is_complete_data_received(cliente);

  esp_http_client_cleanup(cliente);
  free(corpo);

  resultado.codigo = http;
  resultado.permanente=http>=400 && http<500 && http!=408 && http!=429;
  if(http==429) resultado.esperarMs=60000;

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
  
  uint8_t tentativas = 0;

  uint32_t inicioEspera = millis();
  uint32_t duracaoEspera = 0;

  for (;;) {
    const uint32_t agora = millis();

    if (bloqueioPermanente.load()) {
      // Descartar um item por passagem para devolver toda memoria pendente.
      Mensagem descartada{};
      if(xQueueReceive(filaTelegram,&descartada,0)==pdTRUE) liberarMensagem(descartada);
      etapaTelegram.store(EtapaTelegram::Falha);
    } else {
      // Mensagens antigas nao devem virar alertas atuais.
      if (temMensagem &&
          (agora - atual.criadaEm >= VALIDADE_MENSAGEM_MS || (atual.revisao && atual.revisao!=revisaoAtual.load()))) {
        CONSOLE.println("[TELEGRAM] Mensagem expirada.");
        liberarMensagem(atual);temMensagem = false;
      }

      if (WiFi.status() != WL_CONNECTED) {
        etapaTelegram.store(EtapaTelegram::AguardandoWifi);
      } else if (!relogioValido()) {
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
          (agora - atual.criadaEm >= VALIDADE_MENSAGEM_MS || (atual.revisao && atual.revisao!=revisaoAtual.load()))
        ) {
          CONSOLE.println("[TELEGRAM] Mensagem expirada.");
          liberarMensagem(atual);temMensagem = false;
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
            liberarMensagem(atual);temMensagem = false;
            duracaoEspera = INTERVALO_ENVIO_MS;
          } else if (resultado.permanente) {
            // Evita insistir com token, grupo ou permissao invalidos.
            CONSOLE.println(
              "[TELEGRAM] Erro permanente. "
              "Confira token, grupo e permissao; depois reinicie."
            );
            bloqueioPermanente.store(true);
            liberarMensagem(atual);temMensagem=false;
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
              liberarMensagem(atual);temMensagem = false;
            }
          }
        }
      }
    }

    // Apenas a tarefa de comunicacao aguarda este intervalo.
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
} // namespace telegram

// Pagina local: dados constantes
const char PANEL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pt-BR"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Monitor da vaga</title><style>
*{box-sizing:border-box}body{margin:0;background:#102124;color:#e9f2ee;font:16px system-ui,sans-serif}main{max-width:980px;margin:auto;padding:24px}h1{font-size:28px;margin-bottom:6px}p{line-height:1.5;color:#b9cdc7}.card{background:#1a3033;padding:20px;margin:18px 0;border-radius:12px}canvas{width:100%;height:auto;background:#09181a;touch-action:none;border-radius:6px}button,input{font:inherit;padding:10px;border-radius:6px;border:1px solid #75948a}button{background:#a3e4ba;color:#102124;cursor:pointer;margin:6px 6px 6px 0}button.secondary{background:transparent;color:#d5e8df}label{display:inline-block;margin:8px 18px 8px 0}input{width:95px}strong#state{font-size:26px}#message{white-space:pre-wrap}small{color:#b9cdc7}code{color:#a3e4ba}
</style><main><h1>Monitor da vaga</h1><p>Comparação visual com uma referência de vaga livre. Uma alteração pode ser um veículo, uma pessoa ou outro objeto.</p>
<section class="card"><strong id="state">Conectando…</strong><p id="details">Aguardando o ESP32.</p><small id="health"></small><p id="clock"></p><small id="telegram"></small></section>
<section class="card"><h2>1. Delimite a vaga</h2><p>Arraste sobre a imagem para selecionar a região. Evite data, logotipo, passagem de pessoas e vagas vizinhas.</p><canvas id="view" width="640" height="360"></canvas><p id="roiText"></p><button id="saveRoi">Salvar região</button><button class="secondary" id="refresh">Atualizar imagem</button>
<h2>2. Registre a vaga livre</h2><p>Com a câmera fixa e a vaga realmente vazia, registre a referência. Refazer a região invalida a referência anterior.</p><button id="calibrate">Registrar vaga livre</button><button class="secondary" id="clear">Apagar referência</button></section>
<section class="card"><h2>Ajuste da comparação</h2><p>Os limites são a fração de pontos diferentes da referência. Valores intermediários resultam em inconclusiva.</p>
<label>Limite livre <input id="free" type="number" min="0" max="0.99" step="0.01" value="0.07"></label>
<label>Limite ocupada <input id="occupied" type="number" min="0.01" max="1" step="0.01" value="0.22"></label>
<label>Diferença de pixel <input id="delta" type="number" min="1" max="100" value="24"></label>
<label>Confirmações <input id="confirmations" type="number" min="1" max="10" value="3"></label>
<button id="settings">Salvar limites</button></section><p id="message" role="status"></p>
<small>Configuração e referência ficam na memória da placa. Aquisição e classificação continuam sem o navegador aberto.</small></main>
<script>
const $=id=>document.getElementById(id),canvas=$('view'),ctx=canvas.getContext('2d');
let roi={x:.15,y:.15,w:.7,h:.7},dirty=false,image=null,origin=null,token='',initialized=false,lastFrame=0;
function message(s){$('message').textContent=s}
function draw(){ctx.clearRect(0,0,canvas.width,canvas.height);if(image)ctx.drawImage(image,0,0,canvas.width,canvas.height);ctx.strokeStyle='#80ff99';ctx.lineWidth=3;ctx.strokeRect(roi.x*canvas.width,roi.y*canvas.height,roi.w*canvas.width,roi.h*canvas.height);$('roiText').textContent=`Região: ${(100*roi.x).toFixed(1)}%, ${(100*roi.y).toFixed(1)}% · ${(100*roi.w).toFixed(1)}% × ${(100*roi.h).toFixed(1)}%${dirty?' (não salva)':''}`}
function point(e){const b=canvas.getBoundingClientRect();return {x:Math.max(0,Math.min(1,(e.clientX-b.left)/b.width)),y:Math.max(0,Math.min(1,(e.clientY-b.top)/b.height))}}
canvas.onpointerdown=e=>{origin=point(e);canvas.setPointerCapture(e.pointerId)};
canvas.onpointermove=e=>{if(!origin)return;const p=point(e);roi={x:Math.min(origin.x,p.x),y:Math.min(origin.y,p.y),w:Math.abs(p.x-origin.x),h:Math.abs(p.y-origin.y)};dirty=true;draw()};
canvas.onpointerup=()=>origin=null;canvas.onpointercancel=()=>origin=null;
async function refresh(){try{const r=await fetch('/frame.jpg',{cache:'no-store'});if(!r.ok)throw Error('Ainda não há imagem válida.');const u=URL.createObjectURL(await r.blob());const im=new Image();im.onload=()=>{image=im;canvas.width=im.naturalWidth;canvas.height=im.naturalHeight;draw();URL.revokeObjectURL(u)};im.onerror=()=>{URL.revokeObjectURL(u);message('Falha ao exibir imagem')};im.src=u}catch(e){message(e.message)}}
async function post(path,values={}){if(!token)throw Error('Aguarde a conexão com a placa.');const r=await fetch(path,{method:'POST',headers:{'X-Vaga-Token':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(values)});const text=await r.text();if(!r.ok)throw Error(text);message(text)}
$('saveRoi').onclick=async()=>{try{await post('/api/roi',roi);dirty=false}catch(e){message(e.message)}};
$('calibrate').onclick=async()=>{if(dirty){message('Salve a região antes de registrar.');return}if(!confirm('A vaga está livre, com a câmera fixa e a região correta?'))return;try{await post('/api/calibrate')}catch(e){message(e.message)}};
$('clear').onclick=async()=>{try{await post('/api/clear')}catch(e){message(e.message)}};
$('settings').onclick=async()=>{try{await post('/api/settings',{free:$('free').value,occupied:$('occupied').value,delta:$('delta').value,confirmations:$('confirmations').value})}catch(e){message(e.message)}};
$('refresh').onclick=refresh;
async function status(){try{const r=await fetch('/api/status',{cache:'no-store'});if(!r.ok)throw Error('Sem resposta da placa');const s=await r.json();token=s.token;$('clock').textContent='Data e hora: '+s.date_time;$('telegram').textContent='Telegram: '+s.telegram;$('state').textContent=s.state.toUpperCase();$('details').textContent=`${s.reason} · alteração: ${(s.changed*100).toFixed(1)}% · referência: ${s.reference?'registrada':'ausente'}${s.calibrating?' · calibração pendente':''}`;$('health').textContent=`Imagem: ${s.frame_age_ms<0?'indisponível':(s.frame_age_ms/1000).toFixed(1)+' s atrás'} · falhas: ${s.failures} · PSRAM livre: ${Math.round(s.psram_free/1024)} KiB`;
if(!dirty){roi=s.roi;draw()}if(!initialized){$('free').value=s.free;$('occupied').value=s.occupied;$('delta').value=s.delta;$('confirmations').value=s.confirmations;initialized=true}if(s.frame_id!==lastFrame){lastFrame=s.frame_id;await refresh()}}catch(e){$('state').textContent='INCONCLUSIVA';$('details').textContent='Sem comunicação com a placa';message(e.message)}finally{setTimeout(status,2000)}}status();
</script></html>)HTML";
