"""Gera paginas PNG para revisar visualmente recortes e seus rotulos."""
import argparse
from pathlib import Path
from PIL import Image,ImageDraw

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--dados',default='dataset');p.add_argument('--saida',default='artefatos/revisao')
    a=p.parse_args();root=Path(a.dados);out=Path(a.saida);out.mkdir(parents=True,exist_ok=True)
    files=sorted(f for f in root.glob('*/*/*/*') if f.suffix.lower() in ('.pgm','.png'))
    if not files:raise SystemExit('Nenhuma amostra encontrada')
    for offset in range(0,len(files),12):
        page=Image.new('RGB',(4*220,3*260),'white');draw=ImageDraw.Draw(page)
        for i,file in enumerate(files[offset:offset+12]):
            x=(i%4)*220;y=(i//4)*260
            with Image.open(file) as im:
                preview=im.convert('RGB');preview.thumbnail((192,192));page.paste(preview,(x+8,y+8))
            split,session,label,name=file.relative_to(root).parts
            draw.text((x+8,y+204),f'{split} / {label}\n{session[:30]}\n{name[:28]}',fill='black')
        dst=out/f'pagina_{offset//12+1:03d}.png';page.save(dst);print(dst)
    print('Abra os PNGs e confira TODOS os rotulos. Corrija a pasta da amostra original, nao a pagina de revisao.')

if __name__=='__main__':main()
