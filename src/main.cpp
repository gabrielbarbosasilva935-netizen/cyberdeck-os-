#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <RF24.h>
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEScan.h>

// TFT - barramento separado
#define TFT_SCK 12
#define TFT_MOSI 11
#define TFT_CS 10
#define TFT_DC 9
#define TFT_RST 8

// Radios - barramento compartilhado
#define R_SCK 18
#define R_MOSI 17
#define R_MISO 16
#define CC_CS 15
#define CC_GDO0 7
#define NRF_CE 4
#define NRF_CSN 5
#define NRF_IRQ 6

#define BTN_UP 38
#define BTN_DOWN 39
#define BTN_LEFT 40
#define BTN_RIGHT 41
#define BTN_OK 42

SPIClass spiTFT(HSPI);
SPIClass spiRadio(FSPI);
Adafruit_ST7735 tft(&spiTFT, TFT_CS, TFT_DC, TFT_RST);
RF24 radio(NRF_CE, NRF_CSN);

const char* menu[] = {"Relogio","Snake","CC1101","nRF24 Scan","WiFi Scan","BLE Scan","Sistema","Sobre"};
int sel = 0;
bool pressed(int p){ if(!digitalRead(p)){ delay(180); return true; } return false; }
void radiosOff(){ digitalWrite(CC_CS,HIGH); digitalWrite(NRF_CSN,HIGH); }

void header(const char* t){
  tft.fillScreen(ST77XX_BLACK);
  tft.fillRect(0,0,160,18,ST77XX_BLUE);
  tft.setTextColor(ST77XX_WHITE); tft.setTextSize(1);
  tft.setCursor(4,5); tft.print(t);
}
void drawMenu(){
  header("CYBERDECK OS");
  for(int i=0;i<8;i++){
    tft.setCursor(8,26+i*13);
    tft.setTextColor(i==sel?ST77XX_YELLOW:ST77XX_WHITE);
    tft.print(i==sel?"> ":"  "); tft.print(menu[i]);
  }
}
void waitBack(){ while(!pressed(BTN_OK) && !pressed(BTN_LEFT)) delay(20); }

