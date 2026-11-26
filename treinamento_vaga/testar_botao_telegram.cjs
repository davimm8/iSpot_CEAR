const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const s=fs.readFileSync(require('node:path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const js=s.split('// TELEGRAM_MANUAL_BEGIN')[1].split('// TELEGRAM_MANUAL_END')[0];
const els={telegramEnviar:{disabled:false},telegramEnvioManual:{textContent:''}};
let confirma=false,pedidos=0,resolver;
const ctx={document:{getElementById:id=>els[id]},confirm:()=>confirma,token:'teste',URLSearchParams,
 fetch:async(url,opt)=>{pedidos++;assert.equal(url,'/api/telegram/enviar');assert.equal(opt.body.get('confirmacao'),'ENVIAR');return new Promise(r=>resolver=()=>r({text:async()=> 'Aceito'}))}};
vm.createContext(ctx);vm.runInContext(js,ctx);
(async()=>{
 confirma=true;await els.telegramEnviar.onclick();assert.equal(pedidos,0);
 vm.runInContext("manualPermitido=true",ctx);confirma=false;
 await els.telegramEnviar.onclick();assert.equal(pedidos,0);
 confirma=true;const envio=els.telegramEnviar.onclick();assert.equal(pedidos,1);assert(els.telegramEnviar.disabled);
 await els.telegramEnviar.onclick();assert.equal(pedidos,1);
 resolver();await envio;assert(!els.telegramEnviar.disabled);assert.equal(els.telegramEnvioManual.textContent,'Aceito');
 console.log('OK: cancelar nao envia; confirmar envia uma vez; clique repetido bloqueado durante requisicao.');
})().catch(e=>{console.error(e);process.exitCode=1});
