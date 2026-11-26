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
