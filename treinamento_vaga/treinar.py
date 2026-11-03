"""Treina CNN pequena e exporta pesos para MonitorVagaCNN. Nao libera uso automaticamente."""
import argparse
import hashlib
import os
from pathlib import Path
os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL","2")
os.environ.setdefault("TF_NUM_INTRAOP_THREADS","2")
os.environ.setdefault("TF_NUM_INTEROP_THREADS","1")
import numpy as np
from dados import carregar_dataset, metricas, escrever_json

def construir(tf, altura=96):
    return tf.keras.Sequential([
        tf.keras.layers.Input(shape=(altura,96,1)),
        tf.keras.layers.Conv2D(8,3,strides=2,padding="valid",activation="relu",name="conv1"),
        tf.keras.layers.Conv2D(12,3,strides=2,padding="valid",activation="relu",name="conv2"),
        tf.keras.layers.Conv2D(16,3,strides=2,padding="valid",activation="relu",name="conv3"),
        tf.keras.layers.GlobalAveragePooling2D(name="gap"),
        tf.keras.layers.Dense(2,activation="softmax",name="dense"),
    ],name="vaga_cnn_v2")

def exportar(model, out, entrada, p, baixo, alto):
    arrays={}
    expected={"conv1":((3,3,1,8),(8,)),"conv2":((3,3,8,12),(12,)),
              "conv3":((3,3,12,16),(16,)),"dense":((16,2),(2,))}
    for name, shapes in expected.items():
        w,b=model.get_layer(name).get_weights()
        if (w.shape,b.shape)!=shapes:raise ValueError("Modelo incompativel com o firmware")
        arrays[name+"_w"]=w;arrays[name+"_b"]=b
    blob=b"".join(v.tobytes() for v in arrays.values())
    altura=entrada.shape[0]
    model_id="cnn_v2_"+str(altura)+"_"+hashlib.sha256(blob).hexdigest()[:16]
    lines=["#pragma once","// Gerado por treinar.py; nao editar pesos manualmente.","namespace modelo {",
           "constexpr bool TREINADO=true;","constexpr unsigned VERSAO=2;",
           f"constexpr unsigned LARGURA=96, ALTURA={altura};",
           f'constexpr const char *ID="{model_id}";',
           f"constexpr float LIMIAR_LIVRE={baixo:.9e}f, LIMIAR_OCUPADA={alto:.9e}f;"]
    for name,a in arrays.items():
        values=[f"{float(x):.9e}f" for x in a.ravel()]
        lines.append(f"const float {name}[{a.size}]={{\n"+",\n".join(",".join(values[i:i+8]) for i in range(0,len(values),8))+"\n};")
    values=[str(int(x)) for x in entrada.ravel()]
    lines.append(f"const unsigned char teste_imagem[{entrada.size}]={{\n"+",\n".join(",".join(values[i:i+96]) for i in range(0,len(values),96))+"\n};")
    lines.append(f"const float teste_probabilidade={float(p):.9e}f;\n}}\n")
    (out/"modelo_vaga.h").write_text("\n".join(lines),encoding="utf-8")
    np.savez(out/"pesos.npz",**arrays)
    return model_id

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dados",default="dataset");ap.add_argument("--saida",default="artefatos")
    ap.add_argument("--epocas",type=int,default=60);ap.add_argument("--batch",type=int,default=32)
    ap.add_argument("--seed",type=int,default=42)
    ap.add_argument("--inicializar",help="modelo.keras da MESMA arquitetura para ajuste local")
    ap.add_argument("--limiar-livre",type=float,default=.15);ap.add_argument("--limiar-ocupada",type=float,default=.85)
    args=ap.parse_args()
    if args.epocas<1 or args.batch<1 or not 0<args.limiar_livre<args.limiar_ocupada<1:ap.error("Parametros invalidos")
    out=Path(args.saida)
    if (out/"modelo_vaga.h").exists():raise SystemExit("A pasta ja contem um modelo. Use outra --saida para preservar o ensaio anterior.")
    data,manifest=carregar_dataset(args.dados)
    import tensorflow as tf
    tf.keras.utils.set_random_seed(args.seed)
    tf.config.threading.set_intra_op_parallelism_threads(2);tf.config.threading.set_inter_op_parallelism_threads(1)
    altura=data["train"][0].shape[1]
    model=construir(tf,altura)
    if args.inicializar:
        previous=tf.keras.models.load_model(args.inicializar,compile=False)
        model.set_weights(previous.get_weights())
    model.compile(optimizer=tf.keras.optimizers.Adam(learning_rate=1e-3),
                  loss="sparse_categorical_crossentropy",metrics=["accuracy"])
    x,y=data["train"];vx,vy=data["val"]
    counts=np.bincount(y,minlength=2);weights={i:len(y)/(2*counts[i]) for i in (0,1)}
    # Augmentacao somente no treino. Nao cria independência entre dias/veiculos.
    def augment(a,b):
        a=tf.image.random_brightness(a,.12)
        a=tf.image.random_contrast(a,.8,1.2)
        return tf.clip_by_value(a,0,1),b
    opts=tf.data.Options();opts.threading.private_threadpool_size=2
    ds=tf.data.Dataset.from_tensor_slices((x,y)).shuffle(len(y),seed=args.seed).map(augment).batch(args.batch).with_options(opts)
    val=tf.data.Dataset.from_tensor_slices((vx,vy)).batch(args.batch).with_options(opts)
    history=model.fit(ds,validation_data=val,epochs=args.epocas,class_weight=weights,
        callbacks=[tf.keras.callbacks.EarlyStopping(monitor="val_loss",patience=8,restore_best_weights=True)],verbose=2)
    out.mkdir(parents=True,exist_ok=True)
    model.save(out/"modelo.keras")
    # Primeira imagem de treino para autoteste, sem embarcar imagem do teste reservado.
    example=np.rint(x[0]*255).astype(np.uint8)
    p=float(model(x[:1],training=False).numpy()[0,1])
    model_id=exportar(model,out,example,p,args.limiar_livre,args.limiar_ocupada)
    report={"model_id":model_id,"parameters":model.count_params(),"tensorflow":tf.__version__,
            "seed":args.seed,"input_shape":[altura,96,1],"preprocessing":"proporcional-v2",
            "architecture":"gray-conv8s2-conv12s2-conv16s2-GAP-dense2-float32", "results":{}}
    for split,(images,labels) in data.items():
        probs=np.concatenate([model(images[i:i+args.batch],training=False).numpy()[:,1] for i in range(0,len(labels),args.batch)])
        report["results"][split]=metricas(labels,probs,args.limiar_livre,args.limiar_ocupada)
        np.savez(out/(split+"_previsoes.npz"),y=labels,p=probs)
    # Vetores para comparar o nucleo C++ real contra Keras, incluindo imagens reais e extremos.
    probe=np.concatenate([np.rint(x[:min(8,len(x))]*255).astype(np.uint8),np.zeros((1,altura,96,1),np.uint8),np.full((1,altura,96,1),255,np.uint8)])
    prob=model(probe.astype(np.float32)/255,training=False).numpy()[:,1]
    probe.tofile(out/"paridade_entradas.bin");np.asarray(prob,dtype="<f4").tofile(out/"paridade_saidas.bin")
    escrever_json(out/"relatorio.json",report);escrever_json(out/"manifesto.json",manifest)
    escrever_json(out/"historico.json",history.history)
    print(f"Modelo salvo em {out}. Avalie relatorio.json e execute verificar_numerica.py ANTES de copiar os pesos.")
    print("O firmware continua bloqueado ate LIBERAR_CLASSIFICACAO=true. Resultado sintetico nao valida reconhecimento real.")

if __name__=="__main__":main()
