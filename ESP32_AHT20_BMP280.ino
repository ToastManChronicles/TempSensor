#include <WiFi.h>
#include <PubSubClient.h>
#include <Adafruit_AHTX0.h>
#include <Adafruit_BMP280.h>
#include <Wire.h>
#include <time.h>
#include <LittleFS.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <ESP_Mail_Client.h>
#include <ESPmDNS.h> 


// ---------------- CONFIG STRUCT -----------------
struct Config {
  char wifi_ssid[64];
  char wifi_pass[64];
  char mqtt_cid[64];
  char mqtt_server[64];
  int  mqtt_port;
  char mqtt_user[64];
  char mqtt_pass[64];
  char mqtt_temp_topic[64];
  char mqtt_humid_topic[64];
  char mqtt_press_topic[64];
  char mqtt_sensor_topic[64];
  char ntp_server[64];
  long gmtOffset;
  char smtp_host[64];
  int  smtp_port;
  char smtp_s_name[64];
  char smtp_email[64];
  char smtp_pass[64];
  char smtp_r_name[64];
  char smtp_recipient[64];
  char smtp_subject[64];
  float temp_threshold;
  char admin_user[32];
  char admin_pass[32];
  bool mqtt_enable;
  bool smtp_enable;
} config;

// ---------------- GLOBALS -----------------
AsyncWebServer server(80);
Adafruit_AHTX0 aht;
Adafruit_BMP280 bmp;
WiFiClient espClient;
PubSubClient client(espClient);
SMTPSession smtp;

unsigned long lastMillis = 0;
const unsigned long interval = 10000; // sample every 10 seconds
int lastPublishMinute = -1;

float sum_temp_combined = 0, min_temp_combined = 1000, max_temp_combined = -1000;
float sum_humid_aht = 0,    min_humid_aht = 1000,    max_humid_aht = -1000;
float sum_pressure_bmp = 0,  min_pressure_bmp = 1000000, max_pressure_bmp = -1000;
unsigned long sampleCount = 0;
bool alertSent = false;
bool is_default = false;
unsigned long lastAuthTime = 0;
const unsigned long AUTH_TIMEOUT = 10 * 60 * 1000; // 10 minutes
static bool should_reboot = false;

// ---------------- CONFIG HANDLING -----------------
static void setDefaults() {
  // ---------------- WiFi -----------------
  strlcpy(config.wifi_ssid, "", sizeof(config.wifi_ssid));
  strlcpy(config.wifi_pass, "", sizeof(config.wifi_pass));
  // ---------------- MQTT -----------------
  config.mqtt_enable = false;
  strlcpy(config.mqtt_cid,  "TempSens01", sizeof(config.mqtt_cid));
  strlcpy(config.mqtt_server, "", sizeof(config.mqtt_server));
  config.mqtt_port = 1883;
  strlcpy(config.mqtt_user, "", sizeof(config.mqtt_user));
  strlcpy(config.mqtt_pass, "", sizeof(config.mqtt_pass));
  strlcpy(config.mqtt_sensor_topic, "building/room/tempsens01", sizeof(config.mqtt_sensor_topic));
  strlcpy(config.mqtt_temp_topic, "building/room/tempsens01/temp", sizeof(config.mqtt_temp_topic));
  strlcpy(config.mqtt_humid_topic, "building/room/tempsens01/humid", sizeof(config.mqtt_humid_topic));
  strlcpy(config.mqtt_press_topic, "building/room/tempsens01/press", sizeof(config.mqtt_press_topic));
  // ---------------- NTP -----------------
  strlcpy(config.ntp_server, "pool.ntp.org", sizeof(config.ntp_server));
  config.gmtOffset = -14400;
  // ---------------- SMTP -----------------
  config.smtp_enable = false;
  strlcpy(config.smtp_host, "", sizeof(config.smtp_host));
  config.smtp_port = 465;
  strlcpy(config.smtp_s_name, "TempSens01", sizeof(config.smtp_s_name));
  strlcpy(config.smtp_email, "", sizeof(config.smtp_email));
  strlcpy(config.smtp_pass, "", sizeof(config.smtp_pass));
  strlcpy(config.smtp_r_name, "", sizeof(config.smtp_r_name));
  strlcpy(config.smtp_recipient, "", sizeof(config.smtp_recipient));
  strlcpy(config.smtp_subject, "Temperature Alert!", sizeof(config.smtp_subject));
  // ---------------- ALERTS -----------------
  config.temp_threshold = 30;
  // ---------------- AUTH -----------------
  strlcpy(config.admin_user, "admin", sizeof(config.admin_user));
  strlcpy(config.admin_pass, "admin", sizeof(config.admin_pass));
}

