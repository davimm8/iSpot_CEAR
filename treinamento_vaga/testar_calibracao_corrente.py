"""Persistencia real de calibracao com Preferences simulada; sem placa."""
import os, subprocess, tempfile
from pathlib import Path
src=(Path(__file__).resolve().parents[1]/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
types=src[src.index('struct LeituraCorrente {'):src.index('struct AvisoTelegram {')]
code=src.split('// CALIBRACAO_NVS_BEGIN:',1)[1].split('\n',1)[1].split('// CALIBRACAO_NVS_END',1)[0]
stub=r'''
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <cassert>
#include <cstdio>
#include <vector>
#include <atomic>
using std::isfinite;
constexpr uint8_t PIN_SENSOR=16;constexpr float MV_POR_A=3.125f;
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
bool nvsOK=true;
struct {void println(const char*){}} CONSOLE;
struct Memoria {
 std::vector<uint8_t> data;unsigned escritas=0;bool falhar=false;
 size_t getBytesLength(const char*){return data.size();}
 size_t getBytes(const char*,void*p,size_t n){if(n!=data.size())return 0;memcpy(p,data.data(),n);return n;}
 size_t putBytes(const char*,const void*p,size_t n){++escritas;if(falhar)return 0;auto b=(const uint8_t*)p;data.assign(b,b+n);return n;}
} preferencias;
'''
test=r'''
int main(){
 carregarCalibracaoCorrente();assert(!leituraCorrente.calibrado);
 LeituraCorrente l;l.calibrado=true;l.calibracaoId=1;l.zero=2490;l.ruidoZero=.25f;
 salvarCalibracaoCorrente(l);assert(preferencias.escritas==1&&calibracaoSalvaId==1);
 for(int i=0;i<100;i++)salvarCalibracaoCorrente(l);
 assert(preferencias.escritas==1);auto anterior=preferencias.data;
 // Simula reboot: recupera zero e ruido, nao corrente/idade anteriores.
 calibracaoSalvaId=0;leituraCorrente=LeituraCorrente{};carregarCalibracaoCorrente();
 assert(leituraCorrente.calibrado&&leituraCorrente.zero==2490&&leituraCorrente.ruidoZero==.25f);
 assert(!leituraCorrente.sequencia&&!leituraCorrente.instante);
 l.calibrado=false;l.calibracaoId=2;salvarCalibracaoCorrente(l);assert(preferencias.data==anterior);
 l.calibrado=true;l.zero=2510;salvarCalibracaoCorrente(l);assert(preferencias.escritas==2);
 CalibracaoCorrenteSalva c;memcpy(&c,preferencias.data.data(),sizeof(c));
 assert(calibracaoCompativel(c));c.gpio=4;c.crc=crcCalibracao(c);assert(!calibracaoCompativel(c));
 c.gpio=16;c.zero=0;c.crc=crcCalibracao(c);assert(!calibracaoCompativel(c));
 preferencias.data[0]^=1;leituraCorrente=LeituraCorrente{};carregarCalibracaoCorrente();assert(!leituraCorrente.calibrado);
 preferencias.falhar=true;l.calibracaoId=3;salvarCalibracaoCorrente(l);
 assert(falhaSalvarCalibracao&&calibracaoSalvaId==2);auto n=preferencias.escritas;
 salvarCalibracaoCorrente(l);assert(preferencias.escritas==n);
 puts("OK: salvar uma vez, restaurar zero/ruido, recalibrar, rejeitar GPIO/CRC/faixa e falha de escrita.");
}
'''
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    p=Path(d);(p/'teste.cpp').write_text(stub+types+code+test,encoding='utf-8')
    subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',str(p/'teste.cpp'),'-o',str(p/'teste.exe')],check=True)
    subprocess.run([str(p/'teste.exe')],check=True)
