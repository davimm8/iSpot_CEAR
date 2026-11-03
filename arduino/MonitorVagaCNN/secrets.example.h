#pragma once
// Copie como secrets.h e preencha. Nao publique secrets.h.
// Use strings C++: aspas internas e barras invertidas precisam de escape.
#define WIFI_SSID "PREENCHA_REDE"
#define WIFI_PASSWORD "PREENCHA_SENHA_WIFI"
#define CAMERA_HOST "192.168.1.100"
#define CAMERA_HTTP_PORT 80
#define CAMERA_USER "admin"
// iM1: ONVIF foi validado com a chave ORIGINAL da etiqueta, nao a senha atual do VLC.
#define CAMERA_PASSWORD "PREENCHA_CHAVE_ETIQUETA"
#define CAMERA_PROFILE "Profile000" // Perfil principal; conferir resolucao recebida no Serial.
// ONVIF usa CAMERA_PASSWORD (etiqueta). O HTTP do JPEG pode exigir outra chave.
// Se houver rejeicao somente no download, substitua CAMERA_PASSWORD abaixo
// pela senha atual que funciona no VLC, entre aspas. Nao altere a chave ONVIF.
#define SNAPSHOT_USER CAMERA_USER
#define SNAPSHOT_PASSWORD CAMERA_PASSWORD
#define CAMERA_DEVICE_PATH "/onvif/device_service"
#define CAMERA_MEDIA_PATH "/onvif/media_service"
// Senha exclusiva para a pagina do ESP32; nao use a chave da camera.
#define PANEL_PASSWORD "PREENCHA_SENHA_PAINEL"

// Envio das mudancas de estado CNN ao grupo. Bot deve pertencer ao grupo.
#define TELEGRAM_BOT_TOKEN "PREENCHA_TOKEN"
#define TELEGRAM_CHAT_ID "PREENCHA_ID_GRUPO"


