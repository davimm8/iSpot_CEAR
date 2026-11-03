"""Importa SOMENTE imagens ja recortadas por vaga de datasets externos."""
import argparse
from pathlib import Path
import hashlib
import re
import numpy as np
from PIL import Image
from formato import altura_saida, pgm_bytes

def reduzir(im):
    # Mesma media inteira por celula usada no firmware, apos conversao cinza.
    a=np.asarray(im.convert("L"),dtype=np.uint8);h,w=a.shape
    altura=altura_saida(w,h)
    out=np.empty((altura,96),dtype=np.uint8)
    for y in range(altura):
        for x in range(96):
            block=a[y*h//altura:(y+1)*h//altura,x*w//96:(x+1)*w//96]
            out[y,x]=int(block.sum(dtype=np.uint64))//block.size
    return out

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--origem",required=True);p.add_argument("--saida",default="dataset")
    p.add_argument("--sessao",required=True);p.add_argument("--rotulo",required=True,choices=["livre","ocupada"])
    a=p.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,80}",a.sessao):p.error("Nome de sessao invalido")
    dst=Path(a.saida)/"train"/a.sessao/a.rotulo;dst.mkdir(parents=True,exist_ok=True)
    count=0
    for file in sorted(Path(a.origem).rglob("*")):
        if file.suffix.lower() not in (".jpg",".jpeg",".png",".pgm"):continue
        try:
            with Image.open(file) as im:out=reduzir(im)
            digest=hashlib.sha256(out.tobytes()).hexdigest()
            (dst/(digest+".pgm")).write_bytes(pgm_bytes(out));count+=1
        except (ValueError,OSError) as exc:print(f"Ignorado {file.name}: {exc}")
    print(f"Importados {count} recortes externos apenas para treino. Validacao/teste devem representar o local real.")

if __name__=="__main__":main()
