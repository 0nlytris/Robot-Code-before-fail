#include <WiFi.h>
#include <ESP_I2S.h>

const char *WIFI_SSID = "REDACTED";
const char *WIFI_PASS = "REDACTED";
const uint16_t HTTP_PORT = 85;

const int SD   = A6;
const int BCLK = A5;
const int LRC  = A4;
const int DIN  = A3;

const uint32_t SAMPLE_RATE = 24000;
const uint32_t UPLOAD_STOPPED = 1000;
const size_t BUFFER_BYTES = 4194304;

WiFiServer server(HTTP_PORT);
I2SClass i2s;

int16_t *audioBuffer = nullptr;
int16_t zeros[SAMPLE_RATE / 10];


void setup() {
  pinMode(SD, OUTPUT);
  digitalWrite(SD, LOW);
  Serial.begin(115200);

  audioBuffer = (int16_t *)ps_malloc(BUFFER_BYTES);

  i2s.setPins(BCLK, LRC, DIN);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO)) {
    Serial.println("FEIL: I2S startet ikke");
  }

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setSleep(false);              
  while (WiFi.status() != WL_CONNECTED) delay(500);

  server.begin();
  Serial.println("Lyd-URL: http://" + WiFi.localIP().toString() + ":" + HTTP_PORT);
}


void loop() {
  WiFiClient client = server.accept();
  if (client) handleClient(client);
  delay(1);
}


// ============================================================
// HTTP

void handleClient(WiFiClient &client) {
  String requestLine = client.readStringUntil('\n');
  size_t contentLength = 0;

  for (;;) {
    String line = client.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) break;

    line.toLowerCase();
    if (line.startsWith("content-length:")) contentLength = line.substring(15).toInt();
  }

  if (requestLine.startsWith("POST /audio")) {
    handleAudio(client, contentLength);
  } else {
    sendReply(client, 200, "IDLE");
  }
}

void handleAudio(WiFiClient &client, size_t contentLength) {
  if (contentLength > BUFFER_BYTES) {
    sendReply(client, 413, "Too long");
    return;
  }

  uint8_t *dst = (uint8_t *)audioBuffer;
  size_t received = 0;
  unsigned long lastData = millis();

  while (received < contentLength && millis() - lastData < UPLOAD_STOPPED) {
    int n = client.read(dst + received, contentLength - received);
    if (n > 0) {
      received += n;
      lastData = millis();
    } else {
      delay(1);
    }
  }

  size_t bytes = contentLength & ~(size_t)1;  
  sendReply(client, 200, "PLAYING " + String(bytes / 2 * 1000 / SAMPLE_RATE));

  digitalWrite(SD, HIGH); 
  delay(10);
  i2s.write((uint8_t *)audioBuffer, bytes);
  i2s.write((uint8_t *)zeros, sizeof(zeros));
  digitalWrite(SD, LOW);
}

void sendReply(WiFiClient &client, int statusCode, const String &body) {
  client.print("HTTP/1.1 " + String(statusCode) + (statusCode == 200 ? " OK" : " Error"));
  client.print("\r\nConnection: close\r\n\r\n" + body);
  client.stop();
}
