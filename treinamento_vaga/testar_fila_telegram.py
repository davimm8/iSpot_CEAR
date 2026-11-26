"""Publicador, formatador e consumidor reais com fila/HTTP simulados."""
import os, subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
s=(root/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
def trecho(a,b): return s[s.index(a):s.index(b,s.index(a))]
defs=trecho('struct AvisoTelegram {','QueueHandle_t filaAvisos=')
defs+=trecho('struct DiagnosticoTelegram {','struct RespostaTelegram {')
defs+=trecho('struct IntervaloObservado {','IntervaloObservado intervaloOcupacao')
pub=trecho('void atualizarTelegramCNN(uint32_t agora) {','esp_err_t respostaTelegramCNN(')
worker=trecho('void tarefaTelegramCNN(void *) {','// SENSOR_AGENDAMENTO_BEGIN')
ack=trecho('void registrarAvisoTelegram(const AvisoTelegram &a) {','bool telegramConfigurado()')
duration=trecho('uint32_t segundosIntervalo(const IntervaloObservado &i,uint32_t seg,uint32_t utc,uint32_t boot){','void atualizarIntervalo(IntervaloObservado &i,DuracaoEncerrada &d,uint8_t estado,\n    const RegistroHistorico &base,uint8_t tipo,bool interromper) {')
fmt=trecho('void formatarTelegramPadrao(AvisoTelegram &a,const char *data) {','void atualizarHistorico() {')
stub=r'''
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <cassert>
#include <deque>
#include <vector>
#include <string>
#include <stdexcept>
#include <algorithm>
tm *gmtime_r(const time_t *t,tm *o){*o=*std::gmtime(t);return o;}
enum class Estado{Inconclusiva,Livre,Ocupada};
struct Roi{float x=0,y=0,w=1,h=1;};
struct Situacao{Roi roi;bool amostraValida=true;uint32_t quadro=1,geracao=1,recebidoEm=0,diferenteEm=0;size_t jpegBytes=4;time_t instante=1800000000;float probOcupada=.9;Estado estado=Estado::Livre;const char *motivo="CNN";} situacao;
'''
globals=r'''
std::atomic<bool> tgBloqueado{false};
std::atomic<int> tgUltimoResultado{0};
std::atomic<uint32_t> tgUltimoEvento{0},tgUltimoResultadoUTC{0},tgAguardarAte{0};
uint32_t histBoot=1;
std::atomic<unsigned> tgPendentes{0},tgRecusas{0},tgIncertos{0};
std::atomic<size_t> tgFotosBytes{0};
std::atomic<uint32_t> tgRevisao{0},tgConcluido{0},tgOk{0},tgErros{0},tgContextoEntregue{0},tgGeracaoEntregue{0};
std::atomic<int> tgEstadoEntregue{-1},tgConsumoEntregue{-2};
std::atomic<const char*> tgEtapa{"teste"},etapa{"captura"};
bool tgPronto=true,modeloOK=true,LIBERAR_CLASSIFICACAO=true,telegramFormatoTeste=false;
constexpr unsigned OBSOLETO_MS=30000,TG_ESTAVEL_MS=10000,TG_LIVRE_MS=60000,TG_INCONCLUSIVO_MS=120000,TG_FILA_MAX=4;
constexpr size_t JPEG_CAP=262144,TG_FOTOS_MAX=262144,TG_RESERVA_PSRAM=32768;
constexpr int pdTRUE=1,WL_CONNECTED=3,MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
int mutexDados=0,filaAvisos=0,atividadeCorrente=0;
time_t atividadeCorrenteUTC=1800000000;
uint32_t tick=0;unsigned falhasHTTP=0,chamadasHTTP=0;bool incerta=false,erroPermanente=false,semMemoria=false,filaFalha=false;
int wifiEstado=WL_CONNECTED;unsigned esperasWifi=0;
IntervaloObservado intervaloOcupacao,intervaloConsumo;
DuracaoEncerrada duracaoOcupacao,duracaoConsumo;
std::atomic<uint32_t> duracaoOcupacaoEnviada{0},duracaoConsumoEnviada{0};
std::deque<AvisoTelegram> fila;
std::vector<std::string> entregues;
uint8_t fotoPainel[4]={10,20,30,40};
namespace modelo{const char *ID="teste";}
struct{void println(const char*){}} CONSOLE;
struct{int status(){if(wifiEstado!=WL_CONNECTED&&++esperasWifi>2)wifiEstado=WL_CONNECTED;return wifiEstado;}} WiFi;
int xSemaphoreTake(int,int){return pdTRUE;}void xSemaphoreGive(int){}
size_t heap_caps_get_free_size(int){return semMemoria?0:1024*1024;}
void *heap_caps_malloc(size_t n,int){return malloc(n);}
int xQueueSend(int,const AvisoTelegram *a,int){if(filaFalha)return 0;fila.push_back(*a);return pdTRUE;}
int xQueueReceive(int,AvisoTelegram *a,int){if(fila.empty())throw std::runtime_error("fim");*a=fila.front();fila.pop_front();return pdTRUE;}
unsigned pdMS_TO_TICKS(unsigned t){return t;}
uint32_t millis(){return tick;}
int64_t esp_timer_get_time(){return int64_t(tick)*1000;}
uint32_t utcHistorico(){return 1800000000+tick/1000;}
void vTaskDelay(unsigned t){tick+=t;if(tgBloqueado)throw std::runtime_error("bloqueado");}
uint32_t contextoTelegram(const Roi&){return 123;}
const char *nomeEstado(Estado e){return e==Estado::Livre?"livre":e==Estado::Ocupada?"ocupada":"inconclusiva";}
void anexarCorrenteTelegram(AvisoTelegram&,uint32_t){}
const char *enfileirarTelegram(const Situacao&,bool,Estado,int,uint32_t);
void formatarTelegramPadrao(AvisoTelegram&,const char*);
void anexarDuracoesTelegram(AvisoTelegram&);
bool enviarTelegramCNN(const AvisoTelegram &a,bool &p,uint32_t &espera,bool &inc){
 ++chamadasHTTP;espera=5000;p=erroPermanente;inc=incerta;
 if(p||inc)return false;
 if(falhasHTTP){--falhasHTTP;return false;}
 entregues.push_back(a.texto);return true;
}
void drenar(){try{tarefaTelegramCNN(nullptr);}catch(const std::runtime_error&){} }
'''
# Declaracao anterior ao helper drenar.
globals=globals.replace('void drenar(){','void tarefaTelegramCNN(void*);\nvoid drenar(){')
tests=r'''
void passo(uint32_t t,Estado e,int consumo){tick=t;situacao.estado=e;if(consumo!=atividadeCorrente)atividadeCorrenteUTC=1800000000+t/1000;atividadeCorrente=consumo;situacao.instante=1800000000+t/1000;situacao.recebidoEm=situacao.diferenteEm=t;atualizarTelegramCNN(t);}
int main(){
 // Livre inicial; depois ocupada, livre e consumo. Nada foi transmitido ainda.
 passo(1000,Estado::Livre,0);passo(61000,Estado::Livre,0);assert(fila.size()==1);
 assert(fila.front().eventoUTC==1800000001); // Deteccao, 60 s antes da preparacao.
 std::string legendaInicial=fila.front().texto;
 auto fotoInicial=fila.front().foto;assert(fotoInicial[0]==10);fotoPainel[0]=99;
 passo(62000,Estado::Ocupada,0);passo(72000,Estado::Ocupada,0);assert(fila.size()==2);
 passo(73000,Estado::Livre,0);passo(133000,Estado::Livre,0);assert(fila.size()==3);
 passo(136000,Estado::Livre,1);assert(fila.size()==4);
 assert(fila.back().eventoUTC==1800000136); // Transicao eletrica, nao horario da vaga.
 assert(fotoInicial[0]==10&&fila[1].foto[0]==99); // Copias independentes.
 // Fila cheia recusa o novo, sem substituir os quatro eventos aceitos.
 passo(139000,Estado::Livre,0);assert(fila.size()==4&&tgRecusas==1);
 // Revisao, formato e idade mudam; os avisos continuam preservados e em ordem.
 tgRevisao+=100;telegramFormatoTeste=true;tick+=120000;wifiEstado=0;
 falhasHTTP=3;drenar();
 assert(entregues.size()==4&&tgPendentes==0&&tgFotosBytes==0);
 assert(entregues.front()==legendaInicial); // Espera, novas imagens e retries nao alteram horario.
 assert(entregues[0].find("Vaga: livre")!=std::string::npos);
 assert(entregues[1].find("Vaga: ocupada")!=std::string::npos);
 assert(entregues[2].find("Consumo: Abaixo do limiar")!=std::string::npos);
 assert(entregues[3].find("Consumo: Carregando")!=std::string::npos);
 // Estado recusado continua diferente do ultimo aceito; pode entrar apos liberar espaco.
 passo(tick+3000,Estado::Livre,0);assert(fila.size()==1);drenar();
 // Manual usa o mesmo construtor, sem modificar a deduplicacao automatica.
 assert(!enfileirarTelegram(situacao,true,Estado::Livre,0,tick));assert(fila.size()==1);
 passo(tick+3000,Estado::Livre,0);assert(fila.size()==1);drenar();
 // Teste aceita inconclusiva depois de 120 s e pode recuperar a mesma livre.
 passo(tick+3000,Estado::Inconclusiva,0);uint32_t inicio=tick;
 passo(inicio+119999,Estado::Inconclusiva,1);assert(fila.empty());
 passo(inicio+120000,Estado::Inconclusiva,0);assert(fila.size()==1);drenar();
 telegramFormatoTeste=false;passo(tick+3000,Estado::Inconclusiva,0);assert(fila.empty());
 // Sem PSRAM ou falha na fila nao vaza reserva nem memoria contabilizada.
 semMemoria=true;assert(enfileirarTelegram(situacao,true,Estado::Livre,0,tick));semMemoria=false;
 filaFalha=true;assert(enfileirarTelegram(situacao,true,Estado::Livre,0,tick));filaFalha=false;
 assert(tgPendentes==0&&tgFotosBytes==0);
 // Entrega incerta nao e repetida; indicador separado de sucesso.
 assert(!enfileirarTelegram(situacao,true,Estado::Livre,0,tick));incerta=true;
 auto ok=tgOk.load();drenar();assert(tgIncertos==1&&tgOk==ok&&tgPendentes==0);incerta=false;
 // Formato padrao exato, duracoes em seus lugares.
 AvisoTelegram a;a.estado=Estado::Ocupada;a.consumo=1;tick=3661000;
 intervaloOcupacao.anterior=2;intervaloOcupacao.inicio=0;intervaloOcupacao.ultimo=3661;intervaloOcupacao.parcial=false;
 intervaloConsumo.anterior=2;intervaloConsumo.inicio=3601;intervaloConsumo.ultimo=60;intervaloConsumo.parcial=false;
 intervaloOcupacao.bootInicio=intervaloConsumo.bootInicio=1;
 duracaoOcupacao.id=9;duracaoOcupacao.segundos=12; // Trecho antigo nao substitui sessao ativa.
 formatarTelegramPadrao(a,"11/11/2026 10:00:00 UTC-3");
 assert(!strcmp(a.texto,"11/11/2026 10:00:00 UTC-3\nVaga: ocupada\nDuracao da ocupacao: 1 h 01 min 01 s\nConsumo: Carregando\nDuracao do carregamento: 0 h 01 min 00 s"));
 // Erro permanente preserva evento em voo; nao drena o seguinte.
 assert(!enfileirarTelegram(situacao,true,Estado::Livre,0,tick));
 assert(!enfileirarTelegram(situacao,true,Estado::Ocupada,1,tick));erroPermanente=true;
 drenar();assert(tgBloqueado&&tgPendentes==2&&fila.size()==1);
 puts("OK: FIFO, fotos independentes, mudanca durante pendencia, sem expiracao, retry, limites, manual, formatos e bloqueio.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    cpp=Path(d)/'fila.cpp';exe=Path(d)/'fila.exe'
    cpp.write_text(stub+defs+globals+ack+duration+fmt+pub+worker+tests,encoding='utf-8')
    subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',str(cpp),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
