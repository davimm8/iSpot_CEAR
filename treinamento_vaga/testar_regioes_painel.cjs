const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const src=fs.readFileSync(require('node:path').join(__dirname,'../arduino/MonitorVagaCNN/MonitorVagaCNN.ino'),'utf8');
const code=src.split('// ROI_HISTORICO_UI_BEGIN')[1].split('// ROI_HISTORICO_UI_END')[0];
const els={};function el(id){return els[id]??={value:'',textContent:'',children:[],replaceChildren(){this.children=[]},appendChild(o){this.children.push(o)}}}
let sim=false,posts=0,ok=true,bloqueios=0;
const ctx={document:{getElementById:el,createElement:()=>({})},confirm:()=>sim,token:'teste',URLSearchParams,
 roi:{},roiSalva:{},bloquearRoi:()=>bloqueios++,desenhar(){},fetch:async(url,opt)=>{
 posts++;assert.equal(url,'/api/roi/restaurar');assert.equal(opt.body.get('id'),'0');assert.equal(opt.body.get('revisao'),'7');
 assert.equal(opt.body.get('confirmacao'),'RESTAURAR');return {ok,text:async()=>ok?'Restaurada':'Falha'};
}};
vm.createContext(ctx);vm.runInContext(code,ctx);
const treino={id:0,nome:'Treinamento',utc:0,x:.3220626,y:.0859862,w:.3594998,h:.9140138};
(async()=>{
 ctx.mostrarRegioes({ativa:0,revisao:7,salvo:true,itens:[treino]});
 assert.match(el('roiHistorico').children[0].textContent,/EM USO/);
 await el('roiTreino').onclick();assert.equal(posts,0);
 sim=true;ok=false;await el('roiTreino').onclick();assert.equal(posts,1);assert.equal(bloqueios,0);
 ok=true;await el('roiTreino').onclick();assert.equal(bloqueios,1);assert.equal(ctx.roi.x,treino.x);assert.equal(ctx.roi.h,treino.h);
 console.log('OK: restauracao exata, confirmacao, revisao enviada e falha nao aplicada ao painel.');
})().catch(e=>{console.error(e);process.exitCode=1});
