"""Testa a tarefa real com ADC/relogio simulados e a decisao de atividade."""
import os
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
src=(root/"arduino/MonitorVagaCNN/MonitorVagaCNN.ino").read_text(encoding="utf-8")
struct=src[src.index("struct LeituraCorrente {"):src.index("struct AvisoTelegram {")]
task_start=src.index("void tarefaSensorCorrente(void *) {")
task=src[task_start:src.index("LeituraCorrente copiarCorrente() {",task_start)]
scheduler=src.split('// SENSOR_AGENDAMENTO_BEGIN',1)[1].split('// SENSOR_AGENDAMENTO_END',1)[0]
logic=src.split("// CORRENTE_LOGICA_BEGIN:",1)[1].split("\n",1)[1].split("// CORRENTE_LOGICA_END",1)[0]
stub=r'''
#include <cstdint>
#include <cmath>
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <atomic>
#include <ctime>
time_t atividadeCorrenteUTC=0;
using std::isfinite;
using TickType_t=uint32_t;
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
void portENTER_CRITICAL(int*){}
void portEXIT_CRITICAL(int*){}
uint32_t tick=0;
unsigned samples=0;
bool parar=true;
unsigned pararEm=3000;
bool inserirPausa=false,pausaFeita=false;
bool inserirFalha=false;
constexpr unsigned N_JANELA=1000,N_CALIBRACAO=2000;
constexpr uint32_t SENSOR_OBSOLETO_MS=4000;
constexpr int PIN_SENSOR=4;
constexpr float PASSAGENS=1, MV_POR_A=3.125f;
TickType_t xTaskGetTickCount(){return tick;}
TickType_t pdMS_TO_TICKS(unsigned n){return n;}
void vTaskDelayUntil(TickType_t *t,TickType_t p){*t+=p;if(inserirPausa&&!pausaFeita&&samples==2500){*t+=30;pausaFeita=true;}tick=*t;}
unsigned bloqueios=0;
void vTaskDelay(TickType_t p){tick+=p;++bloqueios;}
uint32_t millis(){return tick;}
uint32_t micros(){return tick*1000;}
float analogReadMilliVolts(int){
 if(samples==pararEm && parar)throw std::runtime_error("fim");
 if(inserirFalha && samples==2500){++samples;return 0;}
 // Calibracao sem corrente, depois 10 A RMS AC + 2 A DC.
 if(samples++<2000)return 2500;
 return 2500+MV_POR_A*(2+10*sqrtf(2)*sinf(2*3.141592653589793*60*tick/1000.0));
}
'''
tests=r'''
int main(){
 // Mesmo com ADC atrasado em todos os ciclos, sempre cede CPU ao loop.
 TickType_t ref=0;tick=10;aguardarAmostraCorrente(ref,1);
 assert(bloqueios==1&&tick==11&&ref==11);
 for(unsigned k=0;k<20;k++){tick+=2;aguardarAmostraCorrente(ref,1);}
 assert(bloqueios==21&&sensorCessoes==21);
 unsigned antes=bloqueios;aguardarAmostraCorrente(ref,1);
 assert(bloqueios==antes&&tick==ref); // Ritmo normal: delayUntil.
 ref=UINT32_MAX;tick=0;aguardarAmostraCorrente(ref,1);assert(bloqueios==antes+1);
 tick=0;
 sensorTarefaOk=true;pedidoCalibracao=true;
 try{tarefaSensorCorrente(nullptr);}catch(const std::runtime_error&){}
 auto l=leituraCorrente;
 assert(l.calibrado && !l.calibrando && !l.saturado);
 assert(fabsf(l.ac-10)<.01 && fabsf(l.dc-2)<.01);
 assert(fabsf(l.total-sqrtf(104))<.01 && fabsf(l.hz-1000)<.1);
 assert(correnteValida(l,millis()));
 atualizarAtividadeCorrente(l,millis());assert(atividadeCorrente==-1);
 for(int i=0;i<10;++i)atualizarAtividadeCorrente(l,millis());
 assert(atividadeCorrente==-1); // Repetir a mesma janela nao confirma.
 ++l.sequencia;atualizarAtividadeCorrente(l,millis());assert(atividadeCorrente==-1);
 ++l.sequencia;atualizarAtividadeCorrente(l,millis());assert(atividadeCorrente==1);
 l.ac=.9;for(int i=0;i<4;++i){++l.sequencia;atualizarAtividadeCorrente(l,millis());}
 assert(atividadeCorrente==1); // Histerese.
 l.ac=.1;for(int i=0;i<3;++i){++l.sequencia;atualizarAtividadeCorrente(l,millis());}
 assert(atividadeCorrente==0);
 l.saturado=true;atualizarAtividadeCorrente(l,millis());assert(atividadeCorrente==-1);
 l.saturado=false;l.hz=500;assert(correnteValida(l,millis()));
 l.hz=1000;l.maiorIntervaloUs=30000;l.atrasos=100;assert(correnteValida(l,millis()));
 l.maiorIntervaloUs=1000;assert(!correnteValida(l,l.instante+4000));
 // Residual da calibracao eleva o limiar AC.
 l.ruidoZero=2;l.ac=2;for(int i=0;i<3;++i){++l.sequencia;atualizarAtividadeCorrente(l,millis());}
 assert(atividadeCorrente==0);
 correnteModoAC=false;l.dc=-5;
 for(int i=0;i<3;++i){++l.sequencia;atualizarAtividadeCorrente(l,millis());}
 assert(atividadeCorrente==1);
 // Pausa de 30 ms: completa e publica a janela, sem descarte por tempo.
 leituraCorrente=LeituraCorrente{};pedidoCalibracao=true;
 tick=samples=0;inserirPausa=true;pausaFeita=false;
 try{tarefaSensorCorrente(nullptr);}catch(const std::runtime_error&){}
 assert(leituraCorrente.descartadas==0&&leituraCorrente.sequencia==2);
 assert(leituraCorrente.maiorIntervaloUs>20000);
 assert(correnteValida(leituraCorrente,millis()));
 assert(!correnteValida(leituraCorrente,leituraCorrente.instante+4000));
 // Depois da pausa, uma janela completa volta a acompanhar a corrente.
 leituraCorrente=LeituraCorrente{};pedidoCalibracao=true;
 tick=samples=0;pausaFeita=false;pararEm=4000;
 try{tarefaSensorCorrente(nullptr);}catch(const std::runtime_error&){}
 assert(leituraCorrente.descartadas==0&&leituraCorrente.sequencia==3);
 assert(fabsf(leituraCorrente.ac-10)<.01&&correnteValida(leituraCorrente,millis()));
 // Falha eletrica invalida a janela, mas a seguinte recupera normalmente.
 leituraCorrente=LeituraCorrente{};pedidoCalibracao=true;
 tick=samples=0;inserirPausa=false;inserirFalha=true;pararEm=3000;
 try{tarefaSensorCorrente(nullptr);}catch(const std::runtime_error&){}
 assert(leituraCorrente.saturado&&!correnteValida(leituraCorrente,millis()));
 atualizarAtividadeCorrente(leituraCorrente,millis());assert(atividadeCorrente==-1);
 leituraCorrente=LeituraCorrente{};pedidoCalibracao=true;
 tick=samples=0;pararEm=4000;
 try{tarefaSensorCorrente(nullptr);}catch(const std::runtime_error&){}
 assert(!leituraCorrente.saturado&&correnteValida(leituraCorrente,millis()));
 puts("OK: tarefa RMS AC/DC, calibracao, janelas distintas, histerese, ruido, saturacao e amostragem.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
    cpp=Path(directory)/"corrente.cpp";exe=Path(directory)/"corrente.exe"
    cpp.write_text(stub+struct+'LeituraCorrente copiarCorrente(){return leituraCorrente;}\n'+scheduler+task+logic+tests,encoding="utf-8")
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17",str(cpp),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
