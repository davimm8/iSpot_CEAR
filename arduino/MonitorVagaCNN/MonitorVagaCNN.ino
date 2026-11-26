// 1. BIBLIOTECAS E CONFIGURACOES
// ESP32-S3 N8R2, Arduino-ESP32 3.3.0, USB-UART, Serial0 115200.
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>
#include <errno.h>
#include <TelegramCertificate.h> // Certificado da biblioteca UniversalTelegramBot

#include <WebServer.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <esp_partition.h>
#include <algorithm>
#include <JPEGDEC.h>
#include <esp_http_client.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <esp_system.h>
#include <mbedtls/version.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <cJSON.h>
#include <atomic>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <math.h>
#include <time.h>
#include "secrets.h"
#include "modelo_vaga.h" // Somente pesos/dados: toda a logica permanece neste .ino.
#define CONSOLE Serial0
#ifndef TELEGRAM_BOT_TOKEN
#define TELEGRAM_BOT_TOKEN ""
#endif
#ifndef TELEGRAM_CHAT_ID
#define TELEGRAM_CHAT_ID ""
#endif
constexpr uint32_t TG_ESTAVEL_MS=10000, TG_INCONCLUSIVO_MS=120000;
constexpr uint32_t TG_LIVRE_MS=60000;
constexpr uint32_t TG_HTTP_MS=20000;
constexpr unsigned TG_FILA_MAX=4; // Inclui o aviso atualmente em transmissao.
constexpr size_t TG_FOTOS_MAX=256*1024,TG_RESERVA_PSRAM=32*1024;
// HSTS023R 200 A: saida 2,5 V +/- 625 mV, uma passagem, sem divisor.
// ESP32-S3: GPIO16 e ADC2_CH5; leitura oneshot. Validar amostragem com Wi-Fi ativo.
constexpr uint8_t PIN_SENSOR=16;
constexpr float PASSAGENS=1.0f, MV_POR_A=625.0f/200.0f*PASSAGENS;
constexpr unsigned N_JANELA=1000, N_CALIBRACAO=2000;
constexpr uint32_t SENSOR_OBSOLETO_MS=4000;
constexpr size_t JPEG_CAP=256*1024, GRAY_CAP=1280*720;
constexpr uint32_t HTTP_TIMEOUT_MS=6000, HTTP_TOTAL_MS=15000;
constexpr uint32_t INTERVALO_MS=5000, WIFI_RETRY_MS=15000, OBSOLETO_MS=30000;
constexpr uint32_t LIMITE_DECODE_MS=5000, LIMITE_CNN_MS=10000;
constexpr int64_t ONVIF_CLOCK_REFRESH_US=10LL*60*1000000;
constexpr unsigned ENTRADA=96, ALTURA_MIN=32, ALTURA_MAX=192;
constexpr unsigned PIXELS=ENTRADA*ALTURA_MAX, CONFIRMACOES=3;
// Somente mudar para true apos avaliar um conjunto de teste local independente.
constexpr bool LIBERAR_CLASSIFICACAO=true;
#if __cplusplus >= 201402L
#define VAGA_CONSTEXPR constexpr
#else
#define VAGA_CONSTEXPR
#endif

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





// 2. TIPOS E ESTADO
struct MedidaTempo {
    uint32_t n=0;
    double media=0, m2=0, minimo=0, maximo=0;
};
struct DiagnosticoUri {
    char connect[64]="", reboot[64]="", timeout[64]="";
    const char *reason="aguardando_resposta_ONVIF";
    bool observed=false, reusable=false, truncated=false;
    int64_t observedUs=0;
};
struct Metricas {
    DiagnosticoUri uriValidity;
    uint32_t clockRequests=0, clockHits=0, uriRequests=0, uriHits=0, cacheRecoveries=0;
    uint32_t downloads=0, diferentes=0, repetidos=0, erros=0;
    uint32_t telegramOk=0, telegramFalhas=0;
    int64_t primeiroJpeg=0, ultimoJpeg=0, ultimaDiferente=0;
    uint32_t heapMin=UINT32_MAX, psramMin=UINT32_MAX;
    uint32_t loopMaxUs=0;
    MedidaTempo etapas[5], intervalo, intervaloDiferente, ciclo, painel, envio;
};
Metricas metricas;
portMUX_TYPE mutexMetricas=portMUX_INITIALIZER_UNLOCKED;
namespace onvif_xml {
struct Fields {
    std::string uri;
    std::string invalidAfterConnect, invalidAfterReboot, timeout;
    bool hasUri=false, hasConnect=false, hasReboot=false, hasTimeout=false;
    int year=0, month=0, day=0, hour=-1, minute=-1, second=-1;
};



} // namespace onvif_xml
class CameraClient {
public:
    bool begin();
    bool snapshotUri(String &uri);
    bool download(const String &uri,uint8_t *jpeg,size_t capacity,size_t &length);
    bool syncClock();
    void invalidateCache();
    void handleFailure(bool uriOperation);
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
    String cachedUri_;
    bool clockReused_=false, uriReused_=false, recovering_=false;
    const char *error_="inicializando";
};
namespace camera_detail {
constexpr size_t XML_CAP = 16384;
const char *DEVICE_NS = "http://www.onvif.org/ver10/device/wsdl";
const char *MEDIA_NS = "http://www.onvif.org/ver10/media/wsdl";
struct Sink { uint8_t *data; size_t cap, len; bool overflow; uint32_t started; String challenge; bool headers=false; };
struct DesafioDigest { std::string realm,nonce,opaque,algorithm,qop; };
using XmlFields = onvif_xml::Fields;

}




enum class Estado : uint8_t { Inconclusiva, Livre, Ocupada };
struct LimiaresCNN { float livre=modelo::LIMIAR_LIVRE,ocupada=modelo::LIMIAR_OCUPADA; };
struct Roi { float x=0, y=0, w=1, h=1; };
// ROI_TREINO: metadados 2026-10-29_08-35-03_647192_4bacfaaf.json.
constexpr Roi ROI_TREINO{0.3220626f,0.0859862f,0.3594998f,0.9140138f};
constexpr unsigned ROI_HIST_MAX=8;
struct RegiaoSalva { Roi roi;uint32_t utc=0;uint16_t largura=640,altura=480;char nome[64]={}; };
struct BancoRegioes {
    uint32_t versao=1,revisao=1,quantidade=1,ativa=0;
    RegiaoSalva regioes[ROI_HIST_MAX+1]; // 0: treinamento, nunca removido.
};
BancoRegioes bancoRegioes;
bool bancoRegioesPersistido=false;
struct Situacao {
    Roi roi;
    LimiaresCNN limiares;
    bool roiConfirmada=false, amostraValida=false;
    uint32_t geracao=0, quadro=0, recebidoEm=0, diferenteEm=0;
    unsigned largura=0, altura=0, alturaAmostra=0;
    size_t jpegBytes=0;
    time_t instante=0;
    float probOcupada=0.5f;
    Estado estado=Estado::Inconclusiva;
    const char *motivo="inicializando";
    uint32_t downloadMs=0, decodeMs=0, inferenciaMs=0;
};
struct Decodificacao { unsigned w,h; size_t escritos; uint32_t inicio; };
struct Filtro { Estado candidato=Estado::Inconclusiva; unsigned contagem=0; uint32_t geracao=0; };
// AUTH_MULTICLIENT_BEGIN
// WebServer 3.3.0 troca seu unico nonce em requestAuthentication().
// Reutilizamos o desafio por boot para navegador e coletor nao se invalidarem.
// authenticate() continua verificando usuario/senha e resposta Digest no core.
class ServidorPainel : public WebServer {
public:
    explicit ServidorPainel(uint16_t porta):WebServer(porta) {}
    void desafiarDigest() {
        if(!_snonce.length()) {
            _srealm="Vaga CNN";
            _snonce=_getRandomHexString();
            _sopaque=_getRandomHexString();
        }
        sendHeader("WWW-Authenticate",String("Digest realm=\"")+_srealm+
            "\", qop=\"auth\", nonce=\""+_snonce+"\", opaque=\""+_sopaque+"\"");
        sendHeader("Cache-Control","no-store");
        send(401,"text/plain","Autenticacao necessaria");
    }
};
// AUTH_MULTICLIENT_END
Situacao situacao;
Filtro filtro;
ServidorPainel servidor(80);
Preferences preferencias;
CameraClient camera;
JPEGDEC decoder;
SemaphoreHandle_t mutexDados=nullptr;
TaskHandle_t trabalhador=nullptr;
uint8_t *jpeg=nullptr,*fotoPainel=nullptr,*cinza=nullptr,*amostra=nullptr,*amostraPainel=nullptr;
float *tensorA=nullptr,*tensorB=nullptr;
std::atomic<bool> ocupado{false}, pronto{false}, falhaFatal{false}, autenticacaoBloqueada{false};
std::atomic<bool> modeloOK{false};
std::atomic<bool> falhaRecente{false};
std::atomic<uint32_t> ultimaFalha{0};
std::atomic<const char *> etapa{"inicializando"};
String tokenPainel;
bool nvsOK=false;
uint32_t inicioCNN=0; // Somente a tarefa de camera usa o prazo de inferencia.
std::atomic<uint32_t> capturasIniciadas{0},capturasFalhas{0},capturaInicio{0};
uint32_t loopMaiorIntervalo=0,painelMaiorAtendimento=0;
// Controle em RAM: reiniciar a ESP desabilita a coleta. Arquivos ficam no PC.
bool coletaAtiva=false, coletorVisto=false;
uint32_t coletaIntervalo=240, coletorUltimo=0;
String coletorResultado="Nenhum arquivo confirmado pelo coletor";

struct LeituraCorrente {
    float mv=0,zero=2500,dc=0,ac=0,total=0,ruidoZero=0,hz=0;
    unsigned atrasos=0;
    uint32_t instante=0,sequencia=0,maiorIntervaloUs=0,descartadas=0,calibracaoId=0;
    bool calibrado=false,calibrando=false,erroZero=false,saturado=false;
};
LeituraCorrente leituraCorrente;
portMUX_TYPE travaCorrente=portMUX_INITIALIZER_UNLOCKED;
bool pedidoCalibracao=false,sensorTarefaOk=false;
bool correnteModoAC=true;
float correnteLimiar=1.0f;
// Atualizados somente no loop, inclusive pelos handlers do painel.
int atividadeCorrente=-1,candidatoCorrente=-1;
unsigned confirmacoesCorrente=0;
uint32_t sequenciaCorrente=0;
struct CalibracaoCorrenteSalva {
    uint32_t versao=1,gpio=PIN_SENSOR;
    float mvPorA=MV_POR_A,zero=0,ruido=0;
    uint32_t crc=0;
};
uint32_t calibracaoSalvaId=0;
bool falhaSalvarCalibracao=false;
std::atomic<uint32_t> sensorAdcMaxUs{0},sensorCessoes{0},sensorAdcLeituras{0};

struct AvisoTelegram {
    uint8_t *foto=nullptr;
    size_t tamanho=0;
    uint32_t revisao=0,criado=0;
    time_t eventoUTC=0;
    Estado estado=Estado::Inconclusiva;
    uint32_t geracao=0;
    int consumo=-1;
    uint32_t contexto=0;
    uint32_t duracaoOcupacaoId=0,duracaoConsumoId=0;
    char texto[950]={};
};
QueueHandle_t filaAvisos=nullptr;
time_t atividadeCorrenteUTC=0; // Momento da confirmacao da transicao eletrica.
std::atomic<bool> tgBloqueado{false};
std::atomic<unsigned> tgPendentes{0},tgRecusas{0},tgIncertos{0};
std::atomic<size_t> tgFotosBytes{0};
std::atomic<uint32_t> tgRevisao{0},tgConcluido{0},tgOk{0},tgErros{0};
std::atomic<int> tgEstadoEntregue{-1},tgConsumoEntregue{-2};
std::atomic<int> tgUltimoResultado{0}; // 0=nenhum, 1=confirmado, 2=incerto.
std::atomic<uint32_t> tgUltimoEvento{0},tgUltimoResultadoUTC{0},tgAguardarAte{0};
std::atomic<uint32_t> tgContextoEntregue{0};
bool telegramFormatoTeste=false; // Preferencia persistente; deduplicacao somente em RAM.
std::atomic<uint32_t> tgGeracaoEntregue{0};
std::atomic<const char *> tgEtapa{"desabilitado"};
bool tgPronto=false;
std::atomic<const char*> tgRedeFase{"ocioso"},tgRedeErro{"nenhum"},tgRedeFalhaFase{"nenhuma"};
std::atomic<uint32_t> tgRedeInicio{0},tgRedeFim{0},tgRedeBytes{0},tgRedeTotal{0},tgRedeTentativa{0};
std::atomic<int> tgRedeHTTP{0},tgRedeCodigo{0},tgRedeErrno{0};
String painelRotaAtual="sem_rota",painelRotaLenta="sem_rota";
uint32_t painelTransferenciasInterrompidas=0;
// Diagnostico preenchido pela propria decisao de envio, no loop.
struct DiagnosticoTelegram {
    bool avaliado=false,permitido=false,confirmado=false,novo=false,estavel=false,liberado=false;
    bool novidadeAvaliada=false;
    uint8_t passo=2;
    uint32_t decorrido=0,minimo=0,reinicios=0;
    const char *reinicio="Nenhum reinicio da confirmacao";
    const char *preparo="Aguardando avaliação";
    const char *acao="Aguarde uma leitura do sistema.";
} tgDiagnostico;
struct RespostaTelegram { char dados[4096]={};size_t usados=0;bool overflow=false;uint32_t inicio=0; };

// Historico: calendario UTC-3, 90 dias incluindo hoje, sem fotografias.
constexpr uint32_t HIST_DIAS=90,HIST_CONTINUIDADE_S=300;
constexpr size_t HIST_LIMITE_BYTES=1280*1024,HIST_RESERVA_FS=128*1024;
constexpr unsigned HIST_EXPORT_ARQUIVOS=512,HIST_EXPORT_REGISTROS=96;
enum : uint8_t { HIST_BOOT=1,HIST_ESTADO=2,HIST_CONTINUIDADE=3,HIST_RELOGIO=4,
    HIST_CONFIG=5,HIST_PERDA=6,HIST_FIM=7,HIST_DIA=8,
    HIST_DURACAO_OCUPACAO=9,HIST_DURACAO_CONSUMO=10 };
struct RegistroHistorico {
    uint32_t seq=0,utc=0,boot=0,segundos=0,detalhe=0,contexto=0;
    uint8_t tipo=0,ocupacao=0,consumo=0,flags=0;
    uint32_t crc=0;
};
static_assert(sizeof(RegistroHistorico)==32,"Registro historico deve ter 32 bytes");
// Estados: 0=campo ausente, 1=livre/abaixo limiar, 2=ocupada/consumo.
// Flags: 1=ocupacao valida, 2=consumo valido, 4=UTC disponivel, 8=modo AC.
// Duracoes: detalhe=duracao em segundos, contexto=UTC inicial, flag 16=parcial.
struct IntervaloObservado {
    uint8_t anterior=0;
    uint32_t inicio=0,inicioUTC=0,ultimo=0,ultimoUTC=0;
    bool parcial=true;
    uint32_t bootInicio=0;
};
struct DuracaoEncerrada {
    uint32_t id=0,inicioUTC=0,fimUTC=0,segundos=0;
    bool parcial=false;
    bool valida=true;
};
IntervaloObservado intervaloOcupacao,intervaloConsumo;
DuracaoEncerrada duracaoOcupacao,duracaoConsumo;
std::atomic<uint32_t> duracaoOcupacaoEnviada{0},duracaoConsumoEnviada{0};
struct SessoesSalvas {
    uint32_t versao=1;
    IntervaloObservado ocupacao,consumo;
    DuracaoEncerrada fimOcupacao,fimConsumo;
    uint32_t crc=0;
};
bool sessoesPendentes=false,sessoesRecuperadas=false,sessoesFalha=false;
struct ArquivoHistorico { char nome[56]={};uint32_t bytes=0; };
struct ExportacaoHistorico {
    ArquivoHistorico *arquivos=nullptr;
    unsigned quantidade=0;
    uint32_t ativoEm=0;
    uint32_t ultimaSeq=0;
    char token[17]={};
} histExport;
QueueHandle_t filaHistorico=nullptr;
SemaphoreHandle_t mutexHistorico=nullptr;
std::atomic<bool> histPronto{false};
std::atomic<uint32_t> histBytes{0},histLimite{0},histTotalFS{0},histUsadoFS{0},
    histPerdas{0},histCorrompidos{0},histRegistros{0},histFalhas{0};
std::atomic<const char*> histEtapa{"inicializando"};
uint32_t histBoot=0,histSequencia=0,histUltimaSeqAnterior=0;
// Somente a tarefa do historico altera sequencia/arquivos; rotas usam mutex.
String histArquivoAtual;
int32_t histDiaAtual=0;

// 3. DECLARACOES DAS FUNCOES

uint32_t crcHistorico(const RegistroHistorico &r);
uint32_t utcHistorico();
bool registroHistoricoValido(const RegistroHistorico &r);
int32_t diaHistorico(uint32_t utc);
bool dataHistorico(const char *s,int32_t &dia);
void nomeDiaHistorico(int32_t dia,char *saida,size_t n);
bool periodoHistorico(int32_t inicio,int32_t fim,int32_t hoje);
bool nomeArquivoHistorico(const char *nome,int32_t &dia,bool &semData);
bool montarHistorico();
void atualizarEspacoHistorico();
void examinarHistorico();
void limparHistorico(int32_t hoje);
bool gravarHistorico(RegistroHistorico r);
void tarefaHistorico(void *);
void iniciarHistorico();
bool enfileirarHistorico(RegistroHistorico r);
void atualizarHistorico();
void carregarSessoes();
void salvarSessoes();
uint32_t segundosIntervalo(const IntervaloObservado &i,uint32_t seg,uint32_t utc,uint32_t boot);
void atualizarIntervalo(IntervaloObservado &i,DuracaoEncerrada &d,uint8_t estado,
    const RegistroHistorico &base,uint8_t tipo,bool interromper);
void anexarDuracoesTelegram(AvisoTelegram &a);
void formatarTelegramPadrao(AvisoTelegram &a,const char *data);
void statusHistorico(cJSON *j);
void iniciarExportacaoHistorico();
void paginaExportacaoHistorico();

void iniciarSensorCorrente();
void tarefaSensorCorrente(void *);
void aguardarAmostraCorrente(TickType_t &referencia,TickType_t periodo);
LeituraCorrente copiarCorrente();
void solicitarCalibracaoCorrente();
bool correnteValida(const LeituraCorrente &l,uint32_t agora);
const char *motivoCorrente(const LeituraCorrente &l,uint32_t agora);
const char *nomeConsumo(int estado);
void atualizarCorrente(uint32_t agora);
void atualizarAtividadeCorrente(const LeituraCorrente &l,uint32_t agora);
void adicionarCorrenteJSON(cJSON *j);
void servirCorrente();
uint32_t crcCalibracao(const CalibracaoCorrenteSalva &c);
bool calibracaoCompativel(const CalibracaoCorrenteSalva &c);
void carregarCalibracaoCorrente();
void salvarCalibracaoCorrente(const LeituraCorrente &l);
void configurarCorrente();
void anexarCorrenteTelegram(AvisoTelegram &a,uint32_t agora);

void iniciarTelegramCNN();
uint32_t contextoTelegram(const Roi &r);
void registrarAvisoTelegram(const AvisoTelegram &a);
void atualizarTelegramCNN(uint32_t agora);
const char *enfileirarTelegram(const Situacao &s,bool visual,Estado estado,int consumo,uint32_t agora);
void tarefaTelegramCNN(void *);
esp_err_t respostaTelegramCNN(esp_http_client_event_t *e);
bool enviarTelegramCNN(const AvisoTelegram &aviso,bool &permanente,uint32_t &espera,bool &incerto);
bool telegramConfigurado();
namespace onvif_xml {
inline std::string local(const std::string &s);
inline bool decode(const std::string &s,std::string &out);
inline bool parse(const unsigned char *data,size_t size,Fields &f);
inline bool reusableUri(const Fields &f);
inline DiagnosticoUri diagnoseUri(const Fields &f);
}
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


bool alocarMemoria();
void manterWifi(uint32_t agora);
void agendarCaptura(uint32_t agora);
void informarSerial(uint32_t agora);
void configurarPainel();
void carregarRoi();
bool autorizar(bool escrita=false);
bool roiValida(const Roi &r);
void falhar(const char *motivo);
void tarefaCamera(void *);
void capturarEAnalisar();
int receberBloco(JPEGDRAW *bloco);
bool decodificar(size_t tamanho,unsigned &w,unsigned &h);
bool dimensoesRecorte(unsigned w,unsigned h,const Roi &r,unsigned &altura);
bool recortar(const uint8_t *imagem,unsigned w,unsigned h,const Roi &r,uint8_t *saida,unsigned &altura);
bool inferir(const uint8_t *entrada,float &probabilidade);
bool prazoCNN();
const char *nomeEstado(Estado e);
void resetarFiltro();
bool limiaresValidos(const LimiaresCNN &l);
Estado classificarPontuacao(float p,const LimiaresCNN &l);
Estado confirmar(Estado e);
void servirStatus();
void servirImagem(bool recorte);
void salvarRoi();
bool bancoRegioesValido(const BancoRegioes &b);
void adicionarRegiao(BancoRegioes &b,const RegiaoSalva &r);
bool persistirRegioes(const BancoRegioes &b);
void aplicarRegiao(const BancoRegioes &b);
void restaurarRegiao();
void controlarColeta();
void consultarColeta();
void servirParColeta();
extern const char HTML[] PROGMEM;

// 4. SETUP: hardware, memoria, configuracao e tarefa de camera.
void setup() {
    CONSOLE.begin(115200);
    CONSOLE.println("\n[VAGA CNN] iniciando; console USB-UART");
    CONSOLE.printf("[BOOT] motivo_reset=%d\n",(int)esp_reset_reason());
    if(String(WIFI_SSID).startsWith("PREENCHA") || String(CAMERA_PASSWORD).startsWith("PREENCHA") ||
       String(PANEL_PASSWORD).startsWith("PREENCHA") || strlen(PANEL_PASSWORD)<8) {
        falhaFatal=true;etapa="preencha_secrets_h";return;
    }
    setenv("TZ","UTC0",1);tzset();
    mutexDados=xSemaphoreCreateMutex();
    if(!mutexDados || !alocarMemoria() || !camera.begin()) {
        falhaFatal=true;etapa="sem_memoria_PSRAM";return;
    }
    carregarRoi();
    char token[33];for(int i=0;i<4;++i)snprintf(token+i*8,9,"%08lx",(unsigned long)esp_random());
    tokenPainel=token;
    // Inicializa esp-netif/lwIP antes de abrir o socket do painel.
    // Abrir WebServer antes de WiFi.mode pode acessar um semaforo nulo.
    if(!WiFi.mode(WIFI_STA)) {
        falhaFatal=true;etapa="falha_inicializar_wifi";return;
    }
    WiFi.setAutoReconnect(true);WiFi.begin(WIFI_SSID,WIFI_PASSWORD);
    configurarPainel();
    if(xTaskCreatePinnedToCore(tarefaCamera,"vaga_cnn",16384,nullptr,1,&trabalhador,0)!=pdPASS) {
        falhaFatal=true;etapa="falha_criar_tarefa";return;
    }
    iniciarSensorCorrente();
    iniciarTelegramCNN();
    iniciarHistorico();
    pronto=true;
}

// 5. LOOP: coordena; download, JPEG e CNN executam na tarefa de trabalho.
void loop() {
    uint32_t agora=millis();
    static uint32_t anterior=0;
    if(anterior && agora-anterior>loopMaiorIntervalo)loopMaiorIntervalo=agora-anterior;
    anterior=agora;
    if(pronto) {
        manterWifi(agora);
        // Dispara a camera antes de atender um cliente potencialmente lento.
        agendarCaptura(millis());
        uint32_t inicioPainel=millis();
        servidor.handleClient();
        uint32_t tempoPainel=millis()-inicioPainel;
        if(tempoPainel>painelMaiorAtendimento){painelMaiorAtendimento=tempoPainel;painelRotaLenta=painelRotaAtual;}
        atualizarCorrente(millis());
        atualizarHistorico();
        atualizarTelegramCNN(millis());
    }
    informarSerial(agora);
    // Cede uma fatia ao escalonador; nao determina o intervalo de captura.
    vTaskDelay(1);
}

// 6. IMPLEMENTACAO DAS FUNCOES
// CNN_PORTABLE_BEGIN: mesmo nucleo numerico usado no teste em computador.
namespace cnn {
// Keras Conv2D: NHWC, kernel [ky,kx,entrada,saida], valid, stride=2, ReLU.
bool conv(const float *in,unsigned h,unsigned w,unsigned ci,float *out,unsigned co,
          const float *pesos,const float *bias,bool (*continuar)()) {
    unsigned oh=(h-3)/2+1,ow=(w-3)/2+1;
    for(unsigned y=0;y<oh;++y) {
        if(continuar && !continuar()) return false;
        for(unsigned x=0;x<ow;++x) for(unsigned o=0;o<co;++o) {
            float v=bias[o];
            for(unsigned ky=0;ky<3;++ky) for(unsigned kx=0;kx<3;++kx)
                for(unsigned c=0;c<ci;++c)
                    v+=in[((y*2+ky)*w+x*2+kx)*ci+c]*pesos[((ky*3+kx)*ci+c)*co+o];
            out[(y*ow+x)*co+o]=v>0?v:0;
        }
    }
    return true;
}
bool executar(const uint8_t *input,float *a,float *b,float &p,bool (*continuar)()) {
    const unsigned h=modelo::ALTURA,h1=(h-1)/2,h2=(h1-1)/2,h3=(h2-1)/2;
    if(modelo::LARGURA!=96 || h<32 || h>192)return false;
    for(unsigned i=0;i<96*h;++i)b[i]=input[i]/255.0f;
    if(!conv(b,h,96,1,a,8,modelo::conv1_w,modelo::conv1_b,continuar) ||
       !conv(a,h1,47,8,b,12,modelo::conv2_w,modelo::conv2_b,continuar) ||
       !conv(b,h2,23,12,a,16,modelo::conv3_w,modelo::conv3_b,continuar))return false;
    float medias[16]={};
    for(unsigned i=0;i<h3*11;++i)for(unsigned c=0;c<16;++c)medias[c]+=a[i*16+c]/float(h3*11);
    float z[2]={modelo::dense_b[0],modelo::dense_b[1]};
    for(unsigned c=0;c<16;++c)for(unsigned k=0;k<2;++k)z[k]+=medias[c]*modelo::dense_w[c*2+k];
    float maior=fmaxf(z[0],z[1]),a0=expf(z[0]-maior),a1=expf(z[1]-maior);
    p=a1/(a0+a1);
    return isfinite(p) && p>=0 && p<=1;
}
} // namespace cnn
// CNN_PORTABLE_END

