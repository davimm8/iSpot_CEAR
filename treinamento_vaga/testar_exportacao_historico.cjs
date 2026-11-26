// Exercita o JavaScript real da exportacao, com respostas HTTP simuladas.
const fs=require('fs'),vm=require('vm'),assert=require('assert');
const source=fs.readFileSync(require('path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const start=source.indexOf('let historicoConfigurado='),end=source.indexOf('status();consultarCorrente();foto();</script>',start);
assert(start>=0&&end>start,'Delimitadores do JavaScript de exportacao');
const nodes=new Map();
function el(id){if(!nodes.has(id))nodes.set(id,{value:'',min:'',max:'',disabled:false,textContent:'',style:{}});return nodes.get(id)}
let chamadas=[],downloads=[],blobAtual,modo='ok',falhou=false;
const context={
 el,token:'csrf-teste',console,Blob,URLSearchParams,AbortController,
 document:{body:{appendChild(){}},createElement(){return{click(){downloads.push(this.download)},remove(){}}}},
 URL:{createObjectURL(b){blobAtual=b;return'blob:teste'},revokeObjectURL(){}},
 setTimeout(cb,n){if(n>=10000)return 0;return setTimeout(cb,1)},
 clearTimeout,
 async fetch(url,opts={}){
  chamadas.push(url);
  if(opts.method==='POST')assert.equal(opts.headers['X-Vaga-Token'],'csrf-teste');
  if(url==='/api/historico/exportar')return new Response('{"token":"sessao-teste","arquivos":2}');
  if(url==='/api/historico/encerrar')return new Response('OK');
  if(url.includes('/pagina?')){
   if(!falhou){falhou=true;return new Response('ocupado',{status:503})}
   const pos=new URL(url,'http://esp').searchParams.get('pos');
   if(modo==='cancelar')el('historicoCancelar').onclick();
   if(modo==='erro')return new Response('erro definitivo',{status:409});
   return new Response(pos==='0:0'?'coluna\r\nprimeiro\r\n':'segundo\r\n',{
    headers:{'X-Historico-Proximo':pos==='0:0'?'1:0':'2:0','X-Historico-Fim':pos==='0:0'?'0':'1'}});
  }
  throw Error(url);
 }
};
vm.createContext(context);vm.runInContext(source.slice(start,end),context);
context.mostrarHistorico({etapa:'pronto',registros:2,bytes:64,limite_bytes:1310720,perdidos_boot:0,corrompidos:0,falhas_boot:0,pronto:true,inicio:'2026-08-06',fim:'2026-11-03'});
(async()=>{
 await el('historicoExportar').onclick();
 assert.deepEqual(downloads,['historico_2026-08-06_a_2026-11-03.csv']);
 assert.equal(await blobAtual.text(),'coluna\r\nprimeiro\r\nsegundo\r\n'); // Blob.text remove BOM UTF-8.
 assert.equal(chamadas.filter(x=>x.includes('pos=0%3A0')).length,2);
 assert.equal(chamadas.at(-1),'/api/historico/encerrar');
 for(const caso of ['cancelar','erro']){
  modo=caso;downloads=[];falhou=true;
  await el('historicoExportar').onclick();
  assert.equal(downloads.length,0);
  assert.equal(chamadas.at(-1),'/api/historico/encerrar');
 }
 const antes=chamadas.length;el('historicoInicio').value='2026-08-05';
 await el('historicoExportar').onclick();assert.equal(chamadas.length,antes);
 console.log('OK: exportacao paginada, repeticao sem duplicar linhas, cancelamento, falha e periodo invalido.');
})().catch(e=>{console.error(e);process.exitCode=1});
