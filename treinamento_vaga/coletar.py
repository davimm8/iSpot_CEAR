"""Coleta a entrada EXATA da CNN servida pelo ESP. Nao acessa credenciais da camera."""
import argparse
from datetime import datetime, timezone
from getpass import getpass
import hashlib
import io
import json
from pathlib import Path
import re
import time
from urllib.parse import urlsplit
import requests
from requests.auth import HTTPDigestAuth
from PIL import Image
from formato import ler_pgm

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--esp", required=True, help="Ex.: http://192.168.0.136")
    ap.add_argument("--saida", default="dataset")
    ap.add_argument("--split", required=True, choices=["train", "val", "test"])
    ap.add_argument("--sessao", required=True, help="Mesmo dia/cena deve permanecer no mesmo conjunto")
    ap.add_argument("--rotulo", required=True, choices=["livre", "ocupada"])
    ap.add_argument("--quantidade", type=int, default=30)
    ap.add_argument("--intervalo", type=float, default=10)
    args = ap.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,80}", args.sessao):
        ap.error("Sessao: use apenas letras sem acento, numeros, _ e -")
    u = urlsplit(args.esp)
    if u.scheme != "http" or not u.hostname or u.username or u.password or u.path not in ("", "/") or u.query or u.fragment:
        ap.error("Informe somente http://IP[:porta], sem senha ou caminho")
    if args.intervalo < 2 or args.quantidade < 1:
        ap.error("Intervalo minimo 2 s e quantidade positiva")
    root = Path(args.saida)
    for split in ("train", "val", "test"):
        if split != args.split and (root / split / args.sessao).exists():
            ap.error("Esta sessao ja pertence a outro conjunto")
    session_dir = root / args.split / args.sessao
    out = session_dir / args.rotulo; out.mkdir(parents=True, exist_ok=True)
    auth = HTTPDigestAuth("admin", getpass("Senha do PAINEL do ESP (nao da camera): "))
    session = requests.Session(); session.auth = auth
    hashes = set()
    for file in session_dir.glob("*/*.pgm"):
        hashes.add(hashlib.sha256(ler_pgm(file.read_bytes()).tobytes()).hexdigest())
    metadata = session_dir / "sessao.json"
    previous = json.loads(metadata.read_text()) if metadata.exists() else None
    print("O rotulo e informado por voce. Pare com Ctrl+C ANTES de mudar o estado da vaga.")
    try:
        for attempt in range(args.quantidade):
            try:
                response = session.get(args.esp.rstrip("/") + "/sample.pgm", timeout=(5, 15), allow_redirects=False)
                if response.status_code in (401, 403):
                    raise SystemExit("Autenticacao recusada; confira a senha do painel. Coleta encerrada.")
                response.raise_for_status()
                if len(response.content) > 18500:
                    raise ValueError("Resposta maior que o limite proporcional")
                array = ler_pgm(response.content);pixels=array.tobytes()
                info = {"roi": response.headers.get("X-ROI"), "source_size": response.headers.get("X-Source-Size"),
                    "preprocessing":"proporcional-v2", "sample_size":[96,array.shape[0]]}
                if not all(info.values()):
                    raise ValueError("Metadados ausentes: firmware incorreto?")
                if previous and info != previous:
                    raise SystemExit("ROI/resolucao mudou. Encerre a sessao e revalide o enquadramento.")
                if not previous:
                    metadata.write_text(json.dumps(info,indent=2),encoding="utf-8"); previous=info
                digest = hashlib.sha256(pixels).hexdigest()
                if digest in hashes:
                    print("Quadro identico: ignorado")
                else:
                    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S_%fZ")
                    name = f"{stamp}_{digest[:12]}.pgm"
                    (out/name).write_bytes(response.content);hashes.add(digest)
                    with (session_dir/"coleta.jsonl").open("a",encoding="utf-8") as log:
                        log.write(json.dumps(dict(file=f"{args.rotulo}/{name}", label=args.rotulo,
                            frame=response.headers.get("X-Frame-Id"), sha256=digest, **info))+"\n")
                    print(f"Salvo: {out/name}")
            except (requests.RequestException, ValueError, OSError) as exc:
                print(f"Amostra nao salva: {exc}")
            if attempt+1 < args.quantidade:
                time.sleep(args.intervalo)
    except KeyboardInterrupt:
        print("\nColeta encerrada; arquivos preservados.")

if __name__ == "__main__":
    main()
