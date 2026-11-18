"""Banco NVS real: treino exato, migracao, historico e restauracao apos boot."""
import os, json, subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
s=(root/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
meta=json.loads((root/'treinamento_vaga/dataset/train/29-10-26 - manha/originais ocupada/2026-10-29_08-35-03_647192_4bacfaaf.json').read_text())
def trecho(a,b):return s[s.index(a):s.index(b,s.index(a))]
defs=trecho('struct Roi {','struct Situacao {')
roi=trecho('bool roiValida(const Roi &r) {','// LIMIARES_CNN_BEGIN')
logic=s.split('// ROI_BANCO_BEGIN')[1].split('// ROI_BANCO_END')[0]
load=trecho('void carregarRoi() {','void manterWifi(')
dims=trecho('bool dimensoesRecorte(unsigned w,unsigned h,const Roi &r,unsigned &altura) {','bool recortar(')
stub=r'''
#include <cmath>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using std::isfinite;
struct LimiaresCNN {float livre=.3f,ocupada=.85f;};
bool limiaresValidos(const LimiaresCNN&){return true;}
constexpr unsigned ENTRADA=96,ALTURA_MIN=32,ALTURA_MAX=192;
'''
mock=r'''
bool nvsOK=false;
struct{Roi roi;bool roiConfirmada=false;LimiaresCNN limiares;} situacao;
struct {
 std::map<std::string,std::vector<uint8_t>> dados;bool falha=false;
 bool begin(const char*,bool){return true;}
 size_t getBytesLength(const char *k){return dados[k].size();}
 size_t getBytes(const char *k,void *v,size_t n){if(dados[k].size()!=n)return 0;memcpy(v,dados[k].data(),n);return n;}
 size_t putBytes(const char *k,const void *v,size_t n){if(falha)return 0;const auto *p=(const uint8_t*)v;dados[k]=std::vector<uint8_t>(p,p+n);return n;}
} preferencias;
'''
tests=r'''
int main(){
 Roi antiga{.1f,.1f,.5f,.8f};preferencias.putBytes("roi",&antiga,sizeof(antiga));
 carregarRoi();assert(bancoRegioesPersistido&&situacao.roiConfirmada&&bancoRegioes.ativa==0);
 assert(bancoRegioes.quantidade==2&&bancoRegioes.regioes[1].roi.x==antiga.x);
 assert(situacao.roi.x==ROI_TREINO.x&&situacao.roi.y==ROI_TREINO.y);
 unsigned altura=0;assert(dimensoesRecorte(640,480,situacao.roi,altura)&&altura==183);
 BancoRegioes b=bancoRegioes;
 for(unsigned i=0;i<12;++i){RegiaoSalva r;r.roi=antiga;r.utc=i;snprintf(r.nome,64,"Regiao %u",i);adicionarRegiao(b,r);}
 assert(b.quantidade==9&&b.ativa==8&&b.regioes[1].utc==4&&b.regioes[8].utc==11);
 assert(b.regioes[0].roi.x==ROI_TREINO.x&&bancoRegioesValido(b));
 assert(persistirRegioes(b));bancoRegioes=BancoRegioes{};carregarRoi();
 assert(bancoRegioes.ativa==8&&situacao.roi.x==antiga.x); // Boot restaura escolha.
 b=bancoRegioes;b.ativa=0;++b.revisao;assert(persistirRegioes(b));carregarRoi();
 assert(situacao.roi.x==ROI_TREINO.x&&situacao.roi.h==ROI_TREINO.h);
 preferencias.falha=true;b.ativa=2;assert(!persistirRegioes(b));preferencias.falha=false;carregarRoi();assert(bancoRegioes.ativa==0);
 b=bancoRegioes;b.regioes[0].roi.x=.1f;assert(!bancoRegioesValido(b));
 b=bancoRegioes;b.quantidade=100;assert(!bancoRegioesValido(b));
 puts("OK: ROI treino exata 96x183, migracao, limite de historico, selecao persistente e falha de escrita.");
}
'''
coords=','.join(f'{v}f' for v in meta['roi'])
tests=tests.replace('Roi antiga{',f'Roi json{{{coords}}};assert(!memcmp(&json,&ROI_TREINO,sizeof(json)));\n Roi antiga{{')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    cpp=Path(d)/'roi.cpp';exe=Path(d)/'roi.exe'
    cpp.write_text(stub+defs+mock+roi+logic+load+dims+tests,encoding='utf-8')
    subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',str(cpp),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
