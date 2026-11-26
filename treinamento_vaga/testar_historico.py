"""Executa calendario/CRC/retencao/escrita/seleção reais, com flash e hardware simulados."""
import os
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
src=(root/"arduino/MonitorVagaCNN/MonitorVagaCNN.ino").read_text(encoding="utf-8")
defs=src[src.index("constexpr uint32_t HIST_DIAS"):src.index("struct ArquivoHistorico")]
core=src.split("// HIST_CORE_BEGIN:",1)[1].split("\n",1)[1].split("// HIST_CORE_END",1)[0]
names=src[src.index("bool nomeArquivoHistorico(const char *nome,int32_t &dia,bool &semData) {"):src.index("bool montarHistorico() {")]
disk=src[src.index("void atualizarEspacoHistorico(){"):src.index("void tarefaHistorico(void *) {")]
producer=src[src.index("void atualizarHistorico() {"):src.index("void statusHistorico(cJSON *j){")]
nvs=src.split('// SESSOES_NVS_BEGIN:',1)[1].split('\n',1)[1].split('// SESSOES_NVS_END',1)[0]
intervals=src.split('// DURACOES_BEGIN:',1)[1].split('\n',1)[1].split('// DURACOES_END',1)[0]
stub=r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <cctype>
using std::size_t;
int64_t nowUtc=1800000000;
uint32_t secondsNow=1;
time_t mockTime(time_t*){return nowUtc;}
#ifdef _WIN32
tm *gmtime_r(const time_t *t,tm *out){*out=*std::gmtime(t);return out;}
#endif
struct String:std::string {
 using std::string::string;
 String(const std::string&s):std::string(s){}
 String(uint32_t n,int){char b[16];snprintf(b,16,"%x",n);assign(b);}
 String substring(size_t a,size_t b)const{return substr(a,b-a);}
};
const int HEX=16;
struct File {
 std::shared_ptr<std::vector<uint8_t>> data;
 std::string pathName;size_t pos=0,dirPos=0;bool directory=false,valid=false;
 std::vector<std::string> entries;
 operator bool()const{return valid;}
 bool isDirectory()const{return directory;}
 size_t size()const{return data?data->size():0;}
 const char*path()const{return pathName.c_str();}
 const char*name()const{return pathName.c_str();}
 size_t position()const{return pos;}
 bool seek(size_t p){pos=p;return p<=size();}
 size_t read(uint8_t*b,size_t n){size_t take=std::min(n,size()-std::min(pos,size()));if(take)memcpy(b,data->data()+pos,take);pos+=take;return take;}
 size_t write(const uint8_t*b,size_t n){data->insert(data->end(),b,b+n);pos=data->size();return n;}
 void flush(){}void close(){valid=false;}
 File openNextFile();
};
struct MockFS {
 std::map<std::string,std::shared_ptr<std::vector<uint8_t>>> files;
 size_t totalBytes(){return 1536*1024;}
 size_t usedBytes(){size_t n=0;for(auto &f:files)n+=f.second->size();return n;}
 bool exists(const String&p){return files.count(p);}
 bool remove(const String&p){return files.erase(p);}
 bool rename(const String&a,const String&b){if(!files.count(a)||files.count(b))return false;files[b]=files[a];files.erase(a);return true;}
 File open(const String&p,const char *mode="r"){
   File f;f.pathName=p;
   if(p=="/historico_v1"){f.directory=f.valid=true;for(auto &a:files)f.entries.push_back(a.first);return f;}
   if(mode[0]=='a'&&!files.count(p))files[p]=std::make_shared<std::vector<uint8_t>>();
   if(files.count(p)){f.data=files[p];f.valid=true;if(mode[0]=='a')f.pos=f.size();}
   return f;
 }
} LittleFS;
File File::openNextFile(){if(dirPos>=entries.size())return {};return LittleFS.open(entries[dirPos++]);}
void vTaskDelay(int){}
uint32_t millis(){return secondsNow*1000;}
int64_t esp_timer_get_time(){return int64_t(secondsNow)*1000000;}
'''
globals_=r'''
std::atomic<uint32_t> histBytes=0,histRegistros=0,histCorrompidos=0,histFalhas=0,histTotalFS=0,histUsadoFS=0,histLimite=0;
std::atomic<const char*> histEtapa="teste";
uint32_t histBoot=10,histSequencia=0,histUltimaSeqAnterior=0;
String histArquivoAtual;
bool histPronto=true,nvsOK=true;
struct Prefs {
 std::vector<uint8_t> bytes; bool falhar=false;
 size_t getBytesLength(const char*){return bytes.size();}
 size_t getBytes(const char*,void*p,size_t n){if(n!=bytes.size())return 0;memcpy(p,bytes.data(),n);return n;}
 size_t putBytes(const char*,const void*p,size_t n){if(falhar)return 0;bytes.assign((const uint8_t*)p,(const uint8_t*)p+n);return n;}
} preferencias;
struct {void* arquivos=nullptr;uint32_t ativoEm=0;} histExport;
using ExportacaoHistorico=decltype(histExport);
int mutexDados=0;constexpr int pdTRUE=1,WL_CONNECTED=3;
constexpr uint32_t OBSOLETO_MS=30000,HIST_DUMMY=0;
enum class Estado {Inconclusiva,Livre,Ocupada};
struct Roi {float x=0,y=0,w=1,h=1;};
struct Situacao {bool amostraValida=true;time_t instante=0;uint32_t quadro=1,recebidoEm=1000,diferenteEm=1000;Estado estado=Estado::Inconclusiva;Roi roi;const char *motivo="CNN";} situacao;
time_t atividadeCorrenteUTC=0;
struct Leitura {bool valida=false;} leitura;
Leitura copiarCorrente(){return leitura;}
bool correnteValida(Leitura l,uint32_t){return l.valida;}
bool correnteModoAC=true;float correnteLimiar=1;int atividadeCorrente=-1;
namespace modelo{const char*ID="teste";}
const char*CAMERA_HOST="camera";
struct {int status(){return WL_CONNECTED;}}WiFi;
int xSemaphoreTake(int,int){return pdTRUE;}void xSemaphoreGive(int){}
std::vector<RegistroHistorico> events;
bool enfileirarHistorico(RegistroHistorico r){events.push_back(r);return true;}
'''
tests=r'''
void step(uint32_t seg){
 secondsNow=seg;nowUtc=1800000000+seg;
 situacao.recebidoEm=situacao.diferenteEm=millis();
 atualizarHistorico();
}
int main(){
 setenv("TZ","UTC0",1);tzset();
 nowUtc=-1;assert(utcHistorico()==0);
 nowUtc=0;assert(utcHistorico()==0);
 nowUtc=4294967295LL;assert(utcHistorico()==0);
 nowUtc=1800000000;assert(utcHistorico()==1800000000);
 int32_t hoje,inicio;
 assert(dataHistorico("2026-11-03",hoje));
 assert(dataHistorico("2024-02-29",inicio));
 assert(!dataHistorico("2025-02-29",inicio));
 assert(!dataHistorico("2026-11-31",inicio));
 assert(!dataHistorico("2026-1-03",inicio));
 assert(periodoHistorico(hoje-89,hoje,hoje));
 assert(!periodoHistorico(hoje-90,hoje,hoje));
 assert(diaHistorico(uint32_t(hoje*86400+10800))==hoje);
 assert(diaHistorico(uint32_t(hoje*86400+10799))==hoje-1);
 RegistroHistorico r;r.seq=1;r.tipo=HIST_ESTADO;r.ocupacao=2;r.flags=1;r.crc=crcHistorico(r);
 assert(registroHistoricoValido(r));r.ocupacao=1;assert(!registroHistoricoValido(r));
 r.utc=uint32_t(hoje*86400+10800);r.boot=histBoot;
 assert(gravarHistorico(r));assert(histBytes==32&&histSequencia==1);
 auto nome=histArquivoAtual;auto f=LittleFS.open(nome,"a");uint8_t cauda[3]={1,2,3};f.write(cauda,3);f.close();
 histArquivoAtual="";examinarHistorico();assert(histCorrompidos==1&&histSequencia==1);
 assert(gravarHistorico(r));assert(histSequencia==2);
 assert(LittleFS.files.size()==2); // Cauda preservada em segmento separado.
 size_t antes=LittleFS.files.size();histBytes=HIST_LIMITE_BYTES;
 assert(!gravarHistorico(r));assert(LittleFS.files.size()==antes);
 // Retencao: dia 1 sai no dia 91; os 90 dias recentes permanecem.
 char data[11];nomeDiaHistorico(hoje-90,data,sizeof(data));
 auto velho=String("/historico_v1/")+data+".bin";
 LittleFS.open(velho,"a").write((uint8_t*)&r,32);
 nomeDiaHistorico(hoje-89,data,sizeof(data));auto limite=String("/historico_v1/")+data+".bin";
 LittleFS.open(limite,"a").write((uint8_t*)&r,32);
 LittleFS.open("/historico_v1/u000000ff.bin","a").write((uint8_t*)&r,32);
 examinarHistorico();limparHistorico(hoje);
 assert(!LittleFS.exists(velho)&&LittleFS.exists(limite));
 assert(LittleFS.exists("/historico_v1/2026-11-03-u000000ff.bin"));
 // Inconclusivo nao vira mudanca; mesmas sessoes atravessam falhas.
 step(1);step(2);step(400);
 for(auto &e:events)assert(e.tipo!=HIST_ESTADO&&e.tipo!=HIST_CONTINUIDADE);
 events.clear();situacao.estado=Estado::Livre;leitura.valida=true;atividadeCorrente=0;step(401);
 situacao.estado=Estado::Ocupada;step(410);atividadeCorrente=1;step(420);
 auto inicioSessao=intervaloOcupacao.inicioUTC;events.clear();
 situacao.estado=Estado::Inconclusiva;leitura.valida=false;step(430);step(450);
 assert(intervaloOcupacao.anterior==2&&intervaloConsumo.anterior==2&&events.empty());
 situacao.estado=Estado::Ocupada;leitura.valida=true;step(470);
 assert(intervaloOcupacao.inicioUTC==inicioSessao&&events.empty());
 atividadeCorrente=0;step(500);assert(duracaoConsumo.segundos==80);
 assert(intervaloOcupacao.anterior==2);situacao.estado=Estado::Livre;step(600);
 assert(duracaoOcupacao.segundos==190&&!duracaoOcupacao.parcial);
 // Timestamps monotonicos durante um boot resistem a ajuste do relogio.
 IntervaloObservado i;DuracaoEncerrada d;RegistroHistorico b;b.boot=1;b.utc=1800000000;b.segundos=10;
 atualizarIntervalo(i,d,1,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=20;b.utc+=10;atualizarIntervalo(i,d,2,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=80;b.utc+=3600;atualizarIntervalo(i,d,1,b,HIST_DURACAO_OCUPACAO,false);
 assert(d.segundos==60&&!d.parcial&&d.id==1);
 b.segundos=100;atualizarIntervalo(i,d,2,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=200;atualizarIntervalo(i,d,0,b,HIST_DURACAO_OCUPACAO,true);
 assert(i.anterior==2&&d.id==1);
 b.segundos=340;atualizarIntervalo(i,d,1,b,HIST_DURACAO_OCUPACAO,false);
 assert(d.segundos==240&&!d.parcial);
 // Recupera sessoes, aguarda NTP e contabiliza o tempo entre boots.
 situacao.estado=Estado::Ocupada;atividadeCorrente=1;step(700);
 auto inicioO=intervaloOcupacao.inicioUTC;
 salvarSessoes();assert(!sessoesPendentes&&!preferencias.bytes.empty());
 intervaloOcupacao={};intervaloConsumo={};carregarSessoes();
 assert(sessoesRecuperadas&&intervaloOcupacao.inicioUTC==inicioO&&intervaloOcupacao.bootInicio==0);
 b.boot=11;b.segundos=5;b.utc=0;
 atualizarIntervalo(intervaloOcupacao,duracaoOcupacao,1,b,HIST_DURACAO_OCUPACAO,false);
 assert(intervaloOcupacao.anterior==2);
 b.utc=inicioO+3600;atualizarIntervalo(intervaloOcupacao,duracaoOcupacao,1,b,HIST_DURACAO_OCUPACAO,false);
 assert(duracaoOcupacao.segundos==3600&&intervaloOcupacao.anterior==1);
 // CRC rejeita snapshot corrompido; falha de escrita permanece pendente.
 preferencias.bytes.back()^=1;sessoesRecuperadas=false;carregarSessoes();assert(!sessoesRecuperadas&&sessoesFalha);
 secondsNow+=10;preferencias.falhar=true;sessoesPendentes=true;salvarSessoes();assert(sessoesPendentes&&sessoesFalha);
 secondsNow+=10;preferencias.falhar=false;salvarSessoes();assert(!sessoesPendentes&&!sessoesFalha);
 puts("OK: retencao, CRC, sessoes independentes, falhas sem transicao, NVS, reboot e duracoes.");
}
'''
# Clock control only in firmware snippets; libc calendar routines stay real.
pieces=(defs+core+names+disk+producer).replace("time(nullptr)","mockTime(nullptr)")
# Functions need globals declared after record type but before implementation.
body=stub+defs+globals_+(core+names+disk+nvs+intervals+producer).replace("time(nullptr)","mockTime(nullptr)")+tests
if os.name=="nt":
    body=body.replace('setenv("TZ","UTC0",1);tzset();','_putenv_s("TZ","UTC0");_tzset();')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    cpp=Path(d)/"history.cpp";exe=Path(d)/"history.exe"
    cpp.write_text(body,encoding="utf-8")
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
