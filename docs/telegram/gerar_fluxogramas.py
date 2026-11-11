"""Gera draw.io nativo e fontes Mermaid a partir do mesmo grafo auditado."""
from pathlib import Path
import xml.etree.ElementTree as ET
import json

OUT=Path(__file__).resolve().parent
graphs=[]
def graph(name,nodes,edges): graphs.append((name,nodes,edges))
# id, coluna, linha, tipo (D decisao / P processo / F saida), rotulo
graph('01_decisao',[
('A',0,0,'P','Loop executando com pronto=true'),
('B',0,1,'D','Telegram pronto, não bloqueado, modeloOK e classificação liberada?'),
('C',0,2,'D','Conseguiu copiar situação pelo mutex sem esperar?'),
('D',0,3,'P','Calcular visual válido; sem ele, estado efetivo = inconclusiva'),
('E',0,4,'D','Formato Padrão E estado inconclusiva?'),
('F',0,5,'D','Visual válido E motivo confirmando_quadros?'),
('G',0,6,'P','Sem candidato, estado mudou ou geração mudou: reiniciar tempo visual e criar revisão'),
('H',0,7,'P','Consumo conhecido mudou ou duração completa nova: atualizar revisão somente se não há envio; NÃO reiniciar tempo visual'),
('I',0,8,'D','Existe novidade? Ver fórmula N no guia'),
('J',0,9,'D','Tempo visual atingido? Ocupada 10 s; livre 60 s; inconclusiva Teste 120 s'),
('K',0,10,'D','Revisão não concluída, envio livre e pelo menos 2 s desde preparação anterior?'),
('L',0,11,'D','Conseguiu reservar atomicamente o envio?'),
('M',0,12,'F','Preparar aviso — diagrama 02'),
('X',1,1,'F','NÃO CRIA AVISO nesta passagem; reavalia no loop'),
('Y',1,4,'F','NÃO CRIA AVISO; apaga candidato e invalida revisão anterior se havia candidato'),
('Z',1,8,'F','NÃO CRIA AVISO: estado já comunicado e sem duração completa pendente'),
('W',1,10,'F','AGUARDA; revisão concluída exige nova revisão, não só passagem de tempo')],
[('A','B',''),('B','C','Sim'),('B','X','Não'),('C','D','Sim'),('C','X','Não'),('D','E',''),('E','Y','Sim'),('E','F','Não'),('F','Y','Sim'),('F','G','Não'),('G','H',''),('H','I',''),('I','J','Sim'),('I','Z','Não'),('J','K','Sim'),('J','W','Não'),('K','L','Sim'),('K','W','Não'),('L','M','Sim'),('L','X','Não')])
graph('02_preparacao',[
('A',0,0,'P','Registrar tentativa e reservar envio'),
('B',0,1,'D','Visual válido?'),
('C',0,2,'D','JPEG com tamanho entre 1 e JPEG_CAP?'),
('D',0,3,'D','Conseguiu alocar cópia da foto em PSRAM?'),
('E',0,4,'D','Conseguiu mutex da imagem sem esperar?'),
('F',0,5,'D','Mesmo quadro, geração e estado; amostra ainda válida?'),
('G',0,6,'P','Copiar JPEG usado na decisão'),
('H',0,7,'P','Montar legenda Padrão ou Teste e incluir durações disponíveis'),
('I',0,8,'D','Conseguiu colocar aviso na fila?'),
('J',0,9,'F','AVISO NA FILA — diagrama 03; ainda não comprova entrega'),
('N',1,2,'P','Sem foto: permitido apenas pelo caminho Teste inconclusiva'),
('X',1,5,'F','NÃO ENFILEIRA: liberar memória/reserva; reavaliar no loop após intervalo mínimo'),
('Y',1,8,'F','NÃO ENFILEIRA: liberar memória/reserva; reavaliar no loop')],
[('A','B',''),('B','C','Sim'),('B','N','Não'),('N','H',''),('C','D','Sim'),('C','X','Não'),('D','E','Sim'),('D','X','Não'),('E','F','Sim'),('E','X','Não'),('F','G','Sim'),('F','X','Não'),('G','H',''),('H','I',''),('I','J','Sim'),('I','Y','Não')])
graph('03_transporte',[
('A',0,0,'P','Tarefa retira aviso da fila; tentativas = 0'),
('B',0,1,'D','Idade do aviso < 60 s, revisão atual e sem bloqueio permanente?'),
('C',0,2,'D','Wi-Fi conectado E relógio Unix >= 1700000000?'),
('D',0,3,'D','Espera entre tentativas/transmissões terminou?'),
('E',0,4,'P','Executar HTTPS: sendPhoto se tem foto; sendMessage se não tem; contar tentativa'),
('F',0,5,'D','Resposta completa, JSON com ok=true e HTTP 200?'),
('G',0,6,'D','Corpo inteiro foi enviado, mas confirmação válida não foi obtida?'),
('H',0,7,'D','Erro permanente: HTTP 4xx exceto 408/429, com JSON ok booleano?'),
('I',0,8,'D','Já foram feitas 3 tentativas?'),
('J',0,9,'P','AGUARDAR 5 s; em 429 usar retry_after + 1 s ou 60 s; voltar às verificações'),
('K',1,5,'F','ENTREGA CONFIRMADA: incrementar sucesso e registrar aviso comunicado'),
('L',1,6,'F','ENTREGA INCERTA: registrar como comunicado para evitar duplicação; NÃO repetir'),
('M',1,7,'F','BLOQUEIO PERMANENTE: interromper futuros avisos neste boot'),
('N',1,8,'F','FALHA APÓS 3 TENTATIVAS: não repetir a mesma revisão'),
('O',1,1,'F','DESCARTAR aviso expirado, substituído ou bloqueado'),
('P',1,3,'P','Aguardar 250 ms e reavaliar validade do aviso'),
('Q',1,10,'F','FINALIZAR: liberar foto; revisão marcada concluída; envio desocupado')],
[('A','B',''),('B','C','Sim'),('B','O','Não'),('C','D','Sim'),('C','P','Não'),('D','E','Sim'),('D','P','Não'),('P','B',''),('E','F',''),('F','K','Sim'),('F','G','Não'),('G','L','Sim'),('G','H','Não'),('H','M','Sim'),('H','I','Não'),('I','N','Sim'),('I','J','Não'),('J','B',''),('K','Q',''),('L','Q',''),('M','Q',''),('N','Q',''),('O','Q','')])

