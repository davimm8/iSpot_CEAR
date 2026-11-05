/*
  HSTS023R 200 A / 2.5 V +/- 0.625 V, ESP32-S3 N8R2. Adaptacao direta do sketch WROOM.
  Uma passagem, SEM divisor no GPIO16. Somente sensor 2,5 V +/- 0,625 V.
  Interface local, sem servicos externos e sem bibliotecas extras.
  Rede: ESP32-Corrente | senha: Corrente32!
  Pagina: http://192.168.4.1 | usuario: admin | senha: Corrente32!
  Altere SENHA_PAINEL abaixo para personalizar (8 a 63 caracteres).
*/
// 1. BIBLIOTECAS E CONFIGURACOES
#include <Arduino.h>
#define CONSOLE Serial0 // Conector USB-UART, 115200 baud.
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <math.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

constexpr uint8_t PIN_SENSOR = 16;
constexpr int PIN_LED = -1; // LED GPIO2 do WROOM nao existe nesta S3.
constexpr bool LED_ATIVO_BAIXO = false;
constexpr char NOME_REDE[] = "ESP32-Corrente";
constexpr char SENHA_PAINEL[] = "Corrente32!";
constexpr float PASSAGENS = 1.0f;
constexpr float CORRENTE_NOMINAL_A = 200.0f;
constexpr float EXCURSAO_MV = 625.0f;
constexpr float FATOR_DIVISOR = 1.0f;
constexpr float MV_POR_A = EXCURSAO_MV / CORRENTE_NOMINAL_A / FATOR_DIVISOR * PASSAGENS;
constexpr unsigned N_JANELA = 1000;
constexpr unsigned N_CALIBRACAO = 2000;

#if !defined(CONFIG_IDF_TARGET_ESP32S3)
#error "Selecione ESP32S3 Dev Module na Arduino IDE."
#endif

// 2. TIPOS E ESTADO
struct Leitura {
  float mv = 0, zero = 2500, dc = 0, ac = 0, total = 0;
  float ruidoZero = 0, hz = 0;
  unsigned atrasos = 0;
  uint32_t instante = 0;
  bool calibrado = false, calibrando = false, erroZero = false, saturado = false;
};
Leitura leitura;
portMUX_TYPE trava = portMUX_INITIALIZER_UNLOCKED;
bool pedidoCalibracao = false;
bool tarefaOk = false;
WebServer servidor(80);
Preferences memoria;
String ssid, senhaWifi, csrf;
bool modoAC = true;
bool reconectar = false;
uint32_t reconectarEm = 0, ultimaTentativa = 0, ultimoSerial = 0;
String ipAnunciado;

// 3. DECLARACOES DAS FUNCOES
Leitura copiarLeitura();
void iniciarCalibracao();
void tarefaSensor(void *);
bool valida(const Leitura &l);
String estadoSensor(const Leitura &l);
String json(const String &s);
bool acesso();
bool acessoPost();
void imprimirAcesso();
void statusPagina();
void salvarWifi();
extern const char PAGINA[] PROGMEM;

