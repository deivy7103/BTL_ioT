#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_Fingerprint.h>
#include <Keypad.h>
#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <NTPClient.h>
#include <WiFiUdp.h>


// ===== WIFI =====
const char* ssid = "Redmi Note 14";
const char* password = "12345678";


// ===== THINGSBOARD =====
const char* tbServer = "thingsboard.cloud";
const int tbPort = 1883;
const char* accessToken = "0knpbkgpllgfcbmkb68z";


// ===== MQTT =====
WiFiClient espClient;
PubSubClient mqttClient(espClient);


// ===== Web Server =====
WebServer server(80);
bool wifiConnected = false;


// ===== PINS =====
#define RXD2 16
#define TXD2 17
#define LED_PIN 20
#define BUZZER_PIN 42
#define RELAY_PIN 48


#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define mySerial Serial2


// ===== FINGERPRINT =====
Adafruit_Fingerprint finger(&mySerial);
uint8_t nextID = 1;


// ===== OLED =====
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);


void showOLED(String line1, String line2 = "") {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0); display.println(line1);
  display.setCursor(0, 20); display.println(line2);
  display.display();
}


// ====== KEYPAD ======
const byte ROWS = 4;
const byte COLS = 3;
byte rowPins[ROWS] = {38, 39, 40, 41};
byte colPins[COLS] = {35, 36, 37};
char keys[ROWS][COLS] = {
  {'#','0','*'},
  {'9','8','7'},
  {'6','5','4'},
  {'3','2','1'}
};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);


String inputPassword = "";
String savedPassword = "666666";
unsigned long pressStart = 0;
char activeKey = '\0';
bool isChanging = false;


// ===== NTP =====
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 7*3600);


String getFormattedTime() {
  if (!timeClient.update()) timeClient.forceUpdate();
  unsigned long epoch = timeClient.getEpochTime();
  int h = (epoch % 86400L) / 3600;
  int m = (epoch % 3600) / 60;
  int s = epoch % 60;
  char buf[9];
  sprintf(buf, "%02d:%02d:%02d", h, m, s);
  return String(buf);
}


// ===== Finger Info =====
struct FingerInfo {
  uint8_t id;
  String enrollTime;
};


#define MAX_FINGERS 20
FingerInfo fingerList[MAX_FINGERS];
uint8_t fingerCountStored = 0;


// ===== UTILITY =====
void blinkLED(int times, int delayMs) {
  for(int i=0;i<times;i++){
    digitalWrite(LED_PIN,HIGH); delay(delayMs);
    digitalWrite(LED_PIN,LOW);  delay(delayMs);
  }
}


void beep(int times, int delayMs) {
  for(int i=0;i<times;i++){
    digitalWrite(BUZZER_PIN,HIGH); delay(delayMs);
    digitalWrite(BUZZER_PIN,LOW);  delay(delayMs);
  }
}


// ===== MQTT =====
void connectToThingsBoard() {
  while (!mqttClient.connected() && wifiConnected) {
    Serial.println("Connecting to ThingsBoard...");
    if (mqttClient.connect("ESP32_LOCK", accessToken, NULL)) {
      Serial.println("Connected!");
      mqttClient.subscribe("v1/devices/me/rpc/request/+");
    } else {
      Serial.print("Failed, rc=");
      Serial.println(mqttClient.state());
      delay(3000);
    }
  }
}


// ===== SEND TELEMETRY =====
String lastStateChangeTime = "";


void sendTelemetry(String lockState, int fingerCount, String wifiStatus, String lastEvent) {
  lastStateChangeTime = getFormattedTime();
  if (wifiConnected && mqttClient.connected()) {
    String payload = "{";
    payload += "\"lockState\":\"" + lockState + "\",";
    payload += "\"fingerCount\":" + String(fingerCount) + ",";
    payload += "\"wifiStatus\":\"" + wifiStatus + "\",";
    payload += "\"lastEvent\":\"" + lastEvent + "\",";
    payload += "\"stateChangeTime\":\"" + lastStateChangeTime + "\"";
    payload += "}";
    mqttClient.publish("v1/devices/me/attributes", payload.c_str());
  }
}


void sendFingerList() {
  if (!wifiConnected || !mqttClient.connected()) return;

  String payload = "{";

  // Gửi những vân tay đang có
  for (int i = 0; i < fingerCountStored; i++) {
    payload += "\"finger_" + String(fingerList[i].id) + "\":\"" + fingerList[i].enrollTime + "\",";
  }

  // Gửi các ID còn lại với giá trị rỗng ""
  for (int i = fingerCountStored + 1; i <= MAX_FINGERS; i++) {
    payload += "\"finger_" + String(i) + "\":\"\"";
    if (i < MAX_FINGERS) payload += ",";
  }

  payload += "}";

  mqttClient.publish("v1/devices/me/attributes", payload.c_str());
}


