"""Executa a rotina real de publicacao com camera/fila simuladas (sem rede)."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "arduino/MonitorVagaCNN/MonitorVagaCNN.ino").read_text(encoding="utf-8")
begin = source.index("void atualizarTelegramCNN(uint32_t agora) {")
end = source.index("esp_err_t respostaTelegramCNN(", begin)
routine = source[begin:end]
stub = r'''
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <cassert>
#ifdef _WIN32
tm *gmtime_r(const time_t *t,tm *out){*out=*std::gmtime(t);return out;}
#endif
enum class Estado { Inconclusiva,Livre,Ocupada };
struct Roi { float x=0,y=0,w=1,h=1; };
struct Situacao {
 Roi roi; bool amostraValida=true;
 uint32_t geracao=1,quadro=1,recebidoEm=0,diferenteEm=0;
 size_t jpegBytes=4; time_t instante=1800000000;
 float probOcupada=.95f; Estado estado=Estado::Ocupada;
 const char *motivo="classificacao";
} situacao;
struct AvisoTelegram {
 uint8_t *foto=nullptr; size_t tamanho=0;
 uint32_t revisao=0,criado=0; Estado estado=Estado::Inconclusiva;
 uint32_t geracao=0; int consumo=-1; char texto[950]={};
} enviado;
bool tgPronto=true,modeloOK=true,LIBERAR_CLASSIFICACAO=true;
std::atomic<bool> tgBloqueado=false,tgOcupado=false;
std::atomic<uint32_t> tgRevisao=0,tgConcluido=0,tgGeracaoEntregue=0;
std::atomic<int> tgEstadoEntregue=-1;
std::atomic<int> tgConsumoEntregue=-2;
int atividadeCorrente=-1;
void anexarCorrenteTelegram(AvisoTelegram&,uint32_t){}
std::atomic<const char*> tgEtapa="teste",etapa="captura";
constexpr unsigned OBSOLETO_MS=30000,TG_ESTAVEL_MS=10000,TG_INCONCLUSIVO_MS=30000,JPEG_CAP=262144;
constexpr int pdTRUE=1,WL_CONNECTED=3,MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
int mutexDados=0,filaAvisos=0,quantidade=0,tomadas=0;
bool corrida=false,semMemoria=false;
struct { int status(){return WL_CONNECTED;} } WiFi;
namespace modelo { const char *ID="teste"; }
uint8_t fotoPainel[]={1,2,3,4};
int xSemaphoreTake(int,int) {
 ++tomadas;
 if(corrida && tomadas%2==0)++situacao.quadro;
 return pdTRUE;
}
void xSemaphoreGive(int){}
void *heap_caps_malloc(size_t n,int){return semMemoria?nullptr:malloc(n);}
int xQueueSend(int,const AvisoTelegram *a,int){enviado=*a;++quantidade;return pdTRUE;}
const char *nomeEstado(Estado e){return e==Estado::Livre?"livre":e==Estado::Ocupada?"ocupada":"inconclusiva";}
void entregar(){
 tgEstadoEntregue=(int)enviado.estado;tgGeracaoEntregue=enviado.geracao;
 tgConsumoEntregue=enviado.consumo;
 tgConcluido=enviado.revisao;free(enviado.foto);enviado.foto=nullptr;tgOcupado=false;
}
'''
tests = r'''
void passo(uint32_t t,bool recente=true) {
 if(recente)situacao.recebidoEm=situacao.diferenteEm=t;
 atualizarTelegramCNN(t);
}
int main(){
 passo(1000);passo(10999);assert(quantidade==0);
 passo(11000);assert(quantidade==1 && enviado.tamanho==4);
 assert(strstr(enviado.texto,"Quadro: 1"));
 fotoPainel[0]=99;assert(enviado.foto[0]==1);entregar();
 passo(30000);assert(quantidade==1);
 situacao.motivo="confirmando_quadros";passo(31000);passo(45000);
 assert(quantidade==1);
 situacao.motivo="classificacao";situacao.estado=Estado::Livre;
 passo(46000);passo(56000);assert(quantidade==2);entregar();
 passo(90000,false);passo(119999,false);assert(quantidade==2);
 passo(120000,false);assert(quantidade==3 && enviado.foto==nullptr);
 assert(strstr(enviado.texto,"Sem foto atual valida"));entregar();
 // Foto que mudou entre leitura do estado e copia nao pode ser publicada.
 situacao.estado=Estado::Ocupada;passo(130000);
 corrida=true;tomadas=0;passo(140000);
 assert(quantidade==3 && !tgOcupado);
 corrida=false;passo(142000);assert(quantidade==4);entregar();
 // Falta de memoria nao bloqueia futuras publicacoes.
 situacao.estado=Estado::Livre;passo(150000);
 semMemoria=true;passo(160000);assert(quantidade==4 && !tgOcupado);
 semMemoria=false;passo(162000);assert(quantidade==5);entregar();
 // A vaga nao mudou, mas inicio de consumo deve gerar outro aviso.
 atividadeCorrente=1;passo(170000);passo(180000);
 assert(quantidade==6 && enviado.consumo==1 && enviado.estado==Estado::Livre);
 entregar();passo(190000);assert(quantidade==6);
 puts("OK: estabilidade, deduplicacao, foto vinculada, transicao, imagem antiga, corrida, memoria e consumo.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
    cpp = Path(directory) / "telegram.cpp"
    exe = Path(directory) / "telegram.exe"
    cpp.write_text(stub + routine + tests, encoding="utf-8")
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