void appClock(){
  while(!pressed(BTN_LEFT)){
    header("RELOGIO");
    unsigned long s=millis()/1000;
    tft.setTextSize(2); tft.setTextColor(ST77XX_GREEN); tft.setCursor(25,50);
    tft.printf("%02lu:%02lu:%02lu", (s/3600)%24,(s/60)%60,s%60);
    tft.setTextSize(1); tft.setCursor(10,110); tft.print("LEFT = voltar");
    delay(250);
  }
}
void appSnake(){
  int x=8,y=6,dx=1,dy=0,score=0;
  int fx=random(1,15), fy=random(2,11);
  while(!pressed(BTN_LEFT)){
    if(pressed(BTN_UP)){dx=0;dy=-1;} if(pressed(BTN_DOWN)){dx=0;dy=1;}
    if(pressed(BTN_RIGHT)){dx=1;dy=0;}
    x+=dx; y+=dy;
    if(x<0||x>15||y<2||y>11) break;
    if(x==fx&&y==fy){score++; fx=random(1,15); fy=random(2,11);}
    header("SNAKE"); tft.setCursor(110,5); tft.print(score);
    tft.fillRect(fx*10,fy*10,8,8,ST77XX_RED);
    tft.fillRect(x*10,y*10,8,8,ST77XX_GREEN);
    delay(180);
  }
}
void appCC(){
  radiosOff();
  ELECHOUSE_cc1101.setSpiPin(R_SCK,R_MISO,R_MOSI,CC_CS);
  ELECHOUSE_cc1101.Init();
  ELECHOUSE_cc1101.setMHZ(433.92);
  ELECHOUSE_cc1101.SetRx();
  while(!pressed(BTN_LEFT)){
    header("CC1101 433MHz");
    int rssi = ELECHOUSE_cc1101.getRssi();
    tft.setTextColor(ST77XX_WHITE); tft.setCursor(10,40);
    tft.printf("RSSI: %d dBm", rssi);
    int w = constrain(map(rssi,-100,-30,0,140),0,140);
    tft.drawRect(10,60,140,12,ST77XX_WHITE);
    tft.fillRect(11,61,w,10,ST77XX_GREEN);
    delay(200);
  }
  radiosOff();
}
void appNRF(){
  radiosOff();
  radio.begin(&spiRadio);
  radio.setAutoAck(false);
  header("nRF24 SCAN");
  for(int ch=0;ch<64;ch++){
    radio.setChannel(ch); radio.startListening(); delay(2);
    bool hit = radio.testRPD(); radio.stopListening();
    tft.fillRect(8+(ch%32)*4, 40+(ch/32)*20, 3, hit?16:4, hit?ST77XX_RED:ST77XX_GREEN);
  }
  tft.setCursor(10,110); tft.print("OK = voltar"); waitBack(); radiosOff();
}
void appWiFi(){
  header("WiFi SCAN"); tft.setCursor(10,40); tft.print("Escaneando...");
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(100);
  int n = WiFi.scanNetworks();
  header("WiFi SCAN");
  for(int i=0;i<min(n,8);i++){
    tft.setCursor(4,26+i*13); tft.setTextColor(ST77XX_WHITE);
    tft.printf("%.14s %d", WiFi.SSID(i).c_str(), WiFi.RSSI(i));
  }
  waitBack(); WiFi.mode(WIFI_OFF);
}
void appBLE(){
  header("BLE SCAN"); tft.setCursor(10,40); tft.print("Escaneando 5s...");
  BLEDevice::init("");
  BLEScan* s = BLEDevice::getScan(); s->setActiveScan(true);
  BLEScanResults r = s->start(5,false);
  header("BLE SCAN"); tft.setCursor(10,40);
  tft.printf("Dispositivos: %d", r.getCount());
  for(int i=0;i<min(r.getCount(),6);i++){
    tft.setCursor(4,60+i*12);
    tft.printf("%.18s", r.getDevice(i).getAddress().toString().c_str());
  }
  waitBack(); BLEDevice::deinit(true);
}
void appSys(){
  header("SISTEMA"); tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(8,30); tft.printf("CPU: %d MHz", ESP.getCpuFreqMHz());
  tft.setCursor(8,45); tft.printf("Flash: %d MB", ESP.getFlashChipSize()/1024/1024);
  tft.setCursor(8,60); tft.printf("PSRAM: %d KB", ESP.getPsramSize()/1024);
  tft.setCursor(8,75); tft.printf("Heap: %d KB", ESP.getFreeHeap()/1024);
  tft.setCursor(8,90); tft.print("ESP32-S3 N16R8");
  waitBack();
}
void appAbout(){
  header("SOBRE"); tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(20,45); tft.setTextSize(2); tft.print("CyberDeck");
  tft.setCursor(45,70); tft.print("OS v1.0");
  tft.setTextSize(1); tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(25,105); tft.print("ST7735 + CC1101 + nRF24");
  waitBack();
}

void setup(){
  Serial.begin(115200);
  pinMode(CC_CS,OUTPUT); pinMode(NRF_CSN,OUTPUT); radiosOff();
  int btns[]={BTN_UP,BTN_DOWN,BTN_LEFT,BTN_RIGHT,BTN_OK};
  for(int b:btns) pinMode(b,INPUT_PULLUP);

  spiTFT.begin(TFT_SCK,-1,TFT_MOSI,TFT_CS);
  spiRadio.begin(R_SCK,R_MISO,R_MOSI,-1);

  tft.initR(INITR_BLACKTAB);
  tft.setRotation(1); // 160x128 landscape
  drawMenu();
}
void loop(){
  if(pressed(BTN_UP))   { sel=(sel+7)%8; drawMenu(); }
  if(pressed(BTN_DOWN)) { sel=(sel+1)%8; drawMenu(); }
  if(pressed(BTN_OK)){
    switch(sel){
      case 0: appClock(); break; case 1: appSnake(); break;
      case 2: appCC(); break;    case 3: appNRF(); break;
      case 4: appWiFi(); break;  case 5: appBLE(); break;
      case 6: appSys(); break;   case 7: appAbout(); break;
    }
    drawMenu();
  }
  delay(20);
}
