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
diagnostico=source[source.index('struct DiagnosticoTelegram {'):source.index('struct RespostaTelegram {')]
ack_start = source.index("void registrarAvisoTelegram(const AvisoTelegram &a) {")
ack = source[ack_start:source.index("bool telegramConfigurado()",ack_start)]
duration_defs=source[source.index('struct IntervaloObservado {'):source.index('IntervaloObservado intervaloOcupacao')]
duration_fn=source[source.index('void formatarTelegramPadrao(AvisoTelegram &a,const char *data) {'):source.index('void atualizarHistorico() {')]
current_fn=source[source.index('void anexarCorrenteTelegram(AvisoTelegram &a,uint32_t agora) {'):source.index('// Historico persistente e exportacao paginada.')]
stub = r'''
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <cassert>
#include <initializer_list>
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
 uint32_t geracao=0,contexto=0,duracaoOcupacaoId=0,duracaoConsumoId=0; int consumo=-1; char texto[950]={};
} enviado;
bool tgPronto=true,modeloOK=true,LIBERAR_CLASSIFICACAO=true;
bool telegramFormatoTeste=true;
std::atomic<bool> tgBloqueado=false,tgOcupado=false;
std::atomic<uint32_t> tgRevisao=0,tgConcluido=0,tgGeracaoEntregue=0;
std::atomic<int> tgEstadoEntregue=-1;
std::atomic<int> tgConsumoEntregue=-2;
std::atomic<uint32_t> tgContextoEntregue=0;
uint32_t contextoTelegram(const Roi&){return 123;}
struct {void println(const char*){}} CONSOLE;
void registrarAvisoTelegram(const AvisoTelegram&);
int atividadeCorrente=-1;
void anexarCorrenteTelegram(AvisoTelegram&,uint32_t);
struct LeituraCorrente {float ac=12.34f,dc=0;uint32_t instante=0;};
LeituraCorrente copiarCorrente(){return {};}
bool correnteMockValida=true,correnteModoAC=true;
uint32_t millis(){return 0;}
bool correnteValida(const LeituraCorrente&,uint32_t){return correnteMockValida;}
const char *nomeConsumo(int c){return c==1?"consumo_detectado":c==0?"abaixo_do_limiar":"inconclusivo";}
const char *motivoCorrente(const LeituraCorrente&,uint32_t){return "sinal_fora_faixa";}
std::atomic<const char*> tgEtapa="teste",etapa="captura";
constexpr unsigned OBSOLETO_MS=30000,TG_ESTAVEL_MS=10000,TG_INCONCLUSIVO_MS=120000,TG_LIVRE_MS=60000,TG_MEMORIA_SEG=21600,JPEG_CAP=262144;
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
 registrarAvisoTelegram(enviado);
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
 assert(tgDiagnostico.avaliado && tgDiagnostico.permitido && tgDiagnostico.confirmado);
 assert(tgDiagnostico.novo && !tgDiagnostico.estavel && tgDiagnostico.decorrido==9999);
 atividadeCorrente=1;passo(11000);assert(quantidade==1 && enviado.tamanho==4);
 auto revisaoEmEnvio=tgRevisao.load();atividadeCorrente=0;passo(11001);
 assert(tgRevisao==revisaoEmEnvio); // Corrente nao cancela aviso em andamento.
 atividadeCorrente=1;
 assert(strstr(enviado.texto,"Quadro: 1"));
 fotoPainel[0]=99;assert(enviado.foto[0]==1);entregar();
 passo(30000);assert(quantidade==1);
 assert(!tgDiagnostico.novo);
 situacao.motivo="confirmando_quadros";passo(31000);passo(45000);
 assert(quantidade==1);
 assert(!tgDiagnostico.confirmado);
 situacao.motivo="classificacao";situacao.estado=Estado::Livre;
 passo(46000);passo(105999);assert(quantidade==1);
 passo(106000);assert(quantidade==2);entregar();
 passo(140000,false);
 for(uint32_t t=150000;t<259999;t+=10000){atividadeCorrente=(t/10000)%3-1;passo(t,false);}
 passo(259999,false);assert(quantidade==2);
 passo(260000,false);assert(quantidade==3 && enviado.foto==nullptr);
 assert(strstr(enviado.texto,"Sem foto atual valida"));entregar();
 atividadeCorrente=1;
 // Recuperar a mesma ocupacao apos falha NAO gera outra foto.
 passo(261000);passo(321000);assert(quantidade==3);
 // Foto que mudou entre leitura do estado e copia nao pode ser publicada.
 situacao.estado=Estado::Ocupada;passo(330000);
 corrida=true;tomadas=0;passo(340000);
 assert(quantidade==3 && !tgOcupado);
 corrida=false;passo(342000);assert(quantidade==4);entregar();
 // Falta de memoria nao bloqueia futuras publicacoes.
 situacao.estado=Estado::Livre;passo(350000);
 semMemoria=true;passo(410000);assert(quantidade==4 && !tgOcupado);
 semMemoria=false;passo(412000);assert(quantidade==5);entregar();
 // A vaga nao mudou, mas inicio de consumo deve gerar outro aviso.
 atividadeCorrente=0;passo(420000);passo(480000);
 assert(quantidade==6 && enviado.consumo==0 && enviado.estado==Estado::Livre);
 entregar();passo(490000);assert(quantidade==6);
 // Perder calibracao temporariamente nao reanuncia a mesma vaga.
 atividadeCorrente=-1;passo(500000);passo(560000);assert(quantidade==6);
 atividadeCorrente=0;passo(570000);passo(630000);assert(quantidade==6);
 // Sem memoria entre boots: novo estado estavel pode ser publicado.
 tgEstadoEntregue=-1;tgContextoEntregue=0;tgConsumoEntregue=-2;
 tgConcluido=0;++situacao.geracao;
 passo(640000);passo(700000);assert(quantidade==7);entregar();
 // Troca real de consumo continua sendo notificada.
 atividadeCorrente=1;passo(710000);assert(quantidade==8);passo(770000);assert(quantidade==8);entregar();
 telegramFormatoTeste=false;
 passo(810000,false);passo(940000,false);assert(quantidade==8);
 situacao.estado=Estado::Ocupada;passo(950000);passo(960000);
 assert(quantidade==9 && enviado.foto && strstr(enviado.texto,"Vaga: ocupada"));
 assert(strstr(enviado.texto,"Consumo: Consumo detectado"));
 assert(strstr(enviado.texto,"\nDuracao da ocupacao:"));
 assert(strstr(enviado.texto,"\nConsumo: Consumo detectado\nDuracao do consumo:"));
 assert(!strchr(enviado.texto,'('));
 for(auto palavra:{"Motivo:","Quadro:","Pontuacao","Modelo:","ROI","Foto completa"})
   assert(!strstr(enviado.texto,palavra));
 entregar();
 duracaoOcupacao={1,1800000000,1800000060,60,false};
 passo(980000);assert(quantidade==10&&strstr(enviado.texto,"0 h 01 min 00 s"));
 assert(enviado.duracaoOcupacaoId==1);entregar();passo(990000);assert(quantidade==10);
 // Trechos parciais nao geram, sozinhos, novas notificacoes de ocupacao.
 duracaoOcupacao={2,1800000100,1800000110,10,true};
 passo(1000000);assert(quantidade==10);
 AvisoTelegram resumo;anexarDuracoesTelegram(resumo);
 assert(strstr(resumo.texto,"parcial")&&resumo.duracaoOcupacaoId==2);
 // Sensor invalido nao impede aviso da vaga, nem injeta numero invalido.
 correnteMockValida=false;situacao.estado=Estado::Livre;
 passo(1010000);passo(1070000);assert(quantidade==11);
 assert(strstr(enviado.texto,"Duracao do consumo:"));
 assert(!strstr(enviado.texto,"12.34"));entregar();
 // Cinco linhas: duracoes abaixo dos estados e somente um horario.
 AvisoTelegram compacto;compacto.estado=Estado::Ocupada;compacto.consumo=1;
 duracaoOcupacao={};duracaoConsumo={};
 intervaloOcupacao.anterior=2;intervaloOcupacao.inicio=100;intervaloOcupacao.ultimo=3761;intervaloOcupacao.parcial=false;
 intervaloConsumo.anterior=2;intervaloConsumo.inicio=200;intervaloConsumo.ultimo=260;intervaloConsumo.parcial=true;
 formatarTelegramPadrao(compacto,"11/11/2026 10:00:00 UTC-3");
 assert(strstr(compacto.texto,"Vaga: ocupada\nDuracao da ocupacao: 1 h 01 min 01 s\n11/11/2026 10:00:00 UTC-3\nConsumo: Consumo detectado\nDuracao do consumo: 0 h 01 min 00 s - parcial"));
 unsigned linhas=1;for(const char *p=compacto.texto;*p;++p)if(*p=='\n')++linhas;
 assert(linhas==5&&!strchr(compacto.texto,'('));
 puts("OK: Telegram, duracoes, deduplicacao e identificacao de trecho parcial.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
    cpp = Path(directory) / "telegram.cpp"
    exe = Path(directory) / "telegram.exe"
    duration_globals='IntervaloObservado intervaloOcupacao,intervaloConsumo;DuracaoEncerrada duracaoOcupacao,duracaoConsumo;std::atomic<uint32_t> duracaoOcupacaoEnviada{0},duracaoConsumoEnviada{0};\n'
    cpp.write_text(stub + diagnostico + duration_defs + duration_globals + duration_fn + current_fn + ack + routine + tests, encoding="utf-8")
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
