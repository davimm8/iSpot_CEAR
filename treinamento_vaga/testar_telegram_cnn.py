"""Entrada compativel: a validacao atual usa eventos FIFO em vez de revisao substituivel."""
from pathlib import Path
import runpy
runpy.run_path(str(Path(__file__).with_name('testar_fila_telegram.py')), run_name='__main__')