void loadConfig() {
  if (!LittleFS.begin()) {
    LittleFS.format();
    LittleFS.begin();
  }
  if (!LittleFS.exists("/config.json")) {
    setDefaults();
    is_default = true;

    return;
  }
  File f = LittleFS.open("/config.json", "r");
  if (!f) { setDefaults(); return; }
  StaticJsonDocument<1024> doc;
  if (deserializeJson(doc, f)) { setDefaults(); return; }

  #define COPY(k, dst) strlcpy(dst, (doc[k] | dst), sizeof(dst))
  // ---------------- WiFi -----------------
  COPY("wifi_ssid",     config.wifi_ssid);
  COPY("wifi_pass",     config.wifi_pass);
  // ---------------- MQTT -----------------
  config.mqtt_enable = doc["mqtt_enable"] | config.mqtt_enable;
  COPY("mqtt_cid",      config.mqtt_cid);
  COPY("mqtt_server",   config.mqtt_server);
  config.mqtt_port = doc["mqtt_port"] | config.mqtt_port;
  COPY("mqtt_user",     config.mqtt_user);
  COPY("mqtt_pass",     config.mqtt_pass);
  COPY("mqtt_sensor_topic",     config.mqtt_sensor_topic);
  COPY("mqtt_temp_topic",     config.mqtt_temp_topic);
  COPY("mqtt_humid_topic",     config.mqtt_humid_topic);
  COPY("mqtt_press_topic",     config.mqtt_press_topic);
    // ---------------- NTP -----------------
  COPY("ntp_server",    config.ntp_server);
  config.gmtOffset = doc["gmtOffset"] | config.gmtOffset;
  // ---------------- SMTP -----------------
  config.smtp_enable = doc["smtp_enable"] | config.smtp_enable;
  COPY("smtp_host",     config.smtp_host);
  config.smtp_port = doc["smtp_port"] | config.smtp_port;
  COPY("smtp_s_name",   config.smtp_s_name);
  COPY("smtp_email",    config.smtp_email);
  COPY("smtp_pass",     config.smtp_pass);
  COPY("smtp_r_name",   config.smtp_r_name);
  COPY("smtp_recipient",config.smtp_recipient);
  COPY("smtp_subject",  config.smtp_subject);
  // ---------------- ALERTS -----------------
  config.temp_threshold = doc["temp_threshold"] | config.temp_threshold;
  // ---------------- AUTH -----------------
  COPY("admin_user",    config.admin_user);
  COPY("admin_pass",    config.admin_pass);
  #undef COPY
}