// ===== OPEN LOCK =====
void openLock(String eventType="unlock_button") {
  digitalWrite(RELAY_PIN,HIGH);
  showOLED("KHOA MO","");
  blinkLED(1,200); beep(1,100);
  sendTelemetry("unlocked", fingerCountStored, wifiConnected?"connected":"offline", eventType);
  delay(3000);
  digitalWrite(RELAY_PIN,LOW);
  showOLED("KHOA DONG","");
  sendTelemetry("locked", fingerCountStored, wifiConnected?"connected":"offline", "locked");
}


// ===== API =====
void handleOpen() { openLock("unlock_api"); server.send(200,"text/plain","OK"); }
void handleEnroll() { enrollFingerprint(nextID++); server.send(200,"text/plain","Enrolling..."); }

void handleDeleteAll() {
  for(int i = 1; i <= MAX_FINGERS; i++) {
    finger.deleteModel(i);
  }
  fingerCountStored = 0;
  nextID = 1;  // Reset ID về 1 để enroll mới cho đẹp

  sendFingerList();
  showOLED("Xoa tat ca", "");
  beep(2, 150);

  server.send(200, "text/plain", "ALL FINGERS DELETED");
}



// ===== WIFI =====
void startWiFi() {
  Serial.println("WiFi: Dang ket noi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  showOLED("Dang ket noi WiFi", "");

  unsigned long startAttempt = millis();

  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 10000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    Serial.println("\nWiFi: Ket noi thanh cong!");
    Serial.print("IP ESP32: ");
    Serial.println(WiFi.localIP());

    showOLED("WiFi OK", WiFi.localIP().toString());
    delay(2000);

    server.on("/open", handleOpen);
    server.on("/enroll", handleEnroll);
    server.on("/delete_all", handleDeleteAll);

    server.begin();
  } 
  else {
    wifiConnected = false;
    Serial.println("\nWiFi: Ket noi that bai!");
    showOLED("Khong WiFi", "Chay offline");
  }
}


// ===== ENROLL =====
uint8_t enrollFingerprint(int id){
  if(fingerCountStored>=MAX_FINGERS){
    showOLED("FULL","Cannot enroll");
    beep(3,200);
    return -1;
  }


  int p=-1;
  showOLED("Dat ngon tay","");
  beep(1,200);


  while((p=finger.getImage())!=FINGERPRINT_OK){
    if(p==FINGERPRINT_NOFINGER) continue;
  }


  if(finger.image2Tz(1)!=FINGERPRINT_OK) return -1;
  delay(1500);
  showOLED("Nhac ra","");
  while(finger.getImage()!=FINGERPRINT_NOFINGER);


  showOLED("Dat lai lan 2","");
  beep(1,200);


  while((p=finger.getImage())!=FINGERPRINT_OK){
    if(p==FINGERPRINT_NOFINGER) continue;
  }


  if(finger.image2Tz(2)!=FINGERPRINT_OK) return -1;
  if(finger.createModel()!=FINGERPRINT_OK) return -1;


  if(finger.storeModel(id)==FINGERPRINT_OK){
    String t = getFormattedTime();
    fingerList[fingerCountStored].id = id;
    fingerList[fingerCountStored].enrollTime = t;
    fingerCountStored++;
    showOLED("Thanh cong!","");
    beep(2,200);
    sendTelemetry("locked", fingerCountStored, wifiConnected?"connected":"offline","enroll");
    sendFingerList();
  }
  return 0;
}


// ===== GET FINGER ID =====
int getFingerprintID(){
  uint8_t p=finger.getImage();
  if(p==FINGERPRINT_NOFINGER) return -1;
  if(p!=FINGERPRINT_OK) return -1;
  if(finger.image2Tz()!=FINGERPRINT_OK) return -1;
  p=finger.fingerSearch();
  if(p==FINGERPRINT_NOTFOUND){
    showOLED("Sai van tay","");
    beep(2,100);
    sendTelemetry("locked", fingerCountStored, wifiConnected?"connected":"offline","finger_fail");
    return -1;
  }
  if(p!=FINGERPRINT_OK) return -1;
  return finger.fingerID;
}


// ===== DELETE FINGER =====
void deleteFingerByID(uint8_t id){
  if(finger.deleteModel(id)==FINGERPRINT_OK){
    showOLED("Da xoa ID", String(id));
    for(int i=0;i<fingerCountStored;i++){
      if(fingerList[i].id == id){
        for(int j=i;j<fingerCountStored-1;j++)
          fingerList[j] = fingerList[j+1];
        fingerCountStored--;
        break;
      }
    }
    sendFingerList();
  }
}


// ===== MQTT CALLBACK =====
void mqttCallback(char* topic, byte* payload, unsigned int length){
  payload[length]='\0';
  String msg = String((char*)payload);

  Serial.println("RPC: " + msg);

  // ===== OPEN LOCK =====
  if(msg.indexOf("\"method\":\"open\"") >= 0){
    openLock("unlock_rpc");
    return;
  }

  // ===== ENROLL =====
  if(msg.indexOf("\"method\":\"enroll\"") >= 0){
    enrollFingerprint(nextID++);
    return;
  }

  // ===== DELETE ONE FINGER =====
  if(msg.indexOf("\"method\":\"delete\"") >= 0){
    int p1 = msg.indexOf("\"params\":");
    if(p1>=0){
      int p2 = msg.indexOf("}", p1);
      String sid = msg.substring(p1+9, p2);
      deleteFingerByID(sid.toInt());
    }
    return;
  }

  // ===== DELETE ALL FINGERS =====
  if(msg.indexOf("\"method\":\"delete_all\"") >= 0){
    for(int i=1; i<=MAX_FINGERS; i++){
      finger.deleteModel(i);
    }
    fingerCountStored = 0;
    sendFingerList();
    showOLED("Xoa tat ca", "");
    beep(2,150);
    return;
  }
}



// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN,OUTPUT);
  pinMode(BUZZER_PIN,OUTPUT);
  pinMode(RELAY_PIN,OUTPUT);
  digitalWrite(RELAY_PIN,LOW);


  Wire.begin(5,4);
  if(!display.begin(SSD1306_SWITCHCAPVCC,0x3C)){
    Serial.println("OLED error");
    while(1);
  }
  showOLED("HE THONG VAN TAY","ESP32-S3");


  mySerial.begin(57600,SERIAL_8N1,RXD2,TXD2);
  finger.begin(57600);


  if(!finger.verifyPassword()){
    showOLED("Cam bien loi!","");
    while(1);
  }


  finger.getTemplateCount();
  nextID = finger.templateCount + 1;


  startWiFi();
  timeClient.begin();


  mqttClient.setServer(tbServer, tbPort);
  mqttClient.setCallback(mqttCallback);


  if(wifiConnected) connectToThingsBoard();


  showOLED("SYSTEM READY","");
  Serial.println("Keypad: mo khoa hoac doi mat khau");
}


// ===== LOOP =====
void loop() {
  // ==== Xử lý keypad ====
  if (keypad.getKeys()) {
    for (int i = 0; i < LIST_MAX; i++) {
      if (keypad.key[i].stateChanged) {
        char k = keypad.key[i].kchar;
        KeyState state = keypad.key[i].kstate;


        if (state == PRESSED) {
          activeKey = k;
          pressStart = millis();


          if (k >= '0' && k <= '9') {
            if (inputPassword.length() < 6) {
              inputPassword += k;
              // Hiển thị * thay vì số
              String displayStr = "";
              for(int j=0; j<inputPassword.length(); j++) displayStr += "*";
              showOLED("Nhap mat khau:", displayStr);
            }
          }
        }


        else if (state == RELEASED && activeKey == k) {
          unsigned long pressTime = millis() - pressStart;


          if (pressTime >= 3000) {
            // Giữ lâu: đổi mật khẩu hoặc reset
            if (k == '#') {
              if (!isChanging) {
                // Bắt đầu thay đổi mật khẩu, yêu cầu nhập mật khẩu cũ
                isChanging = true;
                inputPassword = "";
                showOLED("Nhap mat khau cu", "de doi mat khau");
              }
            }
            else if (k == '*') {
              savedPassword = "666666";
              isChanging = false;
              inputPassword = "";
              showOLED("RESET MAT KHAU", "VE MAC DINH");
            }
          }
          else {
            // Nhấn nhanh
            if (k == '#') {
              if (isChanging) {
                // Kiểm tra xem đang nhập mật khẩu cũ hay mật khẩu mới
                if (inputPassword.length() == 6) {
                  if (inputPassword == savedPassword) {
                    // Nhập mật khẩu cũ đúng → cho nhập mật khẩu mới
                    inputPassword = "";
                    showOLED("Nhap mat khau moi", "");
                  } else if (inputPassword != savedPassword && inputPassword.length() == 6) {
                    // Nhập mật khẩu mới
                    savedPassword = inputPassword;
                    isChanging = false;
                    inputPassword = "";
                    showOLED("Doi thanh cong!", "");
                    beep(2, 100);
                  }
                } else {
                  showOLED("Loi!", "Mat khau 6 so!");
                }
              }
              else {
                // Mở khóa nhanh bằng mật khẩu
                if (inputPassword == savedPassword && inputPassword.length() == 6) {
                  showOLED("MO KHOA", "");
                  openLock();
                } else {
                  showOLED("SAI MAT KHAU", "");
                  beep(3, 100);
                }
              }
              inputPassword = "";
            }
            else if (k == '*') {
              inputPassword = "";
              showOLED("XOA NHAP", "");
            }
          }
          activeKey = '\0';
        }
      }
    }
  }


  if(wifiConnected) {
    server.handleClient();
    if(!mqttClient.connected()) connectToThingsBoard();
    mqttClient.loop();
  }


  static unsigned long lastSend = 0;
  if(millis() - lastSend > 5000){
    lastSend = millis();
    sendTelemetry("locked", fingerCountStored, wifiConnected?"connected":"offline","idle");
  }


  // FINGERPRINT SCAN
  int id = getFingerprintID();
  if(id > 0){
    showOLED("MO KHOA","Bang van tay");
    sendTelemetry("unlocked", fingerCountStored, wifiConnected?"connected":"offline","unlock_fingerprint");
    openLock("unlock_fingerprint");
  }
}





