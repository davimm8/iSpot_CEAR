"""Compila o nucleo C++ REAL do .ino e compara sua saida com vetores Keras."""
import argparse
from pathlib import Path
import os
import shutil
import subprocess
import numpy as np

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--artefatos",required=True)
    p.add_argument("--sketch",default=str(Path(__file__).resolve().parents[1]/"arduino/MonitorVagaCNN/MonitorVagaCNN.ino"))
    p.add_argument("--compilador",default="g++")
    a=p.parse_args();out=Path(a.artefatos).resolve()
    source=Path(a.sketch).read_text(encoding="utf-8")
    core=source.split("// CNN_PORTABLE_BEGIN",1)[1].split("\n",1)[1].split("// CNN_PORTABLE_END",1)[0]
    code=r'''#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include "modelo_vaga.h"
using std::isfinite;
'''+core+r'''
int main(int argc,char **argv){
    if(argc!=3)return 2;
    std::ifstream in(argv[1],std::ios::binary);std::ofstream out(argv[2],std::ios::binary);
    if(!in||!out)return 3;
    uint8_t image[96*modelo::ALTURA];float a[((modelo::ALTURA-1)/2)*47*8],b[96*modelo::ALTURA],p;
    while(in.read((char*)image,sizeof(image))){if(!cnn::executar(image,a,b,p,nullptr))return 4;out.write((char*)&p,sizeof(p));}
    if(in.gcount()!=0)return 5;
}
'''
    cpp=out/"paridade.cpp";cpp.write_text(code,encoding="utf-8")
    exe=out/("paridade.exe" if os.name=="nt" else "paridade")
    compiler=shutil.which(a.compilador) or a.compilador
    env=dict(os.environ);env["PATH"]=str(Path(compiler).parent)+os.pathsep+env.get("PATH","")
    subprocess.run([compiler,"-std=c++11","-O2",str(cpp),"-o",str(exe)],check=True,env=env)
    subprocess.run([str(exe),str(out/"paridade_entradas.bin"),str(out/"paridade_cpp.bin")],check=True,env=env)
    actual=np.fromfile(out/"paridade_cpp.bin",dtype="<f4");expected=np.fromfile(out/"paridade_saidas.bin",dtype="<f4")
    if not len(expected) or actual.shape!=expected.shape:raise AssertionError("Numero de vetores divergente")
    np.testing.assert_allclose(actual,expected,atol=1e-4,rtol=1e-4)
    print(f"PASS: {len(actual)} vetores; maior erro absoluto {np.max(np.abs(actual-expected)):.8f}")

if __name__=="__main__":main()