bool alocarMemoria() {
    if(!psramFound() || ESP.getPsramSize()<2*1024*1024)return false;
    auto alloc=[](size_t n){return heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);};
    jpeg=(uint8_t *)alloc(JPEG_CAP);fotoPainel=(uint8_t *)alloc(JPEG_CAP);
    cinza=(uint8_t *)alloc(GRAY_CAP);
    amostra=(uint8_t *)alloc(PIXELS);amostraPainel=(uint8_t *)alloc(PIXELS);
    tensorA=(float *)alloc(((ALTURA_MAX-1)/2)*47*8*sizeof(float));tensorB=(float *)alloc(PIXELS*sizeof(float));
    return jpeg && fotoPainel && cinza && amostra && amostraPainel && tensorA && tensorB;
}
bool roiValida(const Roi &r) {
    return isfinite(r.x)&&isfinite(r.y)&&isfinite(r.w)&&isfinite(r.h)&&
        r.x>=0&&r.y>=0&&r.w>0&&r.h>0&&r.x+r.w<=1.000001f&&r.y+r.h<=1.000001f;
}
// LIMIARES_CNN_BEGIN
bool limiaresValidos(const LimiaresCNN &l){
    return isfinite(l.livre)&&isfinite(l.ocupada)&&l.livre>=0&&l.ocupada<=1&&l.livre<=l.ocupada;
}
Estado classificarPontuacao(float p,const LimiaresCNN &l){
    if(!isfinite(p)||p<0||p>1)return Estado::Inconclusiva;
    return p<l.livre?Estado::Livre:p>=l.ocupada?Estado::Ocupada:Estado::Inconclusiva;
}
// LIMIARES_CNN_END
void carregarRoi() {
    nvsOK=preferencias.begin("vaga_cnn",false);
    LimiaresCNN limites;
    if(nvsOK && preferencias.getBytesLength("cnn_lim") == sizeof(limites) &&
       preferencias.getBytes("cnn_lim",&limites,sizeof(limites))==sizeof(limites) && limiaresValidos(limites))
        situacao.limiares=limites;
    BancoRegioes salvo;
    if(nvsOK && preferencias.getBytesLength("roi_banco")==sizeof(salvo) &&
       preferencias.getBytes("roi_banco",&salvo,sizeof(salvo))==sizeof(salvo) && bancoRegioesValido(salvo)){
        bancoRegioes=salvo;bancoRegioesPersistido=true;
    }else{
        bancoRegioes=BancoRegioes{};
        bancoRegioes.regioes[0].roi=ROI_TREINO;
        snprintf(bancoRegioes.regioes[0].nome,64,"Treinamento 29/10/2026 - 96x183");
        // Migra a antiga selecao sem depender do IP; preserva-a no historico.
        Roi anterior;
        if(nvsOK && preferencias.getBytesLength("roi")==sizeof(anterior) &&
           preferencias.getBytes("roi",&anterior,sizeof(anterior))==sizeof(anterior) && roiValida(anterior)){
            bancoRegioes.regioes[1].roi=anterior;
            bancoRegioes.regioes[1].largura=bancoRegioes.regioes[1].altura=0;
            snprintf(bancoRegioes.regioes[1].nome,64,"Regiao anterior - migrada");bancoRegioes.quantidade=2;
        }
        // Primeira atualizacao: treinamento ativo, conforme solicitado.
        bancoRegioesPersistido=persistirRegioes(bancoRegioes);
    }
    situacao.roi=bancoRegioes.regioes[bancoRegioes.ativa].roi;situacao.roiConfirmada=true;
}
void manterWifi(uint32_t agora) {
    static uint32_t tentativa=0;static bool anunciou=false;
    if(WiFi.status()==WL_CONNECTED) {
        if(!anunciou){CONSOLE.printf("[PAINEL] http://%s (admin)\n",WiFi.localIP().toString().c_str());anunciou=true;}
    } else {
        anunciou=false;
        if(agora-tentativa>=WIFI_RETRY_MS){tentativa=agora;WiFi.reconnect();}
    }
}
void agendarCaptura(uint32_t agora) {
    static uint32_t ultima=0;
    if(falhaFatal || autenticacaoBloqueada || ocupado || WiFi.status()!=WL_CONNECTED || agora-ultima<INTERVALO_MS)return;
    if(falhaRecente && agora-ultimaFalha.load()<INTERVALO_MS)return;
    ultima=agora;ocupado=true;xTaskNotifyGive(trabalhador);
}
const char *nomeEstado(Estado e) {return e==Estado::Livre?"livre":e==Estado::Ocupada?"ocupada":"inconclusiva";}
void informarSerial(uint32_t agora) {
    static uint32_t ultima=0;if(agora-ultima<10000)return;ultima=agora;
    CONSOLE.printf("[CNN] etapa=%s wifi=%s modelo=%s heap=%u psram=%u\n",etapa.load(),
        WiFi.status()==WL_CONNECTED?"conectado":"desconectado",modeloOK?modelo::ID:"nao_habilitado",
        (unsigned)ESP.getFreeHeap(),(unsigned)ESP.getFreePsram());
    CONSOLE.printf("[DIAG] capturas=%lu falhas=%lu ocupada=%d em_captura_ms=%lu auth_bloqueada=%d loop_max_ms=%lu painel_max_ms=%lu adc_max_us=%lu cessoes_sensor=%lu adc_leituras=%lu rssi=%d\n",
        (unsigned long)capturasIniciadas.load(),(unsigned long)capturasFalhas.load(),(int)ocupado.load(),
        (unsigned long)(ocupado?millis()-capturaInicio.load():0),(int)autenticacaoBloqueada.load(),
        (unsigned long)loopMaiorIntervalo,(unsigned long)painelMaiorAtendimento,
        (unsigned long)sensorAdcMaxUs.load(),(unsigned long)sensorCessoes.load(),
        (unsigned long)sensorAdcLeituras.load(),WiFi.RSSI());
}
void resetarFiltro(){filtro.candidato=Estado::Inconclusiva;filtro.contagem=0;}
Estado confirmar(Estado e) {
    if(e==Estado::Inconclusiva){resetarFiltro();return e;}
    if(e!=filtro.candidato){filtro.candidato=e;filtro.contagem=1;}else if(filtro.contagem<CONFIRMACOES)++filtro.contagem;
    return filtro.contagem>=CONFIRMACOES?e:Estado::Inconclusiva;
}
void falhar(const char *motivo) {
    ++capturasFalhas;
    ultimaFalha=millis();falhaRecente=true;
    resetarFiltro();xSemaphoreTake(mutexDados,portMAX_DELAY);
    situacao.estado=Estado::Inconclusiva;situacao.motivo=motivo;situacao.amostraValida=false;
    xSemaphoreGive(mutexDados);etapa=motivo;
}
bool prazoCNN() {vTaskDelay(1);return millis()-inicioCNN<LIMITE_CNN_MS;}
bool inferir(const uint8_t *entrada,float &p) {inicioCNN=millis();return cnn::executar(entrada,tensorA,tensorB,p,prazoCNN);}
void tarefaCamera(void *) {
    if(modelo::TREINADO) {
        float p=0;
        bool ok=modelo::VERSAO==2 && modelo::LIMIAR_LIVRE>0 && modelo::LIMIAR_OCUPADA<1 &&
            modelo::LIMIAR_LIVRE<modelo::LIMIAR_OCUPADA && inferir(modelo::teste_imagem,p) &&
            fabsf(p-modelo::teste_probabilidade)<0.001f;
        modeloOK=ok;CONSOLE.printf("[MODELO] autoteste=%s\n",ok?"ok":"falhou");
    }
    for(;;){ulTaskNotifyTake(pdTRUE,portMAX_DELAY);capturaInicio=millis();++capturasIniciadas;capturarEAnalisar();ocupado=false;}
}
int receberBloco(JPEGDRAW *b) {
    auto &d=*(Decodificacao *)b->pUser;
    if(millis()-d.inicio>LIMITE_DECODE_MS || b->iBpp!=8 || b->x<0 || b->y<0 ||
       b->iWidthUsed<=0 || b->iWidthUsed>b->iWidth || b->iHeight<=0 ||
       (unsigned)(b->x+b->iWidthUsed)>d.w || (unsigned)(b->y+b->iHeight)>d.h)return 0;
    for(int y=0;y<b->iHeight;++y)memcpy(cinza+(b->y+y)*d.w+b->x,((uint8_t *)b->pPixels)+y*b->iWidth,b->iWidthUsed);
    if(b->x==0)vTaskDelay(1); // Cede CPU periodicamente durante a decodificacao.
    d.escritos+=(size_t)b->iWidthUsed*b->iHeight;return 1;
}
bool decodificar(size_t n,unsigned &w,unsigned &h) {
    if(!decoder.openRAM(jpeg,(int)n,receberBloco))return false;
    w=decoder.getWidth();h=decoder.getHeight();
    if(!w||!h||w>1280||h>720||(size_t)w*h>GRAY_CAP){decoder.close();return false;}
    Decodificacao d{w,h,0,millis()};decoder.setUserPointer(&d);decoder.setPixelType(EIGHT_BIT_GRAYSCALE);
    int ok=decoder.decode(0,0,0);decoder.close();return ok && d.escritos==(size_t)w*h;
}
// PREPROCESS_BEGIN
bool dimensoesRecorte(unsigned w,unsigned h,const Roi &r,unsigned &altura) {
    altura=0;if(!roiValida(r)||!w||!h)return false;
    unsigned x0=(unsigned)(r.x*w),y0=(unsigned)(r.y*h);
    unsigned x1=(unsigned)((r.x+r.w)*w),y1=(unsigned)((r.y+r.h)*h);
    if(x1>w)x1=w;if(y1>h)y1=h;
    if(x1<=x0||y1<=y0||x1-x0<ENTRADA)return false;
    unsigned rw=x1-x0,rh=y1-y0;
    altura=(rh*ENTRADA+rw/2)/rw;
    return altura>=ALTURA_MIN && altura<=ALTURA_MAX;
}
bool recortar(const uint8_t *img,unsigned w,unsigned h,const Roi &r,uint8_t *out,unsigned &altura) {
    if(!img||!out||!dimensoesRecorte(w,h,r,altura))return false;
    unsigned x0=(unsigned)(r.x*w),y0=(unsigned)(r.y*h);
    unsigned x1=(unsigned)((r.x+r.w)*w),y1=(unsigned)((r.y+r.h)*h);
    if(x1>w)x1=w;if(y1>h)y1=h;
    for(unsigned y=0;y<altura;++y)for(unsigned x=0;x<ENTRADA;++x){
        unsigned ax=x0+x*(x1-x0)/ENTRADA,bx=x0+(x+1)*(x1-x0)/ENTRADA;
        unsigned ay=y0+y*(y1-y0)/altura,by=y0+(y+1)*(y1-y0)/altura;
        uint32_t soma=0,n=0;for(unsigned yy=ay;yy<by;++yy)for(unsigned xx=ax;xx<bx;++xx){soma+=img[yy*w+xx];++n;}
        out[y*ENTRADA+x]=(uint8_t)(soma/n);
    }
    return true;
}
// PREPROCESS_END
void capturarEAnalisar() {
    static uint8_t hashAnterior[32]={};static bool temAnterior=false;
    static uint32_t diferenteEm=0,ultimaImagem=0;
    Situacao base;
    xSemaphoreTake(mutexDados,portMAX_DELAY);base=situacao;xSemaphoreGive(mutexDados);
    if(base.geracao!=filtro.geracao || millis()-ultimaImagem>OBSOLETO_MS){resetarFiltro();filtro.geracao=base.geracao;}
    etapa="horario_ONVIF";
    if(!camera.syncClock()){camera.handleFailure(true);falhar(camera.error());if(!strcmp(camera.error(),"autenticacao_camera"))autenticacaoBloqueada=true;return;}
    String uri;etapa="URL_ONVIF";
    if(!camera.snapshotUri(uri)){camera.handleFailure(true);falhar(camera.error());if(!strcmp(camera.error(),"autenticacao_camera"))autenticacaoBloqueada=true;return;}
    etapa="download_JPEG";size_t n=0;uint32_t inicio=millis();
    if(!camera.download(uri,jpeg,JPEG_CAP,n)){camera.handleFailure(false);falhar(camera.error());if(!strcmp(camera.error(),"autenticacao_camera"))autenticacaoBloqueada=true;return;}
    uint32_t download=millis()-inicio;
    uint8_t hash[32];vaga_sha256(jpeg,n,hash,0);
    bool nova=!temAnterior || memcmp(hash,hashAnterior,32)!=0;
    if(nova){memcpy(hashAnterior,hash,32);temAnterior=true;diferenteEm=millis();}
    if(!nova && millis()-diferenteEm>OBSOLETO_MS){falhar("JPEG_repetido_por_30s");return;}
    etapa="decodificando";unsigned w=0,h=0;inicio=millis();
    if(!decodificar(n,w,h)){falhar("JPEG_invalido_ou_resolucao_acima_limite");return;}
    uint32_t decode=millis()-inicio;ultimaImagem=millis();
    unsigned alturaAmostra=0;
    bool recorte=base.roiConfirmada && recortar(cinza,w,h,base.roi,amostra,alturaAmostra);
    Estado estado=Estado::Inconclusiva;const char *motivo="selecione_ROI";float p=0.5f;uint32_t tempo=0;
    if(base.roiConfirmada && !recorte)motivo="ROI_largura_min96_altura_saida32a192";
    if(recorte) {
        if(!modelo::TREINADO)motivo="sem_modelo_treinado";
        else if(!modeloOK)motivo="modelo_falhou_autoteste";
        else if(alturaAmostra!=modelo::ALTURA)motivo="dimensoes_diferentes_do_modelo";
        else {
            etapa="inferindo_CNN";inicio=millis();
            bool ok=inferir(amostra,p);tempo=millis()-inicio;
            if(!ok){motivo="falha_ou_prazo_CNN";resetarFiltro();}
            else if(!LIBERAR_CLASSIFICACAO){motivo="modelo_aguarda_validacao_local";resetarFiltro();}
            else {
                Estado candidato=classificarPontuacao(p,base.limiares);
                if(nova)estado=confirmar(candidato);
                else estado=base.estado;
                motivo=candidato==Estado::Inconclusiva?"pontuacao_ambigua":estado==Estado::Inconclusiva?"confirmando_quadros":"CNN";
            }
        }
    }
    xSemaphoreTake(mutexDados,portMAX_DELAY);
    if(situacao.geracao!=base.geracao){xSemaphoreGive(mutexDados);resetarFiltro();etapa="ROI_alterada";return;}
    memcpy(fotoPainel,jpeg,n);if(recorte)memcpy(amostraPainel,amostra,ENTRADA*alturaAmostra);
    situacao.alturaAmostra=recorte?alturaAmostra:0;
    situacao.jpegBytes=n;situacao.amostraValida=recorte;situacao.largura=w;situacao.altura=h;
    situacao.instante=time(nullptr);
    ++situacao.quadro;situacao.recebidoEm=millis();situacao.diferenteEm=diferenteEm;
    situacao.estado=estado;situacao.motivo=motivo;situacao.probOcupada=p;
    situacao.downloadMs=download;situacao.decodeMs=decode;situacao.inferenciaMs=tempo;
    uint32_t quadro=situacao.quadro;xSemaphoreGive(mutexDados);
    CONSOLE.printf("[DECISAO] quadro=%lu JPEG=%ux%u estado=%s p_ocupada=%.4f motivo=%s inferencia=%lums\n",
        (unsigned long)quadro,w,h,nomeEstado(estado),p,motivo,(unsigned long)tempo);
    falhaRecente=false;etapa="aguardando";
}
bool autorizar(bool escrita) {
    painelRotaAtual=servidor.uri();
    if(!servidor.authenticate("admin",PANEL_PASSWORD)){servidor.desafiarDigest();return false;}
    if(escrita && servidor.header("X-Vaga-Token")!=tokenPainel){servidor.send(403,"text/plain","Atualize a pagina.");return false;}
    return true;
}
void servirStatus() {
    if(!autorizar())return;
    Situacao s;xSemaphoreTake(mutexDados,portMAX_DELAY);s=situacao;xSemaphoreGive(mutexDados);
    if(WiFi.status()!=WL_CONNECTED || !s.quadro || millis()-s.recebidoEm>OBSOLETO_MS || millis()-s.diferenteEm>OBSOLETO_MS){s.estado=Estado::Inconclusiva;s.motivo="imagem_ausente_ou_antiga";}
    cJSON *j=cJSON_CreateObject();if(!j){servidor.send(503);return;}
    cJSON_AddStringToObject(j,"state",nomeEstado(s.estado));cJSON_AddStringToObject(j,"reason",s.motivo);
    cJSON_AddStringToObject(j,"stage",etapa.load());cJSON_AddStringToObject(j,"model",modelo::ID);
    cJSON_AddBoolToObject(j,"model_ready",modeloOK && LIBERAR_CLASSIFICACAO);
    cJSON_AddNumberToObject(j,"p_occupied",s.probOcupada);cJSON_AddNumberToObject(j,"frame",s.quadro);
    cJSON_AddNumberToObject(j,"limiar_livre",s.limiares.livre);
    cJSON_AddNumberToObject(j,"limiar_ocupada",s.limiares.ocupada);
    cJSON_AddNumberToObject(j,"width",s.largura);cJSON_AddNumberToObject(j,"height",s.altura);
    cJSON_AddNumberToObject(j,"sample_width",96);cJSON_AddNumberToObject(j,"sample_height",s.alturaAmostra);
    adicionarCorrenteJSON(j);
    statusHistorico(j);
    cJSON_AddStringToObject(j,"telegram_formato",telegramFormatoTeste?"teste":"padrao");
    cJSON_AddStringToObject(j,"telegram",tgEtapa.load());
    cJSON_AddNumberToObject(j,"telegram_ok",tgOk.load());
    cJSON_AddNumberToObject(j,"telegram_erros",tgErros.load());
    cJSON_AddBoolToObject(j,"telegram_pendente",tgPendentes.load()!=0);
    cJSON_AddNumberToObject(j,"telegram_fila",tgPendentes.load());
    cJSON_AddNumberToObject(j,"telegram_fila_max",TG_FILA_MAX);
    cJSON_AddNumberToObject(j,"telegram_recusas",tgRecusas.load());
    cJSON_AddNumberToObject(j,"telegram_incertos",tgIncertos.load());
    bool fotoManual=s.amostraValida && s.quadro && millis()-s.recebidoEm<=OBSOLETO_MS &&
        millis()-s.diferenteEm<=OBSOLETO_MS && WiFi.status()==WL_CONNECTED;
    const char *impedimentoManual=!tgPronto?"Servico Telegram indisponivel":tgBloqueado?"Telegram bloqueado por erro permanente":
        !fotoManual?"Falta uma foto valida e recente":!telegramFormatoTeste && s.estado==Estado::Inconclusiva?
        "Modo Padrao nao envia vaga inconclusiva":tgPendentes>=TG_FILA_MAX?"Fila de avisos cheia":"";
    cJSON_AddStringToObject(j,"telegram_manual_impedimento",impedimentoManual);
    cJSON_AddNumberToObject(j,"telegram_ultimo_resultado",tgUltimoResultado.load());
    cJSON_AddNumberToObject(j,"telegram_ultimo_evento_utc",tgUltimoEvento.load());
    cJSON_AddNumberToObject(j,"telegram_ultima_resposta_utc",tgUltimoResultadoUTC.load());
    int32_t esperaTelegram=int32_t(tgAguardarAte.load()-millis());
    cJSON_AddNumberToObject(j,"telegram_espera_ms",tgPendentes && esperaTelegram>0?esperaTelegram:0);
    cJSON *tg=cJSON_AddObjectToObject(j,"telegram_condicoes");
    if(tg){
        cJSON_AddBoolToObject(tg,"configurado",telegramConfigurado());
        cJSON_AddBoolToObject(tg,"servico",tgPronto && !tgBloqueado);
        cJSON_AddBoolToObject(tg,"modelo",modeloOK && LIBERAR_CLASSIFICACAO);
        cJSON_AddBoolToObject(tg,"wifi",WiFi.status()==WL_CONNECTED);
        cJSON_AddBoolToObject(tg,"horario",time(nullptr)>=1700000000);
        cJSON_AddBoolToObject(tg,"avaliado",tgDiagnostico.avaliado);
        cJSON_AddBoolToObject(tg,"permitido",tgDiagnostico.permitido);
        cJSON_AddBoolToObject(tg,"confirmado",tgDiagnostico.confirmado);
        cJSON_AddBoolToObject(tg,"novo",tgDiagnostico.novo);
        cJSON_AddBoolToObject(tg,"estavel",tgDiagnostico.estavel);
        cJSON_AddBoolToObject(tg,"liberado",tgDiagnostico.liberado);
        cJSON_AddNumberToObject(tg,"decorrido_ms",tgDiagnostico.decorrido);
        cJSON_AddNumberToObject(tg,"minimo_ms",tgDiagnostico.minimo);
        cJSON_AddStringToObject(tg,"preparo",tgDiagnostico.preparo);
        cJSON_AddNumberToObject(tg,"passo",tgDiagnostico.passo);
        cJSON_AddBoolToObject(tg,"novidade_avaliada",tgDiagnostico.novidadeAvaliada);
        cJSON_AddStringToObject(tg,"acao",tgDiagnostico.acao);
        cJSON_AddNumberToObject(tg,"reinicios",tgDiagnostico.reinicios);
        cJSON_AddStringToObject(tg,"ultimo_reinicio",tgDiagnostico.reinicio);
    }
    cJSON *rede=cJSON_AddObjectToObject(j,"telegram_rede");
    if(rede){
        uint32_t inicio=tgRedeInicio.load(),fim=tgRedeFim.load();
        cJSON_AddStringToObject(rede,"fase",tgRedeFase.load());
        cJSON_AddNumberToObject(rede,"duracao_ms",inicio?(fim?fim:millis())-inicio:0);
        cJSON_AddNumberToObject(rede,"tentativa",tgRedeTentativa.load());
        cJSON_AddNumberToObject(rede,"bytes_enviados",tgRedeBytes.load());
        cJSON_AddNumberToObject(rede,"bytes_total",tgRedeTotal.load());
        cJSON_AddStringToObject(rede,"ultimo_erro",tgRedeErro.load());
        cJSON_AddStringToObject(rede,"fase_ultimo_erro",tgRedeFalhaFase.load());
        cJSON_AddNumberToObject(rede,"ultimo_http",tgRedeHTTP.load());
        cJSON_AddNumberToObject(rede,"ultimo_codigo",tgRedeCodigo.load());
        cJSON_AddNumberToObject(rede,"ultimo_errno",tgRedeErrno.load());
    }
    cJSON_AddNumberToObject(j,"age_ms",millis()-s.recebidoEm);
    cJSON_AddNumberToObject(j,"download_ms",s.downloadMs);cJSON_AddNumberToObject(j,"decode_ms",s.decodeMs);
    cJSON_AddNumberToObject(j,"inference_ms",s.inferenciaMs);cJSON_AddNumberToObject(j,"free_psram",ESP.getFreePsram());
    cJSON *diag=cJSON_AddObjectToObject(j,"diagnostico");
    if(diag){
        cJSON_AddNumberToObject(diag,"capturas_iniciadas",capturasIniciadas.load());
        cJSON_AddNumberToObject(diag,"capturas_falhas",capturasFalhas.load());
        cJSON_AddBoolToObject(diag,"camera_ocupada",ocupado.load());
        cJSON_AddBoolToObject(diag,"autenticacao_bloqueada",autenticacaoBloqueada.load());
        cJSON_AddNumberToObject(diag,"loop_max_ms",loopMaiorIntervalo);
        cJSON_AddNumberToObject(diag,"painel_max_ms",painelMaiorAtendimento);
        cJSON_AddStringToObject(diag,"painel_rota_lenta",painelRotaLenta.c_str());
        cJSON_AddNumberToObject(diag,"painel_transferencias_interrompidas",painelTransferenciasInterrompidas);
        cJSON_AddNumberToObject(diag,"adc_max_us",sensorAdcMaxUs.load());
        cJSON_AddNumberToObject(diag,"cessoes_sensor",sensorCessoes.load());
        cJSON_AddNumberToObject(diag,"rssi_dbm",WiFi.RSSI());
    }
    cJSON *r=cJSON_AddObjectToObject(j,"roi");cJSON_AddNumberToObject(r,"x",s.roi.x);cJSON_AddNumberToObject(r,"y",s.roi.y);cJSON_AddNumberToObject(r,"w",s.roi.w);cJSON_AddNumberToObject(r,"h",s.roi.h);
    cJSON *b=cJSON_AddObjectToObject(j,"regioes");
    if(b){
        cJSON_AddBoolToObject(b,"salvo",bancoRegioesPersistido);
        cJSON_AddNumberToObject(b,"ativa",bancoRegioes.ativa);cJSON_AddNumberToObject(b,"revisao",bancoRegioes.revisao);
        cJSON *lista=cJSON_AddArrayToObject(b,"itens");
        if(lista)for(unsigned i=0;i<bancoRegioes.quantidade;++i){
            const auto &v=bancoRegioes.regioes[i];cJSON *item=cJSON_CreateObject();if(!item)break;
            cJSON_AddNumberToObject(item,"id",i);cJSON_AddStringToObject(item,"nome",v.nome);
            cJSON_AddNumberToObject(item,"utc",v.utc);cJSON_AddNumberToObject(item,"largura",v.largura);cJSON_AddNumberToObject(item,"altura",v.altura);
            cJSON_AddNumberToObject(item,"x",v.roi.x);cJSON_AddNumberToObject(item,"y",v.roi.y);cJSON_AddNumberToObject(item,"w",v.roi.w);cJSON_AddNumberToObject(item,"h",v.roi.h);
            cJSON_AddItemToArray(lista,item);
        }
    }
    char *body=cJSON_PrintUnformatted(j);cJSON_Delete(j);if(!body){servidor.send(503);return;}
    servidor.sendHeader("Cache-Control","no-store");servidor.send(200,"application/json",body);free(body);
}
// PAINEL_BINARIO_BEGIN: prazo total do corpo, sem retries ilimitados por progresso.
void enviarBinarioPainel(const char *tipo,const uint8_t *dados,size_t tamanho){
    servidor.setContentLength(tamanho);servidor.send(200,tipo,"");
    auto cliente=servidor.client();uint32_t inicio=millis();size_t enviados=0;
    while(enviados<tamanho && millis()-inicio<5000){
        int n=::send(cliente.fd(),dados+enviados,std::min(size_t(2048),tamanho-enviados),MSG_DONTWAIT);
        if(n>0)enviados+=n;
        else if(n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR))break;
        vTaskDelay(1);
    }
    if(enviados!=tamanho){++painelTransferenciasInterrompidas;cliente.stop();}
}
// PAINEL_BINARIO_END
void servirImagem(bool recorte) {
    if(!autorizar())return;
    xSemaphoreTake(mutexDados,portMAX_DELAY);Situacao s=situacao;
    char header[64];snprintf(header,sizeof(header),"P5\n# vaga-proporcional-v2\n96 %u\n255\n",s.alturaAmostra);
    size_t prefix=recorte?strlen(header):0;
    bool ok=s.quadro && millis()-s.recebidoEm<=OBSOLETO_MS && millis()-s.diferenteEm<=OBSOLETO_MS && (!recorte || s.amostraValida);
    size_t n=recorte?ENTRADA*s.alturaAmostra:s.jpegBytes;
    uint8_t *copy=ok?(uint8_t *)heap_caps_malloc(n+prefix,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT):nullptr;
    if(copy){if(prefix)memcpy(copy,header,prefix);memcpy(copy+prefix,recorte?amostraPainel:fotoPainel,n);}
    xSemaphoreGive(mutexDados);
    if(!copy){servidor.send(ok?503:409,"text/plain",ok?"Sem memoria temporaria":"Aguarde imagem atual e ROI valida");return;}
    char roi[100];snprintf(roi,sizeof(roi),"%.7f,%.7f,%.7f,%.7f",s.roi.x,s.roi.y,s.roi.w,s.roi.h);
    servidor.sendHeader("X-ROI",roi);servidor.sendHeader("X-Frame-Id",String(s.quadro));
    servidor.sendHeader("X-Source-Size",String(s.largura)+"x"+s.altura);
    servidor.sendHeader("Cache-Control","no-store");
    if(recorte)servidor.sendHeader("Content-Disposition","attachment; filename=amostra.pgm");
    enviarBinarioPainel(recorte?"image/x-portable-graymap":"image/jpeg",copy,n+prefix);free(copy);
}
// ROI_BANCO_BEGIN
bool bancoRegioesValido(const BancoRegioes &b){
    if(b.versao!=1||!b.quantidade||b.quantidade>ROI_HIST_MAX+1||b.ativa>=b.quantidade)return false;
    const Roi &t=b.regioes[0].roi;
    if(t.x!=ROI_TREINO.x||t.y!=ROI_TREINO.y||t.w!=ROI_TREINO.w||t.h!=ROI_TREINO.h)return false;
    for(unsigned i=0;i<b.quantidade;++i)
        if(!roiValida(b.regioes[i].roi)||!memchr(b.regioes[i].nome,0,sizeof(b.regioes[i].nome)))return false;
    return true;
}
bool persistirRegioes(const BancoRegioes &b){
    return nvsOK && bancoRegioesValido(b) && preferencias.putBytes("roi_banco",&b,sizeof(b))==sizeof(b);
}
void adicionarRegiao(BancoRegioes &b,const RegiaoSalva &r){
    if(b.quantidade==ROI_HIST_MAX+1){
        for(unsigned i=1;i<ROI_HIST_MAX;++i)b.regioes[i]=b.regioes[i+1];
        --b.quantidade;
    }
    b.ativa=b.quantidade;b.regioes[b.quantidade++]=r;++b.revisao;
}
// ROI_BANCO_END
void aplicarRegiao(const BancoRegioes &b){
    bancoRegioes=b;bancoRegioesPersistido=true;
    xSemaphoreTake(mutexDados,portMAX_DELAY);situacao.roi=b.regioes[b.ativa].roi;
    situacao.roiConfirmada=true;++situacao.geracao;situacao.estado=Estado::Inconclusiva;
    situacao.motivo="ROI_alterada";situacao.amostraValida=false;xSemaphoreGive(mutexDados);
}
void restaurarRegiao(){
    if(!autorizar(true))return;
    if(servidor.arg("confirmacao")!="RESTAURAR"){servidor.send(400,"text/plain","Confirme a restauracao.");return;}
    String id=servidor.arg("id"),rev=servidor.arg("revisao");char *fim;
    unsigned long indice=strtoul(id.c_str(),&fim,10);
    if(id.isEmpty()||*fim||indice>=bancoRegioes.quantidade){servidor.send(400,"text/plain","Regiao invalida.");return;}
    unsigned long revisao=strtoul(rev.c_str(),&fim,10);
    if(rev.isEmpty()||*fim||revisao!=bancoRegioes.revisao){servidor.send(409,"text/plain","Historico mudou. Atualize a pagina.");return;}
    if(coletaAtiva){servidor.send(409,"text/plain","Desabilite a coleta antes de restaurar a regiao.");return;}
    const auto &r=bancoRegioes.regioes[indice];
    xSemaphoreTake(mutexDados,portMAX_DELAY);unsigned w=situacao.largura,h=situacao.altura;xSemaphoreGive(mutexDados);
    if(w&&h&&r.largura&&r.altura&&(w!=r.largura||h!=r.altura)){
        servidor.send(409,"text/plain","Resolucao atual difere da origem desta regiao. Confira a camera.");return;
    }
    BancoRegioes b=bancoRegioes;b.ativa=indice;++b.revisao;
    if(!persistirRegioes(b)){servidor.send(500,"text/plain","Falha ao salvar. Regiao ativa preservada.");return;}
    aplicarRegiao(b);servidor.send(200,"text/plain","Regiao restaurada e salva. Aguarde novas imagens.");
}
void salvarRoi() {
    if(!autorizar(true))return;
    if(servidor.arg("confirmacao")!="ALTERAR"){
        servidor.send(400,"text/plain","Desbloqueie a edicao e confirme a alteracao da regiao.");return;
    }
    Roi r;const char *keys[]={"x","y","w","h"};float *values[]={&r.x,&r.y,&r.w,&r.h};
    for(unsigned i=0;i<4;++i){if(!servidor.hasArg(keys[i])){servidor.send(400);return;}String text=servidor.arg(keys[i]);char *end;*values[i]=strtof(text.c_str(),&end);if(end==text.c_str()||*end){servidor.send(400);return;}}
    if(!roiValida(r)){servidor.send(400,"text/plain","ROI fora dos limites");return;}
    xSemaphoreTake(mutexDados,portMAX_DELAY);unsigned w=situacao.largura,h=situacao.altura;xSemaphoreGive(mutexDados);
    unsigned ah=0;
    if(!dimensoesRecorte(w,h,r,ah)){servidor.send(400,"text/plain","ROI exige largura original >=96 e altura proporcional entre 32 e 192 pixels. Ajuste a selecao.");return;}
    if(coletaAtiva){servidor.send(409,"text/plain","Desabilite a coleta antes de alterar a ROI.");return;}
    BancoRegioes b=bancoRegioes;RegiaoSalva nova;nova.roi=r;nova.largura=w;nova.altura=h;
    time_t utc=time(nullptr);nova.utc=utc>=1700000000?utc:0;
    String nome=servidor.arg("nome");nome.trim();if(nome.isEmpty())nome="Regiao manual";
    if(nome.length()>63){servidor.send(400,"text/plain","Nome deve ter ate 63 bytes.");return;}
    snprintf(nova.nome,sizeof(nova.nome),"%s",nome.c_str());adicionarRegiao(b,nova);
    if(!persistirRegioes(b)){servidor.send(500,"text/plain","Falha ao salvar. Regiao ativa preservada.");return;}
    aplicarRegiao(b);
    servidor.send(200,"text/plain","ROI salva. Aguarde a proxima captura; mudanca de enquadramento exige revalidar o modelo.");
}
void configurarPainel() {
    const char *headers[]={"X-Vaga-Token"};servidor.collectHeaders(headers,1);
    servidor.on("/",HTTP_GET,[]{if(autorizar()){String page=FPSTR(HTML);page.replace("%TOKEN_HTML%",tokenPainel);servidor.send(200,"text/html; charset=utf-8",page);}});
    servidor.on("/api/status",HTTP_GET,servirStatus);
    servidor.on("/api/telegram/enviar",HTTP_POST,[]{
        if(!autorizar(true))return;
        if(servidor.arg("confirmacao")!="ENVIAR"){servidor.send(400,"text/plain","Confirme o envio no painel.");return;}
        if(!tgPronto || tgBloqueado){servidor.send(503,"text/plain","Telegram indisponivel ou bloqueado. Confira o diagnostico.");return;}
        Situacao s;
        if(xSemaphoreTake(mutexDados,0)!=pdTRUE){servidor.send(503,"text/plain","Foto em uso. Tente novamente.");return;}
        s=situacao;xSemaphoreGive(mutexDados);uint32_t agora=millis();
        bool visual=s.amostraValida&&s.quadro&&agora-s.recebidoEm<=OBSOLETO_MS&&agora-s.diferenteEm<=OBSOLETO_MS&&WiFi.status()==WL_CONNECTED;
        if(!visual){servidor.send(409,"text/plain","Sem foto atual valida. Aguarde uma nova imagem.");return;}
        if(!telegramFormatoTeste && s.estado==Estado::Inconclusiva){servidor.send(409,"text/plain","O formato Padrao nao envia vaga inconclusiva. Aguarde ou selecione Teste.");return;}
        const char *erro=enfileirarTelegram(s,true,s.estado,atividadeCorrente,agora);
        servidor.send(erro?503:202,"text/plain",erro?erro:"Aviso manual aceito na fila. A entrega sera confirmada no diagnostico.");
    });
    servidor.on("/api/cnn/limiares",HTTP_POST,[]{
        if(!autorizar(true))return;
        LimiaresCNN l;const char *keys[]={"livre","ocupada"};float *valores[]={&l.livre,&l.ocupada};
        for(unsigned i=0;i<2;++i){
            String texto=servidor.arg(keys[i]);char *fim=nullptr;
            *valores[i]=strtof(texto.c_str(),&fim);
            if(texto.isEmpty()||fim==texto.c_str()||*fim){servidor.send(400,"text/plain","Informe dois percentuais validos.");return;}
            *valores[i]/=100.0f;
        }
        if(!limiaresValidos(l)){servidor.send(400,"text/plain","Use 0 <= livre <= ocupada <= 100. Iguais eliminam a faixa ambigua.");return;}
        xSemaphoreTake(mutexDados,portMAX_DELAY);
        bool igual=l.livre==situacao.limiares.livre && l.ocupada==situacao.limiares.ocupada;
        xSemaphoreGive(mutexDados);
        if(igual){servidor.send(200,"text/plain","Limiares ja em uso.");return;}
        if(!nvsOK||preferencias.putBytes("cnn_lim",&l,sizeof(l))!=sizeof(l)){
            servidor.send(500,"text/plain","Falha ao salvar. Limiares atuais preservados.");return;
        }
        xSemaphoreTake(mutexDados,portMAX_DELAY);
        situacao.limiares=l;++situacao.geracao;situacao.estado=Estado::Inconclusiva;
        situacao.amostraValida=false;situacao.motivo="limiares_alterados";
        xSemaphoreGive(mutexDados);++tgRevisao;
        servidor.send(200,"text/plain","Limiares salvos. Aguarde novas imagens para confirmar o estado.");
    });
    servidor.on("/api/corrente/status",HTTP_GET,servirCorrente);
    servidor.on("/api/historico/exportar",HTTP_POST,iniciarExportacaoHistorico);
    servidor.on("/api/historico/pagina",HTTP_GET,paginaExportacaoHistorico);
    servidor.on("/api/historico/encerrar",HTTP_POST,[]{
        if(!autorizar(true))return;
        if(servidor.arg("sessao")==histExport.token){
            free(histExport.arquivos);histExport=ExportacaoHistorico{};
        }
        servidor.send(200,"text/plain","OK");
    });
    servidor.on("/api/telegram/formato",HTTP_POST,[]{
        if(!autorizar(true))return;
        String formato=servidor.arg("formato");
        if(formato!="teste"&&formato!="padrao"){servidor.send(400,"text/plain","Formato invalido");return;}
        if(!nvsOK||!preferencias.putBool("tg_teste",formato=="teste")){
            servidor.send(500,"text/plain","Falha ao salvar formato");return;
        }
        if(telegramFormatoTeste!=(formato=="teste"))++tgRevisao;
        telegramFormatoTeste=formato=="teste";
        servidor.send(200,"text/plain","Formato salvo para os proximos avisos.");
    });
    servidor.on("/api/corrente/config",HTTP_POST,configurarCorrente);
    servidor.on("/api/corrente/calibrar",HTTP_POST,[]{
        if(!autorizar(true))return;
        if(!sensorTarefaOk){servidor.send(503,"text/plain","Sensor indisponivel");return;}
        solicitarCalibracaoCorrente();
        servidor.send(200,"text/plain","Mantenha corrente ZERO por pelo menos 5 segundos.");
    });
    servidor.on("/frame.jpg",HTTP_GET,[]{servirImagem(false);});
    servidor.on("/sample.pgm",HTTP_GET,[]{servirImagem(true);});
    servidor.on("/api/roi",HTTP_POST,salvarRoi);
    servidor.on("/api/roi/restaurar",HTTP_POST,restaurarRegiao);
    servidor.on("/api/coleta",HTTP_POST,controlarColeta);
    servidor.on("/api/coleta",HTTP_GET,consultarColeta);
    servidor.on("/api/coleta/par",HTTP_GET,servirParColeta);
    servidor.on("/api/coleta/retorno",HTTP_POST,[]{
        if(!autorizar(true))return;
        coletorUltimo=millis();coletorVisto=true;
        coletorResultado=servidor.arg("resultado").substring(0,180);
        servidor.send(200,"text/plain","OK");
    });
    servidor.onNotFound([]{servidor.send(404);});servidor.begin();
}
const char HTML[] PROGMEM=R"HTML(<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Fluxo · Vaga e consumo</title><style>
:root{color-scheme:dark;--bg:#0b121b;--panel:#14202d;--muted:#9eafc2;--green:#5be6b0;--line:#2a3a4d}*{box-sizing:border-box}
body{margin:0;background:radial-gradient(ellipse at 85% 0%,#18342f 0%,transparent 45%),var(--bg);color:#eef4fc;font:15px system-ui,Segoe UI,sans-serif}
main{max-width:1160px;margin:auto;padding:32px 24px}header{display:flex;justify-content:space-between;align-items:center;gap:20px;margin-bottom:24px}
h1{font-size:30px;letter-spacing:-1px;margin:6px 0}h2{font-size:18px;margin:0 0 16px}.eyebrow{color:var(--green);font-size:12px;letter-spacing:2px;text-transform:uppercase}
p{line-height:1.55}.muted,small{color:var(--muted)}button{padding:12px 17px;border-radius:10px;border:1px solid var(--line);background:#23354a;color:#eef4fc;font:600 14px system-ui;cursor:pointer}
button.primary{background:var(--green);color:#09251b;border:0}button:disabled{opacity:.4;cursor:default}.actions{display:flex;flex-wrap:wrap;gap:8px}.card{background:var(--panel);border:1px solid var(--line);border-radius:18px;padding:24px}
.layout{display:grid;grid-template-columns:1.45fr 1fr;gap:20px}.badge{display:inline-flex;align-items:center;gap:8px;border:1px solid var(--line);padding:7px 12px;border-radius:30px;font-size:12px}.dot{height:7px;width:7px;background:#90a3b7;border-radius:50%}
#hero.active .dot{background:var(--green);box-shadow:0 0 12px var(--green)}#state{font-size:24px;font-weight:650;margin:20px 0 4px}.station{width:100%;height:205px;margin:16px 0}
.flow{stroke:#5be6b0;stroke-dasharray:10 12;opacity:0}#hero.active .flow{opacity:1;animation:flow 1s linear infinite}@keyframes flow{to{stroke-dashoffset:-44}}
.bulb{fill:#455c71}#hero.active .bulb{fill:var(--green)}.reading{display:flex;align-items:baseline;gap:10px}.reading strong{font-size:64px;letter-spacing:-3px}.reading span{font-size:24px;color:var(--muted)}
.track{background:#26374a;height:9px;border-radius:9px;margin:18px 0 8px;overflow:hidden}.track div{height:100%;width:0;background:var(--green);transition:width .5s}
.mini{display:grid;grid-template-columns:repeat(3,1fr);gap:12px;margin:20px 0}.mini .card{padding:16px}.mini strong{display:block;font-size:24px;margin:8px 0}.chart{margin-top:20px}canvas{width:100%;height:210px;display:block}
label{display:block;color:var(--muted);font-size:13px;margin:17px 0 7px}select,input{width:100%;padding:11px;border:1px solid #3d5269;border-radius:8px;background:#0d1723;color:#eef4fc;font:inherit}.two{display:grid;grid-template-columns:1fr 1fr;gap:14px}
.notice{border-left:3px solid #d9ad65;padding:8px 13px;color:#dec79f;font-size:13px;margin-top:20px}.statusline{margin:14px 0;min-height:40px;color:var(--muted)}#demoBadge{background:#4a3519;border-color:#9b7534;color:#ffd68b}dl{display:grid;grid-template-columns:1fr auto;gap:10px;font-size:13px;color:var(--muted)}dd{margin:0;color:#eef4fc}footer{margin-top:22px;color:var(--muted);font-size:12px;line-height:1.7}
[hidden]{display:none!important}@media(max-width:850px){.layout{grid-template-columns:1fr}header{align-items:flex-start;flex-direction:column}}@media(max-width:480px){main{padding:20px 12px}.card{padding:18px}.mini{grid-template-columns:1fr}.two{grid-template-columns:1fr}.reading strong{font-size:52px}}
@media(prefers-reduced-motion:reduce){.flow{animation:none!important}.track div{transition:none}}

a{color:var(--green);text-decoration:none}a:hover{text-decoration:underline}
button:hover{filter:brightness(1.12)}button:focus-visible,a:focus-visible,summary:focus-visible{outline:2px solid var(--green);outline-offset:4px}
.layout>*{min-width:0}.summary{display:grid;grid-template-columns:repeat(3,1fr);gap:14px;margin:20px 0}
.summary .card{padding:20px}.summary strong{display:block;font-size:23px;margin:10px 0}
.summary small{line-height:1.5}.section{margin-top:24px}.section-head{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
.section-head h2{margin:0}.camera-layout{display:grid;grid-template-columns:minmax(0,1.5fr) minmax(230px,1fr);gap:24px;margin-top:20px}
#view{width:100%;height:auto;display:block;background:#0b121b;border:1px solid var(--line);border-radius:10px;touch-action:none}
.helper{font-size:13px;color:var(--muted);line-height:1.6}.data{font-size:13px;overflow-wrap:anywhere}
pre{white-space:pre-wrap;overflow-wrap:anywhere;font-size:12px;line-height:1.5;max-height:480px;overflow:auto}
summary{cursor:pointer;font-weight:600}.statusline{overflow-wrap:anywhere}
.two label:first-child{margin-top:0}.col-actions{margin-top:15px}
@media(max-width:850px){.camera-layout{grid-template-columns:1fr}.summary{grid-template-columns:1fr}.summary strong{font-size:22px}}
</style></head><body><main>
<header><div><span class="eyebrow">Fluxo · Monitoramento local</span><h1>Vaga e consumo elétrico</h1><small>Câmera, sensor de corrente e notificações em uma ESP32.</small></div>
<nav class="actions" aria-label="Seções"><a href="#cameraSection">Câmera</a><a href="#medicao">Medição</a><a href="#coletaSection">Coleta</a></nav></header>
<p id="connection" class="statusline" role="status">Conectando ao painel da ESP32…</p>
<p id="wifiRssi" class="statusline">RSSI ESP ↔ roteador: — dBm</p>
<section class="summary" aria-label="Resumo do sistema">
<div class="card"><small>VAGA</small><strong id="vagaEstado">Aguardando</strong><small id="vagaDetalhe">Aguardando análise da câmera.</small></div>
<div class="card"><small>CIRCUITO DO CARREGADOR</small><strong id="consumoEstado">Aguardando</strong><small id="consumoDetalhe">Aguardando uma leitura válida.</small></div>
<div class="card"><small>TELEGRAM</small><strong id="telegramEstado">Aguardando</strong><small id="telegramDetalhe">O envio continua com o painel fechado.</small></div>
</section>
<div class="layout" id="medicao"><section class="card" id="hero">
<span class="badge"><span class="dot"></span><span id="badgeText">SEM DADOS</span></span>
<div id="state">Aguardando conexão</div><p id="stateDetail" class="muted">A atividade depende da medição confirmada pela ESP32.</p>
<svg class="station" viewBox="0 0 560 220" role="img" aria-label="Ilustração de um carregador conectado a um carro">
<path d="M25 199H535" stroke="#33495e" stroke-width="2"/><rect x="43" y="26" width="88" height="170" rx="12" fill="#23394c" stroke="#638198" stroke-width="2"/>
<rect x="57" y="42" width="60" height="64" rx="7" fill="#0c1825"/><path d="M89 50L72 77H86L80 96L102 67H89Z" class="bulb"/>
<circle cx="88" cy="128" r="6" class="bulb"/><path d="M130 80H151V160Q151 181 177 181H207V130H252" fill="none" stroke="#466074" stroke-width="8" stroke-linejoin="round"/>
<path d="M130 80H151V160Q151 181 177 181H207V130H252" fill="none" stroke-width="4" class="flow"/>
<path d="M246 157V128Q246 111 267 107L306 68Q314 61 331 61H407Q424 61 438 78L462 107L498 115Q514 120 514 137V163H246Z" fill="#2c465a" stroke="#7b9bb1" stroke-width="2"/>
<path d="M285 104L318 75H346V104ZM357 75H406Q417 75 426 87L440 104H357Z" fill="#112331" stroke="#506b81"/>
<path d="M355 112V151M389 116H405" stroke="#7b9bb1" stroke-width="2"/><rect x="252" y="121" width="12" height="9" rx="3" class="bulb"/>
<circle cx="301" cy="165" r="29" fill="#0b121b" stroke="#71889d" stroke-width="3"/><circle cx="301" cy="165" r="14" fill="#30465a"/>
<circle cx="459" cy="165" r="29" fill="#0b121b" stroke="#71889d" stroke-width="3"/><circle cx="459" cy="165" r="14" fill="#30465a"/>
</svg>
<small id="readingLabel">CORRENTE AC EFICAZ</small><div class="reading"><strong id="current">—</strong><span>A</span></div>
<div class="track"><div id="bar"></div></div><small id="scaleText">Escala visual de 0 a 32 A — não representa carga da bateria.</small>
</section>
<aside class="card"><h2>Controle da medição</h2>
<label for="correnteModo">Tipo de corrente</label><select id="correnteModo"><option value="ac">AC · entrada do carregador</option><option value="dc">DC · teste de bancada</option></select>
<div class="two"><div><label for="correnteLimiar">Limiar de atividade (A)</label><input id="correnteLimiar" type="number" min="0.1" max="200" step="0.1" value="1"></div>
<div><label for="scale">Escala visual (A)</label><input id="scale" type="number" min="1" max="240" step="1" value="32"></div></div>
<p id="correnteResumo" class="helper">Aguardando configuração da ESP32.</p>
<div class="actions"><button id="correnteAplicar" class="primary">Aplicar medição</button><button id="correnteCalibrar" disabled>Calibrar SEM corrente</button></div>
<p class="helper">A última calibração válida é restaurada ao ligar. Recalibre SEM corrente quando necessário. Modo e limiar também são salvos.</p>
<p id="correnteQualidade" class="helper">Aguardando diagnóstico da aquisição.</p>
<dl><dt>Tensão no GPIO16</dt><dd id="mv">—</dd><dt>Zero calibrado</dt><dd id="zero">—</dd><dt>Residual sem carga</dt><dd id="noise">—</dd><dt>Taxa de amostragem</dt><dd id="hz">—</dd></dl>
<p id="correnteMensagem" class="statusline" role="status"></p>
<div class="notice">Consumo elétrico não confirma a carga da bateria nem informa seu percentual.</div></aside></div>
<section class="mini"><div class="card"><small>MÉDIA / DC</small><strong id="dc">—</strong></div><div class="card"><small>AC RMS</small><strong id="ac">—</strong></div><div class="card"><small>RMS TOTAL</small><strong id="total">—</strong></div></section>
<section class="card chart"><h2>Corrente ao longo do tempo</h2><canvas id="chart" role="img" aria-label="Gráfico das últimas 120 leituras recebidas"></canvas><small>Até 120 janelas distintas recebidas por este navegador. Não é a forma de onda instantânea.</small></section>
<section class="card section" id="cameraSection"><div class="section-head"><h2>Câmera e região da vaga</h2><span class="badge" id="cameraBadge">Aguardando imagem</span></div>
<div class="camera-layout"><div><canvas id="view" width="640" height="480" aria-label="Imagem da câmera; arraste para selecionar a vaga"></canvas><p id="msg" class="statusline" role="status"></p></div>
<aside><p>A região fica bloqueada para preservar o enquadramento do treinamento.</p>
<div class="actions"><button id="refresh">Atualizar foto</button><button id="manual" class="primary" disabled>Coleta manual · baixar JPEG</button></div>
<p class="helper">Baixa o último quadro exibido para este computador ou celular. Não solicita outra foto nem depende do coletor.</p>
<details id="roiAvancada"><summary>Configurações avançadas da região</summary>
<div class="notice">Alterar a região compromete a validade do treinamento atual. Será necessário revalidar o modelo e, se preciso, treinar novamente.</div>
<p id="roiBloqueio">Edição bloqueada.</p>
<button id="roiDesbloquear">Desbloquear edição</button>
<label for="roiNome">Nome da nova região no histórico</label><input id="roiNome" maxlength="63" placeholder="Ex.: enquadramento de novembro">
<button id="save" disabled>Salvar nova região</button><button id="roiCancelar" disabled>Cancelar / bloquear</button>
</details>
<h3>Região do treinamento e histórico</h3>
<p>Treinamento: 640 × 480 → 96 × 183. Restaurar coordenadas exige que a câmera mantenha a posição e o enquadramento usados na coleta.</p>
<button id="roiTreino">Restaurar região do treinamento</button>
<label for="roiHistorico">Regiões salvas</label><select id="roiHistorico"></select>
<button id="roiRestaurar">Restaurar selecionada</button>
<p id="roiHistoricoInfo" role="status">Aguardando histórico.</p>
<small>Treinamento preservado permanentemente e até 8 regiões anteriores. Ao salvar a nona região manual, a mais antiga sai do histórico.</small>
<p><a href="/sample.pgm">Baixar entrada da CNN (PGM)</a></p>
<p class="helper">Mantenha o enquadramento e a região usados no treinamento. Não altere a seleção durante uma sessão de coleta.</p>
<details><summary>Detalhes da região</summary><p id="roi" class="data"></p><p class="helper">Largura original mínima: 96 pixels. Saída com largura 96 e altura proporcional de 32 a 192, sem deformação.</p></details>
<div class="notice">A pontuação da rede não é garantia de acerto. Sem modelo habilitado, a resposta permanece inconclusiva.</div></aside></div></section>
<section class="card section" id="coletaSection"><h2>Coleta automática</h2>
<p class="muted">O coletor no computador salva as imagens. Mantenha-o ligado, sem suspensão e na mesma rede. Fechar este painel não interrompe a coleta.</p>
<div class="two"><div><label for="intervalo">Intervalo entre coletas (segundos)</label><input id="intervalo" type="number" min="30" max="86400" value="240"></div>
<div class="actions col-actions"><button id="coletaOn" class="primary">Habilitar / aplicar</button><button id="coletaOff">Desabilitar coleta</button></div></div>
<p id="coletaInfo" class="statusline" role="status">Consultando coletor…</p></section>
<section class="card section"><h2>Limiares da classificação da vaga</h2>
<p>Valores sobre a pontuação de ocupação da CNN. Livre: abaixo do primeiro limite. Ocupada: igual ou acima do segundo. Entre eles: inconclusiva.</p>
<div class="two"><div><label for="cnnLivre">Livre abaixo de (%)</label><input id="cnnLivre" type="number" min="0" max="100" step="0.1"></div><div><label for="cnnOcupada">Ocupada a partir de (%)</label><input id="cnnOcupada" type="number" min="0" max="100" step="0.1"></div></div>
<p>Use limites iguais para eliminar a faixa inconclusiva por pontuação. No valor exato, o resultado será ocupada. Falhas e confirmação de novas imagens ainda podem produzir inconclusiva.</p>
<button id="cnnSalvar">Salvar limiares</button><p id="cnnMensagem" role="status"></p><p id="cnnEmUso"></p>
<small>Salvos após desligamento. Alterar limites não retreina o modelo; verifique o resultado com exemplos reais de vagas livres e ocupadas.</small></section>
<section class="card section"><h2>Mensagens do Telegram</h2>
<label for="telegramFormato">Formato dos próximos avisos</label>
<select id="telegramFormato"><option value="padrao">Padrão · foto, estado, horário e consumo</option><option value="teste">Teste · diagnóstico completo</option></select>
<p class="helper">Padrão não envia vagas inconclusivas. Teste inclui motivo, quadro, pontuação, modelo e região. A escolha fica salva após reiniciar.</p>
<button id="telegramAplicar">Salvar formato</button><p id="telegramMensagem" role="status"></p>
<button id="telegramEnviar">Enviar agora</button><p id="telegramEnvioManual" role="status"></p>
<p id="telegramManualMotivo"></p>
<small>Usa a última foto válida, sem solicitar uma nova captura. Requer confirmação. Não aguarda o temporizador de envio automático.</small>
<h3 id="telegramResultado">Aguardando diagnóstico</h3>
<p id="telegramPreparo" role="status"></p>
<p id="telegramConexao">Navegador ↔ ESP: aguardando resposta.</p>
<p id="telegramConfirmacao"></p>
<p id="telegramRede"></p>
<p id="painelRede"></p>
<ol id="telegramCondicoes" style="list-style:none;padding:0"></ol>
<p><strong>O que fazer:</strong> <span id="telegramAcao">Aguarde dados da ESP.</span></p>
<hr><p id="telegramTransporte"></p><p id="telegramUltimo"></p>
<small>Preparação e entrega são independentes. Avisos aceitos na fila não são cancelados por mudanças posteriores.</small></section>
<section class="card section" id="historicoSection"><h2>Histórico · últimos 90 dias</h2>
<p class="muted">Mudanças conclusivas de ocupação e consumo, continuidade e interrupções. Sem fotografias. Datas no fuso UTC−3.</p>
<p id="historicoInfo" role="status">Aguardando armazenamento.</p>
<div class="two"><div><label for="historicoInicio">Data inicial</label><input id="historicoInicio" type="date"></div>
<div><label for="historicoFim">Data final (incluída)</label><input id="historicoFim" type="date"></div></div>
<div class="actions col-actions"><button id="historicoExportar" disabled>Exportar CSV</button><button id="historicoCancelar" disabled>Cancelar exportação</button></div>
<p id="historicoMensagem" role="status"></p>
<p class="helper">Hoje e os 89 dias anteriores. Dias expirados são apagados automaticamente. Se faltar espaço antes disso, o sistema sinaliza a perda de registros sem apagar dias ainda válidos. Exportar não apaga o histórico.</p>
</section>
<details class="card section"><summary>Diagnóstico do sistema</summary><pre id="status">Aguardando dados.</pre></details>
<footer>Painel hospedado na ESP32 · Os avisos e fotos são enviados ao Telegram quando configurado.<br>A animação representa consumo confirmado no circuito, não o estado da bateria.</footer>
</main><script>

const token='%TOKEN_HTML%',c=document.getElementById('view'),ctx=c.getContext('2d');let image=null,start=null,roi={x:0,y:0,w:1,h:1},editando=false;
let roiDesbloqueada=false,roiSalva={...roi},fotoExibida=null,nomeFoto='',formatoInicializado=false;
function desenhar(){if(!image)return;ctx.drawImage(image,0,0);ctx.strokeStyle='#00e5ff';ctx.lineWidth=3;ctx.strokeRect(roi.x*c.width,roi.y*c.height,roi.w*c.width,roi.h*c.height);const rw=Math.min(c.width,Math.floor((roi.x+roi.w)*c.width))-Math.floor(roi.x*c.width),rh=Math.min(c.height,Math.floor((roi.y+roi.h)*c.height))-Math.floor(roi.y*c.height),ah=rw?Math.floor((rh*96+Math.floor(rw/2))/rw):0;document.getElementById('roi').textContent=JSON.stringify(roi)+' | Recorte aproximado: '+rw+' × '+rh+' → 96 × '+ah+((rw<96||ah<32||ah>192)?' — fora dos limites':' — proporcional (dimensões finais confirmadas após salvar/capturar)')}
function ponto(e){const b=c.getBoundingClientRect();return{x:Math.min(1,Math.max(0,(e.clientX-b.left)/b.width)),y:Math.min(1,Math.max(0,(e.clientY-b.top)/b.height))}}
c.onpointerdown=e=>{if(!roiDesbloqueada)return;start=ponto(e);editando=true;c.setPointerCapture(e.pointerId)};
c.onpointermove=e=>{if(!start)return;let p=ponto(e);roi={x:Math.min(p.x,start.x),y:Math.min(p.y,start.y),w:Math.abs(p.x-start.x),h:Math.abs(p.y-start.y)};desenhar()};c.onpointerup=()=>{start=null};c.onpointercancel=()=>{start=null};
let carregandoFoto=false;
async function foto(){if(carregandoFoto)return;carregandoFoto=true;const botao=document.getElementById('refresh'),msg=document.getElementById('msg'),controle=new AbortController();botao.disabled=true;msg.textContent='Carregando foto...';let url=null;const prazo=setTimeout(()=>controle.abort(),15000);try{const r=await fetch('/frame.jpg',{cache:'no-store',signal:controle.signal});if(!r.ok)throw Error(await r.text());if(!(r.headers.get('Content-Type')||'').includes('image/jpeg'))throw Error('Resposta não é JPEG');const blob=await r.blob();url=URL.createObjectURL(blob);const im=new Image();im.src=url;await im.decode();image=im;fotoExibida=blob;nomeFoto='vaga_'+new Date().toISOString().replace(/[:.]/g,'-')+'.jpg';document.getElementById('manual').disabled=false;c.width=im.naturalWidth;c.height=im.naturalHeight;desenhar();msg.textContent='Foto atualizada.'}catch(e){msg.textContent='Foto não atualizada: '+(e.name==='AbortError'?'tempo de espera excedido':e.message)+(image?' — mantendo a foto anterior.':'')}finally{clearTimeout(prazo);if(url)URL.revokeObjectURL(url);carregandoFoto=false;botao.disabled=false}}
function bloquearRoi(){roiDesbloqueada=false;editando=false;start=null;c.style.touchAction='auto';document.getElementById('save').disabled=true;document.getElementById('roiCancelar').disabled=true;document.getElementById('roiBloqueio').textContent='Edição bloqueada.'}
document.getElementById('roiDesbloquear').onclick=()=>{
 if(!image){document.getElementById('msg').textContent='Atualize a foto antes de editar.';return}
 if(prompt('Alterar a região exige revalidar o modelo. Digite ALTERAR para liberar a seleção:')!=='ALTERAR')return;
 roiDesbloqueada=true;editando=true;c.style.touchAction='none';
 document.getElementById('save').disabled=false;document.getElementById('roiCancelar').disabled=false;
 document.getElementById('roiBloqueio').textContent='Edição liberada. Arraste na foto e confirme ao salvar.';
};
document.getElementById('roiCancelar').onclick=()=>{roi={...roiSalva};bloquearRoi();desenhar()};
document.getElementById('roiAvancada').addEventListener('toggle',()=>{if(!document.getElementById('roiAvancada').open){roi={...roiSalva};bloquearRoi();desenhar()}});
document.getElementById('save').onclick=async()=>{
 if(!roiDesbloqueada||!confirm('Salvar esta nova região? O modelo precisará ser revalidado para este recorte.'))return;
 const b=document.getElementById('save');b.disabled=true;
 try{const r=await fetch('/api/roi',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({...roi,nome:document.getElementById('roiNome').value,confirmacao:'ALTERAR'})});
 document.getElementById('msg').textContent=await r.text();
 if(r.ok){roiSalva={...roi};bloquearRoi();document.getElementById('roiAvancada').open=false}
 }catch(e){document.getElementById('msg').textContent=e.message}finally{b.disabled=!roiDesbloqueada}
};
document.getElementById('manual').onclick=()=>{
 if(!fotoExibida)return;
 const url=URL.createObjectURL(fotoExibida),a=document.createElement('a');
 a.href=url;a.download=nomeFoto;document.body.appendChild(a);a.click();a.remove();
 setTimeout(()=>URL.revokeObjectURL(url),60000);
 document.getElementById('msg').textContent='Download do JPEG exibido solicitado. Confira os downloads do navegador.';
};
// ROI_HISTORICO_UI_BEGIN
let regioesConhecidas=null,regioesRevisao=null,restaurandoRegiao=false;
function mostrarRegioes(b){
 if(!b)return;regioesConhecidas=b;
 const lista=document.getElementById('roiHistorico');
 if(regioesRevisao!==b.revisao){
   const anterior=lista.value;lista.replaceChildren();
   for(const r of b.itens){const o=document.createElement('option');o.value=String(r.id);
     const data=r.utc?' · '+new Date(r.utc*1000).toLocaleString('pt-BR',{timeZone:'America/Sao_Paulo'}):'';
     o.textContent=r.nome+data+(r.id===b.ativa?' · EM USO':'');lista.appendChild(o)}
   lista.value=b.itens.some(r=>String(r.id)===anterior)?anterior:String(b.ativa);regioesRevisao=b.revisao;
 }
 const ativa=b.itens.find(r=>r.id===b.ativa);
 document.getElementById('roiHistoricoInfo').textContent=(b.salvo?'Salvo na ESP. ':'ATENÇÃO: banco não persistido; confira a memória. ')+(ativa?'Em uso: '+ativa.nome:'');
}
async function restaurarRegiaoPainel(id){
 if(restaurandoRegiao||!regioesConhecidas)return;
 const r=regioesConhecidas.itens.find(v=>v.id===id);if(!r)return;
 if(!confirm('Restaurar "'+r.nome+'"? Confirme que a câmera mantém o enquadramento correspondente.'))return;
 restaurandoRegiao=true;const revisao=regioesConhecidas.revisao;
 try{const res=await fetch('/api/roi/restaurar',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({id,revisao,confirmacao:'RESTAURAR'})});
   document.getElementById('msg').textContent=await res.text();
   if(res.ok){roi={x:r.x,y:r.y,w:r.w,h:r.h};roiSalva={...roi};bloquearRoi();desenhar();regioesRevisao=null}
 }catch(e){document.getElementById('msg').textContent='Não foi possível confirmar a restauração: '+e.message}
 finally{restaurandoRegiao=false}
}
document.getElementById('roiTreino').onclick=()=>restaurarRegiaoPainel(0);
document.getElementById('roiRestaurar').onclick=()=>restaurarRegiaoPainel(Number(document.getElementById('roiHistorico').value));
// ROI_HISTORICO_UI_END
document.getElementById('telegramAplicar').onclick=async()=>{
 try{const r=await fetch('/api/telegram/formato',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({formato:document.getElementById('telegramFormato').value})});
 document.getElementById('telegramMensagem').textContent=await r.text();
 }catch(e){document.getElementById('telegramMensagem').textContent=e.message}
};
// TELEGRAM_MANUAL_BEGIN
let manualEmAndamento=false,manualPermitido=false;
document.getElementById('telegramEnviar').onclick=async()=>{
  if(manualEmAndamento||!manualPermitido)return;
  if(!confirm('Enviar agora ao grupo do Telegram a última foto válida e os dados mais recentes disponíveis?'))return;
  const botao=document.getElementById('telegramEnviar'),msg=document.getElementById('telegramEnvioManual');
  if(botao.disabled)return;
  manualEmAndamento=true;botao.disabled=true;msg.textContent='Solicitando envio...';
  try{const r=await fetch('/api/telegram/enviar',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({confirmacao:'ENVIAR'})});msg.textContent=await r.text()}
  catch(e){msg.textContent='Não foi possível confirmar a aceitação. Confira a fila/Telegram antes de repetir: '+e.message}
  finally{manualEmAndamento=false;botao.disabled=!manualPermitido}
};
// TELEGRAM_MANUAL_END
bloquearRoi();
document.getElementById('refresh').onclick=foto;
async function configurarColeta(ativa){try{const r=await fetch('/api/coleta',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({ativa:ativa?'1':'0',intervalo:document.getElementById('intervalo').value})});if(!r.ok)throw Error(await r.text());await lerColeta()}catch(e){document.getElementById('coletaInfo').textContent=e.message}}
document.getElementById('coletaOn').onclick=()=>configurarColeta(true);
document.getElementById('coletaOff').onclick=()=>configurarColeta(false);
async function lerColeta(){const r=await fetch('/api/coleta');if(!r.ok)throw Error('Falha ao consultar coleta');const s=await r.json();document.getElementById('coletaInfo').textContent=(s.enabled?'Habilitada':'Desabilitada')+' | intervalo '+s.interval_s+' s | coletor '+(s.collector_online?'conectado':'ausente: nenhum salvamento garantido')+' | '+s.result;}
async function atualizarColeta(){try{await lerColeta()}catch(e){document.getElementById('coletaInfo').textContent=e.message}finally{setTimeout(atualizarColeta,5000)}}atualizarColeta();
let correnteInicializada=false;
let limiaresInicializados=false;
document.getElementById('cnnSalvar').onclick=async()=>{
  const livre=document.getElementById('cnnLivre').value,ocupada=document.getElementById('cnnOcupada').value;
  const msg=document.getElementById('cnnMensagem');
  if(livre===''||ocupada===''||!Number.isFinite(+livre)||!Number.isFinite(+ocupada)||+livre<0||+ocupada>100||+livre>+ocupada){msg.textContent='Use 0 ≤ livre ≤ ocupada ≤ 100.';return}
  try{const r=await fetch('/api/cnn/limiares',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({livre,ocupada})});msg.textContent=await r.text();if(r.ok)limiaresInicializados=false}
  catch(e){msg.textContent='Não foi possível confirmar o salvamento: '+e.message}
};
async function comandoCorrente(caminho,body){try{const r=await fetch(caminho,{method:'POST',headers:{'X-Vaga-Token':token},body});document.getElementById('correnteMensagem').textContent=await r.text()}catch(e){document.getElementById('correnteMensagem').textContent=e.message}}
document.getElementById('correnteAplicar').onclick=()=>comandoCorrente('/api/corrente/config',new URLSearchParams({modo:document.getElementById('correnteModo').value,limiar:document.getElementById('correnteLimiar').value}));
document.getElementById('correnteCalibrar').onclick=()=>{if(confirm('Confirma que o circuito está SEM corrente?'))comandoCorrente('/api/corrente/calibrar',new URLSearchParams())};
const el=id=>document.getElementById(id);
let historicoCorrente=[],ultimaJanela=null,ultimoModo=null,ultimaResposta=0,ultimoSensor=null;
let recebidoCorrenteEm=0;
function desenharGrafico(){
  const canvas=el('chart'),d=window.devicePixelRatio||1,w=canvas.clientWidth,h=210;
  canvas.width=Math.max(1,w*d);canvas.height=h*d;const g=canvas.getContext('2d');
  g.scale(d,d);g.clearRect(0,0,w,h);
  const valores=historicoCorrente.map(p=>p.valor),lo=Math.min(0,...valores),hi=Math.max(1,...valores),span=hi-lo||1;
  const y=v=>h-28-(v-lo)/span*(h-52);g.font='12px system-ui';g.fillStyle='#9eafc2';
  g.fillText(hi.toFixed(2)+' A',4,14);g.fillText(lo.toFixed(2)+' A',4,h-4);
  g.strokeStyle='#30465a';g.beginPath();g.moveTo(0,y(0));g.lineTo(w,y(0));g.stroke();
  if(valores.length<2)return;
  g.strokeStyle='#5be6b0';g.lineWidth=2;g.beginPath();
  const inicio=historicoCorrente[0].tempo,intervalo=historicoCorrente.at(-1).tempo-inicio||1;
  historicoCorrente.forEach((p,i)=>{const x=8+(p.tempo-inicio)/intervalo*(w-16);i?g.lineTo(x,y(p.valor)):g.moveTo(x,y(p.valor))});g.stroke();
}
function limparCorrente(titulo,detalhe){
  const manter=ultimaJanela!==null && titulo!=='Calibrando';
  el('hero').classList.remove('active');el('badgeText').textContent=manter?'ÚLTIMA MEDIÇÃO VÁLIDA':'SEM LEITURA VÁLIDA';
  el('state').textContent=titulo;el('stateDetail').textContent=detalhe;
  if(manter)el('stateDetail').textContent=detalhe+' Valor mantido da última medição válida; não representa uma leitura atual.';
  else{
    el('current').textContent='—';el('bar').style.width='0%';
    for(const k of ['dc','ac','total'])el(k).textContent='—';
    historicoCorrente=[];ultimaJanela=null;desenharGrafico();
  }
  el('consumoEstado').textContent=titulo;el('consumoDetalhe').textContent=detalhe;
}
function motivoSensor(l){
  const motivos={calibre_sem_corrente:'Calibre sem corrente para iniciar.',calibrando_sem_corrente:'Mantenha corrente zero por pelo menos cinco segundos.',amostragem_irregular:'Amostragem irregular; consulte o diagnóstico.',sinal_fora_faixa:'Sinal fora da faixa de medição.',leitura_antiga:'Aguardando leitura recente.',falha_tarefa:'Aquisição indisponível.',calibracao_rejeitada_tensao_ou_amostragem:'Calibração rejeitada; confira tensão e amostragem.',confirmando_janelas:'Aguardando três janelas de confirmação.',medicao_disponivel:'Medição disponível.'};
  return motivos[l.motivo]||l.motivo||'Aguardando medição.';
}
function mostrarCorrente(l){
  if(!l){limparCorrente('Sem dados','Aguardando sensor.');return}
  ultimoSensor=l;
  if(!correnteInicializada){el('correnteModo').value=l.modo;el('correnteLimiar').value=l.limiar_a;correnteInicializada=true}
  el('correnteResumo').textContent='Em uso: '+(l.modo==='ac'?'AC RMS':'DC')+' · limiar efetivo '+l.limiar_efetivo_a.toFixed(2)+' A'+(l.modo==='ac'?' (considera o residual da calibração).':'.');
  el('correnteCalibrar').disabled=l.calibrando;
  el('correnteQualidade').textContent='Idade: '+(l.idade_ms/1000).toFixed(1)+' s · janelas descartadas: '+(l.janelas_descartadas||0)+' · '+(l.falha_salvar_calibracao?'Falha ao salvar calibração':l.calibracao_salva?'Calibração salva':'Calibração ainda não salva');
  el('mv').textContent=l.mv.toFixed(1)+' mV';el('zero').textContent=l.zero_mv.toFixed(1)+' mV';
  el('noise').textContent=l.ruido_a.toFixed(2)+' A RMS';el('hz').textContent=l.hz.toFixed(0)+' Hz';
  el('readingLabel').textContent=l.modo==='ac'?'CORRENTE AC EFICAZ':'CORRENTE MÉDIA / DC';
  if(!l.valida||l.idade_ms>=4000){limparCorrente(l.calibrando?'Calibrando':'Inconclusivo',motivoSensor(l));return}
  const ativo=l.estado==='consumo_detectado',valor=l.modo==='ac'?l.ac_a:l.dc_a;
  el('hero').classList.toggle('active',ativo);
  el('badgeText').textContent=ativo?'CONSUMO CONFIRMADO':'MONITORANDO';
  const titulo=ativo?'Consumo detectado':l.estado==='abaixo_do_limiar'?'Abaixo do limiar':'Confirmando leitura';
  el('state').textContent=titulo;el('consumoEstado').textContent=titulo;
  el('stateDetail').textContent=ativo?'Atividade confirmada pela ESP32 em três janelas de medição.':motivoSensor(l);
  el('consumoDetalhe').textContent=(l.modo==='ac'?'AC RMS: ':'DC: ')+valor.toFixed(2)+' A';
  el('current').textContent=valor.toFixed(2);
  const escala=Math.min(240,Math.max(1,Number(el('scale').value)||32));
  el('bar').style.width=Math.min(100,Math.abs(valor)/escala*100)+'%';
  el('scaleText').textContent='Escala visual de 0 a '+escala+' A — não representa carga da bateria.';
  for(const k of ['dc','ac','total'])el(k).textContent=l[k+'_a'].toFixed(2)+' A';
  if(ultimoModo!==l.modo){historicoCorrente=[];ultimaJanela=null;ultimoModo=l.modo}
  if(ultimaJanela!==l.sequencia){
    ultimaJanela=l.sequencia;historicoCorrente.push({valor,tempo:Date.now()});
    if(historicoCorrente.length>120)historicoCorrente.shift();desenharGrafico();
  }
}
// TELEGRAM_TABELA_BEGIN
function mostrarCondicoesTelegram(s){
  const c=s.telegram_condicoes,corpo=el('telegramCondicoes');corpo.replaceChildren();
  el('telegramConexao').textContent='✓ Navegador ↔ ESP: conectado · diagnóstico atualizado às '+new Date().toLocaleTimeString();
  el('telegramConexao').style.color='#5be6b0';
  if(!c){el('telegramResultado').textContent='SEM DIAGNÓSTICO';el('telegramPreparo').textContent='Aguardando resposta da ESP.';return}
  const rede=s.telegram_rede;
  if(rede)el('telegramRede').textContent='Tentativa '+rede.tentativa+' · '+rede.fase+' · '+(rede.duracao_ms/1000).toFixed(1)+' s · corpo enviado: '+rede.bytes_enviados+'/'+rede.bytes_total+' bytes. Última falha: '+rede.ultimo_erro+' em '+rede.fase_ultimo_erro+' · HTTP '+rede.ultimo_http+' · código '+rede.ultimo_codigo+' · errno '+rede.ultimo_errno+'.';
  if(s.diagnostico)el('painelRede').textContent='Maior atendimento do painel: '+s.diagnostico.painel_max_ms+' ms · rota '+s.diagnostico.painel_rota_lenta+' · transferências interrompidas: '+s.diagnostico.painel_transferencias_interrompidas+'.';
  const passo=c.passo||2,normal=c.novidade_avaliada&&!c.novo;
  const nomes=['Detectar mudança ou estado inicial','Verificar dados para envio','Confirmar a mudança','Preservar aviso na fila','Enviar e confirmar entrega'];
  const faltam=Math.max(0,Math.ceil((c.minimo_ms-c.decorrido_ms)/1000));
  let titulo=normal?'NÃO ENVIA · nenhuma mudança':passo===3?'AGUARDANDO CONFIRMAÇÃO':passo===4?'AGUARDANDO PREPARAÇÃO':passo===5?'AVISO ACEITO NA FILA':'NÃO ENVIA · verifique o motivo';
  el('telegramResultado').textContent=titulo;
  el('telegramResultado').style.color=normal?'#5be6b0':passo>=3?'#ffd68b':'#ffadb1';
  el('telegramPreparo').textContent=c.preparo+(passo===3&&c.minimo_ms?' · faltam '+faltam+' s':'');
  el('telegramAcao').textContent=c.acao;
  const progresso=c.minimo_ms?Math.min(Math.floor(c.decorrido_ms/1000),Math.ceil(c.minimo_ms/1000))+' de '+Math.ceil(c.minimo_ms/1000)+' s':'';
  el('telegramConfirmacao').textContent=(passo===3?'Confirmação: '+(progresso||c.preparo)+'. ':'')+'Reinícios da confirmação: '+(c.reinicios||0)+'. Último motivo: '+(c.ultimo_reinicio||'nenhum')+'.';
  for(let i=1;i<=5;i++){
    let marca='—',detalhe='Não avaliado';
    if(i===1){if(c.novidade_avaliada){marca=normal?'○':'✓';detalhe=normal?'Sem novidade; funcionamento normal':'Mudança ainda não aceita na fila'}}
    else if(!normal&&i<passo){marca='✓';detalhe='Concluído'}
    if(i===passo&&!normal){marca=passo===2?'✕':'◷';detalhe=i===5?'Acompanhe a entrega abaixo':c.preparo+(i===3&&progresso?' · '+progresso+' · faltam '+faltam+' s':'')}
    const li=document.createElement('li');li.style.padding='9px 0';
    li.textContent=marca+' '+i+'. '+nomes[i-1]+' — '+detalhe;
    li.style.color=marca==='✓'?'#5be6b0':marca==='✕'?'#ffadb1':marca==='◷'?'#ffd68b':'#adc1d7';corpo.appendChild(li);
  }
  let transporte='Nenhum aviso aguardando envio.';
  if(s.telegram_fila>0){
    if(!c.wifi)transporte='NÃO ENVIOU AINDA: sem Wi-Fi. Restabeleça a conexão; aviso preservado.';
    else if(!c.horario)transporte='NÃO ENVIOU AINDA: relógio sem sincronização. Confira acesso à internet/NTP.';
    else if(!c.servico)transporte='ENVIO BLOQUEADO: confira credenciais e permissão do bot. O firmware exige reinício após corrigir; a fila em RAM não sobrevive ao reset.';
    else if(s.telegram==='enviando')transporte='ENVIANDO: '+(rede?rede.fase:'operação de rede')+'.';
    else if(s.telegram==='aguardando_nova_tentativa')transporte='NÃO ENVIOU AINDA: nova tentativa em '+Math.ceil((s.telegram_espera_ms||0)/1000)+' s.';
    else transporte='Aviso aceito; aguardando transporte.';
    transporte+=' Avisos pendentes: '+s.telegram_fila+'.';
  }
  el('telegramTransporte').textContent='Entrega dos avisos aceitos: '+transporte;
  if(s.telegram_fila>0){
    el('telegramResultado').textContent=s.telegram==='enviando'?'ENVIANDO AO TELEGRAM':'AVISO NA FILA · aguardando envio';
    el('telegramPreparo').textContent=transporte;
    el('telegramAcao').textContent='O aviso aceito está preservado. As etapas acima descrevem a próxima mudança; não cancelam este envio.';
  }
  const hora=u=>u?new Date(u*1000).toLocaleString('pt-BR',{timeZone:'America/Sao_Paulo'}):'sem horário';
  el('telegramUltimo').textContent=s.telegram_ultimo_resultado===1?'Último aviso: ENVIADO E CONFIRMADO. Evento: '+hora(s.telegram_ultimo_evento_utc)+'.':
    s.telegram_ultimo_resultado===2?'Último aviso: ENTREGA NÃO CONFIRMADA. Confira o grupo antes de enviar manualmente.':'Último aviso: nenhuma entrega confirmada nesta sessão.';
}
// TELEGRAM_TABELA_END
function mostrarResumo(s){
  manualPermitido=s.telegram_manual_impedimento==='';
  el('telegramEnviar').disabled=manualEmAndamento||!manualPermitido;
  el('telegramManualMotivo').textContent=manualPermitido?'Disponivel; exige confirmacao. Pode repetir o estado atual.':
    'Indisponivel: '+(s.telegram_manual_impedimento||'aguardando diagnostico');
  mostrarRegioes(s.regioes);
  const rssi=s.diagnostico?.rssi_dbm;
  el('wifiRssi').textContent='RSSI ESP ↔ roteador: '+(Number.isFinite(rssi)&&rssi<0?rssi:'—')+' dBm';
  if(Number.isFinite(s.limiar_livre)&&Number.isFinite(s.limiar_ocupada)){
    const livre=(s.limiar_livre*100).toFixed(1),ocupada=(s.limiar_ocupada*100).toFixed(1);
    el('cnnEmUso').textContent='Em uso: livre < '+livre+'%; ocupada ≥ '+ocupada+'%. Faixa inconclusiva: '+((s.limiar_ocupada-s.limiar_livre)*100).toFixed(1)+' pontos percentuais.';
    if(!limiaresInicializados){el('cnnLivre').value=livre;el('cnnOcupada').value=ocupada;limiaresInicializados=true}
  }
  mostrarCondicoesTelegram(s);
  mostrarHistorico(s.historico);
  if(!formatoInicializado&&s.telegram_formato){el('telegramFormato').value=s.telegram_formato;formatoInicializado=true}
  el('vagaEstado').textContent=({livre:'Livre',ocupada:'Ocupada',inconclusiva:'Inconclusiva'})[s.state]||'Inconclusiva';
  el('vagaDetalhe').textContent=s.model_ready?'Pontuação de ocupação: '+(s.p_occupied*100).toFixed(1)+'% · quadro '+s.frame:'Modelo não habilitado.';
  el('cameraBadge').textContent=s.age_ms>30000?'Imagem antiga':'Quadro '+s.frame+' · '+s.width+' × '+s.height;
  el('telegramEstado').textContent=s.telegram_pendente?'Enviando / aguardando':s.telegram==='desabilitado'?'Desabilitado':s.telegram==='entrega_confirmada'?'Entrega confirmada':'Monitorando';
  el('telegramDetalhe').textContent=s.telegram_ok+' entregas · '+s.telegram_erros+' erros · '+s.telegram;
}
function semComunicacao(mensagem){
  manualPermitido=false;el('telegramEnviar').disabled=true;
  el('telegramManualMotivo').textContent='Aguardando comunicacao com a ESP.';
  el('wifiRssi').textContent='RSSI ESP ↔ roteador: — dBm';
  el('telegramConexao').textContent='✕ Navegador ↔ ESP: sem atualização · '+mensagem+' Os dados abaixo são da última resposta; não confirmam a situação atual. O envio pode continuar na ESP.';
  el('telegramConexao').style.color='#ffd68b';
  // Uma falha do status da camera nao invalida a rota independente do sensor.
  el('connection').textContent=mensagem;
  for(const k of ['vagaEstado','telegramEstado'])el(k).textContent='Sem atualização';
  el('vagaDetalhe').textContent='Aguardando comunicação com a ESP32.';
  el('telegramDetalhe').textContent='O painel não consegue confirmar o estado atual.';
  el('cameraBadge').textContent='Sem atualização · foto anterior';
}
async function status(){
  const controle=new AbortController(),prazo=setTimeout(()=>controle.abort(),5000);
  try{
    const r=await fetch('/api/status',{cache:'no-store',signal:controle.signal});
    if(!r.ok)throw Error('Painel indisponível (HTTP '+r.status+')');
    const s=await r.json();mostrarResumo(s);
    ultimaResposta=Date.now();el('connection').textContent='Conectado à ESP32 · '+location.host+' · atualizado às '+new Date().toLocaleTimeString();
    el('status').textContent=JSON.stringify(s,null,2);roiSalva={...s.roi};if(!editando){roi={...roiSalva};desenhar()}
  }catch(e){semComunicacao(e.name==='AbortError'?'Tempo de resposta excedido.':e.message);el('status').textContent=e.message}
  finally{clearTimeout(prazo);setTimeout(status,2000)}
}
setInterval(()=>{if(ultimaResposta&&Date.now()-ultimaResposta>6500)semComunicacao('Sem resposta recente da ESP32.')},1000);
// CORRENTE_POLL_BEGIN: idade real da amostra, mesmo com erro HTTP ou escala alterada.
function correnteRecente(){
  return ultimoSensor?.valida && ultimoSensor.idade_ms+Date.now()-recebidoCorrenteEm<4000;
}
function verificarIdadeCorrente(){
  if(ultimoSensor?.valida&&!correnteRecente()){
    limparCorrente('Sem leitura recente','Última amostra expirou; aguardando nova medição.');
    el('correnteQualidade').textContent='Amostra com mais de 4 s; não utilizada como corrente atual.';
  }
}
function falhaConsultaCorrente(mensagem){
  if(correnteRecente()){
    el('stateDetail').textContent='Aguardando atualização; exibindo a última amostra recente.';
    el('correnteQualidade').textContent=mensagem+' · idade '+((ultimoSensor.idade_ms+Date.now()-recebidoCorrenteEm)/1000).toFixed(1)+' s';
  }else{
    limparCorrente('Sem leitura recente',mensagem);
    el('correnteCalibrar').disabled=true;
  }
}
async function consultarCorrente(){
  const inicio=Date.now(),controle=new AbortController(),prazo=setTimeout(()=>controle.abort(),3000);
  try{
    const r=await fetch('/api/corrente/status',{cache:'no-store',signal:controle.signal});
    if(!r.ok)throw Error('Sensor: HTTP '+r.status);
    const s=await r.json(),l=s.corrente;
    if(!l||typeof l.valida!=='boolean'||!['idade_ms','ac_a','dc_a','total_a','sequencia','mv','zero_mv','ruido_a','hz','limiar_a','limiar_efetivo_a'].every(k=>Number.isFinite(l[k])))throw Error('Resposta inválida do sensor');
    // Inclui o tempo de transporte de forma conservadora.
    l.idade_ms+=Date.now()-inicio;recebidoCorrenteEm=Date.now();mostrarCorrente(l);
  }catch(e){falhaConsultaCorrente(e.name==='AbortError'?'Sensor: tempo de resposta excedido.':e.message)}
  finally{clearTimeout(prazo);setTimeout(consultarCorrente,Math.max(100,1000-(Date.now()-inicio)))}
}
function atualizarEscalaCorrente(){
  if(correnteRecente())mostrarCorrente({...ultimoSensor,idade_ms:ultimoSensor.idade_ms+Date.now()-recebidoCorrenteEm}),recebidoCorrenteEm=Date.now();
  else verificarIdadeCorrente();
}
// CORRENTE_POLL_END
setInterval(verificarIdadeCorrente,250);
el('scale').addEventListener('change',atualizarEscalaCorrente);
window.addEventListener('resize',desenharGrafico);desenharGrafico();
let historicoConfigurado=false,historicoExportando=false,historicoCancelar=false;
function mostrarHistorico(h){
  if(!h)return;
  const info=el('historicoInfo');
  const erroParticao=h.etapa==='particao_ausente'?'Histórico indisponível: selecione 8M with spiffs na Arduino IDE e regrave. ':h.etapa==='particao_existente_nao_montada'?'Partição contém dados incompatíveis; não foi apagada. Exporte os dados antes de qualquer formatação. ':'';
  info.textContent=erroParticao+h.etapa+' · '+h.registros+' registros · '+(h.bytes/1024).toFixed(0)+' / '+(h.limite_bytes/1024).toFixed(0)+' KiB · perdas neste boot: '+h.perdidos_boot+' · registros corrompidos: '+h.corrompidos;
  info.style.color=(h.perdidos_boot||h.corrompidos||h.falhas_boot||h.etapa.includes('cheio'))?'#ffd68b':'';
  if(h.inicio&&h.fim){
    for(const id of ['historicoInicio','historicoFim']){el(id).min=h.inicio;el(id).max=h.fim}
    if(!historicoConfigurado){el('historicoInicio').value=h.inicio;el('historicoFim').value=h.fim;historicoConfigurado=true}
  }
  el('historicoExportar').disabled=historicoExportando||!h.pronto||!h.fim;
}
async function requisicaoHistorico(url,opcoes={}){
  const controle=new AbortController(),prazo=setTimeout(()=>controle.abort(),12000);
  try{
    const r=await fetch(url,{cache:'no-store',...opcoes,signal:controle.signal});
    if(!r.ok)throw Error(await r.text()||'HTTP '+r.status);
    // Consome o corpo sob o mesmo prazo da requisicao.
    return {texto:await r.text(),proximo:r.headers.get('X-Historico-Proximo'),fim:r.headers.get('X-Historico-Fim')};
  }finally{clearTimeout(prazo)}
}
el('historicoCancelar').onclick=()=>{historicoCancelar=true;el('historicoMensagem').textContent='Cancelando após a página atual…'};
el('historicoExportar').onclick=async()=>{
  if(historicoExportando)return;
  const inicio=el('historicoInicio').value,fim=el('historicoFim').value;
  if(!inicio||!fim||inicio>fim||inicio<el('historicoInicio').min||fim>el('historicoFim').max){el('historicoMensagem').textContent='Escolha um período válido dentro dos últimos 90 dias.';return}
  historicoExportando=true;historicoCancelar=false;el('historicoExportar').disabled=true;el('historicoCancelar').disabled=false;
  let sessao='',pos='0:0',paginas=0;const partes=[];
  try{
    el('historicoMensagem').textContent='Preparando exportação…';
    const inicial=await requisicaoHistorico('/api/historico/exportar',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({inicio,fim})});
    sessao=JSON.parse(inicial.texto).token;
    while(!historicoCancelar){
      let resposta;
      for(let tentativa=0;tentativa<3;++tentativa){
        try{resposta=await requisicaoHistorico('/api/historico/pagina?'+new URLSearchParams({sessao,pos}));break}
        catch(e){if(tentativa===2)throw e;await new Promise(r=>setTimeout(r,750))}
      }
      partes.push(resposta.texto);++paginas;
      el('historicoMensagem').textContent='Recebidas '+paginas+' páginas. Não feche esta aba.';
      if(resposta.fim==='1')break;
      if(!resposta.proximo||resposta.proximo===pos)throw Error('Resposta de paginação inválida.');
      pos=resposta.proximo;
      await new Promise(r=>setTimeout(r,40));
    }
    if(historicoCancelar){el('historicoMensagem').textContent='Exportação cancelada; nenhum arquivo parcial foi baixado.';return}
    const url=URL.createObjectURL(new Blob(['\ufeff',...partes],{type:'text/csv;charset=utf-8'})),a=document.createElement('a');
    a.href=url;a.download='historico_'+inicio+'_a_'+fim+'.csv';document.body.appendChild(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),60000);
    el('historicoMensagem').textContent='CSV solicitado ao navegador. Confira os downloads. O histórico permanece na ESP.';
  }catch(e){el('historicoMensagem').textContent='Exportação não concluída: '+e.message}
  finally{
    if(sessao)try{await requisicaoHistorico('/api/historico/encerrar',{method:'POST',headers:{'X-Vaga-Token':token},body:new URLSearchParams({sessao})})}catch(e){}
    historicoExportando=false;el('historicoCancelar').disabled=true;el('historicoExportar').disabled=false;
  }
};

status();consultarCorrente();foto();</script></body></html>)HTML";

// Transporte ONVIF/Digest reutilizado da versao validada do projeto.
void controlarColeta() {
    if(!autorizar(true))return;
    String valor=servidor.arg("intervalo");char *fim=nullptr;
    long segundos=strtol(valor.c_str(),&fim,10);
    if(!valor.length() || *fim || segundos<30 || segundos>86400 ||
       (servidor.arg("ativa")!="0" && servidor.arg("ativa")!="1")) {
        servidor.send(400,"text/plain","Use intervalo inteiro de 30 a 86400 segundos.");return;
    }
    coletaIntervalo=segundos;coletaAtiva=servidor.arg("ativa")=="1";
    servidor.send(200,"text/plain","OK");
}
void consultarColeta() {
    if(!autorizar())return;
    // Somente o processo coletor apresenta esse token; visitas ao painel nao contam como coletor.
    bool agente=servidor.hasArg("agente") && servidor.header("X-Vaga-Token")==tokenPainel;
    if(agente){coletorVisto=true;coletorUltimo=millis();}
    cJSON *j=cJSON_CreateObject();if(!j){servidor.send(503);return;}
    cJSON_AddBoolToObject(j,"enabled",coletaAtiva);
    cJSON_AddNumberToObject(j,"interval_s",coletaIntervalo);
    cJSON_AddBoolToObject(j,"collector_online",coletorVisto && millis()-coletorUltimo<15000);
    cJSON_AddStringToObject(j,"result",coletorResultado.c_str());
    // Endpoint ja exige a senha Digest do painel.
    cJSON_AddStringToObject(j,"token",tokenPainel.c_str());
    char *body=cJSON_PrintUnformatted(j);cJSON_Delete(j);
    if(!body){servidor.send(503);return;}
    servidor.sendHeader("Cache-Control","no-store");servidor.send(200,"application/json",body);free(body);
}
void servirParColeta() {
    if(!autorizar())return;
    if(!coletaAtiva){servidor.send(409,"text/plain","Coleta desabilitada");return;}
    // Copia os DOIS arquivos sob o mesmo mutex: nunca mistura quadros/ROIs.
    xSemaphoreTake(mutexDados,portMAX_DELAY);Situacao s=situacao;
    char pgm[64];snprintf(pgm,sizeof(pgm),"P5\n# vaga-proporcional-v2\n96 %u\n255\n",s.alturaAmostra);
    size_t cab=strlen(pgm),pixels=ENTRADA*s.alturaAmostra;
    bool ok=s.quadro && s.amostraValida && s.jpegBytes &&
        millis()-s.recebidoEm<=OBSOLETO_MS && millis()-s.diferenteEm<=OBSOLETO_MS;
    size_t n=cab+pixels+s.jpegBytes;
    uint8_t *copy=ok?(uint8_t *)heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT):nullptr;
    if(copy){memcpy(copy,pgm,cab);memcpy(copy+cab,amostraPainel,pixels);memcpy(copy+cab+pixels,fotoPainel,s.jpegBytes);}
    uint32_t idade=millis()-s.recebidoEm;
    xSemaphoreGive(mutexDados);
    if(!copy){servidor.send(ok?503:409,"text/plain",ok?"Sem memoria para o par":"Aguarde quadro recente e ROI valida");return;}
    char roi[100];snprintf(roi,sizeof(roi),"%.7f,%.7f,%.7f,%.7f",s.roi.x,s.roi.y,s.roi.w,s.roi.h);
    servidor.sendHeader("X-ROI",roi);servidor.sendHeader("X-Frame-Id",String(s.quadro));
    servidor.sendHeader("X-Source-Size",String(s.largura)+"x"+s.altura);
    servidor.sendHeader("X-Frame-Age-Ms",String(idade));
    servidor.sendHeader("X-PGM-Bytes",String(cab+pixels));servidor.sendHeader("Cache-Control","no-store");
    enviarBinarioPainel("application/octet-stream",copy,n);free(copy);
}
namespace camera_detail {
using onvif_xml::parse;
// HTTP_RESPONSE_GUARD_BEGIN
// ESP_FAIL tambem pode encerrar um desafio Digest legitimo (sem retry no SDK).
// Somente cabecalhos novos permitem interpretar 401/403 como rejeicao real.
bool respostaHttpAtual(esp_err_t result,int status,bool headers) {
    return headers && (result==ESP_OK ||
        (result==ESP_FAIL && (status==401 || status==403)));
}
// HTTP_RESPONSE_GUARD_END
esp_err_t receive(esp_http_client_event_t *e) {
    Sink *s=static_cast<Sink *>(e->user_data);
    if(millis()-s->started>HTTP_TOTAL_MS) return ESP_FAIL;
    if (e->event_id==HTTP_EVENT_HEADERS_SENT) { s->len=0; s->overflow=false; s->challenge=""; s->headers=false; }
    if (e->event_id==HTTP_EVENT_ON_HEADER) s->headers=true;
    if(e->event_id==HTTP_EVENT_ON_HEADER && e->header_key && e->header_value &&
       !strcasecmp(e->header_key,"WWW-Authenticate")) {
        if(strlen(e->header_value)>4096) return ESP_FAIL;
        if(!strncasecmp(e->header_value,"Digest ",7)) s->challenge=e->header_value;
    }
    if (e->event_id==HTTP_EVENT_ON_DATA &&
        (esp_http_client_get_status_code(e->client)==200 || esp_http_client_get_status_code(e->client)==400)) {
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
    if(!body && status==401 && respostaHttpAtual(result,status,sink.headers)) {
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
        // Um timeout antes de HEADERS_SENT pode deixar o 401 anterior no SDK.
        sink.len=0;sink.overflow=false;sink.challenge="";sink.headers=false;
        esp_http_client_set_header(client,"Authorization",authorization.c_str());
        result=esp_http_client_perform(client);
        status=esp_http_client_get_status_code(client);
        CONSOLE.printf("[HTTP JPEG] autenticado=%d transporte=%d resposta_nova=%s\n",sink.headers?status:0,(int)result,sink.headers?"sim":"nao");
    }
    bool complete=esp_http_client_is_complete_data_received(client);
    esp_http_client_cleanup(client);
    if(!respostaHttpAtual(result,status,sink.headers)) {
        CONSOLE.printf("[CAMERA] Falha de transporte/resposta: codigo=%d status_sdk=%d cabecalhos_novos=%s; nova tentativa apos 5 s.\n",(int)result,status,sink.headers?"sim":"nao");
        error_="falha_http_camera";return false;
    }
    // Algumas cameras respondem Fault ONVIF de credenciais com HTTP 400.
    if(body && status==400 && complete && !sink.overflow && sink.len &&
       std::string((const char *)sink.data,sink.len).find("NotAuthorized")!=std::string::npos) {
        epoch_=0;error_="autenticacao_camera";return false;
    }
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
    clockReused_=epoch_>0 && esp_timer_get_time()-clockMicros_<ONVIF_CLOCK_REFRESH_US;
    portENTER_CRITICAL(&mutexMetricas);
    if(clockReused_) ++metricas.clockHits; else ++metricas.clockRequests;
    portEXIT_CRITICAL(&mutexMetricas);
    if(clockReused_) return true;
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
    uriReused_=cachedUri_.length()>0;
    portENTER_CRITICAL(&mutexMetricas);
    if(uriReused_) ++metricas.uriHits; else ++metricas.uriRequests;
    portEXIT_CRITICAL(&mutexMetricas);
    if(uriReused_) {uri=cachedUri_;return true;}
    String parameters=String("<m:ProfileToken>")+escaped(CAMERA_PROFILE)+"</m:ProfileToken>";
    if(!soap(CAMERA_MEDIA_PATH,"GetSnapshotUri",parameters,true)) return false;
    XmlFields fields;
    if(!parse(xml_,xmlLength_,fields) || fields.uri.empty()) {error_="snapshot_uri_invalida";return false;}
    uri=fields.uri.c_str();
    if(!trusted(uri)) {error_="snapshot_uri_nao_confiavel";return false;}
    if(onvif_xml::reusableUri(fields)) cachedUri_=uri;
    DiagnosticoUri diagnostico=onvif_xml::diagnoseUri(fields);
    diagnostico.observedUs=esp_timer_get_time();
    portENTER_CRITICAL(&mutexMetricas);
    const bool mudou=!metricas.uriValidity.observed ||
        strcmp(metricas.uriValidity.connect,diagnostico.connect) ||
        strcmp(metricas.uriValidity.reboot,diagnostico.reboot) ||
        strcmp(metricas.uriValidity.timeout,diagnostico.timeout) ||
        strcmp(metricas.uriValidity.reason,diagnostico.reason);
    metricas.uriValidity=diagnostico;
    portEXIT_CRITICAL(&mutexMetricas);
    if(mudou) CONSOLE.printf("[ONVIF] InvalidAfterConnect=%s | InvalidAfterReboot=%s | Timeout=%s | motivo=%s | truncado=%s\n",
        diagnostico.connect,diagnostico.reboot,diagnostico.timeout,diagnostico.reason,diagnostico.truncated?"sim":"nao");
    return true;
}
bool CameraClient::download(const String &uri,uint8_t *jpeg,size_t capacity,size_t &length) {
    const bool ok=request(uri,nullptr,"",jpeg,capacity,length);
    if(ok) recovering_=false;
    return ok;
}
void CameraClient::invalidateCache() {
    cachedUri_="";epoch_=0;clockReused_=false;uriReused_=false;
}
void CameraClient::handleFailure(bool uriOperation) {
    // Um erro HTTP generico renova os dados no proximo ciclo (backoff existente).
    // Credenciais rejeitadas so ganham UMA recuperacao se dados reutilizados
    // puderem explica-la. A segunda rejeicao mantem o bloqueio de autenticacao.
    const bool authError=!strcmp(error_,"autenticacao_camera");
    const bool reused=uriOperation?clockReused_:uriReused_;
    const bool retry=authError && reused && !recovering_;
    if(!strcmp(error_,"falha_http_camera") || authError) {
        invalidateCache();
        if(retry) {
            recovering_=true;
            error_="cache_camera_invalidado";
            portENTER_CRITICAL(&mutexMetricas);++metricas.cacheRecoveries;portEXIT_CRITICAL(&mutexMetricas);
            CONSOLE.println("[ONVIF] Cache invalidado; uma recuperacao sera tentada apos 5 s.");
        }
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

inline bool reusableUri(const Fields &f) {
    // Validade indefinida declarada pelo dispositivo (ONVIF Media 5.16).
    // Campos ausentes, uso unico ou duracao finita: consulta a cada ciclo.
    return (f.invalidAfterConnect=="false" || f.invalidAfterConnect=="0") &&
           (f.invalidAfterReboot=="false" || f.invalidAfterReboot=="0") && f.timeout=="PT0S";
}
inline DiagnosticoUri diagnoseUri(const Fields &f) {
    DiagnosticoUri d;
    d.observed=true;d.reusable=reusableUri(f);
    auto copy=[&](char *out,const std::string &value,bool present) {
        const std::string text=!present?"(ausente)":value.empty()?"(vazio)":value;
        const size_t n=text.size()<63?text.size():63;
        for(size_t i=0;i<n;++i) out[i]=(unsigned char)text[i]<32 || (unsigned char)text[i]==127?'?':text[i];
        out[n]=0;
        if(text.size()>63) d.truncated=true;
    };
    copy(d.connect,f.invalidAfterConnect,f.hasConnect);
    copy(d.reboot,f.invalidAfterReboot,f.hasReboot);
    copy(d.timeout,f.timeout,f.hasTimeout);
    if(!f.hasConnect) d.reason="invalid_after_connect_ausente";
    else if(f.invalidAfterConnect.empty()) d.reason="invalid_after_connect_vazio";
    else if(f.invalidAfterConnect=="true" || f.invalidAfterConnect=="1") d.reason="url_valida_ate_conexao";
    else if(f.invalidAfterConnect!="false" && f.invalidAfterConnect!="0") d.reason="invalid_after_connect_nao_reconhecido";
    else if(!f.hasReboot) d.reason="invalid_after_reboot_ausente";
    else if(f.invalidAfterReboot.empty()) d.reason="invalid_after_reboot_vazio";
    else if(f.invalidAfterReboot=="true" || f.invalidAfterReboot=="1") d.reason="url_invalida_apos_reboot";
    else if(f.invalidAfterReboot!="false" && f.invalidAfterReboot!="0") d.reason="invalid_after_reboot_nao_reconhecido";
    else if(!f.hasTimeout) d.reason="timeout_ausente";
    else if(f.timeout.empty()) d.reason="timeout_vazio";
    else if(f.timeout!="PT0S") d.reason="timeout_diferente_de_PT0S";
    else d.reason="validade_indefinida_declarada";
    return d;
}
inline bool parse(const unsigned char *data,size_t size,Fields &f) {
    if(!data || !size || size>16384 || memchr(data,0,size)) return false;
    std::string xml((const char *)data,size), stack[32], field, text;
    unsigned depth=0, utc=0, capture=0; bool root=false,body=false,fault=false;
    size_t p=0;
    if(size>=3 && data[0]==0xef && data[1]==0xbb && data[2]==0xbf) p=3;
    auto finish=[&]() -> bool {
        if(field=="Uri" || field=="InvalidAfterConnect" || field=="InvalidAfterReboot" || field=="Timeout") {
            std::string &dest=field=="Uri"?f.uri:field=="InvalidAfterConnect"?f.invalidAfterConnect:
                              field=="InvalidAfterReboot"?f.invalidAfterReboot:f.timeout;
            bool &present=field=="Uri"?f.hasUri:field=="InvalidAfterConnect"?f.hasConnect:
                          field=="InvalidAfterReboot"?f.hasReboot:f.hasTimeout;
            if(present) return false;
            present=true;
            size_t first=text.find_first_not_of(" \t\r\n"),last=text.find_last_not_of(" \t\r\n");
            dest=first==std::string::npos?"":text.substr(first,last-first+1);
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
                if(tag=="Uri" || tag=="InvalidAfterConnect" || tag=="InvalidAfterReboot" || tag=="Timeout" || (utc && (tag=="Year" || tag=="Month" || tag=="Day" || tag=="Hour" || tag=="Minute" || tag=="Second"))) {
                    field=tag;text.clear();capture=depth;
                }
            } else if(tag=="Uri" || tag=="InvalidAfterConnect" || tag=="InvalidAfterReboot" || tag=="Timeout") {
                field=tag;text.clear();if(!finish()) return false;
            }
        }
        p=end+1;
    }
    return root && body && !depth && !fault;
}
}



// Telegram: publicacao no loop, transporte lento somente na tarefa dedicada.
uint32_t contextoTelegram(const Roi &r) {
    uint32_t h=2166136261u;
    auto juntar=[&](const void *p,size_t n){auto b=(const uint8_t*)p;while(n--){h^=*b++;h*=16777619u;}};
    juntar(&r.x,sizeof(float));juntar(&r.y,sizeof(float));
    juntar(&r.w,sizeof(float));juntar(&r.h,sizeof(float));
    const char *partes[]={CAMERA_HOST,CAMERA_PROFILE,modelo::ID,TELEGRAM_CHAT_ID,TELEGRAM_BOT_TOKEN};
    for(auto p:partes){juntar(p,strlen(p));const char sep=0;juntar(&sep,1);}
    return h;
}
void registrarAvisoTelegram(const AvisoTelegram &a) {
    if(a.duracaoOcupacaoId)duracaoOcupacaoEnviada=a.duracaoOcupacaoId;
    if(a.duracaoConsumoId)duracaoConsumoEnviada=a.duracaoConsumoId;
    // Falha visual nao apaga o ultimo estado conhecido de ocupacao.
    if(a.estado==Estado::Inconclusiva)return;
    bool mesmoContexto=tgContextoEntregue==a.contexto;
    tgEstadoEntregue=(int)a.estado;
    if(a.consumo>=0 || !mesmoContexto)tgConsumoEntregue=a.consumo;
    tgGeracaoEntregue=a.geracao;tgContextoEntregue=a.contexto;

}
bool telegramConfigurado() {
    return strlen(TELEGRAM_BOT_TOKEN)>10 && strlen(TELEGRAM_CHAT_ID)>1 &&
        !String(TELEGRAM_BOT_TOKEN).startsWith("PREENCHA") &&
        !String(TELEGRAM_CHAT_ID).startsWith("PREENCHA");
}
void iniciarTelegramCNN() {
    if(!telegramConfigurado()){tgEtapa="configure_secrets";return;}
    if(nvsOK)telegramFormatoTeste=preferencias.getBool("tg_teste",false);
    configTime(0,0,"pool.ntp.org","time.google.com"); // Mantem UTC para ONVIF/TLS.
    filaAvisos=xQueueCreate(TG_FILA_MAX,sizeof(AvisoTelegram));
    if(!filaAvisos){tgEtapa="sem_memoria_fila";return;}
    if(xTaskCreate(tarefaTelegramCNN,"telegram_cnn",12288,nullptr,1,nullptr)!=pdPASS){
        vQueueDelete(filaAvisos);filaAvisos=nullptr;tgEtapa="falha_criar_tarefa";return;
    }
    tgPronto=true;tgEtapa="aguardando_estado";
}
void atualizarTelegramCNN(uint32_t agora) {
    const auto anterior=tgDiagnostico;
    tgDiagnostico=DiagnosticoTelegram{};
    tgDiagnostico.reinicios=anterior.reinicios;tgDiagnostico.reinicio=anterior.reinicio;
    auto reiniciarDiagnostico=[&](const char *motivo){++tgDiagnostico.reinicios;tgDiagnostico.reinicio=motivo;};
    if(!tgPronto){tgDiagnostico.preparo="Servico Telegram indisponivel";tgDiagnostico.acao="Confira bot/grupo e o diagnostico de inicializacao.";return;}
    if(!modeloOK || !LIBERAR_CLASSIFICACAO){tgDiagnostico.preparo="Classificacao CNN desabilitada";tgDiagnostico.acao="Carregue e habilite o modelo treinado.";return;}
    static bool temCandidato=false;static Estado candidato=Estado::Inconclusiva;
    static uint32_t inicio=0,geracao=0,tentativa=0;
    static int ultimoEstado=-1,ultimoConsumo=-2;
    static time_t inicioUTC=0;
    static uint32_t ultimoContexto=0;
    static uint32_t duracaoOcupacaoVista=0,duracaoConsumoVista=0;
    Situacao s;
    if(xSemaphoreTake(mutexDados,0)!=pdTRUE){tgDiagnostico=anterior;return;}
    s=situacao;xSemaphoreGive(mutexDados);
    uint32_t contexto=contextoTelegram(s.roi);
    bool visual=s.amostraValida && s.quadro && agora-s.recebidoEm<=OBSOLETO_MS &&
        agora-s.diferenteEm<=OBSOLETO_MS && WiFi.status()==WL_CONNECTED;
    Estado estado=visual?s.estado:Estado::Inconclusiva;
    const char *motivo=visual?s.motivo:"sem_imagem_atual_valida";
    tgDiagnostico.avaliado=true;
    tgDiagnostico.permitido=telegramFormatoTeste || estado!=Estado::Inconclusiva;
    tgDiagnostico.confirmado=!(visual && !strcmp(s.motivo,"confirmando_quadros"));
    tgDiagnostico.preparo="Aguardando condições abaixo";
    if(!telegramFormatoTeste && estado==Estado::Inconclusiva){
        tgDiagnostico.preparo=!visual?"Sem imagem recente da camera":
            !strcmp(s.motivo,"selecione_ROI")?"Regiao da vaga nao definida":"Vaga inconclusiva no modo Padrao";
        tgDiagnostico.acao=!visual?"Confira camera e rede; aguarde uma captura valida.":
            !strcmp(s.motivo,"selecione_ROI")?"Restaure a regiao do treinamento.":"Confira imagem e regiao; aguarde uma classificacao conclusiva.";
        if(visual&&!strcmp(s.motivo,"confirmando_quadros")){
            tgDiagnostico.passo=3;tgDiagnostico.preparo="Confirmando imagens da vaga";
            tgDiagnostico.acao="Aguarde as tres imagens de confirmacao.";
        }
        if(temCandidato){++tgRevisao;reiniciarDiagnostico(!visual?"Imagem ausente/antiga ou Wi-Fi da ESP desconectado":"Classificacao inconclusiva ou novas imagens em confirmacao");}
        temCandidato=false;return;
    }
    // A confirmacao interna de 3 quadros nao e, por si, um alerta.
    if(visual && !strcmp(s.motivo,"confirmando_quadros")){
        tgDiagnostico.passo=3;tgDiagnostico.preparo="Confirmando imagens da vaga";
        tgDiagnostico.acao="Aguarde as tres imagens de confirmacao.";
        if(temCandidato){++tgRevisao;reiniciarDiagnostico("Novas imagens em confirmacao");}
        temCandidato=false;return;
    }
    int consumo=atividadeCorrente;
    if(!temCandidato || estado!=candidato || geracao!=s.geracao){
        if(temCandidato)reiniciarDiagnostico(geracao!=s.geracao?"Regiao/configuracao alterada":"Estado da vaga mudou");
        candidato=estado;geracao=s.geracao;inicio=agora;temCandidato=true;
        inicioUTC=visual?s.instante:time(nullptr);
        ++tgRevisao;
    }
    // Deduplica por ACEITACAO na fila, nao por entrega: estados intermediarios
    // aceitos permanecem com sua propria foto mesmo enquanto outro e enviado.
    bool intervaloEncerrado=(!duracaoOcupacao.parcial && duracaoOcupacao.id!=duracaoOcupacaoVista)||
        (!duracaoConsumo.parcial && duracaoConsumo.id!=duracaoConsumoVista);
    tgDiagnostico.novo=intervaloEncerrado || ultimoEstado!=(int)estado || ultimoContexto!=contexto ||
        (consumo>=0 && ultimoConsumo!=consumo);
    tgDiagnostico.novidadeAvaliada=true;
    uint32_t minimo=estado==Estado::Inconclusiva?TG_INCONCLUSIVO_MS:
        estado==Estado::Livre?TG_LIVRE_MS:TG_ESTAVEL_MS;
    tgDiagnostico.minimo=minimo;tgDiagnostico.decorrido=agora-inicio;
    tgDiagnostico.estavel=agora-inicio>=minimo;
    tgDiagnostico.liberado=tgPendentes<TG_FILA_MAX && agora-tentativa>=2000;
    if(!tgDiagnostico.novo){tgDiagnostico.passo=1;tgDiagnostico.preparo="Nenhuma nova mudanca para comunicar";tgDiagnostico.acao="Nenhuma acao necessaria; monitoramento continua.";return;}
    if(agora-inicio<minimo){tgDiagnostico.passo=3;tgDiagnostico.preparo="Aguardando estabilidade da vaga";tgDiagnostico.acao="Aguarde a contagem; uma mudanca da vaga reinicia a confirmacao.";return;}
    tgDiagnostico.passo=4;
    if(agora-tentativa<2000){tgDiagnostico.preparo="Aguardando intervalo entre preparacoes";tgDiagnostico.acao="Aguarde; intervalo minimo de 2 segundos.";return;}
    tentativa=agora;
    Situacao evento=s;
    // Horario da deteccao que originou o aviso, nao da foto mais recente apos
    // a estabilidade. A legenda e congelada na fila junto com a foto.
    if(ultimoEstado!=(int)estado || ultimoContexto!=contexto)evento.instante=inicioUTC;
    else if(consumo>=0 && ultimoConsumo!=consumo)evento.instante=atividadeCorrenteUTC;
    else evento.instante=std::max(
        !duracaoOcupacao.parcial&&duracaoOcupacao.id!=duracaoOcupacaoVista?duracaoOcupacao.fimUTC:0u,
        !duracaoConsumo.parcial&&duracaoConsumo.id!=duracaoConsumoVista?duracaoConsumo.fimUTC:0u);
    const char *erro=enfileirarTelegram(evento,visual,estado,consumo,agora);
    if(erro){tgDiagnostico.preparo=erro;tgDiagnostico.acao="A ESP tentara preparar novamente se a mudanca continuar pendente.";return;}
    ultimoEstado=(int)estado;ultimoContexto=contexto;
    if(consumo>=0)ultimoConsumo=consumo;
    duracaoOcupacaoVista=duracaoOcupacao.id;duracaoConsumoVista=duracaoConsumo.id;
    tgDiagnostico.preparo="Evento preservado na fila";
    tgDiagnostico.passo=5;tgDiagnostico.acao="Aguarde a confirmacao do Telegram; este aviso nao sera cancelado por mudancas.";
}
const char *enfileirarTelegram(const Situacao &s,bool visual,Estado estado,int consumo,uint32_t agora){
    auto recusar=[](const char *motivo){++tgRecusas;return motivo;};
    if(!tgPronto)return recusar("Telegram nao inicializado");
    if(tgPendentes>=TG_FILA_MAX)return recusar("Fila cheia; novo aviso nao foi aceito");
    AvisoTelegram a{};a.criado=agora;a.revisao=++tgRevisao;a.estado=estado;a.geracao=s.geracao;a.consumo=consumo;
    a.eventoUTC=s.instante;
    a.contexto=contextoTelegram(s.roi);
    const char *motivo=visual?s.motivo:"sem_imagem_atual_valida";
    if(visual){
        if(!s.jpegBytes || s.jpegBytes>JPEG_CAP)return recusar("JPEG indisponivel ou acima do limite");
        if(s.jpegBytes>TG_FOTOS_MAX-tgFotosBytes.load() || heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<s.jpegBytes+TG_RESERVA_PSRAM)
            return recusar("Sem memoria para preservar outra foto; aviso nao aceito");
        a.foto=(uint8_t*)heap_caps_malloc(s.jpegBytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(!a.foto)return recusar("Sem memoria para copiar a foto");
        if(xSemaphoreTake(mutexDados,0)!=pdTRUE){free(a.foto);return recusar("Foto em uso; aviso nao aceito");}
        bool corresponde=s.quadro==situacao.quadro && s.geracao==situacao.geracao &&
            situacao.amostraValida && s.estado==situacao.estado;
        if(corresponde){memcpy(a.foto,fotoPainel,s.jpegBytes);a.tamanho=s.jpegBytes;}
        xSemaphoreGive(mutexDados);
        if(!corresponde){free(a.foto);return recusar("Foto mudou durante a copia; aviso nao aceito");}
    }
    char data[48]="horario nao sincronizado";
    time_t instante=a.eventoUTC;
    if(instante>1700000000){instante-=3*3600;struct tm tmLocal;gmtime_r(&instante,&tmLocal);strftime(data,sizeof(data),"%d/%m/%Y %H:%M:%S UTC-3",&tmLocal);}
    if(visual)snprintf(a.texto,sizeof(a.texto),
        "Vaga: %s\nMotivo: %s\nDecisao: %s\nQuadro: %lu\nPontuacao CNN ocupada: %.4f\nModelo: %s\nROI x/y/w/h: %.4f/%.4f/%.4f/%.4f\nFoto completa usada nesta analise. Estado da bateria nao inferido.",
        nomeEstado(estado),motivo,data,(unsigned long)s.quadro,s.probOcupada,modelo::ID,s.roi.x,s.roi.y,s.roi.w,s.roi.h);
    else snprintf(a.texto,sizeof(a.texto),"Vaga: inconclusiva\nMotivo: %s\nEtapa da camera: %s\nRegistro: %s\nSem foto atual valida. Estado da bateria nao inferido.",motivo,etapa.load(),data);
    if(telegramFormatoTeste){
        anexarCorrenteTelegram(a,agora);
        anexarDuracoesTelegram(a);
    }else formatarTelegramPadrao(a,data);
    // Contabiliza antes de publicar: a tarefa consumidora pode executar imediatamente.
    tgFotosBytes.fetch_add(a.tamanho);tgPendentes.fetch_add(1);
    if(xQueueSend(filaAvisos,&a,0)!=pdTRUE){
        tgFotosBytes.fetch_sub(a.tamanho);tgPendentes.fetch_sub(1);
        free(a.foto);return recusar("Fila indisponivel; aviso nao aceito");
    }
    return nullptr;
}
esp_err_t respostaTelegramCNN(esp_http_client_event_t *e) {
    auto *r=(RespostaTelegram*)e->user_data;
    if(!r)return ESP_FAIL;
    if(millis()-r->inicio>TG_HTTP_MS){r->overflow=true;return ESP_FAIL;}
    // O corpo e acumulado por read(), incluindo bytes ja recebidos com os headers.
    return ESP_OK;
}
bool enviarTelegramCNN(const AvisoTelegram &a,bool &permanente,uint32_t &espera,bool &incerto) {
    permanente=false;espera=5000;incerto=false;
    tgRedeInicio=millis();tgRedeFim=0;tgRedeBytes=0;tgRedeTotal=0;++tgRedeTentativa;tgRedeFase="preparando";
    struct Finalizar { ~Finalizar(){tgRedeFim=millis();} } finalizar;
    auto falha=[&](const char *motivo,int codigo,int http,int sistema){
        tgRedeErro=motivo;tgRedeFalhaFase=tgRedeFase.load();tgRedeCodigo=codigo;tgRedeHTTP=http;tgRedeErrno=sistema;return false;
    };
    String url=String("https://api.telegram.org/bot")+TELEGRAM_BOT_TOKEN+(a.foto?"/sendPhoto":"/sendMessage");
    String boundary=String("VagaCNN")+String(esp_random(),HEX);
    String inicio,fim,contentType;
    char *jsonBody=nullptr;
    if(a.foto){
        contentType="multipart/form-data; boundary="+boundary;
        inicio="--"+boundary+"\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n"+String(TELEGRAM_CHAT_ID)+
            "\r\n--"+boundary+"\r\nContent-Disposition: form-data; name=\"caption\"\r\n\r\n"+a.texto+
            "\r\n--"+boundary+"\r\nContent-Disposition: form-data; name=\"photo\"; filename=\"decisao.jpg\"\r\nContent-Type: image/jpeg\r\n\r\n";
        fim="\r\n--"+boundary+"--\r\n";
    }else{
        contentType="application/json";cJSON *j=cJSON_CreateObject();if(!j)return falha("Sem memoria para mensagem",0,0,0);
        cJSON_AddStringToObject(j,"chat_id",TELEGRAM_CHAT_ID);cJSON_AddStringToObject(j,"text",a.texto);
        jsonBody=cJSON_PrintUnformatted(j);cJSON_Delete(j);if(!jsonBody)return falha("Sem memoria para JSON",0,0,0);inicio=jsonBody;free(jsonBody);
    }
    RespostaTelegram resposta{};resposta.inicio=millis();
    esp_http_client_config_t cfg{};cfg.url=url.c_str();cfg.method=HTTP_METHOD_POST;
    cfg.cert_pem=TELEGRAM_CERTIFICATE_ROOT;cfg.timeout_ms=5000;cfg.disable_auto_redirect=true;
    cfg.user_data=&resposta;cfg.event_handler=respostaTelegramCNN;
    auto client=esp_http_client_init(&cfg);if(!client)return falha("Falha ao criar cliente HTTPS",0,0,0);
    esp_http_client_set_header(client,"Content-Type",contentType.c_str());
    // Envia partes diretamente; nao aloca outra copia do JPEG em multipart.
    tgRedeTotal=inicio.length()+a.tamanho+fim.length();tgRedeFase="conectando HTTPS (DNS/TCP/TLS)";
    esp_err_t transport=esp_http_client_open(client,tgRedeTotal.load());
    if(transport==ESP_OK)tgRedeFase="transmitindo mensagem/foto";
    auto escrever=[&](const uint8_t *p,size_t n){
        while(n){
            if(millis()-resposta.inicio>TG_HTTP_MS)return false;
            size_t bloco=n>2048?2048:n;
            int escrito=esp_http_client_write(client,(const char*)p,bloco);
            if(escrito<=0)return false;tgRedeBytes.fetch_add(escrito);p+=escrito;n-=escrito;vTaskDelay(1);
        }return true;
    };
    bool ok=transport==ESP_OK && escrever((const uint8_t*)inicio.c_str(),inicio.length()) &&
        (!a.foto || escrever(a.foto,a.tamanho)) && escrever((const uint8_t*)fim.c_str(),fim.length());
    incerto=ok; // Corpo completo enviado: resposta perdida nao autoriza duplicar.
    int http=0;
    if(ok){
        tgRedeFase="aguardando cabecalhos do Telegram";
        int64_t length=esp_http_client_fetch_headers(client);
        ok=length>=0;
        http=esp_http_client_get_status_code(client);
        if(ok)tgRedeFase="lendo resposta do Telegram";
        char temp[512];
        while(ok){
            if(millis()-resposta.inicio>TG_HTTP_MS){ok=false;break;}
            int n=esp_http_client_read(client,temp,sizeof(temp));
            if(n<0){ok=false;break;}
            if(n==0){ok=esp_http_client_is_complete_data_received(client);break;}
            if((size_t)n>=sizeof(resposta.dados)-resposta.usados){resposta.overflow=true;ok=false;break;}
            memcpy(resposta.dados+resposta.usados,temp,n);
            resposta.usados+=n;resposta.dados[resposta.usados]=0;
        }
        ok=ok && !resposta.overflow && esp_http_client_is_complete_data_received(client);
    }
    int erroSistema=esp_http_client_get_errno(client);
    esp_http_client_close(client);esp_http_client_cleanup(client);
    CONSOLE.printf("[TELEGRAM CNN] HTTP=%d transporte=%d completo=%s\n",http,(int)transport,ok?"sim":"nao");
    if(!ok)return falha(millis()-resposta.inicio>TG_HTTP_MS?"Prazo total excedido":resposta.overflow?"Resposta excedeu capacidade":"Operacao HTTPS falhou ou resposta incompleta",transport,http,erroSistema);
    cJSON *j=cJSON_Parse(resposta.dados);if(!j)return falha("Resposta JSON invalida",transport,http,erroSistema);
    if(!cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(j,"ok"))){cJSON_Delete(j);return falha("Resposta sem campo ok",transport,http,erroSistema);}
    incerto=false;
    bool sucesso=http==200 && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"ok"));
    permanente=http>=400 && http<500 && http!=408 && http!=429;
    if(http==429){
        espera=60000;
        auto *v=cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j,"parameters"),"retry_after");
        if(cJSON_IsNumber(v)&&v->valuedouble>0)espera=(uint32_t)fmin(v->valuedouble,86400.0)*1000+1000;
    }
    cJSON_Delete(j);if(sucesso){tgRedeFase="entrega confirmada";return true;}
    return falha("Telegram recusou a requisicao; confira HTTP",transport,http,erroSistema);
}
void tarefaTelegramCNN(void *) {
    uint32_t inicioEspera=0,duracaoEspera=0;
    for(;;){
        AvisoTelegram a{};
        if(xQueueReceive(filaAvisos,&a,pdMS_TO_TICKS(250))!=pdTRUE)continue;
        unsigned tentativas=0;
        // Evento aceito nao expira nem e cancelado por alteracoes de estado/ROI/formato.
        for(;;){
            if(tgBloqueado){tgEtapa="bloqueado_evento_preservado";vTaskDelay(pdMS_TO_TICKS(250));continue;}
            if(WiFi.status()!=WL_CONNECTED){tgEtapa="aguardando_wifi";vTaskDelay(pdMS_TO_TICKS(250));continue;}
            if(time(nullptr)<1700000000){tgEtapa="aguardando_NTP";vTaskDelay(pdMS_TO_TICKS(250));continue;}
            if(millis()-inicioEspera<duracaoEspera){tgEtapa="aguardando_nova_tentativa";vTaskDelay(pdMS_TO_TICKS(250));continue;}
            tgEtapa="enviando";bool permanente=false,incerto=false;uint32_t espera=5000;
            bool ok=enviarTelegramCNN(a,permanente,espera,incerto);++tentativas;
            inicioEspera=millis();duracaoEspera=ok?4000:espera;
            tgAguardarAte=inicioEspera+duracaoEspera;
            if(ok){++tgOk;registrarAvisoTelegram(a);tgUltimoResultado=1;tgUltimoEvento=a.eventoUTC;tgUltimoResultadoUTC=time(nullptr);tgEtapa="entrega_confirmada";break;}
            ++tgErros;
            if(incerto){
                ++tgIncertos;registrarAvisoTelegram(a);tgUltimoResultado=2;tgUltimoEvento=a.eventoUTC;tgUltimoResultadoUTC=time(nullptr);tgEtapa="entrega_incerta_sem_reenvio";
                CONSOLE.println("[TELEGRAM CNN] Corpo enviado sem confirmacao valida; nao reenviando para evitar duplicata.");
                break;
            }
            if(permanente){tgBloqueado=true;tgEtapa="bloqueado_evento_preservado";continue;}
            if(tentativas>=3){duracaoEspera=std::max(duracaoEspera,uint32_t(60000));tentativas=0;}
            tgAguardarAte=inicioEspera+duracaoEspera;
            tgEtapa="aguardando_nova_tentativa";
        }
        free(a.foto);tgFotosBytes.fetch_sub(a.tamanho);tgConcluido=a.revisao;
        tgPendentes.fetch_sub(1);
    }
}

