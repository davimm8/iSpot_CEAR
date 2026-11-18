"""Exercita limites reais e o bloco real de restauracao NVS sem hardware."""
import os
import subprocess
import tempfile
from pathlib import Path

root=Path(__file__).resolve().parents[1]
src=(root/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
logic=src.split('// LIMIARES_CNN_BEGIN')[1].split('// LIMIARES_CNN_END')[0]
logic=next(l for l in src.splitlines() if l.startswith('struct LimiaresCNN'))+'\n'+logic
load=src.split('void carregarRoi() {')[1].split('BancoRegioes salvo;')[0]
stub=r'''
#include <cmath>
#include <cassert>
#include <cstring>
#include <cstdio>
using std::isfinite;
namespace modelo {constexpr float LIMIAR_LIVRE=.30f,LIMIAR_OCUPADA=.85f;}
enum class Estado {Inconclusiva,Livre,Ocupada};
'''
mock=r'''
struct {LimiaresCNN limiares;} situacao;
bool nvsOK=false;
struct {
 bool online=true;size_t tamanho=0;LimiaresCNN dados;
 bool begin(const char*,bool){return online;}
 size_t getBytesLength(const char*){return tamanho;}
 size_t getBytes(const char*,void *p,size_t n){memcpy(p,&dados,n);return n;}
} preferencias;
'''
tests=r'''
int main(){
 LimiaresCNN l;
 assert(classificarPontuacao(.299f,l)==Estado::Livre);
 assert(classificarPontuacao(.30f,l)==Estado::Inconclusiva);
 assert(classificarPontuacao(.85f,l)==Estado::Ocupada);
 l={.5f,.5f};assert(limiaresValidos(l));
 for(int i=0;i<=1000;i++)assert(classificarPontuacao(i/1000.f,l)!=Estado::Inconclusiva);
 assert(classificarPontuacao(.5f,l)==Estado::Ocupada);
 assert(limiaresValidos({0,0})&&limiaresValidos({1,1}));
 assert(!limiaresValidos({.8f,.2f})&&!limiaresValidos({NAN,.8f}));
 assert(!limiaresValidos({-.1f,.8f})&&!limiaresValidos({.2f,1.1f}));
 assert(classificarPontuacao(NAN,l)==Estado::Inconclusiva);
 restaurar();assert(situacao.limiares.livre==.30f);
 preferencias.dados=l;preferencias.tamanho=sizeof(l);restaurar();
 assert(situacao.limiares.livre==.5f&&situacao.limiares.ocupada==.5f);
 situacao.limiares={};preferencias.dados={.9f,.1f};restaurar();
 assert(situacao.limiares.livre==.30f); // Dados invalidos nao substituem padrao.
 preferencias.online=false;preferencias.dados=l;restaurar();assert(situacao.limiares.livre==.30f);
 puts("OK: fronteiras, faixa zero, valores invalidos e restauracao NVS.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    cpp=Path(d)/'limiares.cpp';exe=Path(d)/'limiares.exe'
    cpp.write_text(stub+logic+mock+'void restaurar(){'+load+'}\n'+tests,encoding='utf-8')
    subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',str(cpp),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
