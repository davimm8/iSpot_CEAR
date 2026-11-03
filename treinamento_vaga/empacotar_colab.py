"""Monta pacote minimo para Colab: scripts, .ino sem secrets e dataset escolhido."""
import argparse
from pathlib import Path
import zipfile

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--dados",required=True);p.add_argument("--saida",default="pacote_colab.zip")
    a=p.parse_args();here=Path(__file__).resolve().parent;data=Path(a.dados).resolve()
    if not data.is_dir():p.error("Pasta de dados inexistente")
    output=Path(a.saida)
    if output.exists():p.error("O ZIP ja existe; escolha outro nome para preservar o anterior")
    with zipfile.ZipFile(output,"w",zipfile.ZIP_DEFLATED) as z:
        for name in ("formato.py","dados.py","treinar.py","verificar_numerica.py","requirements.txt","requirements-colab.txt"):
            z.write(here/name,"treinamento_vaga/"+name)
        z.write(here.parent/"arduino/MonitorVagaCNN/MonitorVagaCNN.ino","arduino/MonitorVagaCNN/MonitorVagaCNN.ino")
        for split in ("train","val","test"):
            for f in sorted((data/split).glob("*/*/*")):
                if f.is_file() and f.suffix.lower() in (".pgm",".png"):
                    z.write(f,"dataset/"+f.relative_to(data).as_posix())
    print(f"Pacote criado: {output}. Contem IMAGENS; nao contem secrets.h ou senhas.")

if __name__=="__main__":main()