// SENSOR_AGENDAMENTO_BEGIN
void aguardarAmostraCorrente(TickType_t &referencia,TickType_t periodo){
    TickType_t agora=xTaskGetTickCount();
    if(TickType_t(agora-referencia)>=periodo){
        // Deadline perdido: vTaskDelayUntil sozinho pode retornar sem bloquear.
        // Cede um tick de verdade para o loop/painel, em vez de tentar recuperar amostras.
        ++sensorCessoes;vTaskDelay(periodo);referencia=xTaskGetTickCount();
    }else vTaskDelayUntil(&referencia,periodo);
}
// SENSOR_AGENDAMENTO_END
// Corrente: aquisicao independente da camera e da rede.
void tarefaSensorCorrente(void *) {
  TickType_t referencia = xTaskGetTickCount();
  const TickType_t periodo = pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1;
  LeituraCorrente local=copiarCorrente(); // Inclui zero/resto de ruido restaurados da NVS.
  unsigned n = 0, atrasos = 0;
  double media = 0, m2 = 0;
  uint32_t inicioCal = 0, primeiroUs = 0, anteriorUs = 0;
  bool foraFaixa = false;
  uint32_t maiorIntervaloUs=0;
  for (;;) {
    aguardarAmostraCorrente(referencia,periodo);
    bool calibrar;
    portENTER_CRITICAL(&travaCorrente);
    calibrar = pedidoCalibracao;
    pedidoCalibracao = false;
    portEXIT_CRITICAL(&travaCorrente);
    if (calibrar) {
      local.calibrando = true; local.calibrado = false; local.erroZero = false;
      inicioCal = millis(); n = 0; media = m2 = 0;
      atrasos = 0; foraFaixa = false; anteriorUs = 0; maiorIntervaloUs=0;
    }
    if (local.calibrando && millis() - inicioCal < 3000) continue;
    uint32_t agoraUs = micros();
    // Completa e publica cada janela. Atrasos sao diagnostico, nao reiniciam o RMS.
    if (!n) primeiroUs = agoraUs;
    else {
      uint32_t intervalo=agoraUs-anteriorUs;
      if(intervalo>2000)++atrasos;
      if(intervalo>maiorIntervaloUs)maiorIntervaloUs=intervalo;
    }
    anteriorUs = agoraUs;
    uint32_t inicioAdc=micros();
    float mv = analogReadMilliVolts(PIN_SENSOR);
    uint32_t tempoAdc=micros()-inicioAdc;
    if(tempoAdc>sensorAdcMaxUs.load())sensorAdcMaxUs=tempoAdc;
    ++sensorAdcLeituras;
    foraFaixa |= mv < 200 || mv > 3000;
    if (local.calibrado) {
      // Faixa indicada pelo datasheet: +/- 240 A, para esta versao de 200 A.
      foraFaixa |= fabsf(mv - local.zero) > MV_POR_A * 240.0f / PASSAGENS;
    }
    ++n;
    double delta = mv - media;
    media += delta / n;
    m2 += delta * (mv - media); // Welford: variancia estavel numericamente.
    unsigned alvo = local.calibrando ? N_CALIBRACAO : N_JANELA;
    if (n < alvo) continue;

    float variancia = float(m2 / n);
    if (variancia < 0) variancia = 0;
    local.mv = media;
    local.hz = (n - 1) * 1000000.0 / uint32_t(agoraUs - primeiroUs);
    local.atrasos = atrasos;
    local.maiorIntervaloUs=maiorIntervaloUs;
    local.saturado = foraFaixa;
    if (local.calibrando) {
      local.zero = media;
      local.ruidoZero = sqrtf(variancia) / MV_POR_A;
      local.calibrado = !foraFaixa && media >= 2300 && media <= 2700;
      local.erroZero = !local.calibrado;
      local.calibrando = false;
      if(local.calibrado)++local.calibracaoId;
    }
    local.dc = (media - local.zero) / MV_POR_A;
    local.ac = sqrtf(variancia) / MV_POR_A;
    local.total = sqrtf(local.dc * local.dc + local.ac * local.ac);
    local.instante = millis();++local.sequencia;
    portENTER_CRITICAL(&travaCorrente);
    // Nao sobrescreve a indicacao de um pedido feito no meio desta janela.
    if (!pedidoCalibracao) leituraCorrente = local;
    portEXIT_CRITICAL(&travaCorrente);
    n = 0; media = m2 = 0; atrasos = 0; foraFaixa = false; maiorIntervaloUs=0;
  }
}


