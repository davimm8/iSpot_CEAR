// Exercita o JavaScript real do painel sem rede/hardware.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const src=fs.readFileSync(require('node:path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const ui=src.slice(src.indexOf('const el=id=>'),src.indexOf('function mostrarResumo(s)'));
const poll=src.split('// CORRENTE_POLL_BEGIN:')[1].split('\n').slice(1).join('\n').split('// CORRENTE_POLL_END')[0];
const error=src.slice(src.indexOf('function semComunicacao(mensagem)'),src.indexOf('async function status()'));
let now=10000,timers=[],fail=false;
const elements={};
function element(id){return elements[id]??=( {value:id==='scale'?'32':'',textContent:'',style:{},disabled:false,
 replaceChildren(){},classList:{remove(){},toggle(){}},clientWidth:600,getContext:()=>new Proxy({}, {get:()=>()=>{}})} );}
const sample={valida:true,calibrando:false,idade_ms:100,sequencia:1,modo:'ac',estado:'consumo_detectado',motivo:'medicao_disponivel',ac_a:10,dc_a:0,total_a:10,mv:2500,zero_mv:2500,ruido_a:0,hz:1000,limiar_a:1,limiar_efetivo_a:1,calibracao_salva:true,janelas_descartadas:0};
const sandbox={document:{getElementById:element},window:{devicePixelRatio:1},Date:{now:()=>now},AbortController,
 setTimeout:(f,ms)=>{timers.push(ms);return timers.length},clearTimeout(){},
 fetch:async()=>{if(fail)throw Error('HTTP indisponivel');return {ok:true,json:async()=>({corrente:{...sample}})}}};
vm.createContext(sandbox);vm.runInContext('let correnteInicializada=false;'+ui+poll+error,sandbox);
(async()=>{
 await sandbox.consultarCorrente();assert.equal(element('current').textContent,'10.00');
 assert.equal(timers.at(-1),1000);
 sandbox.semComunicacao('Falha so no status da camera');assert.equal(element('current').textContent,'10.00');
 fail=true;now+=1000;await sandbox.consultarCorrente();assert.equal(element('current').textContent,'10.00');
 assert.match(element('stateDetail').textContent,/última amostra/);
 now+=1000;sandbox.atualizarEscalaCorrente();assert.equal(element('current').textContent,'10.00');
 now+=2000;sandbox.verificarIdadeCorrente();assert.equal(element('current').textContent,'10.00');
 assert.equal(element('badgeText').textContent,'ÚLTIMA MEDIÇÃO VÁLIDA');
 assert.match(element('stateDetail').textContent,/não representa uma leitura atual/);
 // Recupera imediatamente, sem repetir uma janela no grafico.
 fail=false;sample.sequencia++;sample.ac_a=20;await sandbox.consultarCorrente();
 assert.equal(element('current').textContent,'20.00');
 sample.valida=false;sample.motivo='sinal_fora_faixa';sample.ac_a=999;
 await sandbox.consultarCorrente();assert.equal(element('current').textContent,'20.00');
 assert.equal(element('badgeText').textContent,'ÚLTIMA MEDIÇÃO VÁLIDA');
 assert.equal(element('state').textContent,'Inconclusivo');
 sample.valida=false;sample.calibrando=true;sample.motivo='calibrando_sem_corrente';
 await sandbox.consultarCorrente();assert.equal(element('current').textContent,'—');
 assert.equal(element('state').textContent,'Calibrando');
 console.log('OK: corrente independente, retencao sinalizada sem validar leitura antiga/invalida, recuperacao e calibracao.');
})().catch(e=>{console.error(e);process.exitCode=1});
