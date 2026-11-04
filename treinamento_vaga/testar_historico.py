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
bool histPronto=true;
struct {void* arquivos=nullptr;uint32_t ativoEm=0;} histExport;
using ExportacaoHistorico=decltype(histExport);
int mutexDados=0;constexpr int pdTRUE=1,WL_CONNECTED=3;
constexpr uint32_t OBSOLETO_MS=30000,HIST_DUMMY=0;
enum class Estado {Inconclusiva,Livre,Ocupada};
struct Roi {float x=0,y=0,w=1,h=1;};
struct Situacao {bool amostraValida=true;uint32_t quadro=1,recebidoEm=1000,diferenteEm=1000;Estado estado=Estado::Inconclusiva;Roi roi;const char *motivo="CNN";} situacao;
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
 // Ambos inconclusivos: nenhum registro de estado ou continuidade.
 step(1);step(2);step(400);
 for(auto &e:events)assert(e.tipo!=HIST_ESTADO&&e.tipo!=HIST_CONTINUIDADE);
 events.clear();situacao.estado=Estado::Ocupada;step(401);
 assert(events.size()==1&&events[0].tipo==HIST_ESTADO&&events[0].ocupacao==2&&events[0].consumo==0);
 events.clear();step(402);assert(events.empty());
 situacao.estado=Estado::Inconclusiva;step(403);
 assert(events.size()==2&&events[0].tipo==HIST_DURACAO_OCUPACAO&&events[0].detalhe==1&&(events[0].flags&16));
 assert(events[1].tipo==HIST_FIM&&events[1].detalhe==1&&events[1].ocupacao==0);
 events.clear();step(404);step(800);assert(events.empty());
 leitura.valida=true;atividadeCorrente=1;step(801);
 assert(events.size()==1&&events[0].ocupacao==0&&events[0].consumo==2);
 events.clear();step(1101);assert(events.size()==1&&events[0].tipo==HIST_CONTINUIDADE);
 // Transicao confirmada aguarda os quadros sem fragmentar a duracao.
 situacao.estado=Estado::Livre;step(1200);
 situacao.estado=Estado::Ocupada;step(1210);
 situacao.estado=Estado::Inconclusiva;situacao.motivo="confirmando_quadros";step(1250);
 situacao.estado=Estado::Livre;situacao.motivo="CNN";step(1260);
 assert(duracaoOcupacao.segundos==50&&!duracaoOcupacao.parcial);
 atividadeCorrente=0;step(1270);
 assert(duracaoConsumo.segundos==469&&duracaoConsumo.parcial);
 // Intervalos completos, lacunas, inicio desconhecido e salto de relogio.
 IntervaloObservado i;DuracaoEncerrada d;RegistroHistorico b;b.boot=1;b.utc=1800000000;b.segundos=10;
 atualizarIntervalo(i,d,1,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=20;b.utc+=10;atualizarIntervalo(i,d,2,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=80;b.utc+=3600;atualizarIntervalo(i,d,1,b,HIST_DURACAO_OCUPACAO,false);
 assert(d.segundos==60&&!d.parcial&&d.id==1); // Relogio civil nao altera duracao.
 assert(events.back().tipo==HIST_DURACAO_OCUPACAO&&events.back().detalhe==60);
 b.segundos=100;atualizarIntervalo(i,d,2,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=120;atualizarIntervalo(i,d,2,b,HIST_DURACAO_OCUPACAO,false);
 b.segundos=200;atualizarIntervalo(i,d,0,b,HIST_DURACAO_OCUPACAO,false);
 assert(d.segundos==20&&d.parcial&&events.back().segundos==120);
 b.segundos=300;atualizarIntervalo(i,d,2,b,HIST_DURACAO_CONSUMO,false);
 b.segundos=340;atualizarIntervalo(i,d,1,b,HIST_DURACAO_CONSUMO,false);
 assert(d.segundos==40&&d.parcial); // Nao junta atraves da lacuna.
 auto id=d.id;atualizarIntervalo(i,d,1,b,HIST_DURACAO_CONSUMO,false);assert(d.id==id);
 IntervaloObservado boot;DuracaoEncerrada fim;
 atualizarIntervalo(boot,fim,2,b,HIST_DURACAO_CONSUMO,false);
 b.segundos+=20;atualizarIntervalo(boot,fim,1,b,HIST_DURACAO_CONSUMO,false);assert(fim.parcial);
 puts("OK: historico, retencao, duracoes completas/parciais, lacunas e correcao do relogio.");
}
'''
# Clock control only in firmware snippets; libc calendar routines stay real.
pieces=(defs+core+names+disk+producer).replace("time(nullptr)","mockTime(nullptr)")
# Functions need globals declared after record type but before implementation.
body=stub+defs+globals_+(core+names+disk+intervals+producer).replace("time(nullptr)","mockTime(nullptr)")+tests
if os.name=="nt":
    body=body.replace('setenv("TZ","UTC0",1);tzset();','_putenv_s("TZ","UTC0");_tzset();')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    cpp=Path(d)/"history.cpp";exe=Path(d)/"history.exe"
    cpp.write_text(body,encoding="utf-8")
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
