const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const src=fs.readFileSync(require('node:path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const code=src.split('// TELEGRAM_TABELA_BEGIN')[1].split('// TELEGRAM_TABELA_END')[0];
function node(){return {textContent:'',style:{},children:[],appendChild(n){this.children.push(n)},replaceChildren(){this.children=[]},setAttribute(){}}}
const elements={};const el=id=>elements[id]??=node();
const ctx={el,document:{createElement:node}};vm.createContext(ctx);vm.runInContext(code,ctx);
const s={telegram_formato:'padrao',telegram:'aguardando_estado',telegram_ok:0,telegram_condicoes:{
 configurado:true,servico:true,modelo:true,wifi:true,horario:true,avaliado:true,permitido:true,confirmado:true,
 novo:true,estavel:false,liberado:true,decorrido_ms:5000,minimo_ms:10000,preparo:'Aguardando condições'}};
ctx.mostrarCondicoesTelegram(s);
const rows=el('telegramCondicoes').children;
assert.equal(rows.length,10);assert.equal(rows[8].children[1].textContent,'✕');
assert.match(rows[8].children[2].textContent,/5.0 \/ 10 s/);
s.telegram_condicoes.estavel=true;s.telegram_condicoes.decorrido_ms=12000;
s.telegram_condicoes.novo=false;s.telegram_ok=1;
ctx.mostrarCondicoesTelegram(s);
assert.equal(el('telegramCondicoes').children[7].children[1].textContent,'✕');
assert.equal(el('telegramCondicoes').children[8].children[1].textContent,'✓');
s.telegram_condicoes.avaliado=false;ctx.mostrarCondicoesTelegram(s);
assert.equal(el('telegramCondicoes').children[8].children[1].textContent,'✕');
ctx.mostrarCondicoesTelegram({});assert.equal(el('telegramCondicoes').children.length,0);
console.log('OK: tabela Telegram, tempo pendente, deduplicacao, avaliacao indisponivel.');
