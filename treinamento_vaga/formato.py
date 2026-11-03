"""Contrato proporcional v2 compartilhado pela coleta e treinamento."""
import io
import numpy as np
from PIL import Image

MARCA = b"# vaga-proporcional-v2\n"
ALTURA_MIN, ALTURA_MAX = 32, 192

def altura_saida(w, h):
    if w < 96:
        raise ValueError("Largura original deve ter pelo menos 96 pixels")
    height = (h * 96 + w // 2) // w
    if not ALTURA_MIN <= height <= ALTURA_MAX:
        raise ValueError("Altura proporcional deve ficar entre 32 e 192; ajuste a ROI, sem deformacao")
    return height

def pgm_bytes(array):
    a = np.asarray(array, dtype=np.uint8)
    if a.ndim != 2 or a.shape[1] != 96 or not ALTURA_MIN <= a.shape[0] <= ALTURA_MAX:
        raise ValueError("Dimensoes invalidas")
    return b"P5\n" + MARCA + f"96 {a.shape[0]}\n255\n".encode() + a.tobytes()

def ler_pgm(data):
    if not data.startswith(b"P5\n" + MARCA):
        raise ValueError("PGM antigo/sem identificacao proporcional v2. Nao misture com recortes deformados.")
    with Image.open(io.BytesIO(data)) as im:
        im.load()
        if im.mode != "L" or im.width != 96 or not ALTURA_MIN <= im.height <= ALTURA_MAX:
            raise ValueError("Esperado PGM proporcional, largura 96 e altura 32..192")
        return np.asarray(im,dtype=np.uint8).copy()
