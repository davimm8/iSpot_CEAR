"""Contrato proporcional v2: largura 96, altura fixa por dataset/modelo, cinza uint8."""
from pathlib import Path
import hashlib
import json
import numpy as np
from PIL import Image
from formato import ler_pgm

CLASSES = ("livre", "ocupada")
SPLITS = ("train", "val", "test")

def carregar_imagem(path):
    return ler_pgm(Path(path).read_bytes())

def carregar_dataset(root):
    root = Path(root)
    result, sessoes, hashes, manifest = {}, {}, {}, []
    shape=None
    for split in SPLITS:
        xs, ys = [], []
        for sessao in sorted((root / split).glob("*")):
            if not sessao.is_dir():
                continue
            if sessao.name in sessoes and sessoes[sessao.name] != split:
                raise ValueError(f"Sessao {sessao.name} aparece em dois conjuntos. Separe por dia/sessao antes de coletar.")
            sessoes[sessao.name] = split
            for label, nome in enumerate(CLASSES):
                for p in sorted((sessao / nome).glob("*")):
                    if p.suffix.lower() not in (".pgm", ".png"):
                        continue
                    img = carregar_imagem(p)
                    if shape is not None and img.shape!=shape:
                        raise ValueError(f"Dimensoes diferentes no dataset: {img.shape} vs {shape}: {p}. Use uma ROI/proporcao fixa por modelo.")
                    shape=img.shape
                    digest = hashlib.sha256(img.tobytes()).hexdigest()
                    if digest in hashes:
                        previous = hashes[digest]
                        raise ValueError(f"Imagem duplicada: {p} e {previous}. Remova duplicatas; nao copie imagens entre conjuntos.")
                    hashes[digest] = str(p)
                    xs.append(img); ys.append(label)
                    manifest.append(dict(split=split, session=sessao.name, label=nome,
                                         path=str(p.relative_to(root)), sha256=digest))
        if not xs or set(ys) != {0, 1}:
            raise ValueError(f"O conjunto {split} precisa conter exemplos das DUAS classes.")
        result[split] = (np.asarray(xs)[..., None].astype(np.float32) / 255.0,
                         np.asarray(ys, dtype=np.int32))
    return result, manifest

def metricas(y, p, baixo=.15, alto=.85):
    y = np.asarray(y); p = np.asarray(p)
    pred = (p >= .5).astype(int)
    aceito = (p <= baixo) | (p >= alto)
    conf = [[int(np.sum((y == a) & (pred == b))) for b in (0, 1)] for a in (0, 1)]
    tp, fn = conf[1][1], conf[1][0]
    fp = conf[0][1]
    precisao = tp / (tp + fp) if tp + fp else None
    recall = tp / (tp + fn) if tp + fn else None
    return {
        "n": int(len(y)), "classes": list(CLASSES),
        "matriz_linhas_reais_colunas_preditas": conf,
        "acuracia_sem_rejeicao": float(np.mean(pred == y)),
        "precisao_ocupada": precisao, "recall_ocupada": recall,
        "cobertura_com_rejeicao": float(np.mean(aceito)),
        "acuracia_entre_aceitos": float(np.mean(pred[aceito] == y[aceito])) if np.any(aceito) else None,
        "falsos_livres_aceitos": int(np.sum((y == 1) & (p <= baixo))),
        "falsos_ocupados_aceitos": int(np.sum((y == 0) & (p >= alto))),
        "inconclusivos": int(np.sum(~aceito)),
        "limiar_livre": baixo, "limiar_ocupada": alto,
    }

def escrever_json(path, data):
    Path(path).write_text(json.dumps(data, indent=2, ensure_ascii=False, allow_nan=False), encoding="utf-8")
