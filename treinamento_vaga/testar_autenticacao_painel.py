"""Regressao do desafio multicliente: executa a classe C++ real com transporte simulado."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class DigestTest(unittest.TestCase):
    def test_desafio_persistente_e_novo_no_reboot(self):
        source=(Path(__file__).resolve().parents[1]/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
        core=source.split('// AUTH_MULTICLIENT_BEGIN')[1].split('// AUTH_MULTICLIENT_END')[0]
        # Mock somente do transporte/base Arduino. A classe sob teste e extraida do .ino.
        code=r'''
#include <string>
#include <cstdint>
#include <cassert>
using String=std::string;
class WebServer {
protected:
 String _srealm,_snonce,_sopaque;
 String _getRandomHexString(){static unsigned n=0;return std::to_string(++n);}
public:
 String desafio,cache;int status=0;
 explicit WebServer(uint16_t){}
 void sendHeader(const char *k,const String &v){if(String(k)=="WWW-Authenticate")desafio=v;else cache=v;}
 void send(int s,const char *,const char *){status=s;}
};
'''+core+r'''
int main(){
 ServidorPainel server(80);
 server.desafiarDigest();auto navegador=server.desafio;
 assert(server.status==401 && server.cache=="no-store");
 assert(navegador.find("Digest realm=\"Vaga CNN\"")!=String::npos);
 for(unsigned i=0;i<20;++i){server.desafiarDigest();assert(server.desafio==navegador);assert(server.status==401);}
 ServidorPainel reboot(80);reboot.desafiarDigest();assert(reboot.desafio!=navegador);
}
'''
        compiler=os.environ.get('CXX',shutil.which('g++') or 'g++')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
            p=Path(d);(p/'test.cpp').write_text(code,encoding='utf-8')
            exe=p/('test.exe' if os.name=='nt' else 'test')
            env=dict(os.environ);env['PATH']=str(Path(compiler).parent)+os.pathsep+env.get('PATH','')
            subprocess.run([compiler,'-std=c++11',str(p/'test.cpp'),'-o',str(exe)],check=True,env=env)
            subprocess.run([str(exe)],check=True,env=env)


if __name__=='__main__':unittest.main()