LeituraCorrente copiarCorrente() {
    portENTER_CRITICAL(&travaCorrente);
    LeituraCorrente l=leituraCorrente;
    portEXIT_CRITICAL(&travaCorrente);
    return l;
}
void solicitarCalibracaoCorrente() {
    portENTER_CRITICAL(&travaCorrente);
    pedidoCalibracao=true;leituraCorrente.calibrando=true;
    leituraCorrente.calibrado=false;leituraCorrente.erroZero=false;
    portEXIT_CRITICAL(&travaCorrente);
    atividadeCorrente=candidatoCorrente=-1;confirmacoesCorrente=0;
}
// CALIBRACAO_NVS_BEGIN: bloco versionado; so grava apos calibracao bem-sucedida.
uint32_t crcCalibracao(const CalibracaoCorrenteSalva &c){
    uint32_t crc=0xffffffffu;const auto *p=(const uint8_t*)&c;
    for(size_t i=0;i<offsetof(CalibracaoCorrenteSalva,crc);++i){
        crc^=p[i];for(int b=0;b<8;++b)crc=(crc>>1)^(0xedb88320u&-(crc&1));
    }
    return ~crc;
}
bool calibracaoCompativel(const CalibracaoCorrenteSalva &c){
    return c.versao==1 && c.gpio==PIN_SENSOR && c.mvPorA==MV_POR_A &&
        isfinite(c.zero)&&c.zero>=2300&&c.zero<=2700 &&
        isfinite(c.ruido)&&c.ruido>=0&&c.ruido<=240 && c.crc==crcCalibracao(c);
}
void carregarCalibracaoCorrente(){
    if(!nvsOK||preferencias.getBytesLength("sensor_cal")!=sizeof(CalibracaoCorrenteSalva))return;
    CalibracaoCorrenteSalva c;
    if(preferencias.getBytes("sensor_cal",&c,sizeof(c))!=sizeof(c)||!calibracaoCompativel(c))return;
    leituraCorrente.zero=c.zero;leituraCorrente.ruidoZero=c.ruido;
    leituraCorrente.calibrado=true;leituraCorrente.calibracaoId=calibracaoSalvaId=1;
    // Sequencia zero: aguarda uma medicao nova, nao reaproveita corrente do boot anterior.
}
void salvarCalibracaoCorrente(const LeituraCorrente &l){
    static uint32_t tentativaId=0;
    if(!l.calibrado||l.calibrando||!l.calibracaoId||l.calibracaoId==calibracaoSalvaId||l.calibracaoId==tentativaId)return;
    tentativaId=l.calibracaoId;
    CalibracaoCorrenteSalva c;c.zero=l.zero;c.ruido=l.ruidoZero;c.crc=crcCalibracao(c);
    bool ok=nvsOK&&calibracaoCompativel(c)&&preferencias.putBytes("sensor_cal",&c,sizeof(c))==sizeof(c);
    falhaSalvarCalibracao=!ok;
    if(ok)calibracaoSalvaId=l.calibracaoId;
    CONSOLE.println(ok?"[CORRENTE] Calibracao salva; sera restaurada ao reiniciar.":
        "[CORRENTE] Falha ao salvar calibracao; valida somente neste boot. Recalibre para tentar novamente.");
}
// CALIBRACAO_NVS_END
void iniciarSensorCorrente() {
    pinMode(PIN_SENSOR,INPUT);analogReadResolution(12);
    analogSetPinAttenuation(PIN_SENSOR,ADC_11db);
    carregarCalibracaoCorrente();
    if(nvsOK){
        correnteModoAC=preferencias.getBool("sensor_ac",true);
        correnteLimiar=preferencias.getFloat("sensor_lim",1.0f);
        if(!isfinite(correnteLimiar)||correnteLimiar<.1f||correnteLimiar>200) correnteLimiar=1;
    }
    // Prioridade 2, core 1; camera no core 0. Dorme entre as amostras.
    sensorTarefaOk=xTaskCreatePinnedToCore(tarefaSensorCorrente,"corrente",4096,nullptr,2,nullptr,1)==pdPASS;
    CONSOLE.printf("[CORRENTE] GPIO%u | tarefa=%s | calibracao=%s | z para recalibrar SEM corrente\n",
        PIN_SENSOR,sensorTarefaOk?"ok":"falha",calibracaoSalvaId?"restaurada":"necessaria");
}
// CORRENTE_LOGICA_BEGIN: exercitado tambem no teste em computador.
bool correnteValida(const LeituraCorrente &l,uint32_t agora) {
    return sensorTarefaOk && l.sequencia && l.calibrado && !l.calibrando &&
        !l.saturado && agora-l.instante<SENSOR_OBSOLETO_MS &&
        isfinite(l.ac) && isfinite(l.dc);
}
const char *nomeConsumo(int estado) {
    return estado==1?"consumo_detectado":estado==0?"abaixo_do_limiar":"inconclusivo";
}
void atualizarAtividadeCorrente(const LeituraCorrente &l,uint32_t agora) {
    if(!correnteValida(l,agora)){
        atividadeCorrente=candidatoCorrente=-1;confirmacoesCorrente=0;return;
    }
    if(l.sequencia==sequenciaCorrente)return;
    sequenciaCorrente=l.sequencia;
    float limite=correnteModoAC?fmaxf(correnteLimiar,2*l.ruidoZero):correnteLimiar;
    float valor=correnteModoAC?l.ac:fabsf(l.dc);
    int candidato=valor>=limite?1:valor<limite*.8f?0:-1;
    // Na banda de histerese mantem o estado ja confirmado.
    if(candidato<0){candidatoCorrente=-1;confirmacoesCorrente=0;return;}
    if(candidato!=candidatoCorrente){candidatoCorrente=candidato;confirmacoesCorrente=0;}
    if(confirmacoesCorrente<3)++confirmacoesCorrente;
    if(confirmacoesCorrente>=3 && atividadeCorrente!=candidato){
        atividadeCorrente=candidato;atividadeCorrenteUTC=time(nullptr);
    }
}
// CORRENTE_LOGICA_END
const char *motivoCorrente(const LeituraCorrente &l,uint32_t agora) {
    if(!sensorTarefaOk)return "falha_tarefa";
    if(l.calibrando)return "calibrando_sem_corrente";
    if(l.erroZero)return "calibracao_rejeitada_tensao_ou_amostragem";
    if(!l.calibrado)return "calibre_sem_corrente";
    if(!l.sequencia || agora-l.instante>=SENSOR_OBSOLETO_MS)return "leitura_antiga";
    if(l.saturado)return "sinal_fora_faixa";
    if(!correnteValida(l,agora))return "amostragem_irregular";
    return atividadeCorrente<0?"confirmando_janelas":"medicao_disponivel";
}
void atualizarCorrente(uint32_t agora) {
    if(CONSOLE.available()){char c=CONSOLE.read();if((c=='z'||c=='Z')&&sensorTarefaOk)solicitarCalibracaoCorrente();}
    LeituraCorrente l=copiarCorrente();
    salvarCalibracaoCorrente(l);
    agora=millis(); // A tarefa pode publicar uma janela entre a chamada e a copia.
    atualizarAtividadeCorrente(l,agora);
    static uint32_t ultimo=0;
    if(agora-ultimo>=5000){
        ultimo=agora;
        CONSOLE.printf("[CORRENTE] AC=%.2fA DC=%.2fA %s | %s | %.0fHz atrasos=%u idade=%lums descartadas=%lu\n",
            l.ac,l.dc,nomeConsumo(atividadeCorrente),motivoCorrente(l,agora),l.hz,l.atrasos,
            (unsigned long)(agora-l.instante),(unsigned long)l.descartadas);
    }
}
void adicionarCorrenteJSON(cJSON *j) {
    LeituraCorrente l=copiarCorrente();uint32_t agora=millis();
    cJSON *c=cJSON_AddObjectToObject(j,"corrente");if(!c)return;
    cJSON_AddNumberToObject(c,"gpio",PIN_SENSOR);
    cJSON_AddBoolToObject(c,"valida",correnteValida(l,agora));
    cJSON_AddBoolToObject(c,"calibrando",l.calibrando);
    cJSON_AddStringToObject(c,"estado",nomeConsumo(correnteValida(l,agora)?atividadeCorrente:-1));
    cJSON_AddStringToObject(c,"motivo",motivoCorrente(l,agora));
    cJSON_AddStringToObject(c,"modo",correnteModoAC?"ac":"dc");
    cJSON_AddNumberToObject(c,"limiar_a",correnteLimiar);
    cJSON_AddNumberToObject(c,"limiar_efetivo_a",correnteModoAC?fmaxf(correnteLimiar,2*l.ruidoZero):correnteLimiar);
    cJSON_AddNumberToObject(c,"mv",l.mv);cJSON_AddNumberToObject(c,"zero_mv",l.zero);
    cJSON_AddNumberToObject(c,"ruido_a",l.ruidoZero);cJSON_AddNumberToObject(c,"ac_a",l.ac);
    cJSON_AddNumberToObject(c,"dc_a",l.dc);cJSON_AddNumberToObject(c,"total_a",l.total);
    cJSON_AddNumberToObject(c,"hz",l.hz);cJSON_AddNumberToObject(c,"atrasos",l.atrasos);
    cJSON_AddNumberToObject(c,"maior_intervalo_us",l.maiorIntervaloUs);
    cJSON_AddNumberToObject(c,"idade_ms",agora-l.instante);
    cJSON_AddNumberToObject(c,"sequencia",l.sequencia);
    cJSON_AddNumberToObject(c,"janelas_descartadas",l.descartadas);
    cJSON_AddBoolToObject(c,"calibracao_salva",l.calibracaoId && l.calibracaoId==calibracaoSalvaId);
    cJSON_AddBoolToObject(c,"falha_salvar_calibracao",falhaSalvarCalibracao);
}
void servirCorrente(){
    if(!autorizar())return;
    cJSON *j=cJSON_CreateObject();if(!j){servidor.send(503);return;}
    adicionarCorrenteJSON(j);
    char *body=cJSON_PrintUnformatted(j);cJSON_Delete(j);
    if(!body){servidor.send(503);return;}
    servidor.sendHeader("Cache-Control","no-store");servidor.send(200,"application/json",body);free(body);
}
void configurarCorrente() {
    if(!autorizar(true))return;
    String modo=servidor.arg("modo"),valor=servidor.arg("limiar");char *fim=nullptr;
    float limite=strtof(valor.c_str(),&fim);
    if((modo!="ac"&&modo!="dc")||valor.isEmpty()||*fim||!isfinite(limite)||limite<.1f||limite>200){
        servidor.send(400,"text/plain","Use modo ac/dc e limiar de 0.1 a 200 A.");return;
    }
    if(!nvsOK){servidor.send(503,"text/plain","Memoria de configuracao indisponivel.");return;}
    if(!preferencias.putBool("sensor_ac",modo=="ac")||preferencias.putFloat("sensor_lim",limite)!=sizeof(float)){
        servidor.send(500,"text/plain","Falha ao persistir configuracao. Confira apos reiniciar.");return;
    }
    correnteModoAC=modo=="ac";correnteLimiar=limite;
    atividadeCorrente=candidatoCorrente=-1;confirmacoesCorrente=0;
    servidor.send(200,"text/plain","Modo e limiar salvos. Aguarde tres janelas novas.");
}
void anexarCorrenteTelegram(AvisoTelegram &a,uint32_t agora) {
    LeituraCorrente l=copiarCorrente();
    agora=millis();
    size_t n=strlen(a.texto);
    if(!telegramFormatoTeste){
        if(correnteValida(l,agora))
            snprintf(a.texto+n,sizeof(a.texto)-n,"\nCorrente %s: %.2f A (na preparacao do aviso).",correnteModoAC?"AC RMS":"DC",correnteModoAC?l.ac:l.dc);
        else snprintf(a.texto+n,sizeof(a.texto)-n,"\nCorrente: indisponivel (%s).",motivoCorrente(l,agora));
        return;
    }
    if(correnteValida(l,agora))
        snprintf(a.texto+n,sizeof(a.texto)-n,"\nCircuito: %s\nCorrente %s: %.2f A; janela de %u ms atras.\nMedicao eletrica proxima ao aviso, nao sincronizada com a foto.",
            nomeConsumo(a.consumo),correnteModoAC?"AC RMS":"DC",correnteModoAC?l.ac:l.dc,agora-l.instante);
    else snprintf(a.texto+n,sizeof(a.texto)-n,"\nCircuito: inconclusivo (%s).",motivoCorrente(l,agora));
}