void saveConfig() {
  StaticJsonDocument<1024> doc;
  // ---------------- WiFi -----------------
  doc["wifi_ssid"]      = config.wifi_ssid;
  doc["wifi_pass"]      = config.wifi_pass;
  // ---------------- MQTT -----------------
  doc["mqtt_enable"]       = config.mqtt_enable;
  doc["mqtt_cid"]          = config.mqtt_cid;
  doc["mqtt_server"]       = config.mqtt_server;
  doc["mqtt_port"]         = config.mqtt_port;
  doc["mqtt_user"]         = config.mqtt_user;
  doc["mqtt_pass"]         = config.mqtt_pass;
  doc["mqtt_sensor_topic"] = config.mqtt_sensor_topic;
  doc["mqtt_temp_topic"]   = config.mqtt_temp_topic;
  doc["mqtt_humid_topic"]  = config.mqtt_humid_topic;
  doc["mqtt_press_topic"]  = config.mqtt_press_topic;
  // ---------------- NTP -----------------
  doc["ntp_server"]     = config.ntp_server;
  doc["gmtOffset"]      = config.gmtOffset;
  // ---------------- SMTP -----------------
  doc["smtp_enable"]    = config.smtp_enable;
  doc["smtp_host"]      = config.smtp_host;
  doc["smtp_port"]      = config.smtp_port;
  doc["smtp_s_name"]    = config.smtp_s_name;
  doc["smtp_email"]     = config.smtp_email;
  doc["smtp_pass"]      = config.smtp_pass;
  doc["smtp_r_name"]    = config.smtp_r_name;
  doc["smtp_recipient"] = config.smtp_recipient;
  doc["smtp_subject"]   = config.smtp_subject;
  // ---------------- ALERTS -----------------
  doc["temp_threshold"] = config.temp_threshold;
  // ---------------- AUTH -----------------
  doc["admin_user"]     = config.admin_user;
  doc["admin_pass"]     = config.admin_pass;

  File f = LittleFS.open("/config.json", "w");
  if (f) serializeJson(doc, f);
}

// ---------------- MQTT -----------------
void reconnectMQTT() {
  while (!client.connected()) {
    if (client.connect(config.mqtt_cid, config.mqtt_user, config.mqtt_pass)) {
      char topic[64]="";
      strcat(topic,config.mqtt_sensor_topic);
      client.publish(strcat(topic , "/status"), "online", true);
      break;
    }
    delay(2000);
  }
}

// ---------------- HELPERS -----------------
static bool authOK(AsyncWebServerRequest *req) {
  if (!req->authenticate(config.admin_user, config.admin_pass)) {
    req->requestAuthentication("TempSens01", true);
    return false;
  }
  
  if (millis() - lastAuthTime > AUTH_TIMEOUT) {
    lastAuthTime = millis();
    return false; 
  }
  
  lastAuthTime = millis();
  return true;
}

