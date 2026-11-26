"""Exercita o envio binario real com socket e tempo simulados."""
import os, subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
s=(root/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
code=s.split('// PAINEL_BINARIO_BEGIN')[1].split('// PAINEL_BINARIO_END')[0]
code=code[code.index('void enviarBinarioPainel'):]
stub=r"""
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <cerrno>
#include <cassert>
constexpr int MSG_DONTWAIT=1;
unsigned tempo=0,painelTransferenciasInterrompidas=0,modo=0,recebidos=0;
bool fechado=false;
unsigned millis(){return tempo;}
void vTaskDelay(int){tempo+=10;}
int send(int,const void*,size_t n,int){
 if(modo==1){errno=EAGAIN;return -1;}
 if(modo==2)n=1;
 if(modo==3){errno=ECONNRESET;return -1;}
 if(modo==4)n=std::min(n,size_t(37));
 recebidos+=n;return n;
}
struct Cliente{int fd(){return 1;}void stop(){fechado=true;}};
struct Servidor{size_t length=0;void setContentLength(size_t n){length=n;}
 void send(int,const char*,const char*){} Cliente client(){return {};}} servidor;
"""
main=r"""
int main(){
 uint8_t bytes[8000]={};
 for(unsigned m=0;m<5;++m){
  modo=m;tempo=recebidos=0;fechado=false;
  unsigned antes=painelTransferenciasInterrompidas;
  enviarBinarioPainel("image/jpeg",bytes,sizeof(bytes));
  assert(servidor.length==sizeof(bytes));assert(tempo<=5000);
  if(m==0||m==4){assert(recebidos==sizeof(bytes));assert(!fechado);assert(antes==painelTransferenciasInterrompidas);}
  else{assert(fechado);assert(recebidos<sizeof(bytes));assert(painelTransferenciasInterrompidas==antes+1);}
 }
}
"""
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
 source=Path(d)/'teste.cpp';exe=Path(d)/'teste.exe'
 source.write_text(stub+code+main,encoding='utf-8')
 subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',str(source),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
print('OK: envio completo, escritas parciais, cliente parado, progresso lento e desconexao; prazo total preservado.')
