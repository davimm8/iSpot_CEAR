"""Verifica integridade do par e armazenamento; nao valida reconhecimento visual."""
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from PIL import Image
from coletar_automatico import validar_par, salvar_par
import coletar_automatico
import numpy as np
from formato import pgm_bytes


class ColetaTest(unittest.TestCase):
    def test_409_exibe_motivo(self):
        response=coletar_automatico.requests.Response()
        response.status_code=409
        response._content=b"Aguarde quadro recente e ROI valida"
        with self.assertRaisesRegex(coletar_automatico.requests.HTTPError,"409 em /api/coleta/par: Aguarde quadro recente e ROI valida"):
            coletar_automatico.verificar_resposta(response,"/api/coleta/par")

    def setUp(self):
        p = io.BytesIO(pgm_bytes(np.full((192,96),30,dtype=np.uint8)))
        j = io.BytesIO(); Image.new("RGB", (320,240), "red").save(j, format="JPEG")
        self.pgm, self.jpg = p.getvalue(), j.getvalue()
        self.headers = {"X-PGM-Bytes": str(len(self.pgm)), "X-Source-Size": "320x240",
            "X-ROI": "0.1,0.1,0.5,0.5", "X-Frame-Id": "12", "X-Frame-Age-Ms": "500"}

    def test_roundtrip(self):
        pgm,jpg,info = validar_par(self.pgm+self.jpg, self.headers)
        with tempfile.TemporaryDirectory() as d:
            path = salvar_par(Path(d),pgm,jpg,info)
            self.assertEqual(path.read_bytes(),self.jpg)
            self.assertEqual(path.with_suffix(".pgm").read_bytes(),self.pgm)
            meta = json.loads(path.with_suffix(".json").read_text())
            self.assertIsNone(meta["label"])
            self.assertEqual(meta["frame"],12)
            self.assertEqual(path.parent.parent,Path(d))
            self.assertEqual(meta["capture_id"],path.stem)
            self.assertEqual({f.stem for f in path.parent.iterdir()},{path.stem})
            self.assertEqual(len(list(path.parent.iterdir())),3)
            local=coletar_automatico.datetime.fromisoformat(meta["received_local"])
            self.assertEqual(path.parent.name,local.strftime("%Y-%m-%d"))
            self.assertTrue(path.stem.startswith(local.strftime("%Y-%m-%d_%H-%M-%S")))
            self.assertFalse(list(Path(d).rglob("*.part")))

    def test_falha_na_publicacao_remove_apenas_captura_incompleta(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            original=salvar_par(root,self.pgm,self.jpg,{})
            rename=Path.rename
            def fail_json(path,target):
                if path.name.endswith('.json.part'):raise OSError('Disco indisponivel')
                return rename(path,target)
            with patch.object(Path,'rename',fail_json), self.assertRaises(OSError):
                salvar_par(root,self.pgm,self.jpg,{})
            self.assertEqual(len(list(root.rglob('*.jpg'))),1)
            self.assertTrue(original.exists())
            self.assertEqual(len(list(root.rglob('*.pgm'))),1)
            self.assertEqual(len(list(root.rglob('*.json'))),1)
            self.assertFalse(list(root.rglob('*.part')))

    def test_truncated(self):
        with self.assertRaises((ValueError,OSError)):
            validar_par(self.pgm+self.jpg[:30], self.headers)

    def test_wrong_size(self):
        self.headers["X-Source-Size"]="640x480"
        with self.assertRaises(ValueError):
            validar_par(self.pgm+self.jpg,self.headers)

    def test_panel_start_stop_resume(self):
        # Simula controle remoto: parado, ligado, parado, ligado. Sem sockets reais.
        owner=self
        class Response:
            status_code=200
            content=owner.pgm+owner.jpg
            headers=owner.headers
            def raise_for_status(self):pass
            def json(self):return self.config
        class Session:
            def __init__(self):self.states=iter([False,True,False,True]);self.downloads=0
            def request(self,method,url,**kwargs):
                r=Response()
                if "?agente" in url:
                    try:enabled=next(self.states)
                    except StopIteration:raise KeyboardInterrupt
                    r.config={"enabled":enabled,"interval_s":120,"token":"test"}
                elif url.endswith("/par"):self.downloads+=1
                return r
            def close(self):pass
        session=Session()
        with tempfile.TemporaryDirectory() as d, \
             patch("sys.argv",["coletor","--esp","http://192.0.2.1","--saida",d]), \
             patch.object(coletar_automatico,"getpass",return_value="test"), \
             patch.object(coletar_automatico.requests,"Session",return_value=session), \
             patch.object(coletar_automatico.time,"sleep"), patch("builtins.print"):
            coletar_automatico.main()
            self.assertEqual(session.downloads,2)
            self.assertEqual(len(list(Path(d).rglob("*.jpg"))),2)


if __name__ == "__main__":
    unittest.main()