// ---------------- SETUP -----------------
void setup() {
  Serial.begin(115200);
  loadConfig();

  WiFi.mode(WIFI_STA);
  WiFi.begin(config.wifi_ssid, config.wifi_pass);
  Serial.print("Connecting to WiFi");
  unsigned long startAttemptTime = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
    Serial.print(".");
    delay(500);
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nConnected! IP: %s\n", WiFi.localIP().toString().c_str());  
  } else {
    Serial.println("\nWiFi failed. Starting AP mode for configuration...");

    // Fallback Access Point
    WiFi.mode(WIFI_AP);
    WiFi.softAP("TempSens_Config", "12345678"); // SSID, Password

    Serial.print("AP IP address: ");
    Serial.println(WiFi.softAPIP());
    
    if (MDNS.begin("tempsens")) {  
      Serial.println("mDNS responder started");
      Serial.println("Access via http://tempsens.local/");
    } else {
      Serial.println("Error starting mDNS");
    }
  }

  if (!aht.begin() || !bmp.begin()) {
    Serial.println("Sensor init failed");
    while (1) delay(100);
  }
  
  bmp.setSampling(
    Adafruit_BMP280::MODE_NORMAL,
    Adafruit_BMP280::SAMPLING_X4,
    Adafruit_BMP280::SAMPLING_X4,
    Adafruit_BMP280::FILTER_X16,
    Adafruit_BMP280::STANDBY_MS_125
  );

  configTime(config.gmtOffset, 0, config.ntp_server);
  
  if (config.mqtt_enable){
  client.setServer(config.mqtt_server, config.mqtt_port);
  }
  
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS, "/index.html", "text/html");
  });

  server.on("/setup", HTTP_GET, [](AsyncWebServerRequest *req){
    if (!authOK(req)) return;
    req->send(LittleFS, "/setup.html", "text/html");
  });

  server.on("/favicon.ico", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS, "/favicon.ico", "image/x-icon");
  });

  server.on("/wham.png", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS, "/wham.png", "image/png");
  });
  
  // --- read config JSON ---
  server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest *req){
    if (!authOK(req)) return;
    StaticJsonDocument<1024> doc;
    // ---------------- WiFi -----------------
    doc["wifi_ssid"]      = config.wifi_ssid;
    // ---------------- MQTT -----------------
    doc["mqtt_enable"]     = config.mqtt_enable;
    doc["mqtt_cid"]       = config.mqtt_cid;
    doc["mqtt_server"]    = config.mqtt_server;
    doc["mqtt_port"]      = config.mqtt_port;
    doc["mqtt_user"]      = config.mqtt_user;
    doc["mqtt_sensor_topic"] = config.mqtt_sensor_topic;
    doc["mqtt_temp_topic"]   = config.mqtt_temp_topic;
    doc["mqtt_humid_topic"]  = config.mqtt_humid_topic;
    doc["mqtt_press_topic"]  = config.mqtt_press_topic;
    // ---------------- NTP -----------------
    doc["ntp_server"]     = config.ntp_server;
    doc["gmtOffset"]      = config.gmtOffset;
    // ---------------- SMTP -----------------
    doc["smtp_enable"]    = config.smtp_enable;
    doc["smtp_host"]      = config.smtp_host;
    doc["smtp_port"]      = config.smtp_port;
    doc["smtp_s_name"]    = config.smtp_s_name;
    doc["smtp_email"]     = config.smtp_email;
    doc["smtp_r_name"]    = config.smtp_r_name;
    doc["smtp_recipient"] = config.smtp_recipient;
    doc["smtp_subject"]   = config.smtp_subject;
    // ---------------- Alerts -----------------
    doc["temp_threshold"] = config.temp_threshold;
    // ---------------- Auth -----------------
    doc["admin_user"]     = config.admin_user;
    // ---------------- Extras -----------------
    doc["is_default"]     = is_default;

    String out; out.reserve(512);
    serializeJson(doc, out);
    req->send(200, "application/json", out);
  });

  // --- save config (POST JSON) ---
  server.on("/api/config", HTTP_POST, [](AsyncWebServerRequest *req){

  }, NULL,
    [](AsyncWebServerRequest *req, uint8_t *data, size_t len, size_t, size_t){
      if (!authOK(req)) return;
      StaticJsonDocument<1024> doc;
      DeserializationError e = deserializeJson(doc, data, len);
      if (e) { req->send(400, "text/plain", "bad json"); return; }

      auto setStr = [](const JsonVariant &v, char *dst, size_t n){
        if (v.is<const char*>()) strlcpy(dst, v.as<const char*>(), n);
      };

      // ---------------- WiFi -----------------
      setStr(doc["wifi_ssid"],  config.wifi_ssid,  sizeof(config.wifi_ssid));
 
      if (doc["wifi_pass"].is<const char*>()) {
        const char* np = doc["wifi_pass"].as<const char*>();
        if (np && *np) strlcpy(config.wifi_pass, np, sizeof(config.wifi_pass));
      }
 
      // ---------------- MQTT -----------------
      if (doc["mqtt_enable"]=="on"){
        config.mqtt_enable = true;
      }else{
        config.mqtt_enable = false;
      }

      setStr(doc["mqtt_cid"],   config.mqtt_cid,   sizeof(config.mqtt_cid));
      setStr(doc["mqtt_server"],config.mqtt_server,sizeof(config.mqtt_server));
 
      if (doc["mqtt_port"].is<int>()) config.mqtt_port = doc["mqtt_port"].as<int>();
 
      setStr(doc["mqtt_user"],  config.mqtt_user,  sizeof(config.mqtt_user));
 
      if (doc["mqtt_pass"].is<const char*>()) {
        const char* np = doc["mqtt_pass"].as<const char*>();
        if (np && *np) strlcpy(config.mqtt_pass, np, sizeof(config.mqtt_pass));
      }

      setStr(doc["mqtt_sensor_topic"],  config.mqtt_sensor_topic,  sizeof(config.mqtt_sensor_topic));
      setStr(doc["mqtt_temp_topic"],  config.mqtt_temp_topic,  sizeof(config.mqtt_temp_topic));
      setStr(doc["mqtt_humid_topic"],  config.mqtt_humid_topic,  sizeof(config.mqtt_humid_topic));
      setStr(doc["mqtt_press_topic"],  config.mqtt_press_topic,  sizeof(config.mqtt_press_topic));
 
      // ---------------- NTP -----------------
      setStr(doc["ntp_server"], config.ntp_server, sizeof(config.ntp_server));
 
      if (doc["gmtOffset"].is<long>()) config.gmtOffset = doc["gmtOffset"].as<long>();
 
      // ---------------- SMTP -----------------
      if (doc["smtp_enable"]=="on"){
        config.smtp_enable = true;
      }else{
        config.smtp_enable = false;
      }

      setStr(doc["smtp_host"],  config.smtp_host,  sizeof(config.smtp_host));
 
      if (doc["smtp_port"].is<int>()) config.smtp_port = doc["smtp_port"].as<int>();
 
      setStr(doc["smtp_s_name"],config.smtp_s_name,sizeof(config.smtp_s_name));
      setStr(doc["smtp_email"], config.smtp_email, sizeof(config.smtp_email));
 
      if (doc["smtp_pass"].is<const char*>()) {
        const char* np = doc["smtp_pass"].as<const char*>();
        if (np && *np) strlcpy(config.smtp_pass, np, sizeof(config.smtp_pass));
      }
 
      setStr(doc["smtp_r_name"],config.smtp_r_name,sizeof(config.smtp_r_name));
      setStr(doc["smtp_recipient"], config.smtp_recipient, sizeof(config.smtp_recipient));
      setStr(doc["smtp_subject"],   config.smtp_subject,   sizeof(config.smtp_subject));
 
      // ---------------- ALERTS -----------------
      if (doc["temp_threshold"].is<float>()) config.temp_threshold = doc["temp_threshold"].as<float>();

      // ---------------- AUTH -----------------
      if (doc["admin_user"].is<const char*>()) setStr(doc["admin_user"], config.admin_user, sizeof(config.admin_user));
      if (doc["admin_pass"].is<const char*>()) {
        const char* np = doc["admin_pass"].as<const char*>();
        if (np && *np) strlcpy(config.admin_pass, np, sizeof(config.admin_pass));
      }

      saveConfig();
      req->send(200, "text/plain", "saved, rebooting...");

      should_reboot = true;
    }
  );

  server.on("/401", HTTP_GET, [](AsyncWebServerRequest *req){
      AsyncWebServerResponse *resp = req->beginResponse(401,"text/plain","Logged out");
      req->send(resp);     
  });

  server.on("/logout", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS,"/logout.html","text/html");
    });

  server.on("/api/data", HTTP_GET, [](AsyncWebServerRequest *req){
    //if (!authOK(req)) return;
    StaticJsonDocument<512> doc;

    doc["temp_avg"] = sum_temp_combined / max((unsigned long)1, sampleCount);
    doc["temp_min"] = min_temp_combined;
    doc["temp_max"] = max_temp_combined;

    doc["humid_avg"] = sum_humid_aht / max((unsigned long)1, sampleCount);
    doc["humid_min"] = min_humid_aht;
    doc["humid_max"] = max_humid_aht;

    doc["press_avg"] = sum_pressure_bmp / max((unsigned long)1, sampleCount);
    doc["press_min"] = min_pressure_bmp;
    doc["press_max"] = max_pressure_bmp;

    String out; serializeJson(doc, out);
    req->send(200, "application/json", out);
  });
   
  server.onNotFound([](AsyncWebServerRequest *r){ r->send(404, "text/plain", "Not found"); });

  server.begin();

    if (WiFi.status() == WL_CONNECTED) {
      struct tm timeinfo;
      if (!getLocalTime(&timeinfo)) {
        Serial.println("Failed to obtain time");
        return;
      }
      Serial.print("Current time: ");
      Serial.println(&timeinfo, "%Y-%m-%d %H:%M:%S");
    }
}
// ---------------- LOOP -----------------
void loop() {
  if (config.mqtt_enable){
    if (!client.connected()) reconnectMQTT();
    client.loop();
  }

  if (should_reboot) {
    delay(2000); // Give the response a moment to be sent
    ESP.restart();
  }

  unsigned long now = millis();
  if (now - lastMillis < interval) return;
  lastMillis = now;

  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return;

  sensors_event_t humidity, temp_aht;
  aht.getEvent(&humidity, &temp_aht);
  float temperature_bmp = bmp.readTemperature();
  float pressure_bmp = bmp.readPressure();
  float combined_temp = (temp_aht.temperature + temperature_bmp) / 2.0f;

  sum_temp_combined += combined_temp;
  sum_humid_aht     += humidity.relative_humidity;
  sum_pressure_bmp  += pressure_bmp;
  
  if (combined_temp < min_temp_combined) min_temp_combined = combined_temp;
  if (combined_temp > max_temp_combined) max_temp_combined = combined_temp;
  
  if (humidity.relative_humidity < min_humid_aht) min_humid_aht = humidity.relative_humidity;
  if (humidity.relative_humidity > max_humid_aht) max_humid_aht = humidity.relative_humidity;
  
  if (pressure_bmp < min_pressure_bmp) min_pressure_bmp = pressure_bmp;
  if (pressure_bmp > max_pressure_bmp) max_pressure_bmp = pressure_bmp;
  
  sampleCount++;
  
  const int m = timeinfo.tm_min;
  if ((m % 5 == 0) && lastPublishMinute != m && sampleCount > 0) {
    float avgTemp = sum_temp_combined / (float)sampleCount;
    if (config.mqtt_enable){
      char buf[24];
      char topic[64]="";

      dtostrf(avgTemp, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_temp_topic);
      client.publish(strcat(topic,"/avg"), buf, true);

      dtostrf(min_temp_combined, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_temp_topic);
      client.publish(strcat(topic,"/min"), buf, true);

      dtostrf(max_temp_combined, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_temp_topic);
      client.publish(strcat(topic,"/max"), buf, true);

      dtostrf(sum_humid_aht / (float)sampleCount, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_humid_topic);
      client.publish(strcat(topic,"/avg"), buf, true);

      dtostrf(min_humid_aht, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_humid_topic);
      client.publish(strcat(topic,"/min"), buf, true);

      dtostrf(max_humid_aht, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_humid_topic);
      client.publish(strcat(topic,"/max"), buf, true);
      
      dtostrf(sum_pressure_bmp / (float)sampleCount, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_press_topic);
      client.publish(strcat(topic,"/avg"), buf, true);
      
      dtostrf(min_pressure_bmp, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_press_topic);
      client.publish(strcat(topic,"/min"), buf, true);
      
      dtostrf(max_pressure_bmp, 2, 2, buf);
      strcpy(topic, "");
      strcat(topic,config.mqtt_press_topic);
      client.publish(strcat(topic,"/max"), buf, true);
      
      Serial.printf("Published (samples=%lu) at %02d:%02d\n", sampleCount, timeinfo.tm_hour, m);
    }
  
    if (config.smtp_enable)
    {
      if (avgTemp > config.temp_threshold && !alertSent) {
        ESP_Mail_Session session;
        session.server.host_name = config.smtp_host;
        session.server.port = config.smtp_port;
        session.login.email = config.smtp_email;
        session.login.password = config.smtp_pass;
        session.login.user_domain = "";

        SMTP_Message message;
        message.sender.name = config.smtp_s_name;
        message.sender.email = config.smtp_email;
        message.subject = config.smtp_subject;
        message.addRecipient(config.smtp_r_name, config.smtp_recipient);
        String textMsg = "Warning! Avg temp exceeded: " + String(avgTemp,2);
        message.text.content = textMsg.c_str();
        if (smtp.connect(&session)) {
          MailClient.sendMail(&smtp, &message);
          alertSent = true;
        }
      }
     if (avgTemp <= config.temp_threshold - 1) alertSent = false;
   }

    sum_temp_combined = sum_humid_aht = sum_pressure_bmp = 0;
    min_temp_combined = min_humid_aht = 1000;
    min_pressure_bmp  = 1000000;
    max_temp_combined = max_humid_aht = max_pressure_bmp = -1000;
    sampleCount = 0;
    lastPublishMinute = m;
    
  }
}