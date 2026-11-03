"""Coletor persistente controlado pelo painel da ESP; salva pares sem rotulo no PC."""
import argparse
from datetime import datetime, timezone
from getpass import getpass
import hashlib
import io
import json
from pathlib import Path
import time
from urllib.parse import urlsplit
from uuid import uuid4

import requests
from requests.auth import HTTPDigestAuth
from PIL import Image
from formato import ler_pgm


def verificar_resposta(response, path):
    if response.status_code == 401:
        raise SystemExit("Senha do painel recusada. Coletor encerrado.")
    if response.status_code >= 400:
        motivo=" ".join(response.text.split())[:300] or "Sem explicacao no corpo da resposta"
        raise requests.HTTPError(f"HTTP {response.status_code} em {path}: {motivo}", response=response)
    response.raise_for_status()


def validar_par(data, headers):
    n = int(headers["X-PGM-Bytes"])
    if not 3000 <= n <= 18500 or len(data) > 282000:
        raise ValueError("Tamanho inesperado do pacote")
    pgm, jpeg = data[:n], data[n:]
    if not jpeg.startswith(b"\xff\xd8"):
        raise ValueError("Par incompleto ou formato incorreto")
    pixels=ler_pgm(pgm)
    with Image.open(io.BytesIO(jpeg)) as im:
        im.load()
        size = f"{im.width}x{im.height}"
    if size != headers["X-Source-Size"]:
        raise ValueError("Resolucao JPEG difere dos metadados")
    roi = [float(x) for x in headers["X-ROI"].split(",")]
    if len(roi) != 4 or not all(0 <= x <= 1 for x in roi) or roi[2] <= 0 or roi[3] <= 0:
        raise ValueError("ROI invalida")
    return pgm, jpeg, {"roi": roi, "source_size": size, "preprocessing":"proporcional-v2", "sample_size": [96,pixels.shape[0]],
        "frame": int(headers["X-Frame-Id"]), "age_ms": int(headers["X-Frame-Age-Ms"])}


def salvar_par(root, pgm, jpeg, info):
    now = datetime.now(timezone.utc)
    local = now.astimezone()
    day = root / local.strftime("%Y-%m-%d")
    day.mkdir(parents=True, exist_ok=True)
    name = local.strftime("%Y-%m-%d_%H-%M-%S_%f") + "_" + uuid4().hex[:8]
    paths = {ext: day / (name + "." + ext) for ext in ("jpg", "pgm", "json")}
    record = dict(info, label=None, received_utc=now.isoformat(),
        received_local=local.isoformat(), capture_id=name,
        files={ext: p.name for ext,p in paths.items()},
        sha256_pgm=hashlib.sha256(pgm).hexdigest(),
        sha256_jpeg=hashlib.sha256(jpeg).hexdigest())
    payloads = {"jpg":jpeg, "pgm":pgm,
        "json":json.dumps(record,indent=2).encode("utf-8")}
    temporary, published = [], []
    # Nunca substituir uma captura existente, mesmo em colisao de identificador.
    if any(p.exists() for p in paths.values()):
        raise FileExistsError(f"Identificador de captura ja existe: {name}")
    try:
        for ext,path in paths.items():
            part = path.with_suffix(path.suffix + ".part")
            with part.open("xb") as f:
                temporary.append(part)
                f.write(payloads[ext])
        # JSON por ultimo: sua presenca confirma a publicacao das duas imagens.
        for part,path in zip(temporary,paths.values()):
            part.rename(path)
            published.append(path)
    except Exception:
        for path in temporary + published:
            path.unlink(missing_ok=True)
        raise
    return paths["jpg"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--esp", required=True, help="http://IP da ESP")
    parser.add_argument("--saida", default="coletas_campo")
    args = parser.parse_args()
    url = urlsplit(args.esp)
    if url.scheme != "http" or not url.hostname or url.username or url.password or url.path not in ("", "/") or url.query or url.fragment:
        parser.error("Informe somente http://IP[:porta]")
    base = args.esp.rstrip("/")
    root = Path(args.saida).resolve()
    root.mkdir(parents=True, exist_ok=True)
    session = requests.Session()
    session.auth = HTTPDigestAuth("admin", getpass("Senha do PAINEL da ESP: "))
    due = 0.0
    active = False
    interval = None
    token = ""
    count = 0
    print(f"Destino: {root}\nHabilite a coleta no painel. Mantenha este processo e o computador ligados.", flush=True)

    def request(method, path, **kwargs):
        response = session.request(method, base + path, timeout=(5, 20), allow_redirects=False, **kwargs)
        verificar_resposta(response,path)
        return response

    try:
        while True:
            try:
                config = request("GET", "/api/coleta?agente=1", headers={"X-Vaga-Token": token}).json()
                token = config["token"]
                enabled = config["enabled"]
                new_interval = int(config["interval_s"])
                if not 30 <= new_interval <= 86400:
                    raise ValueError("Intervalo invalido")
                if enabled and (not active or interval != new_interval):
                    due = time.monotonic()  # Primeira captura imediata; nao recupera horarios perdidos.
                active, interval = enabled, new_interval
                if active and time.monotonic() >= due:
                    due = time.monotonic() + interval
                    try:
                        response = request("GET", "/api/coleta/par")
                        pgm, jpeg, info = validar_par(response.content, response.headers)
                        info["interval_s"] = interval
                        path = salvar_par(root, pgm, jpeg, info)
                        count += 1
                        result = f"Salvos nesta execucao: {count}; ultimo: {path.name}"
                        print(f"{result}\n{path}", flush=True)
                    except (requests.RequestException, ValueError, KeyError, OSError) as exc:
                        result = f"Falha ao salvar: {type(exc).__name__}: {exc}"[:180]
                        print(result, flush=True)
                    request("POST", "/api/coleta/retorno", headers={"X-Vaga-Token": token}, data={"resultado": result})
            except (requests.RequestException, ValueError, KeyError, OSError) as exc:
                print(f"Conexao/coleta indisponivel: {exc}; nova consulta em 2 s", flush=True)
            time.sleep(2)
    except KeyboardInterrupt:
        print("\nColetor encerrado; arquivos preservados. Nenhuma coleta ocorre com este processo fechado.")
    finally:
        session.close()


if __name__ == "__main__":
    main()
