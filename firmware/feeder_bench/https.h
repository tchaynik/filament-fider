// HTTPS-запит для telegram.h. Сертифікат сервера звіряється з набором, вбудованим у ядро ESP32.
#pragma once
#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>

// Лише для однієї задачі: з'єднання лишається відкритим, щоб не шифруватися заново на кожен запит.
int httpsPost(const char* url, const char* body, String& reply) {
  static esp_http_client_handle_t h = nullptr;
  static String* to;
  to = &reply;
  if (!h) {
    esp_http_client_config_t c = {};
    c.url = url;
    c.method = HTTP_METHOD_POST;
    c.timeout_ms = 20000;  // довше за очікування в getUpdates
    c.crt_bundle_attach = esp_crt_bundle_attach;
    c.keep_alive_enable = true;
    c.event_handler = [](esp_http_client_event_t* e) {
      if (e->event_id == HTTP_EVENT_ON_DATA && to->length() + e->data_len < 30000) to->concat((const char*)e->data, e->data_len);
      return ESP_OK;
    };
    h = esp_http_client_init(&c);
    if (!h) return -1;
    esp_http_client_set_header(h, "Content-Type", "application/json");
  }
  esp_http_client_set_url(h, url);
  esp_http_client_set_post_field(h, body, strlen(body));
  if (esp_http_client_perform(h) == ESP_OK) return esp_http_client_get_status_code(h);
  esp_http_client_cleanup(h);
  h = nullptr;
  return -1;
}
