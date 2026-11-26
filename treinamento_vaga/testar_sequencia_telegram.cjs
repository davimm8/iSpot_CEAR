const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const src=fs.readFileSync(require('node:path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const code=src.split('// TELEGRAM_TABELA_BEGIN')[1].split('// TELEGRAM_TABELA_END')[0];
function node(){return {textContent:'',style:{},children:[],appendChild(n){this.children.push(n)},replaceChildren(){this.children=[]},setAttribute(){}}}
const elements={};const el=id=>elements[id]??=node();
const ctx={el,document:{createElement:node}};vm.createContext(ctx);vm.runInContext(code,ctx);
const s={telegram:'aguardando_estado',telegram_fila:0,telegram_condicoes:{
 configurado:true,servico:true,modelo:true,wifi:true,horario:true,avaliado:true,
 passo:2,novidade_avaliada:false,novo:false,preparo:'Sem imagem recente',acao:'Confira a camera'}};
ctx.mostrarCondicoesTelegram(s);
assert.equal(el('telegramCondicoes').children.length,5);
assert.match(el('telegramCondicoes').children[0].textContent,/Não avaliado/);
assert.match(el('telegramCondicoes').children[1].textContent,/✕/);
assert.match(el('telegramCondicoes').children[3].textContent,/Não avaliado/);
assert.equal(el('telegramAcao').textContent,'Confira a camera');
Object.assign(s.telegram_condicoes,{passo:3,novidade_avaliada:true,novo:true,minimo_ms:10000,decorrido_ms:3000});
ctx.mostrarCondicoesTelegram(s);assert.match(el('telegramPreparo').textContent,/faltam 7 s/);
Object.assign(s.telegram_condicoes,{passo:1,novo:false});
ctx.mostrarCondicoesTelegram(s);assert.match(el('telegramResultado').textContent,/nenhuma mudança/);
Object.assign(s.telegram_condicoes,{passo:2,novidade_avaliada:false});s.telegram_fila=1;s.telegram='enviando';
ctx.mostrarCondicoesTelegram(s);assert.match(el('telegramTransporte').textContent,/ENVIANDO/);
s.telegram_condicoes.wifi=false;ctx.mostrarCondicoesTelegram(s);assert.match(el('telegramTransporte').textContent,/sem Wi-Fi/);
s.telegram_fila=0;s.telegram_ultimo_resultado=2;ctx.mostrarCondicoesTelegram(s);
assert.match(el('telegramUltimo').textContent,/ENTREGA NÃO CONFIRMADA/);
s.telegram_ultimo_resultado=1;s.telegram_ultimo_evento_utc=1800000000;ctx.mostrarCondicoesTelegram(s);
assert.match(el('telegramUltimo').textContent,/ENVIADO E CONFIRMADO/);
ctx.mostrarCondicoesTelegram({});assert.equal(el('telegramCondicoes').children.length,0);
console.log('OK: cinco etapas, nao avaliado, contagem, ausencia de novidade, fila independente e entrega incerta.');

// Falha de consulta preserva as cinco etapas e a ultima entrega; retorno atualiza.
vm.runInContext(src.split('function semComunicacao(mensagem){')[1].split('async function status(){')[0].replace(/^/, 'function semComunicacao(mensagem){'),ctx);
Object.assign(s.telegram_condicoes,{passo:3,novo:true,novidade_avaliada:true,minimo_ms:10000,decorrido_ms:3000,reinicios:2,ultimo_reinicio:'Estado da vaga mudou'});
ctx.mostrarCondicoesTelegram(s);
const linhas=el('telegramCondicoes').children.map(n=>n.textContent);
const entrega=el('telegramUltimo').textContent;
assert.match(el('telegramConfirmacao').textContent,/3 de 10 s/);
assert.match(el('telegramConfirmacao').textContent,/Estado da vaga mudou/);
ctx.semComunicacao('Tempo excedido');
assert.deepEqual(el('telegramCondicoes').children.map(n=>n.textContent),linhas);
assert.equal(el('telegramUltimo').textContent,entrega);
assert.match(el('telegramConexao').textContent,/resposta; n/);
ctx.mostrarCondicoesTelegram(s);assert.match(el('telegramConexao').textContent,/conectado/);
s.telegram_fila=1;s.telegram='enviando';ctx.mostrarCondicoesTelegram(s);
assert.equal(el('telegramResultado').textContent,'ENVIANDO AO TELEGRAM');
console.log('OK: interrupcao preserva diagnostico, retorno atualiza, reinicio explicado e envio em andamento prioritario.');

s.telegram_condicoes.wifi=true;
s.telegram_rede={fase:'transmitindo mensagem/foto',tentativa:18,duracao_ms:4200,bytes_enviados:2048,bytes_total:80000,ultimo_erro:'Operacao HTTPS falhou',fase_ultimo_erro:'conectando HTTPS',ultimo_http:0,ultimo_codigo:32774,ultimo_errno:110};
ctx.mostrarCondicoesTelegram(s);
assert.match(el('telegramRede').textContent,/2048\/80000/);
assert.match(el('telegramRede').textContent,/32774/);
assert.match(el('telegramTransporte').textContent,/transmitindo mensagem/);
ctx.semComunicacao('Sem resposta');assert.match(el('telegramRede').textContent,/32774/);
console.log('OK: progresso e ultimo erro de transporte visiveis, preservados sem comunicacao.');
