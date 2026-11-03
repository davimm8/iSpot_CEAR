"""Regressoes do timeout com 401 antigo e da atualizacao da foto no painel."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino'


class RecuperacaoTest(unittest.TestCase):
    def test_status_antigo_nao_vira_rejeicao(self):
        source=SOURCE.read_text(encoding='utf-8')
        guard=source.split('// HTTP_RESPONSE_GUARD_BEGIN')[1].split('// HTTP_RESPONSE_GUARD_END')[0]
        code='''#include <cassert>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1;
'''+guard+'''
int main(){
 // Desafio recebido: SDK termina com ESP_FAIL pois nao faz retry automatico.
 assert(respostaHttpAtual(ESP_FAIL,401,true));
 // Caso exato do log: conexao falhou, SDK ainda informa 401 anterior.
 assert(!respostaHttpAtual(28674,401,false));
 assert(!respostaHttpAtual(28674,401,true));
 assert(!respostaHttpAtual(ESP_FAIL,401,false));
 assert(!respostaHttpAtual(28676,200,true));
 assert(!respostaHttpAtual(ESP_FAIL,200,true));
 // Nova tentativa funciona; uma rejeicao NOVA ainda e reconhecida.
 assert(respostaHttpAtual(ESP_OK,200,true));
 assert(respostaHttpAtual(ESP_OK,401,true));
 assert(respostaHttpAtual(ESP_OK,403,true));
 assert(respostaHttpAtual(ESP_OK,400,true));
}
'''
        compiler=os.environ.get('CXX',shutil.which('g++') or 'g++')
        # Windows pode manter o .exe bloqueado apos seu termino (antivirus/indexacao).
        # Ignorar somente limpeza; erros de compilacao/execucao continuam falhando.
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
            p=Path(d);(p/'test.cpp').write_text(code,encoding='utf-8')
            exe=p/('test.exe' if os.name=='nt' else 'test')
            env=dict(os.environ);env['PATH']=str(Path(compiler).parent)+os.pathsep+env.get('PATH','')
            subprocess.run([compiler,'-std=c++11',str(p/'test.cpp'),'-o',str(exe)],check=True,env=env)
            subprocess.run([str(exe)],check=True,env=env)

    def test_painel_preserva_foto_e_evita_requisicoes_duplicadas(self):
        source=SOURCE.read_text(encoding='utf-8')
        photo=source.split('let carregandoFoto=false;',1)[1].split('function bloquearRoi()',1)[0]
        js=r'''
const assert=require('node:assert/strict'),vm=require('node:vm');
const elements={refresh:{disabled:false},manual:{disabled:true},msg:{textContent:''}};
let failDecode=false,calls=0,draws=0,resolveFetch;
const oldImage={old:true};
const sandbox={image:oldImage,c:{width:640,height:480},
 document:{getElementById:id=>elements[id]},AbortController,
 setTimeout:()=>0,clearTimeout:()=>{},
 URL:{createObjectURL:()=> 'blob:test',revokeObjectURL:()=>{}},
 Image:class{constructor(){this.naturalWidth=640;this.naturalHeight=480}
 async decode(){if(failDecode)throw Error('JPEG incompleto')}},
 desenhar:()=>draws++,fetch:()=>{calls++;return new Promise(r=>resolveFetch=r)}};
vm.createContext(sandbox);
'''+f'vm.runInContext({json.dumps("let carregandoFoto=false;"+photo)},sandbox);'+r'''
(async()=>{
 const first=sandbox.foto();assert.equal(elements.refresh.disabled,true);
 await sandbox.foto();assert.equal(calls,1);
 resolveFetch({ok:false,text:async()=> 'Aguarde imagem atual e ROI valida'});
 await first;assert.equal(sandbox.image,oldImage);assert.equal(elements.refresh.disabled,false);
 assert.match(elements.msg.textContent,/mantendo a foto anterior/);assert.equal(draws,0);
 sandbox.fetch=async()=>({ok:true,headers:{get:()=> 'image/jpeg'},blob:async()=>({})});
 failDecode=true;await sandbox.foto();assert.equal(sandbox.image,oldImage);assert.equal(draws,0);
 failDecode=false;await sandbox.foto();assert.notEqual(sandbox.image,oldImage);assert.equal(draws,1);
 assert.equal(elements.msg.textContent,'Foto atualizada.');
})().catch(e=>{console.error(e);process.exitCode=1});
'''
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'panel.js';p.write_text(js,encoding='utf-8')
            subprocess.run(['node',str(p)],check=True)


if __name__=='__main__':unittest.main()
