"""Garante delegacao integral do binario ao WebServer, sem socket manual."""
from pathlib import Path
s=(Path(__file__).resolve().parents[1]/'arduino/MonitorVagaCNN/MonitorVagaCNN.ino').read_text(encoding='utf-8')
code=s.split('// PAINEL_BINARIO_BEGIN')[1].split('// PAINEL_BINARIO_END')[0]
assert 'servidor.send_P(200,tipo,(const char*)dados,tamanho);' in code
assert '::send(' not in code and 'cliente.stop' not in code
assert 'enviarBinarioPainel("application/octet-stream",copy,n)' in s
assert 'enviarBinarioPainel(recorte?' in s
print('OK: JPEG/PGM e coleta usam transporte WebServer original, sem escrita direta no socket.')