// Historico persistente e exportacao paginada.
// HIST_CORE_BEGIN: formato e calendario testados no computador.
uint32_t utcHistorico(){
    time_t t=time(nullptr);
    return t>=1704067200 && int64_t(t)<=4102444799LL?uint32_t(t):0;
}
uint32_t crcHistorico(const RegistroHistorico &r) {
    uint32_t crc=0xffffffffu;
    auto p=(const uint8_t*)&r;
    for(size_t i=0;i<offsetof(RegistroHistorico,crc);++i){
        crc^=p[i];for(int j=0;j<8;++j)crc=(crc>>1)^(0xedb88320u&-(crc&1));
    }
    return ~crc;
}
bool registroHistoricoValido(const RegistroHistorico &r){
    return r.seq && r.tipo>=HIST_BOOT && r.tipo<=HIST_DURACAO_CONSUMO &&
        r.ocupacao<=2 && r.consumo<=2 && r.crc==crcHistorico(r);
}
int32_t diaHistorico(uint32_t utc){return (int64_t(utc)-10800)/86400;}
bool dataHistorico(const char *s,int32_t &dia) {
    if(strlen(s)!=10||s[4]!='-'||s[7]!='-')return false;
    for(int i=0;i<10;++i)if(i!=4&&i!=7&&(s[i]<'0'||s[i]>'9'))return false;
    int y=atoi(s),m=atoi(s+5),d=atoi(s+8);
    if(y<2024||y>2100||m<1||m>12||d<1||d>31)return false;
    struct tm t{};t.tm_year=y-1900;t.tm_mon=m-1;t.tm_mday=d;
    time_t epoch=mktime(&t);struct tm v;gmtime_r(&epoch,&v);
    if(v.tm_year!=y-1900||v.tm_mon!=m-1||v.tm_mday!=d)return false;
    dia=epoch/86400;return true;
}
void nomeDiaHistorico(int32_t dia,char *saida,size_t n) {
    time_t t=int64_t(dia)*86400;struct tm v;gmtime_r(&t,&v);
    strftime(saida,n,"%Y-%m-%d",&v);
}
bool periodoHistorico(int32_t inicio,int32_t fim,int32_t hoje){
    return inicio<=fim && inicio>=hoje-int32_t(HIST_DIAS)+1 && fim<=hoje;
}
// HIST_CORE_END
bool nomeArquivoHistorico(const char *nome,int32_t &dia,bool &semData) {
    const char *base=strrchr(nome,'/');base=base?base+1:nome;
    size_t n=strlen(base);
    semData=n==13&&base[0]=='u'&&!strcmp(base+9,".bin");
    if(semData){for(int i=1;i<9;++i)if(!isxdigit(base[i]))return false;dia=0;return true;}
    if(n<14||strcmp(base+n-4,".bin"))return false;
    char data[11];memcpy(data,base,10);data[10]=0;
    if(!dataHistorico(data,dia))return false;
    if(n==14)return true;
    if(base[10]!='-')return false;
    for(size_t i=11;i<n-4;++i)if(!isalnum(base[i]))return false;
    return true;
}
bool montarHistorico() {
    if(LittleFS.begin(false,"/historico_fs",6,"spiffs"))return true;
    // Nunca formata uma particao que ja contem dados desconhecidos.
    auto p=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"spiffs");
    if(!p){histEtapa="particao_ausente";return false;}
    uint8_t bloco[512];
    for(size_t off=0;off<p->size;off+=sizeof(bloco)){
        size_t n=std::min(sizeof(bloco),size_t(p->size-off));
        if(esp_partition_read(p,off,bloco,n)!=ESP_OK){histEtapa="falha_leitura_particao";return false;}
        for(size_t i=0;i<n;++i)if(bloco[i]!=0xff){
            histEtapa="particao_existente_nao_montada";return false;
        }
        if(!(off%4096))vTaskDelay(1);
    }
    // Inicializacao autorizada somente se toda a particao estava apagada.
    if(!LittleFS.begin(true,"/historico_fs",6,"spiffs")){histEtapa="falha_formatacao";return false;}
    return true;
}
void atualizarEspacoHistorico(){
    histTotalFS=LittleFS.totalBytes();histUsadoFS=LittleFS.usedBytes();
    histLimite=std::min(size_t(HIST_LIMITE_BYTES),
        histTotalFS>HIST_RESERVA_FS?size_t(histTotalFS-HIST_RESERVA_FS):size_t(0));
}
void examinarHistorico(){
    histBytes=0;histRegistros=0;histSequencia=0;
    File dir=LittleFS.open("/historico_v1");if(!dir)return;
    File f;
    while((f=dir.openNextFile())){
        int32_t dia;bool semData;
        if(f.isDirectory()||!nomeArquivoHistorico(f.name(),dia,semData)){f.close();continue;}
        histBytes+=f.size();
        RegistroHistorico r;
        while(f.read((uint8_t*)&r,sizeof(r))==sizeof(r)){
            if(registroHistoricoValido(r)){++histRegistros;if(r.seq>histSequencia)histSequencia=r.seq;}
            else ++histCorrompidos;
            if(!(f.position()%4096))vTaskDelay(1);
        }
        if(f.size()%sizeof(r))++histCorrompidos;
        f.close();
    }
    dir.close();histUltimaSeqAnterior=histSequencia;atualizarEspacoHistorico();
}
void limparHistorico(int32_t hoje){
    File dir=LittleFS.open("/historico_v1");if(!dir)return;
    File f;
    while((f=dir.openNextFile())){
        String caminho=f.path();int32_t dia;bool semData;
        size_t tamanho=f.size();bool arquivo=!f.isDirectory();f.close();
        if(!arquivo||!nomeArquivoHistorico(caminho.c_str(),dia,semData))continue;
        if(semData){
            // Sem UTC: data abaixo serve APENAS para retencao, nunca como hora do evento.
            char data[11];nomeDiaHistorico(hoje,data,sizeof(data));
            const char *base=strrchr(caminho.c_str(),'/');base=base?base+1:caminho.c_str();
            String destino=String("/historico_v1/")+data+"-"+base;
            if(!LittleFS.exists(destino)&&!LittleFS.rename(caminho,destino))++histFalhas;
        }else if(dia<hoje-int32_t(HIST_DIAS)+1){
            uint32_t validos=0;RegistroHistorico r;
            File antigo=LittleFS.open(caminho,"r");
            if(!antigo){++histFalhas;continue;}
            while(antigo.read((uint8_t*)&r,sizeof(r))==sizeof(r)){
                if(registroHistoricoValido(r))++validos;
                if(!(antigo.position()%4096))vTaskDelay(1);
            }
            antigo.close();
            if(LittleFS.remove(caminho)){
                histBytes-=tamanho;
                histRegistros=histRegistros>validos?uint32_t(histRegistros-validos):0;
            }else ++histFalhas;
        }
    }
    dir.close();atualizarEspacoHistorico();
}
bool gravarHistorico(RegistroHistorico r) {
    atualizarEspacoHistorico();
    if(histBytes+sizeof(r)>histLimite || histUsadoFS+HIST_RESERVA_FS>=histTotalFS){
        histEtapa="cheio_preservando_90_dias";return false;
    }
    if(histSequencia==UINT32_MAX){histEtapa="sequencia_esgotada";return false;}
    String caminho;
    if(r.utc){
        char data[11];nomeDiaHistorico(diaHistorico(r.utc),data,sizeof(data));
        caminho=String("/historico_v1/")+data+".bin";
    }else{
        char nome[56];uint32_t agora=utcHistorico();
        if(agora>=1704067200){
            char data[11];nomeDiaHistorico(diaHistorico(agora),data,sizeof(data));
            snprintf(nome,sizeof(nome),"/historico_v1/%s-u%08lx.bin",data,(unsigned long)histBoot);
        }else snprintf(nome,sizeof(nome),"/historico_v1/u%08lx.bin",(unsigned long)histBoot);
        caminho=nome;
    }
    // Preserva arquivo interrompido em segmento separado; nao anexa apos cauda parcial.
    if(caminho!=histArquivoAtual && LittleFS.exists(caminho)){
        File f=LittleFS.open(caminho,"r");bool integra=false;
        if(f){
            size_t n=f.size();RegistroHistorico ultimo;
            integra=n==0;
            if(n>=sizeof(ultimo)&&n%sizeof(ultimo)==0){
                f.seek(n-sizeof(ultimo));
                integra=f.read((uint8_t*)&ultimo,sizeof(ultimo))==sizeof(ultimo)&&registroHistoricoValido(ultimo);
            }
            f.close();
        }
        if(!integra){
            String copia=caminho.substring(0,caminho.length()-4)+"-x"+String(histBoot,HEX)+".bin";
            // Undated cauda e mantida; nesse caso sinaliza falha em vez de apagar.
            if(!r.utc||LittleFS.exists(copia)||!LittleFS.rename(caminho,copia)){
                histEtapa="cauda_corrompida";return false;
            }
        }
    }
    r.seq=histSequencia+1;
    if(r.tipo==HIST_BOOT)r.contexto=histUltimaSeqAnterior;
    r.crc=crcHistorico(r);
    File f=LittleFS.open(caminho,"a");
    if(!f){histEtapa="falha_abrir_arquivo";return false;}
    size_t antes=f.size(),n=f.write((const uint8_t*)&r,sizeof(r));f.flush();
    size_t depois=f.size();f.close();
    if(depois>antes)histBytes+=depois-antes;
    if(n!=sizeof(r)||depois!=antes+sizeof(r)){
        histArquivoAtual="";histEtapa="falha_gravacao";return false;
    }
    histArquivoAtual=caminho;histSequencia=r.seq;++histRegistros;
    histEtapa="gravando";return true;
}
void tarefaHistorico(void *) {
    if(!montarHistorico()){
        CONSOLE.printf("[HISTORICO] %s\n",histEtapa.load());
        vTaskDelete(nullptr);return;
    }
    if(!LittleFS.exists("/historico_v1")&&!LittleFS.mkdir("/historico_v1")){
        histEtapa="falha_diretorio";vTaskDelete(nullptr);return;
    }
    examinarHistorico();histPronto=true;histEtapa="pronto";
    CONSOLE.printf("[HISTORICO] pronto | registros=%lu | bytes=%lu | limite=%lu | retencao=90 dias UTC-3\n",
        (unsigned long)histRegistros.load(),(unsigned long)histBytes.load(),(unsigned long)histLimite.load());
    int32_t ultimoDia=0;uint32_t perdasRegistradas=0;
    for(;;){
        uint32_t utc=utcHistorico();
        int32_t hoje=utc>=1704067200?diaHistorico(utc):0;
        if(hoje && hoje!=ultimoDia && xSemaphoreTake(mutexHistorico,pdMS_TO_TICKS(20))==pdTRUE){
            limparHistorico(hoje);ultimoDia=hoje;histArquivoAtual="";xSemaphoreGive(mutexHistorico);
        }
        RegistroHistorico r;
        if(xQueueReceive(filaHistorico,&r,pdMS_TO_TICKS(1000))!=pdTRUE)continue;
        if(xSemaphoreTake(mutexHistorico,pdMS_TO_TICKS(100))!=pdTRUE){++histPerdas;continue;}
        if(r.utc&&hoje&&diaHistorico(r.utc)<hoje-int32_t(HIST_DIAS)+1){++histPerdas;xSemaphoreGive(mutexHistorico);continue;}
        uint32_t perdas=histPerdas;
        if(perdas>perdasRegistradas){
            RegistroHistorico gap=r;gap.tipo=HIST_PERDA;gap.ocupacao=gap.consumo=0;gap.flags&=~3;
            gap.detalhe=perdas-perdasRegistradas;
            if(gravarHistorico(gap))perdasRegistradas=perdas;
        }
        if(!gravarHistorico(r)){++histPerdas;++histFalhas;}
        xSemaphoreGive(mutexHistorico);
    }
}
void iniciarHistorico(){
    carregarSessoes();
    mutexHistorico=xSemaphoreCreateMutex();filaHistorico=xQueueCreate(64,sizeof(RegistroHistorico));
    if(!mutexHistorico||!filaHistorico){histEtapa="sem_memoria";return;}
    histBoot=esp_random();if(!histBoot)histBoot=1;
    // ID persistente apenas uma escrita por boot; fallback aleatorio se NVS indisponivel.
    if(nvsOK){
        uint32_t n=preferencias.getUInt("hist_boot",0)+1;
        if(n && preferencias.putUInt("hist_boot",n)==sizeof(n))histBoot=n;
    }
    configTime(0,0,"pool.ntp.org","time.google.com");
    if(xTaskCreate(tarefaHistorico,"historico",6144,nullptr,1,nullptr)!=pdPASS){
        histEtapa="falha_tarefa";return;
    }
    RegistroHistorico r;r.tipo=HIST_BOOT;r.boot=histBoot;
    r.segundos=esp_timer_get_time()/1000000;r.detalhe=esp_reset_reason();
    r.utc=utcHistorico();if(r.utc)r.flags=4;
    if(xQueueSend(filaHistorico,&r,0)!=pdTRUE)++histPerdas;
}
bool enfileirarHistorico(RegistroHistorico r){
    if(!filaHistorico||xQueueSend(filaHistorico,&r,0)!=pdTRUE){++histPerdas;return false;}
    return true;
}
// SESSOES_NVS_BEGIN: uma gravacao por transicao/ancoragem UTC, nunca por segundo.
uint32_t crcSessoes(const SessoesSalvas &s){
    uint32_t c=2166136261u;const auto *p=(const uint8_t*)&s;
    for(size_t n=0;n<offsetof(SessoesSalvas,crc);++n){c^=p[n];c*=16777619u;}return c;
}
void carregarSessoes(){
    if(!nvsOK||preferencias.getBytesLength("sessoes_v1")!=sizeof(SessoesSalvas))return;
    SessoesSalvas s{};
    if(preferencias.getBytes("sessoes_v1",&s,sizeof(s))!=sizeof(s)||s.versao!=1||
       s.crc!=crcSessoes(s)||s.ocupacao.anterior>2||s.consumo.anterior>2){sessoesFalha=true;return;}
    intervaloOcupacao=s.ocupacao;intervaloConsumo=s.consumo;
    duracaoOcupacao=s.fimOcupacao;duracaoConsumo=s.fimConsumo;
    // Uptime nao atravessa reinicios. A recuperacao usa os horarios UTC salvos.
    intervaloOcupacao.bootInicio=intervaloConsumo.bootInicio=0;
    sessoesRecuperadas=true;
}
void salvarSessoes(){
    if(!sessoesPendentes)return;
    static uint32_t tentativa=0;
    if(sessoesFalha && millis()-tentativa<5000)return;
    tentativa=millis();SessoesSalvas s{};
    s.ocupacao=intervaloOcupacao;s.consumo=intervaloConsumo;
    s.fimOcupacao=duracaoOcupacao;s.fimConsumo=duracaoConsumo;s.crc=crcSessoes(s);
    bool ok=nvsOK&&preferencias.putBytes("sessoes_v1",&s,sizeof(s))==sizeof(s);
    sessoesFalha=!ok;if(ok)sessoesPendentes=false;
}
// SESSOES_NVS_END
// DURACOES_BEGIN: estado desconhecido nao encerra nem reinicia uma sessao.
uint32_t segundosIntervalo(const IntervaloObservado &i,uint32_t seg,uint32_t utc,uint32_t boot){
    if(i.bootInicio && i.bootInicio==boot)return seg>=i.inicio?seg-i.inicio:0;
    return i.inicioUTC && utc>=i.inicioUTC?utc-i.inicioUTC:0;
}
void atualizarIntervalo(IntervaloObservado &i,DuracaoEncerrada &d,uint8_t estado,
    const RegistroHistorico &base,uint8_t tipo,bool interromper) {
    (void)interromper; // Configuracao/perda de sinal nao e mudanca fisica de estado.
    if(!estado)return;
    if(i.anterior==2 && !i.inicioUTC && base.utc && i.bootInicio==base.boot){
        uint32_t decorrido=base.segundos-i.inicio;
        if(base.utc>=decorrido){i.inicioUTC=base.utc-decorrido;sessoesPendentes=true;}
    }
    // Depois de reboot, nao inventar fim/duracao antes de sincronizar o relogio.
    if(i.anterior==2 && i.bootInicio!=base.boot && !base.utc)return;
    if(i.anterior==2 && estado==1){
        RegistroHistorico r=base;r.tipo=tipo;r.ocupacao=r.consumo=0;r.flags&=~3;
        r.flags&=~4;if(r.utc)r.flags|=4;
        const bool parcial=i.parcial || !i.inicioUTC || (base.utc && base.utc<i.inicioUTC);
        if(parcial)r.flags|=16;
        r.detalhe=segundosIntervalo(i,base.segundos,base.utc,base.boot);r.contexto=i.inicioUTC;
        d.id++;if(!d.id)d.id=1;
        d.inicioUTC=i.inicioUTC;d.fimUTC=r.utc;d.segundos=r.detalhe;d.parcial=parcial;
        d.valida=(i.bootInicio && i.bootInicio==base.boot) || (i.inicioUTC && base.utc>=i.inicioUTC);
        enfileirarHistorico(r);
    }
    if(estado==2 && i.anterior!=2){
        i.inicio=base.segundos;i.inicioUTC=base.utc;
        i.bootInicio=base.boot;i.parcial=i.anterior!=1;
    }
    if(estado!=i.anterior)sessoesPendentes=true;
    if(estado==2){i.ultimo=base.segundos;i.ultimoUTC=base.utc;}
    i.anterior=estado;
}
// DURACOES_END
void formatarTelegramPadrao(AvisoTelegram &a,const char *data) {
    auto duracao=[&a](bool ativo,const IntervaloObservado &i,const DuracaoEncerrada &d,uint32_t enviada,
                   char *texto,size_t tamanho,uint32_t &id){
        uint32_t segundos=0;bool parcial=false;const char *tipo="";
        if(ativo && i.anterior==2){
            uint32_t agoraUTC=utcHistorico();
            if(!i.bootInicio && (!i.inicioUTC || !agoraUTC)){
                snprintf(texto,tamanho,"indisponivel; aguardando horario de inicio");return;
            }
            uint32_t seg=esp_timer_get_time()/1000000,refUTC=agoraUTC;
            // A duracao corresponde ao horario do evento, nao ao atraso da fila.
            if(a.eventoUTC>=1700000000 && agoraUTC>=a.eventoUTC){
                uint32_t atraso=agoraUTC-uint32_t(a.eventoUTC);
                seg=atraso<=seg?seg-atraso:0;refUTC=uint32_t(a.eventoUTC);
            }
            if(i.inicioUTC && refUTC && refUTC<i.inicioUTC){snprintf(texto,tamanho,"indisponivel neste horario");return;}
            segundos=segundosIntervalo(i,seg,refUTC,histBoot);parcial=i.parcial;
        }
        else if(!ativo && d.id){
            if(!d.valida){snprintf(texto,tamanho,"indisponivel; inicio sem horario salvo");return;}
            segundos=d.segundos;parcial=d.parcial;tipo="";id=d.id;
        }
        else{snprintf(texto,tamanho,"indisponivel");return;}
        snprintf(texto,tamanho,"%lu h %02lu min %02lu s%s%s",
            (unsigned long)(segundos/3600),(unsigned long)(segundos/60%60),
            (unsigned long)(segundos%60),tipo,parcial?" - inicio nao observado":"");
    };
    char ocupacao[100],consumo[100];
    duracao(a.estado==Estado::Ocupada,intervaloOcupacao,duracaoOcupacao,duracaoOcupacaoEnviada,ocupacao,sizeof(ocupacao),a.duracaoOcupacaoId);
    if(a.consumo<0)snprintf(consumo,sizeof(consumo),"indisponivel; sessao preservada");
    else duracao(a.consumo==1,intervaloConsumo,duracaoConsumo,duracaoConsumoEnviada,consumo,sizeof(consumo),a.duracaoConsumoId);
    const char *circuito=a.consumo==1?"Carregando":a.consumo==0?"Abaixo do limiar":"Indisponivel";
    snprintf(a.texto,sizeof(a.texto),"%s\nVaga: %s\n%s: %s\nConsumo: %s\n%s: %s",
        data,nomeEstado(a.estado),a.estado==Estado::Livre?"Ultima ocupacao":"Duracao da ocupacao",ocupacao,
        circuito,a.consumo==0?"Ultimo carregamento":"Duracao do carregamento",consumo);
}
void anexarDuracoesTelegram(AvisoTelegram &a) {
    auto anexar=[&](const DuracaoEncerrada &d,uint32_t enviada,const char *nome,uint32_t &id){
        if(!d.id || d.id==enviada)return;
        char inicio[24]="sem horario",fim[24]="sem horario";
        auto hora=[](uint32_t utc,char *s,size_t n){if(!utc)return;
            time_t t=utc-10800;struct tm v;gmtime_r(&t,&v);strftime(s,n,"%d/%m %H:%M:%S",&v);};
        hora(d.inicioUTC,inicio,sizeof(inicio));hora(d.fimUTC,fim,sizeof(fim));
        char linha[210];snprintf(linha,sizeof(linha),
            "\n%s%s: %lu h %02lu min %02lu s\n%s a %s UTC-3",nome,
            d.parcial?" (trecho observado; parcial)":" - intervalo encerrado",
            (unsigned long)(d.segundos/3600),(unsigned long)(d.segundos/60%60),
            (unsigned long)(d.segundos%60),inicio,fim);
        size_t usado=strlen(a.texto),n=strlen(linha);
        if(usado+n<sizeof(a.texto)){memcpy(a.texto+usado,linha,n+1);id=d.id;}
    };
    anexar(duracaoOcupacao,duracaoOcupacaoEnviada,"Ocupacao",a.duracaoOcupacaoId);
    anexar(duracaoConsumo,duracaoConsumoEnviada,"Consumo",a.duracaoConsumoId);
}
void atualizarHistorico() {
    static uint32_t ultimaConsulta=0,ultimaContinuidade=0,ultimoUTC=0,ultimoSeg=0,contextoAnterior=0;
    static int32_t ultimoDia=0;
    static uint8_t mascaraAnterior=0,ocupacaoAnterior=0,consumoAnterior=0;
    uint32_t seg=esp_timer_get_time()/1000000;if(seg==ultimaConsulta)return;ultimaConsulta=seg;
    if(histExport.arquivos&&millis()-histExport.ativoEm>=300000){
        free(histExport.arquivos);histExport=ExportacaoHistorico{};
    }
    Situacao s;if(xSemaphoreTake(mutexDados,0)!=pdTRUE)return;s=situacao;xSemaphoreGive(mutexDados);
    auto l=copiarCorrente();uint32_t agora=millis();
    bool visual=s.amostraValida&&s.quadro&&agora-s.recebidoEm<=OBSOLETO_MS&&
        agora-s.diferenteEm<=OBSOLETO_MS&&WiFi.status()==WL_CONNECTED;
    RegistroHistorico r;r.boot=histBoot;r.segundos=seg;
    uint32_t utc=utcHistorico();
    if(utc>=1704067200){r.utc=utc;r.flags|=4;}
    if(correnteModoAC)r.flags|=8;
    if(visual&&s.estado!=Estado::Inconclusiva){r.flags|=1;r.ocupacao=s.estado==Estado::Livre?1:2;}
    if(correnteValida(l,agora)&&atividadeCorrente>=0){r.flags|=2;r.consumo=atividadeCorrente?2:1;}
    uint32_t hash=2166136261u;
    auto somar=[&](const void *p,size_t n){auto b=(const uint8_t*)p;while(n--){hash^=*b++;hash*=16777619u;}};
    somar(&s.roi,sizeof(s.roi));somar(modelo::ID,strlen(modelo::ID));
    somar(CAMERA_HOST,strlen(CAMERA_HOST));somar(&correnteLimiar,sizeof(correnteLimiar));
    somar(&correnteModoAC,sizeof(correnteModoAC));r.contexto=hash;
    uint8_t mascara=r.flags&3;
    if(r.utc && (!ultimoUTC || llabs(int64_t(r.utc)-ultimoUTC-int64_t(seg-ultimoSeg))>5)){
        RegistroHistorico a=r;a.tipo=HIST_RELOGIO;a.ocupacao=a.consumo=0;a.flags&=~3;
        a.detalhe=ultimoUTC;enfileirarHistorico(a);
    }
    ultimoUTC=r.utc;ultimoSeg=seg;
    if(contextoAnterior && contextoAnterior!=hash){
        RegistroHistorico a=r;a.tipo=HIST_CONFIG;a.ocupacao=a.consumo=0;a.flags&=~3;
        a.detalhe=uint32_t(correnteLimiar*1000);enfileirarHistorico(a);
    }
    bool config=contextoAnterior!=hash;contextoAnterior=hash;
    const uint8_t antesOcupacao=intervaloOcupacao.anterior,antesConsumo=intervaloConsumo.anterior;
    // So estados conclusivos atualizam sessoes; falhas preservam inicio e estado.
    auto deteccao=[&](time_t instante){
        RegistroHistorico b=r;
        if(instante>=1700000000 && r.utc>=instante){
            uint32_t atraso=r.utc-uint32_t(instante);
            if(atraso<=r.segundos){b.utc=uint32_t(instante);b.segundos-=atraso;}
        }
        return b;
    };
    if(visual && strcmp(s.motivo,"confirmando_quadros")){
        RegistroHistorico b=r.ocupacao && r.ocupacao!=antesOcupacao?deteccao(s.instante):r;
        atualizarIntervalo(intervaloOcupacao,duracaoOcupacao,r.ocupacao,b,HIST_DURACAO_OCUPACAO,config);
    }
    RegistroHistorico b=r.consumo && r.consumo!=antesConsumo?deteccao(atividadeCorrenteUTC):r;
    atualizarIntervalo(intervaloConsumo,duracaoConsumo,r.consumo,b,HIST_DURACAO_CONSUMO,config);
    salvarSessoes();
    bool mudou=antesOcupacao!=intervaloOcupacao.anterior || antesConsumo!=intervaloConsumo.anterior;
    // Registro de estado guarda o ultimo estado confirmado; desconhecido nao vira transicao.
    r.ocupacao=intervaloOcupacao.anterior;r.consumo=intervaloConsumo.anterior;
    r.flags&=~3;if(r.ocupacao)r.flags|=1;if(r.consumo)r.flags|=2;
    mascara=r.flags&3;
    int32_t dia=r.utc?diaHistorico(r.utc):0;
    if(mascara && (mudou || seg-ultimaContinuidade>=HIST_CONTINUIDADE_S || dia!=ultimoDia)){
        r.tipo=mudou?HIST_ESTADO:dia!=ultimoDia?HIST_DIA:HIST_CONTINUIDADE;
        if(enfileirarHistorico(r))ultimaContinuidade=seg;
    }
    mascaraAnterior=mascara;ocupacaoAnterior=r.ocupacao;consumoAnterior=r.consumo;ultimoDia=dia;
}
void statusHistorico(cJSON *j){
    cJSON *h=cJSON_AddObjectToObject(j,"historico");if(!h)return;
    cJSON_AddStringToObject(h,"etapa",histEtapa.load());cJSON_AddBoolToObject(h,"pronto",histPronto);
    cJSON_AddBoolToObject(h,"sessoes_recuperadas",sessoesRecuperadas);
    cJSON_AddBoolToObject(h,"sessoes_pendentes",sessoesPendentes);
    cJSON_AddBoolToObject(h,"falha_salvar_sessoes",sessoesFalha);
    cJSON_AddNumberToObject(h,"ocupacao_inicio_utc",intervaloOcupacao.inicioUTC);
    cJSON_AddNumberToObject(h,"consumo_inicio_utc",intervaloConsumo.inicioUTC);
    cJSON_AddNumberToObject(h,"dias",HIST_DIAS);cJSON_AddNumberToObject(h,"registros",histRegistros);
    cJSON_AddNumberToObject(h,"bytes",histBytes);cJSON_AddNumberToObject(h,"limite_bytes",histLimite);
    cJSON_AddNumberToObject(h,"capacidade_bruta",histLimite/32);
    cJSON_AddNumberToObject(h,"perdidos_boot",histPerdas);cJSON_AddNumberToObject(h,"corrompidos",histCorrompidos);
    cJSON_AddNumberToObject(h,"falhas_boot",histFalhas);
    uint32_t t=utcHistorico();
    if(t>=1704067200){
        char primeiro[11],ultimo[11];int32_t d=diaHistorico(t);
        nomeDiaHistorico(d-89,primeiro,sizeof(primeiro));nomeDiaHistorico(d,ultimo,sizeof(ultimo));
        cJSON_AddStringToObject(h,"inicio",primeiro);cJSON_AddStringToObject(h,"fim",ultimo);
    }
}
void iniciarExportacaoHistorico(){
    if(!autorizar(true))return;
    uint32_t utc=utcHistorico();int32_t inicio,fim;
    if(utc<1704067200||!dataHistorico(servidor.arg("inicio").c_str(),inicio)||
        !dataHistorico(servidor.arg("fim").c_str(),fim)||!periodoHistorico(inicio,fim,diaHistorico(utc))){
        servidor.send(400,"text/plain","Escolha datas dentro dos ultimos 90 dias (UTC-3), incluindo hoje.");return;
    }
    if(!histPronto||xSemaphoreTake(mutexHistorico,pdMS_TO_TICKS(20))!=pdTRUE){
        servidor.send(503,"text/plain","Historico indisponivel; tente novamente.");return;
    }
    if(histExport.arquivos && millis()-histExport.ativoEm<300000){
        xSemaphoreGive(mutexHistorico);servidor.send(409,"text/plain","Outra exportacao em andamento. Aguarde ou cancele-a.");return;
    }
    free(histExport.arquivos);histExport=ExportacaoHistorico{};
    histExport.arquivos=(ArquivoHistorico*)heap_caps_calloc(HIST_EXPORT_ARQUIVOS,sizeof(ArquivoHistorico),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!histExport.arquivos){xSemaphoreGive(mutexHistorico);servidor.send(503,"text/plain","Memoria insuficiente para exportar.");return;}
    File dir=LittleFS.open("/historico_v1"),f;bool excedeu=false;
    while(dir && (f=dir.openNextFile())){
        int32_t dia;bool semData;
        if(!f.isDirectory()&&nomeArquivoHistorico(f.name(),dia,semData)&&!semData&&dia>=inicio&&dia<=fim){
            if(histExport.quantidade==HIST_EXPORT_ARQUIVOS){excedeu=true;f.close();break;}
            auto &a=histExport.arquivos[histExport.quantidade++];
            snprintf(a.nome,sizeof(a.nome),"%s",f.path());a.bytes=f.size();
        }
        f.close();
    }
    dir.close();
    std::sort(histExport.arquivos,histExport.arquivos+histExport.quantidade,
        [](const ArquivoHistorico &a,const ArquivoHistorico &b){return strcmp(a.nome,b.nome)<0;});
    snprintf(histExport.token,sizeof(histExport.token),"%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
    histExport.ultimaSeq=histSequencia;
    histExport.ativoEm=millis();xSemaphoreGive(mutexHistorico);
    if(excedeu){free(histExport.arquivos);histExport=ExportacaoHistorico{};servidor.send(413,"text/plain","Muitos segmentos. Exporte um periodo menor.");return;}
    String resposta=String("{\"token\":\"")+histExport.token+"\",\"arquivos\":"+histExport.quantidade+"}";
    servidor.send(200,"application/json",resposta);
}
void paginaExportacaoHistorico(){
    if(!autorizar())return;
    if(!histExport.arquivos||servidor.arg("sessao")!=histExport.token||millis()-histExport.ativoEm>300000){
        servidor.send(410,"text/plain","Exportacao expirada. Inicie novamente.");return;
    }
    String pos=servidor.arg("pos");char *fim;
    unsigned long arquivo=strtoul(pos.c_str(),&fim,10);
    if(fim==pos.c_str()||*fim!=':'){servidor.send(400);return;}
    const char *p=fim+1;unsigned long offset=strtoul(p,&fim,10);
    if(fim==p||*fim||arquivo>histExport.quantidade||offset%32||
       (arquivo<histExport.quantidade&&offset>histExport.arquivos[arquivo].bytes)){
        servidor.send(400);return;
    }
    if(xSemaphoreTake(mutexHistorico,pdMS_TO_TICKS(20))!=pdTRUE){servidor.send(503,"text/plain","Armazenamento ocupado.");return;}
    String csv;
    if(!csv.reserve(25000)){xSemaphoreGive(mutexHistorico);servidor.send(503,"text/plain","Memoria insuficiente.");return;}
    if(arquivo==0&&offset==0)csv="sequencia;utc;horario_utc_menos_3;boot;segundos_desde_boot;evento;ocupacao;consumo;modo_corrente;campos_validos;detalhe;contexto;dia_retencao;duracao_segundos;inicio_utc;parcial\r\n";
    const char *tipos[]={"","reinicio","estado","continuidade","relogio","configuracao","perda_registros","fim_observacao","continuidade_dia","duracao_ocupacao","duracao_consumo"};
    unsigned n=0;bool falhou=false;
    while(arquivo<histExport.quantidade&&n<HIST_EXPORT_REGISTROS){
        auto &a=histExport.arquivos[arquivo];File f=LittleFS.open(a.nome,"r");
        if(!f){falhou=true;break;}f.seek(offset);
        while(offset+32<=a.bytes&&n<HIST_EXPORT_REGISTROS){
            RegistroHistorico r;if(f.read((uint8_t*)&r,sizeof(r))!=sizeof(r)){falhou=true;break;}
            offset+=32;++n;
            char dia[11];memcpy(dia,strrchr(a.nome,'/')+1,10);dia[10]=0;
            if(!registroHistoricoValido(r)){
                csv+=";;;;;registro_corrompido;;;;;;;";csv+=dia;csv+=";;;\r\n";continue;
            }
            if(r.seq>histExport.ultimaSeq){falhou=true;break;}
            char hora[24]="",linha[256];
            if(r.utc){time_t t=r.utc-10800;struct tm v;gmtime_r(&t,&v);strftime(hora,sizeof(hora),"%Y-%m-%d %H:%M:%S",&v);}
            snprintf(linha,sizeof(linha),"%lu;%lu;%s;%lu;%lu;%s;%s;%s;%s;%u;%lu;%lu;%s",
                (unsigned long)r.seq,(unsigned long)r.utc,hora,(unsigned long)r.boot,(unsigned long)r.segundos,tipos[r.tipo],
                r.ocupacao==1?"livre":r.ocupacao==2?"ocupada":"",
                r.consumo==1?"abaixo_do_limiar":r.consumo==2?"consumo_detectado":"",
                (r.tipo==HIST_ESTADO||r.tipo==HIST_CONTINUIDADE||r.tipo==HIST_DIA||r.tipo==HIST_CONFIG||r.tipo==HIST_DURACAO_CONSUMO)?(r.flags&8?"ac":"dc"):"",
                r.flags&3,(unsigned long)r.detalhe,(unsigned long)r.contexto,dia);
            csv+=linha;
            if(r.tipo==HIST_DURACAO_OCUPACAO||r.tipo==HIST_DURACAO_CONSUMO){
                snprintf(linha,sizeof(linha),";%lu;%lu;%u\r\n",(unsigned long)r.detalhe,
                    (unsigned long)r.contexto,(r.flags&16)?1:0);csv+=linha;
            }else csv+=";;;\r\n";
        }
        f.close();if(falhou)break;
        if(offset+32>a.bytes){
            if(offset<a.bytes){csv+=";;;;;cauda_incompleta;;;;;;;;;;\r\n";}
            ++arquivo;offset=0;
        }
    }
    histExport.ativoEm=millis();xSemaphoreGive(mutexHistorico);
    if(falhou){servidor.send(409,"text/plain","Arquivo mudou ou expirou. Reinicie a exportacao.");return;}
    servidor.sendHeader("Cache-Control","no-store");
    servidor.sendHeader("X-Historico-Proximo",String(arquivo)+":"+offset);
    servidor.sendHeader("X-Historico-Fim",arquivo==histExport.quantidade?"1":"0");
    servidor.send(200,"text/csv; charset=utf-8",csv);
}