mx=ET.Element('mxfile',host='app.diagrams.net',type='device')
for name,nodes,edges in graphs:
    diagram=ET.SubElement(mx,'diagram',id=name,name=name)
    model=ET.SubElement(diagram,'mxGraphModel',grid='1',gridSize='10',page='0',pageScale='1')
    root=ET.SubElement(model,'root');ET.SubElement(root,'mxCell',id='0');ET.SubElement(root,'mxCell',id='1',parent='0')
    lines=['flowchart TD']
    ids={n[0] for n in nodes}
    for ident,col,row,kind,label in nodes:
        shape='rhombus;' if kind=='D' else 'rounded=1;'
        color='#fff2cc' if kind=='D' else '#f8cecc' if kind=='F' else '#dae8fc'
        cell=ET.SubElement(root,'mxCell',id=ident,value=label,style=f'{shape}whiteSpace=wrap;html=0;fillColor={color};fontSize=14;',vertex='1',parent='1')
        ET.SubElement(cell,'mxGeometry',x=str(40+col*620),y=str(40+row*190),width='440',height='140' if kind=='D' else '105',attrib={'as':'geometry'})
        quoted=json.dumps(label,ensure_ascii=False)
        lines.append(f'  {ident}'+('{'+quoted+'}' if kind=='D' else '['+quoted+']'))
    for i,(a,b,label) in enumerate(edges):
        assert a in ids and b in ids
        cell=ET.SubElement(root,'mxCell',id=f'e{i}',value=label,edge='1',parent='1',source=a,target=b,style='edgeStyle=orthogonalEdgeStyle;rounded=0;endArrow=block;html=0;fontSize=12;')
        ET.SubElement(cell,'mxGeometry',relative='1',attrib={'as':'geometry'})
        lines.append(f'  {a} -->'+(f'|{label}|' if label else '')+f' {b}')
    (OUT/(name+'.mmd')).write_text('\n'.join(lines)+'\n',encoding='utf-8')
ET.indent(mx)
ET.ElementTree(mx).write(OUT/'Fluxo_Telegram.drawio',encoding='utf-8',xml_declaration=True)
ET.parse(OUT/'Fluxo_Telegram.drawio')
print('Gerados e validados: draw.io com 3 paginas e 3 fontes Mermaid.')
