"""Exercita treino/exportacao. Os pesos gerados NAO devem ser instalados na vaga."""
import argparse
from pathlib import Path
import subprocess
import sys
import numpy as np
from PIL import Image
from formato import pgm_bytes

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--saida',required=True)
    ap.add_argument('--altura',type=int,default=192)
    args=ap.parse_args();root=Path(args.saida).resolve()
    if root.exists():ap.error('Use uma pasta nova para este teste sintetico')
    rng=np.random.default_rng(7)
    for split,n in [('train',16),('val',4),('test',4)]:
        for label in ('livre','ocupada'):
            out=root/'dataset'/split/(split+'_sintetico')/label;out.mkdir(parents=True)
            for i in range(n):
                img=rng.integers(30,120,(args.altura,96),dtype=np.uint8)
                if label=='ocupada':
                    y0=args.altura//4;y1=args.altura*3//4
                    img[y0:y1,20:76]=rng.integers(150,240,(y1-y0,56),dtype=np.uint8)
                (out/(str(i)+'.pgm')).write_bytes(pgm_bytes(img))
    here=Path(__file__).resolve().parent
    subprocess.run([sys.executable,str(here/'treinar.py'),'--dados',str(root/'dataset'),
                    '--saida',str(root/'artefatos'),'--epocas','2','--batch','8'],check=True)
    print('TESTE SINTETICO CONCLUIDO. Nao mede acuracia de ocupacao real e nao libera o firmware.')

if __name__=='__main__':main()
