"""Testes de infraestrutura: dados sinteticos NAO sao validacao de estacionamento."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import numpy as np
from PIL import Image
from dados import carregar_dataset,metricas
from importar_recortes import reduzir
from formato import pgm_bytes, altura_saida

ROOT=Path(__file__).resolve().parents[1]

class DadosTest(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.root=Path(self.temp.name)
        rng=np.random.default_rng(123)
        for split in ("train","val","test"):
            for classe in ("livre","ocupada"):
                p=self.root/split/(split+"_dia")/classe;p.mkdir(parents=True)
                (p/"1.pgm").write_bytes(pgm_bytes(rng.integers(0,256,(96,96),dtype=np.uint8)))
    def tearDown(self):self.temp.cleanup()
    def test_load(self):
        data,manifest=carregar_dataset(self.root)
        self.assertEqual(len(manifest),6);self.assertEqual(data["train"][0].shape,(2,96,96,1))
    def test_duplicate(self):
        shutil.copyfile(self.root/"train/train_dia/livre/1.pgm",self.root/"test/test_dia/livre/1.pgm")
        with self.assertRaisesRegex(ValueError,"duplicada"):carregar_dataset(self.root)
    def test_session_leak(self):
        (self.root/"test/test_dia").rename(self.root/"test/train_dia")
        with self.assertRaisesRegex(ValueError,"Sessao"):carregar_dataset(self.root)
    def test_missing_class(self):
        (self.root/"test/test_dia/ocupada/1.pgm").unlink()
        with self.assertRaisesRegex(ValueError,"DUAS"):carregar_dataset(self.root)
    def test_metrics(self):
        m=metricas([0,0,1,1],[.1,.95,.05,.5])
        self.assertEqual(m["falsos_livres_aceitos"],1)
        self.assertEqual(m["falsos_ocupados_aceitos"],1)
        self.assertEqual(m["inconclusivos"],1)
        self.assertEqual(m["cobertura_com_rejeicao"],.75)

    def test_rejeita_alturas_misturadas(self):
        (self.root/'val/val_dia/livre/1.pgm').write_bytes(pgm_bytes(np.zeros((192,96),dtype=np.uint8)))
        with self.assertRaisesRegex(ValueError,"Dimensoes diferentes"):carregar_dataset(self.root)

    def test_rejeita_pgm_antigo(self):
        Image.new('L',(96,96)).save(self.root/'train/train_dia/livre/1.pgm')
        with self.assertRaisesRegex(ValueError,"antigo"):carregar_dataset(self.root)

    def test_exemplos_proporcionais(self):
        self.assertEqual(altura_saida(200,400),192)
        self.assertEqual(altura_saida(300,400),128)
        self.assertEqual(altura_saida(400,200),48)
        with self.assertRaises(ValueError):altura_saida(95,100)
        with self.assertRaises(ValueError):altura_saida(96,400)

class NucleoTest(unittest.TestCase):
    def test_roi_e_confirmacoes_reais(self):
        source=(ROOT/"arduino/MonitorVagaCNN/MonitorVagaCNN.ino").read_text(encoding="utf-8")
        preprocess=source.split('// PREPROCESS_BEGIN')[1].split('// PREPROCESS_END')[0]
        def func(name):
            start=source.index(name);begin=source.index('{',start);depth=1;i=begin+1
            while depth:
                if source[i]=='{':depth+=1
                if source[i]=='}':depth-=1
                i+=1
            return source[start:i]
        code='''#include <cmath>
#include <cstdint>
#include <cassert>
#include <fstream>
using std::isfinite;
constexpr unsigned ENTRADA=96,CONFIRMACOES=3,ALTURA_MIN=32,ALTURA_MAX=192;
struct Roi{float x,y,w,h;};
enum class Estado{Inconclusiva,Livre,Ocupada};
struct Filtro{Estado candidato=Estado::Inconclusiva;unsigned contagem=0;} filtro;
'''+func('bool roiValida(const Roi &r) {')+preprocess+func('void resetarFiltro(){')+func('Estado confirmar(Estado e) {')+'''
int main(int argc,char **argv){
 assert(argc==3);
 uint8_t input[200*150],out[96*72];unsigned altura=0;std::ifstream f(argv[1],std::ios::binary);f.read((char*)input,sizeof(input));
 assert(recortar(input,200,150,{0,0,1,1},out,altura));assert(altura==72);
 std::ofstream g(argv[2],std::ios::binary);g.write((char*)out,sizeof(out));
 assert(!recortar(input,200,150,{0,0,.1f,.1f},out,altura));
 assert(!recortar(input,200,150,{-1,0,1,1},out,altura));
 assert(dimensoesRecorte(200,400,{0,0,1,1},altura)&&altura==192);
 assert(dimensoesRecorte(300,400,{0,0,1,1},altura)&&altura==128);
 assert(dimensoesRecorte(400,200,{0,0,1,1},altura)&&altura==48);
 assert(!dimensoesRecorte(96,400,{0,0,1,1},altura));
 assert(confirmar(Estado::Livre)==Estado::Inconclusiva);
 assert(confirmar(Estado::Livre)==Estado::Inconclusiva);
 assert(confirmar(Estado::Livre)==Estado::Livre);
 assert(confirmar(Estado::Ocupada)==Estado::Inconclusiva);
 assert(confirmar(Estado::Inconclusiva)==Estado::Inconclusiva);
 assert(confirmar(Estado::Ocupada)==Estado::Inconclusiva);
}
'''
        compiler=os.environ.get('CXX',shutil.which('g++') or 'g++')
        with tempfile.TemporaryDirectory() as tmp:
            t=Path(tmp);(t/'test.cpp').write_text(code,encoding='utf-8')
            inp=np.random.default_rng(5).integers(0,256,(150,200),dtype=np.uint8);inp.tofile(t/'input.bin')
            exe=t/('test.exe' if os.name=='nt' else 'test')
            env=dict(os.environ);env['PATH']=str(Path(compiler).parent)+os.pathsep+env['PATH']
            subprocess.run([compiler,'-std=c++11',str(t/'test.cpp'),'-o',str(exe)],check=True,env=env)
            subprocess.run([str(exe),str(t/'input.bin'),str(t/'output.bin')],check=True,env=env)
            np.testing.assert_array_equal(np.fromfile(t/'output.bin',dtype=np.uint8).reshape(72,96),reduzir(Image.fromarray(inp)))

if __name__=='__main__':unittest.main()