// 4. SETUP: inicializacao original, adaptada para S3.
void setup() {
  CONSOLE.begin(115200);
  if (PIN_LED >= 0) { pinMode(PIN_LED, OUTPUT); digitalWrite(PIN_LED, LED_ATIVO_BAIXO ? HIGH : LOW); }
  pinMode(PIN_SENSOR, INPUT); analogReadResolution(12);
  analogSetPinAttenuation(PIN_SENSOR, ADC_11db);
  if (!memoria.begin("corrente-ui", false)) {
    CONSOLE.println("Falha ao abrir memoria."); while (true) delay(1000);
  }
  size_t len = memoria.getBytesLength("wifi");
  if (len >= 2 && len <= 97) {
    char dados[98] = {};
    memoria.getBytes("wifi", dados, len);
    size_t a = strnlen(dados, len);
    if (a > 0 && a <= 32 && a + 1 < len && dados[len - 1] == 0) {
      ssid = dados; senhaWifi = dados + a + 1;
    }
  }
  modoAC = memoria.getBool("ac", true);
  WiFi.persistent(false); WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(IPAddress(192,168,4,1), IPAddress(192,168,4,1), IPAddress(255,255,255,0));
  if (!WiFi.softAP(NOME_REDE, SENHA_PAINEL)) CONSOLE.println("Falha ao iniciar ponto de acesso.");
  WiFi.setAutoReconnect(true);
  if (!ssid.isEmpty()) WiFi.begin(ssid.c_str(), senhaWifi.c_str());
  char nonce[17]; snprintf(nonce, sizeof(nonce), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
  csrf = nonce;
  servidor.on("/", HTTP_GET, []() {
    if (!acesso()) return;
    String page = FPSTR(PAGINA); page.replace("@@CSRF@@", csrf);
    servidor.sendHeader("Cache-Control", "no-store");
    servidor.send(200, "text/html; charset=utf-8", page);
  });
  servidor.on("/status", HTTP_GET, statusPagina);
  servidor.on("/wifi", HTTP_POST, salvarWifi);
  servidor.on("/mode", HTTP_POST, []() {
    if (!acessoPost()) return;
    String modo = servidor.arg("mode");
    if (modo != "ac" && modo != "dc") { servidor.send(400, "text/plain", "Modo invalido"); return; }
    if (!memoria.putBool("ac", modo == "ac")) { servidor.send(500, "text/plain", "Erro ao salvar"); return; }
    modoAC = modo == "ac";
    servidor.send(200, "text/plain; charset=utf-8", "Modo atualizado. Nao e necessario recalibrar para trocar o modo.");
  });
  servidor.on("/calibrate", HTTP_POST, []() {
    if (!acessoPost()) return;
    if (!tarefaOk) { servidor.send(503, "text/plain", "Aquisicao indisponivel"); return; }
    iniciarCalibracao();
    servidor.send(200, "text/plain; charset=utf-8", "Mantenha corrente ZERO por pelo menos 5 segundos.");
  });
  servidor.onNotFound([]() { servidor.send(404, "text/plain", "Pagina inexistente"); });
  servidor.begin();
  tarefaOk = xTaskCreatePinnedToCore(tarefaSensor, "sensor", 4096, nullptr, 2, nullptr, 1) == pdPASS;
  imprimirAcesso();
}

// 5. LOOP: painel, comandos, diagnostico e reconexao.
void loop() {
  servidor.handleClient();
  if (WiFi.status() == WL_CONNECTED) {
    String ipAtual = WiFi.localIP().toString();
    if (ipAtual != ipAnunciado) {
      ipAnunciado = ipAtual;
      CONSOLE.println("PAINEL NA SUA REDE: http://" + ipAtual);
      CONSOLE.println("Usuario: admin | Senha: " + String(SENHA_PAINEL));
    }
  } else if (!ipAnunciado.isEmpty()) {
    CONSOLE.println("Wi-Fi do roteador desconectado; reconectando.");
    ipAnunciado = "";
  }
  if (CONSOLE.available()) {
    char c = CONSOLE.read();
    if (c == 'z' || c == 'Z') { if (tarefaOk) iniciarCalibracao(); }
    if (c == 'i' || c == 'I') imprimirAcesso();
  }
  Leitura l = copiarLeitura();
  bool on = l.calibrando ? ((millis() / 500) % 2) : valida(l) ? true : ((millis() / 150) % 2);
  if (PIN_LED >= 0) digitalWrite(PIN_LED, (on != LED_ATIVO_BAIXO) ? HIGH : LOW);
  if (millis() - ultimoSerial >= 1000) {
    ultimoSerial = millis();
    if (valida(l)) CONSOLE.printf("GPIO%u: %.1f mV | DC: %.2f A | AC RMS: %.2f A | RMS total: %.2f A\n",
                                 PIN_SENSOR, l.mv, l.dc, l.ac, l.total);
    else CONSOLE.printf("GPIO%u: %.1f mV | %s\n", PIN_SENSOR, l.mv, estadoSensor(l).c_str());
  }
  if (reconectar && (int32_t)(millis() - reconectarEm) >= 0) {
    reconectar = false; WiFi.disconnect(false, false);
    WiFi.begin(ssid.c_str(), senhaWifi.c_str()); ultimaTentativa = millis();
  }
  if (!reconectar && !ssid.isEmpty() && WiFi.status() != WL_CONNECTED && millis() - ultimaTentativa > 30000) {
    ultimaTentativa = millis(); WiFi.reconnect();
  }
  delay(2);
}

// 6. IMPLEMENTACAO DAS FUNCOES
Leitura copiarLeitura() {
  portENTER_CRITICAL(&trava);
  Leitura copia = leitura;
  portEXIT_CRITICAL(&trava);
  return copia;
}

void iniciarCalibracao() {
  portENTER_CRITICAL(&trava);
  pedidoCalibracao = true;
  leitura.calibrando = true;
  leitura.calibrado = false;
  leitura.erroZero = false;
  portEXIT_CRITICAL(&trava);
}

// Tarefa separada: a pagina e o Wi-Fi nao bloqueiam diretamente a janela.
// Taxa aproximada de 1 kHz; o painel informa taxa real e intervalos > 2 ms.
void tarefaSensor(void *) {
  TickType_t referencia = xTaskGetTickCount();
  const TickType_t periodo = pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1;
  Leitura local;
  unsigned n = 0, atrasos = 0;
  double media = 0, m2 = 0;
  uint32_t inicioCal = 0, primeiroUs = 0, anteriorUs = 0;
  bool foraFaixa = false;
  for (;;) {
    vTaskDelayUntil(&referencia, periodo);
    TickType_t agoraTick = xTaskGetTickCount();
    if (TickType_t(agoraTick - referencia) >= periodo) referencia = agoraTick;
    bool calibrar;
    portENTER_CRITICAL(&trava);
    calibrar = pedidoCalibracao;
    pedidoCalibracao = false;
    portEXIT_CRITICAL(&trava);
    if (calibrar) {
      local.calibrando = true; local.calibrado = false; local.erroZero = false;
      inicioCal = millis(); n = 0; media = m2 = 0;
      atrasos = 0; foraFaixa = false; anteriorUs = 0;
    }
    if (local.calibrando && millis() - inicioCal < 3000) continue;
    uint32_t agoraUs = micros();
    if (!n) primeiroUs = agoraUs;
    else if (uint32_t(agoraUs - anteriorUs) > 2000) ++atrasos;
    anteriorUs = agoraUs;
    float mv = analogReadMilliVolts(PIN_SENSOR);
    foraFaixa |= mv < 200 || mv > 3000;
    if (local.calibrado) {
      // Faixa indicada pelo datasheet: +/- 240 A, para esta versao de 200 A.
      foraFaixa |= fabsf(mv - local.zero) > MV_POR_A * 240.0f / PASSAGENS;
    }
    ++n;
    double delta = mv - media;
    media += delta / n;
    m2 += delta * (mv - media); // Welford: variancia estavel numericamente.
    unsigned alvo = local.calibrando ? N_CALIBRACAO : N_JANELA;
    if (n < alvo) continue;

    float variancia = float(m2 / n);
    if (variancia < 0) variancia = 0;
    local.mv = media;
    local.hz = (n - 1) * 1000000.0 / uint32_t(agoraUs - primeiroUs);
    local.atrasos = atrasos;
    local.saturado = foraFaixa;
    if (local.calibrando) {
      local.zero = media;
      local.ruidoZero = sqrtf(variancia) / MV_POR_A;
      local.calibrado = !foraFaixa && media >= 2300 && media <= 2700;
      local.erroZero = !local.calibrado;
      local.calibrando = false;
    }
    local.dc = (media - local.zero) / MV_POR_A;
    local.ac = sqrtf(variancia) / MV_POR_A;
    local.total = sqrtf(local.dc * local.dc + local.ac * local.ac);
    local.instante = millis();
    portENTER_CRITICAL(&trava);
    // Nao sobrescreve a indicacao de um pedido feito no meio desta janela.
    if (!pedidoCalibracao) leitura = local;
    portEXIT_CRITICAL(&trava);
    n = 0; media = m2 = 0; atrasos = 0; foraFaixa = false;
  }
}

bool valida(const Leitura &l) {
  return tarefaOk && l.calibrado && !l.calibrando && !l.saturado &&
         uint32_t(millis() - l.instante) < 4000;
}

String estadoSensor(const Leitura &l) {
  if (!tarefaOk) return "Falha ao iniciar aquisicao. Reinicie a ESP32.";
  if (l.calibrando) return "Calibrando: mantenha corrente ZERO por pelo menos 5 segundos.";
  if (l.erroZero) return "Zero fora de 2300–2700 mV. Confira fonte, sinal e GND comum.";
  if (!l.calibrado) return "Aguardando calibracao sem corrente, apos estabilizar.";
  if (uint32_t(millis() - l.instante) >= 4000) return "Leitura desatualizada.";
  if (l.saturado) return "Sinal fora da faixa: confira a ligacao ou sobrecarga do sensor.";
  return "Leitura disponivel. Compare com um instrumento de referencia.";
}

String json(const String &s) {
  String out = "\"";
  for (size_t i = 0; i < s.length(); ++i) {
    unsigned char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
    else if (c < 32) { char b[7]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
    else out += char(c);
  }
  return out + "\"";
}

bool acesso() {
  if (servidor.authenticate("admin", SENHA_PAINEL)) return true;
  servidor.requestAuthentication(); return false;
}

bool acessoPost() {
  if (!acesso()) return false;
  if (servidor.arg("csrf") == csrf) return true;
  servidor.send(403, "text/plain; charset=utf-8", "Reabra a pagina e tente novamente.");
  return false;
}

void imprimirAcesso() {
  CONSOLE.printf("\nRede: %s\nSenha Wi-Fi e painel: %s\nUsuario: admin\nPainel: http://192.168.4.1\n",
                NOME_REDE, SENHA_PAINEL);
  if (WiFi.status() == WL_CONNECTED) CONSOLE.println("IP no roteador: http://" + WiFi.localIP().toString());
  CONSOLE.println("Comandos: i = acesso ao painel | z = calibrar SEM corrente");
}

const char PAGINA[] PROGMEM = R"PAGE(<!doctype html>
<html lang="pt-BR">
<head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Fluxo · Monitor de corrente Wi-Fi</title>
<style>
:root{color-scheme:dark;--bg:#0b121b;--panel:#14202d;--muted:#9eafc2;--green:#5be6b0;--line:#2a3a4d}*{box-sizing:border-box}
body{margin:0;background:radial-gradient(ellipse at 85% 0%,#18342f 0%,transparent 45%),var(--bg);color:#eef4fc;font:15px system-ui,Segoe UI,sans-serif}
main{max-width:1160px;margin:auto;padding:32px 24px}header{display:flex;justify-content:space-between;align-items:center;gap:20px;margin-bottom:24px}
h1{font-size:30px;letter-spacing:-1px;margin:6px 0}h2{font-size:18px;margin:0 0 16px}.eyebrow{color:var(--green);font-size:12px;letter-spacing:2px;text-transform:uppercase}
p{line-height:1.55}.muted,small{color:var(--muted)}button{padding:12px 17px;border-radius:10px;border:1px solid var(--line);background:#23354a;color:#eef4fc;font:600 14px system-ui;cursor:pointer}
button.primary{background:var(--green);color:#09251b;border:0}button:disabled{opacity:.4;cursor:default}.actions{display:flex;flex-wrap:wrap;gap:8px}.card{background:var(--panel);border:1px solid var(--line);border-radius:18px;padding:24px}
.layout{display:grid;grid-template-columns:1.45fr 1fr;gap:20px}.badge{display:inline-flex;align-items:center;gap:8px;border:1px solid var(--line);padding:7px 12px;border-radius:30px;font-size:12px}.dot{height:7px;width:7px;background:#90a3b7;border-radius:50%}
#hero.active .dot{background:var(--green);box-shadow:0 0 12px var(--green)}#state{font-size:24px;font-weight:650;margin:20px 0 4px}.station{width:100%;height:205px;margin:16px 0}
.flow{stroke:#5be6b0;stroke-dasharray:10 12;opacity:0}#hero.active .flow{opacity:1;animation:flow 1s linear infinite}@keyframes flow{to{stroke-dashoffset:-44}}
.bulb{fill:#455c71}#hero.active .bulb{fill:var(--green)}.reading{display:flex;align-items:baseline;gap:10px}.reading strong{font-size:64px;letter-spacing:-3px}.reading span{font-size:24px;color:var(--muted)}
.track{background:#26374a;height:9px;border-radius:9px;margin:18px 0 8px;overflow:hidden}.track div{height:100%;width:0;background:var(--green);transition:width .5s}
.mini{display:grid;grid-template-columns:repeat(3,1fr);gap:12px;margin:20px 0}.mini .card{padding:16px}.mini strong{display:block;font-size:24px;margin:8px 0}.chart{margin-top:20px}canvas{width:100%;height:210px;display:block}
label{display:block;color:var(--muted);font-size:13px;margin:17px 0 7px}select,input{width:100%;padding:11px;border:1px solid #3d5269;border-radius:8px;background:#0d1723;color:#eef4fc;font:inherit}.two{display:grid;grid-template-columns:1fr 1fr;gap:14px}
.notice{border-left:3px solid #d9ad65;padding:8px 13px;color:#dec79f;font-size:13px;margin-top:20px}.statusline{margin:14px 0;min-height:40px;color:var(--muted)}#demoBadge{background:#4a3519;border-color:#9b7534;color:#ffd68b}dl{display:grid;grid-template-columns:1fr auto;gap:10px;font-size:13px;color:var(--muted)}dd{margin:0;color:#eef4fc}footer{margin-top:22px;color:var(--muted);font-size:12px;line-height:1.7}
[hidden]{display:none!important}@media(max-width:850px){.layout{grid-template-columns:1fr}header{align-items:flex-start;flex-direction:column}}@media(max-width:480px){main{padding:20px 12px}.card{padding:18px}.mini{grid-template-columns:1fr}.two{grid-template-columns:1fr}.reading strong{font-size:52px}}
@media(prefers-reduced-motion:reduce){.flow{animation:none!important}.track div{transition:none}}
</style></head><body><main>
<header><div><span class="eyebrow">ESP32 + HSTS023R · Wi-Fi local · Sem divisor</span><h1>Monitor de carregamento</h1><small>Atividade indicada pela corrente medida. Acesso pela sua rede local.</small></div>
<div class="actions"><a href="#networkConfig" style="color:var(--green)">Configurar Wi-Fi</a></div></header>

<p id="connection" class="statusline" role="status">Conectando ao painel da ESP32…</p>
<div class="layout"><section class="card" id="hero"><span class="badge"><span class="dot"></span><span id="badgeText">SEM DADOS</span></span>
<div id="state">Aguardando conexão</div><p id="stateDetail" class="muted">A interface só indica atividade quando recebe uma leitura válida.</p>
<svg class="station" viewBox="0 0 560 220" role="img" aria-label="Ilustração de um carregador conectado a um carro">
<path d="M25 199H535" stroke="#33495e" stroke-width="2"/><rect x="43" y="26" width="88" height="170" rx="12" fill="#23394c" stroke="#638198" stroke-width="2"/>
<rect x="57" y="42" width="60" height="64" rx="7" fill="#0c1825"/><path d="M89 50L72 77H86L80 96L102 67H89Z" class="bulb"/>
<circle cx="88" cy="128" r="6" class="bulb"/><path d="M130 80H151V160Q151 181 177 181H207V130H252" fill="none" stroke="#466074" stroke-width="8" stroke-linejoin="round"/>
<path d="M130 80H151V160Q151 181 177 181H207V130H252" fill="none" stroke-width="4" class="flow"/>
<path d="M246 157V128Q246 111 267 107L306 68Q314 61 331 61H407Q424 61 438 78L462 107L498 115Q514 120 514 137V163H246Z" fill="#2c465a" stroke="#7b9bb1" stroke-width="2"/>
<path d="M285 104L318 75H346V104ZM357 75H406Q417 75 426 87L440 104H357Z" fill="#112331" stroke="#506b81"/>
<path d="M355 112V151M389 116H405" stroke="#7b9bb1" stroke-width="2"/><rect x="252" y="121" width="12" height="9" rx="3" class="bulb"/>
<circle cx="301" cy="165" r="29" fill="#0b121b" stroke="#71889d" stroke-width="3"/><circle cx="301" cy="165" r="14" fill="#30465a"/>
<circle cx="459" cy="165" r="29" fill="#0b121b" stroke="#71889d" stroke-width="3"/><circle cx="459" cy="165" r="14" fill="#30465a"/>
</svg>
<small id="readingLabel">CORRENTE AC EFICAZ</small><div class="reading"><strong id="current">—</strong><span>A</span></div>
<div class="track"><div id="bar"></div></div><small id="scaleText">Escala visual de 0 a 32 A — não representa carga da bateria.</small>
</section><aside class="card"><h2>Controle da medição</h2><label for="mode">Tipo de corrente</label><select id="mode"><option value="ac">AC · entrada do carregador</option><option value="dc">DC · teste de bancada</option></select>
<div class="two"><div><label for="threshold">Limiar de atividade (A)</label><input id="threshold" type="number" min="0.1" max="200" step="0.1" value="1"></div><div><label for="scale">Escala visual (A)</label><input id="scale" type="number" min="1" max="240" step="1" value="32"></div></div>
<p id="limitInfo" class="muted"></p><button id="calibrate" disabled>Calibrar SEM corrente</button>
<p class="muted">Deixe estabilizar e retire a corrente antes de calibrar. Repita após reiniciar a ESP32.</p>
<dl><dt>Tensão no GPIO16</dt><dd id="mv">—</dd><dt>Zero calibrado</dt><dd id="zero">—</dd><dt>Residual sem carga</dt><dd id="noise">—</dd><dt>Taxa de amostragem</dt><dd id="hz">—</dd></dl>
<div class="notice">A corrente indica consumo elétrico. Ela não confirma que a bateria está carregando nem informa seu percentual.</div>
</aside></div>
<section class="mini"><div class="card"><small>MÉDIA / DC</small><strong id="dc">—</strong></div><div class="card"><small>AC RMS</small><strong id="ac">—</strong></div><div class="card"><small>RMS TOTAL</small><strong id="total">—</strong></div></section>
<section class="card chart"><h2>Corrente ao longo do tempo</h2><canvas id="chart" role="img" aria-label="Gráfico das últimas 120 leituras"></canvas><small>Últimas 120 leituras recebidas. Não é a forma de onda instantânea de 60 Hz.</small></section>
<section class="card chart" id="networkConfig"><h2>Conectar ao seu roteador</h2>
<p id="wifiStatus" class="muted">Aguardando status da rede…</p>
<p><a id="lanLink" hidden style="color:var(--green)" target="_blank" rel="noopener">Abrir painel pelo IP da rede</a></p>
<form id="wifiForm"><div class="two"><div><label for="ssid">Nome da rede Wi-Fi (2,4 GHz)</label><input id="ssid" name="ssid" maxlength="32" required autocomplete="off"></div>
<div><label for="pass">Senha da sua rede</label><input id="pass" name="pass" type="password" maxlength="63" placeholder="Em branco mantém a senha salva" autocomplete="new-password"></div></div>
<label><input name="open" type="checkbox" style="width:auto"> Minha rede não tem senha</label><button type="submit">Salvar e conectar</button></form>
<p class="muted">Após conectar, volte seu celular à rede do roteador e abra o IP mostrado acima. A rede ESP32-Corrente fica disponível para configuração.</p></section>
<p id="feedback" class="statusline" role="status"></p><footer>Interface hospedada na ESP32 · Nenhum dado é enviado à internet. O limiar só controla a animação; as leituras não são zeradas artificialmente.<br>Protótipo para validação. Não substitui proteção elétrica ou medição certificada.</footer>
</main><script>
'use strict';
const $=id=>document.getElementById(id);
const csrf='@@CSRF@@';
let last=null,lastAt=0,history=[],lastStamp=null,active=false,above=0,below=0;
let initialized=false,busy=false;
function resetActivity(){active=false;above=below=0;$('hero').classList.remove('active');}
function settings(){const t=Number($('threshold').value),s=Number($('scale').value);return{mode:$('mode').value,threshold:Number.isFinite(t)&&t>=.1?Math.min(t,200):1,scale:Number.isFinite(s)&&s>=1?Math.min(s,240):32};}
function effectiveLimit(sample){const c=settings();return c.mode==='ac'?Math.max(c.threshold,2*(sample?.noise||0)):c.threshold;}
function clearReadings(title,detail){resetActivity();$('state').textContent=title;$('stateDetail').textContent=detail;$('badgeText').textContent='SEM LEITURA VÁLIDA';$('current').textContent='—';$('bar').style.width='0%';for(const k of ['dc','ac','total'])$(k).textContent='—';}
function draw(){const canvas=$('chart'),d=window.devicePixelRatio||1,w=canvas.clientWidth,h=210;canvas.width=w*d;canvas.height=h*d;const ctx=canvas.getContext('2d');ctx.scale(d,d);ctx.clearRect(0,0,w,h);const values=history.map(p=>p.value);const lo=Math.min(0,...values),hi=Math.max(1,...values),span=hi-lo||1;const y=v=>h-28-(v-lo)/span*(h-52);ctx.font='12px system-ui';ctx.fillStyle='#9eafc2';ctx.fillText(hi.toFixed(2)+' A',4,14);ctx.fillText(lo.toFixed(2)+' A',4,h-4);ctx.strokeStyle='#30465a';ctx.beginPath();ctx.moveTo(0,y(0));ctx.lineTo(w,y(0));ctx.stroke();if(values.length<2)return;ctx.strokeStyle='#5be6b0';ctx.lineWidth=2;ctx.beginPath();values.forEach((v,i)=>{let x=8+i/(values.length-1)*(w-16);i?ctx.lineTo(x,y(v)):ctx.moveTo(x,y(v));});ctx.stroke();}
function render(sample,newFrame=true){
  newFrame=newFrame&&sample?.stamp!==lastStamp;
  const c=settings(),limit=effectiveLimit(sample);
  $('readingLabel').textContent=c.mode==='ac'?'CORRENTE AC EFICAZ':'CORRENTE MÉDIA / DC';
  $('scaleText').textContent=`Escala visual de 0 a ${c.scale} A — não representa carga da bateria.`;
  $('limitInfo').textContent=c.mode==='ac'?`Limiar efetivo: ${limit.toFixed(2)} A (maior entre o ajuste e 2× o residual da calibração).`:`Limiar de atividade: ${limit.toFixed(2)} A, aplicado ao módulo da corrente DC.`;
  if(!sample){clearReadings('Aguardando conexão','Aguarde a resposta da ESP32 pela rede local.');return;}
  $('mv').textContent=sample.mv.toFixed(1)+' mV';$('zero').textContent=sample.zero.toFixed(1)+' mV';$('noise').textContent=sample.noise.toFixed(2)+' A RMS';$('hz').textContent=sample.hz.toFixed(0)+' Hz';
  $('calibrate').disabled=sample.state==='calibrating';
  if(!sample.valid||sample.state!=='ready'){clearReadings(sample.stateText||'Aguardando medição',sample.state==='calibrating'?'Mantenha corrente zero por pelo menos 5 segundos.':'Verifique a ligação e calibre sem corrente.');history=[];lastStamp=null;draw();return;}
  const value=c.mode==='ac'?sample.ac:sample.dc,magnitude=Math.abs(value);
  if(newFrame){if(magnitude>=limit){above++;below=0;if(above>=3)active=true;}else if(magnitude<limit*.8){below++;above=0;if(below>=3)active=false;}else{above=below=0;}}
  $('hero').classList.toggle('active',active);$('badgeText').textContent=active?'ATIVIDADE DETECTADA':'MONITORANDO';
  $('state').textContent=active?'Corrente detectada':magnitude>=limit?'Confirmando atividade…':'Sem atividade confirmada';
  $('stateDetail').textContent=active?'Fluxo elétrico acima do limiar. A animação não confirma o estado da bateria.':`A indicação exige 3 leituras acima de ${limit.toFixed(2)} A. Valores baixos podem incluir ruído.`;
  $('current').textContent=value.toFixed(2);$('bar').style.width=Math.min(100,magnitude/c.scale*100)+'%';
  for(const k of ['dc','ac','total'])$(k).textContent=sample[k].toFixed(2)+' A';
  if(newFrame&&sample.stamp!==lastStamp){lastStamp=sample.stamp;history.push({value});if(history.length>120)history.shift();draw();}
}
async function request(path,options={}){
  const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),5000);
  try{const r=await fetch(path,{cache:'no-store',...options,signal:controller.signal});
    if(!r.ok){if(r.status===401)throw Error('Login necessário. Reabra a página e entre com admin.');throw Error(await r.text());}return r;
  }finally{clearTimeout(timer);}
}
async function post(path,data){if(busy)return false;busy=true;$('feedback').textContent='Processando…';
  try{const r=await request(path,{method:'POST',body:data||new URLSearchParams({csrf})});$('feedback').textContent=await r.text();return true;}
  catch(e){$('feedback').textContent='Falha: '+e.message;return false;}finally{busy=false;}
}
$('wifiForm').onsubmit=async e=>{e.preventDefault();const data=new URLSearchParams(new FormData(e.target));data.set('csrf',csrf);if(await post('/wifi',data))$('pass').value='';};
$('calibrate').onclick=async()=>{if(!confirm('Confirma que NÃO há corrente passando no sensor?'))return;if(await post('/calibrate')){last=null;history=[];lastStamp=null;clearReadings('Calibrando sem corrente…','Aguarde pelo menos cinco segundos.');$('calibrate').disabled=true;draw();}};
$('mode').onchange=async()=>{if(await post('/mode',new URLSearchParams({csrf,mode:$('mode').value}))){last=null;resetActivity();history=[];lastStamp=null;draw();}};
for(const key of ['threshold','scale'])$(key).addEventListener('change',()=>{resetActivity();history=[];lastStamp=null;render(last,false);draw();});
async function poll(){try{if(!busy){
  const r=await request('/status'),s=await r.json();
  if(!['dc','ac','total','mv','zero','noise','hz','stamp'].every(k=>typeof s[k]==='number'&&Number.isFinite(s[k]))||typeof s.valid!=='boolean')throw Error('Resposta de medição inválida');
  if(!initialized){$('ssid').value=s.ssid;initialized=true;}
  // O modo e compartilhado: acompanhe mudancas feitas por outro dispositivo.
  if($('mode').value!==s.mode){$('mode').value=s.mode;history=[];lastStamp=null;resetActivity();}
  last={...s,state:s.calibrating?'calibrating':s.valid?'ready':'invalid',stateText:s.state};lastAt=Date.now();render(last);
  $('connection').textContent='Painel conectado à ESP32 · Atualização pela rede local';
  $('wifiStatus').textContent=s.wifi?'Conectado ao roteador. IP da ESP32: '+s.ip:'Sem conexão ao roteador. Informe nome e senha da sua rede de 2,4 GHz.';
  const ipOk=s.wifi&&/^\d{1,3}(\.\d{1,3}){3}$/.test(s.ip)&&s.ip!=='0.0.0.0';
  $('lanLink').hidden=!ipOk;
  if(ipOk){$('lanLink').href='http://'+s.ip+'/';$('lanLink').textContent='Abrir http://'+s.ip;}
}}catch(e){last=null;history=[];lastStamp=null;clearReadings('Sem comunicação','Confira se o aparelho e a ESP32 estão na mesma rede.');$('connection').textContent=e.message;$('calibrate').disabled=true;draw();}
finally{setTimeout(poll,1000);}}
setInterval(()=>{if(lastAt&&Date.now()-lastAt>4500){last=null;history=[];lastStamp=null;clearReadings('Sem dados recentes','Aguarde ou confira a conexão Wi-Fi.');$('calibrate').disabled=true;draw();}},1000);
window.addEventListener('resize',draw);render(null);draw();poll();

</script></body></html>
)PAGE";

void statusPagina() {
  if (!acesso()) return;
  Leitura l = copiarLeitura();
  String s = "{\"valid\":" + String(valida(l) ? "true" : "false") +
    ",\"calibrating\":" + (l.calibrando ? "true" : "false") +
    ",\"state\":" + json(estadoSensor(l)) + ",\"mv\":" + String(l.mv, 2) +
    ",\"zero\":" + String(l.zero, 2) + ",\"dc\":" + String(l.dc, 3) +
    ",\"ac\":" + String(l.ac, 3) + ",\"total\":" + String(l.total, 3) +
    ",\"noise\":" + String(l.ruidoZero, 3) + ",\"hz\":" + String(l.hz, 1) +
    ",\"late\":" + String(l.atrasos) + ",\"stamp\":" + String(l.instante) +
    ",\"mode\":" + json(modoAC ? "ac" : "dc") + ",\"ssid\":" + json(ssid) +
    ",\"wifi\":" + (WiFi.status() == WL_CONNECTED ? "true" : "false") +
    ",\"ip\":" + json(WiFi.localIP().toString()) + "}";
  servidor.sendHeader("Cache-Control", "no-store");
  servidor.send(200, "application/json", s);
}

void salvarWifi() {
  if (!acessoPost()) return;
  String novoSsid = servidor.arg("ssid"), novaSenha = servidor.arg("pass");
  if (servidor.hasArg("open")) novaSenha = "";
  else if (novaSenha.isEmpty()) novaSenha = senhaWifi;
  if (novoSsid.isEmpty() || novoSsid.length() > 32 ||
      (!novaSenha.isEmpty() && (novaSenha.length() < 8 || novaSenha.length() > 63))) {
    servidor.send(400, "text/plain; charset=utf-8", "Confira nome da rede e senha (8 a 63 caracteres)."); return;
  }
  // Um registro binario: SSID + NUL + senha + NUL.
  char dados[97] = {};
  memcpy(dados, novoSsid.c_str(), novoSsid.length());
  memcpy(dados + novoSsid.length() + 1, novaSenha.c_str(), novaSenha.length());
  size_t tamanho = novoSsid.length() + novaSenha.length() + 2;
  if (memoria.putBytes("wifi", dados, tamanho) != tamanho) {
    servidor.send(500, "text/plain; charset=utf-8", "Falha ao salvar configuracao."); return;
  }
  ssid = novoSsid; senhaWifi = novaSenha;
  reconectar = true; reconectarEm = millis() + 1500;
  servidor.send(200, "text/plain; charset=utf-8", "Wi-Fi salvo. Aguarde a conexao; reconecte ao ponto de acesso se necessario.");
}

