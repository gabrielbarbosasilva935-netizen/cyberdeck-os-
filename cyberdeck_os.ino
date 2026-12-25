/*
  CyberDeck OS - firmware proprio (nao usa o Bruce)
  ESP32-S3 N16R8 + TFT 1.8" ST7735 128x160 + CC1101 433MHz + nRF24L01+ + 5 botoes

  Bibliotecas necessarias (Gerenciador de Bibliotecas do Arduino IDE):
    - Adafruit GFX Library
    - Adafruit ST7735 and ST7789 Library
    - RF24 (by TMRh20)
    - ELECHOUSE_CC1101_SRC_DRV (by LSatan / ELECHOUSE)

  Placa: "ESP32S3 Dev Module" (Arduino IDE -> Tools -> Board -> ESP32 Arduino)
  Configure: USB CDC On Boot: Enabled | Flash Size: 16MB | PSRAM: OPI PSRAM
*/

#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>
#include <RF24.h>
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include <WiFi.h>
#include "BLEDevice.h"
#include "BLEScan.h"

// ---------- Pinagem ----------
#define TFT_CS   10
#define TFT_DC    9
#define TFT_RST   8
#define TFT_MOSI 11
#define TFT_SCLK 12

#define BTN_UP    38
#define BTN_DOWN  39
#define BTN_LEFT  40
#define BTN_RIGHT 41
#define BTN_OK    42

#define RADIO_SCK  18
#define RADIO_MOSI 17
#define RADIO_MISO 16
#define CC1101_CS   15
#define CC1101_GDO0  7
#define NRF24_CE     4
#define NRF24_CSN    5

Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);
RF24 radio(NRF24_CE, NRF24_CSN);

// Cores
#define COL_BG     ST77XX_BLACK
#define COL_TEXT   ST77XX_WHITE
#define COL_ACCENT ST77XX_CYAN
#define COL_SEL    ST77XX_YELLOW
#define COL_WARN   ST77XX_RED
#define COL_OK     ST77XX_GREEN

// ---------- Botoes com debounce ----------
struct Btn { uint8_t pin; bool last; uint32_t t; };
Btn btns[5] = { {BTN_UP,true,0}, {BTN_DOWN,true,0}, {BTN_LEFT,true,0}, {BTN_RIGHT,true,0}, {BTN_OK,true,0} };
enum { B_UP=0, B_DOWN, B_LEFT, B_RIGHT, B_OK };
bool pressed[5];

void pollButtons() {
  for (int i=0;i<5;i++) {
    bool v = digitalRead(btns[i].pin); // pull-up: LOW = apertado
    pressed[i] = false;
    if (v != btns[i].last && millis()-btns[i].t > 40) {
      btns[i].t = millis();
      btns[i].last = v;
      if (v == LOW) pressed[i] = true; // borda de descida = apertou
    }
  }
}

// ---------- Estado do sistema ----------
enum Screen { SCR_MENU, SCR_CLOCK, SCR_SNAKE, SCR_CC1101, SCR_NRF24, SCR_WIFI, SCR_BLE, SCR_SYS, SCR_ABOUT };
Screen screen = SCR_MENU;

const char* menuItems[] = { "Relogio", "Jogo da cobrinha", "Medidor CC1101", "Scanner nRF24",
                             "Scanner WiFi", "Scanner Bluetooth", "Sistema", "Sobre" };
const int menuCount = 8;
int menuSel = 0;

void drawMenu() {
  tft.fillScreen(COL_BG);
  tft.setTextSize(1);
  tft.setCursor(4,2); tft.setTextColor(COL_ACCENT); tft.print("CyberDeck OS");
  tft.drawFastHLine(0,12,128,COL_ACCENT);
  for (int i=0;i<menuCount;i++) {
    int y = 18 + i*20;
    if (i==menuSel) {
      tft.fillRoundRect(2,y-2,124,16,3,COL_SEL);
      tft.setTextColor(COL_BG);
    } else {
      tft.setTextColor(COL_TEXT);
    }
    tft.setCursor(8,y+3);
    tft.print(menuItems[i]);
  }
}

void handleMenu() {
  if (pressed[B_UP])   { menuSel = (menuSel-1+menuCount)%menuCount; drawMenu(); }
  if (pressed[B_DOWN]) { menuSel = (menuSel+1)%menuCount; drawMenu(); }
  if (pressed[B_OK]) {
    switch (menuSel) {
      case 0: screen = SCR_CLOCK; break;
      case 1: screen = SCR_SNAKE; initSnake(); break;
      case 2: screen = SCR_CC1101; initCC1101Screen(); break;
      case 3: screen = SCR_NRF24; initNrf24Screen(); break;
      case 4: screen = SCR_WIFI; initWifiScreen(); break;
      case 5: screen = SCR_BLE; initBleScreen(); break;
      case 6: screen = SCR_SYS; drawSysInfo(); break;
      case 7: screen = SCR_ABOUT; drawAbout(); break;
    }
  }
}

// ---------- Relogio simples (contador desde o boot, sem RTC) ----------
uint32_t clockLastDraw = 0;
void drawClock() {
  uint32_t s = millis()/1000;
  int hh=(s/3600)%24, mm=(s/60)%60, ss=s%60;
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("Tempo ligado");
  tft.setTextColor(COL_TEXT); tft.setTextSize(2);
  tft.setCursor(14,60);
  char buf[9]; sprintf(buf,"%02d:%02d:%02d",hh,mm,ss);
  tft.print(buf);
  tft.setTextSize(1); tft.setTextColor(COL_WARN);
  tft.setCursor(8,140); tft.print("ESQUERDA = voltar");
}
void handleClock() {
  if (millis()-clockLastDraw > 500) { drawClock(); clockLastDraw = millis(); }
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Jogo da cobrinha ----------
#define GRID_W 32
#define GRID_H 38
#define CELL   4
int snakeX[200], snakeY[200];
int snakeLen;
int dirX, dirY;
int foodX, foodY;
bool gameOver;
uint32_t lastStep;

void placeFood() {
  foodX = random(0,GRID_W);
  foodY = random(1,GRID_H); // deixa linha 0 livre pro placar
}
void initSnake() {
  snakeLen = 3;
  for (int i=0;i<snakeLen;i++) { snakeX[i]=10-i; snakeY[i]=10; }
  dirX=1; dirY=0;
  gameOver=false;
  placeFood();
  lastStep = millis();
  tft.fillScreen(COL_BG);
}
void drawSnakeFrame() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(2,0); tft.print("Pontos: "); tft.print(snakeLen-3);
  for (int i=0;i<snakeLen;i++)
    tft.fillRect(snakeX[i]*CELL, 8+snakeY[i]*CELL, CELL-1, CELL-1, i==0?COL_OK:COL_TEXT);
  tft.fillRect(foodX*CELL, 8+foodY*CELL, CELL-1, CELL-1, COL_WARN);
  if (gameOver) {
    tft.setTextColor(COL_WARN); tft.setTextSize(1);
    tft.setCursor(20,70); tft.print("FIM DE JOGO");
    tft.setCursor(10,85); tft.print("OK = reiniciar");
  }
}
void handleSnake() {
  if (pressed[B_LEFT] && dirX==0)  { dirX=-1; dirY=0; }
  if (pressed[B_RIGHT] && dirX==0) { dirX=1;  dirY=0; }
  if (pressed[B_UP] && dirY==0)    { dirX=0;  dirY=-1; }
  if (pressed[B_DOWN] && dirY==0)  { dirX=0;  dirY=1; }

  if (gameOver) {
    if (pressed[B_OK]) initSnake();
    if (pressed[B_LEFT] && snakeLen<=3) { screen = SCR_MENU; drawMenu(); }
    return;
  }

  if (millis()-lastStep < 160) return;
  lastStep = millis();

  int nx = snakeX[0]+dirX, ny = snakeY[0]+dirY;
  if (nx<0||nx>=GRID_W||ny<0||ny>=GRID_H) { gameOver=true; drawSnakeFrame(); return; }
  for (int i=0;i<snakeLen;i++) if (snakeX[i]==nx && snakeY[i]==ny) { gameOver=true; drawSnakeFrame(); return; }

  for (int i=snakeLen;i>0;i--) { snakeX[i]=snakeX[i-1]; snakeY[i]=snakeY[i-1]; }
  snakeX[0]=nx; snakeY[0]=ny;

  if (nx==foodX && ny==foodY) { snakeLen++; placeFood(); }
  else snakeLen = snakeLen; // sem crescer, a cauda ja foi deslocada

  drawSnakeFrame();
}

// ---------- Medidor CC1101 (RSSI ao vivo) ----------
uint32_t cc1101LastDraw = 0;
void initCC1101Screen() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("CC1101 - 433MHz");
  tft.setCursor(8,140); tft.setTextColor(COL_WARN); tft.print("ESQUERDA = voltar");
}
void handleCC1101() {
  if (millis()-cc1101LastDraw > 300) {
    cc1101LastDraw = millis();
    float rssi = ELECHOUSE_cc1101.getRssi();
    tft.fillRect(0,20,128,100,COL_BG);
    tft.setTextColor(COL_TEXT); tft.setTextSize(2);
    tft.setCursor(10,40); tft.print(rssi,1); tft.print(" dBm");
    int barLen = constrain(map((int)rssi, -100, 0, 0, 110), 0, 110);
    tft.drawRect(9,70,112,14,COL_TEXT);
    tft.fillRect(10,71,barLen,12, rssi > -60 ? COL_WARN : COL_OK);
  }
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Scanner de canais nRF24 ----------
uint32_t nrfLastScan = 0;
int nrfChannel = 0;
int nrfHits[16];
void initNrf24Screen() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("nRF24 - canais 0-15");
  tft.setCursor(8,140); tft.setTextColor(COL_WARN); tft.print("ESQUERDA = voltar");
  for (int i=0;i<16;i++) nrfHits[i]=0;
  radio.setAutoAck(false);
  radio.stopListening();
}
void handleNrf24() {
  if (millis()-nrfLastScan > 20) {
    nrfLastScan = millis();
    radio.setChannel(nrfChannel*5); // espalha nos 100MHz do ISM 2.4GHz
    radio.startListening();
    delayMicroseconds(130);
    if (radio.testCarrier()) nrfHits[nrfChannel]++;
    radio.stopListening();

    tft.fillRect(0,20,128,110,COL_BG);
    for (int i=0;i<16;i++) {
      int h = constrain(nrfHits[i],0,80);
      tft.fillRect(6+i*7, 120-h, 5, h, h>40?COL_WARN:COL_ACCENT);
    }
    nrfChannel = (nrfChannel+1)%16;
  }
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Scanner de WiFi ----------
void initWifiScreen() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("Scanner WiFi");
  tft.setCursor(8,140); tft.setTextColor(COL_WARN); tft.print("ESQ=voltar OK=escanear");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
}
void doWifiScan() {
  tft.fillRect(0,16,128,120,COL_BG);
  tft.setTextColor(COL_TEXT); tft.setCursor(4,18); tft.print("Escaneando...");
  int n = WiFi.scanNetworks();
  tft.fillRect(0,16,128,120,COL_BG);
  if (n <= 0) { tft.setCursor(4,18); tft.setTextColor(COL_WARN); tft.print("Nada encontrado"); return; }
  for (int i=0; i<n && i<9; i++) {
    tft.setCursor(2, 18+i*11);
    int rssi = WiFi.RSSI(i);
    tft.setTextColor(rssi > -60 ? COL_WARN : COL_TEXT);
    String ssid = WiFi.SSID(i);
    if (ssid.length() > 14) ssid = ssid.substring(0,14);
    tft.print(ssid); tft.print(" "); tft.print(rssi);
  }
  WiFi.scanDelete();
}
void handleWifi() {
  if (pressed[B_OK]) doWifiScan();
  if (pressed[B_LEFT]) { WiFi.mode(WIFI_OFF); screen = SCR_MENU; drawMenu(); }
}

// ---------- Scanner de Bluetooth (BLE) ----------
BLEScan* bleScanner = nullptr;
void initBleScreen() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("Scanner Bluetooth");
  tft.setCursor(8,140); tft.setTextColor(COL_WARN); tft.print("ESQ=voltar OK=escanear");
  if (!bleScanner) {
    BLEDevice::init("");
    bleScanner = BLEDevice::getScan();
    bleScanner->setActiveScan(true);
  }
}
void doBleScan() {
  tft.fillRect(0,16,128,120,COL_BG);
  tft.setTextColor(COL_TEXT); tft.setCursor(4,18); tft.print("Escaneando...");
  BLEScanResults* results = bleScanner->start(3, false);
  int n = results->getCount();
  tft.fillRect(0,16,128,120,COL_BG);
  if (n <= 0) { tft.setCursor(4,18); tft.setTextColor(COL_WARN); tft.print("Nada encontrado"); bleScanner->clearResults(); return; }
  for (int i=0; i<n && i<9; i++) {
    BLEAdvertisedDevice d = results->getDevice(i);
    tft.setCursor(2, 18+i*11);
    int rssi = d.getRSSI();
    tft.setTextColor(rssi > -60 ? COL_WARN : COL_TEXT);
    String name = d.haveName() ? String(d.getName().c_str()) : d.getAddress().toString().c_str();
    if (name.length() > 14) name = name.substring(0,14);
    tft.print(name); tft.print(" "); tft.print(rssi);
  }
  bleScanner->clearResults();
}
void handleBle() {
  if (pressed[B_OK]) doBleScan();
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Informacoes do sistema ----------
void drawSysInfo() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,4); tft.print("Sistema");
  tft.setTextColor(COL_TEXT);
  tft.setCursor(4,22); tft.print("Chip: "); tft.print(ESP.getChipModel());
  tft.setCursor(4,34); tft.print("Cores: "); tft.print(ESP.getChipCores());
  tft.setCursor(4,46); tft.print("CPU: "); tft.print(ESP.getCpuFreqMHz()); tft.print(" MHz");
  tft.setCursor(4,58); tft.print("Flash: "); tft.print(ESP.getFlashChipSize()/1024/1024); tft.print(" MB");
  tft.setCursor(4,70); tft.print("Heap livre:");
  tft.setCursor(4,82); tft.print(ESP.getFreeHeap()/1024); tft.print(" KB");
  tft.setCursor(4,94); tft.print("PSRAM livre:");
  tft.setCursor(4,106); tft.print(ESP.getFreePsram()/1024); tft.print(" KB");
  tft.setCursor(4,118); tft.print("Temp. interna:");
  tft.setCursor(4,130); tft.print(temperatureRead(),1); tft.print(" C");
  tft.setTextColor(COL_WARN); tft.setCursor(8,150); tft.print("ESQUERDA = voltar");
}
void handleSysInfo() {
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Sobre ----------
void drawAbout() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_ACCENT); tft.setTextSize(1);
  tft.setCursor(4,10); tft.print("CyberDeck OS v1.0");
  tft.setTextColor(COL_TEXT);
  tft.setCursor(4,30); tft.print("Firmware proprio,");
  tft.setCursor(4,42); tft.print("feito do zero.");
  tft.setCursor(4,60); tft.print("ESP32-S3 N16R8");
  tft.setCursor(4,72); tft.print("TFT ST7735 128x160");
  tft.setCursor(4,84); tft.print("CC1101 + nRF24");
  tft.setTextColor(COL_WARN);
  tft.setCursor(8,140); tft.print("ESQUERDA = voltar");
}
void handleAbout() {
  if (pressed[B_LEFT]) { screen = SCR_MENU; drawMenu(); }
}

// ---------- Setup / loop ----------
void setup() {
  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_LEFT, INPUT_PULLUP);
  pinMode(BTN_RIGHT, INPUT_PULLUP);
  pinMode(BTN_OK, INPUT_PULLUP);
  for (int i=0;i<5;i++) btns[i].last = HIGH;

  tft.initR(INITR_BLACKTAB); // se as cores/borda saírem erradas, troque por GREENTAB ou REDTAB
  tft.setRotation(1);
  tft.fillScreen(COL_BG);

  // Barramento de radio compartilhado (SCK=18, MOSI=17, MISO=16), CS proprio de cada modulo
  SPIClass* radioSPI = new SPIClass(HSPI);
  radioSPI->begin(RADIO_SCK, RADIO_MISO, RADIO_MOSI, CC1101_CS);

  ELECHOUSE_cc1101.setSpiPin(RADIO_SCK, RADIO_MISO, RADIO_MOSI, CC1101_CS);
  ELECHOUSE_cc1101.Init();
  ELECHOUSE_cc1101.setMHZ(433.92);

  radio.begin(radioSPI, NRF24_CE, NRF24_CSN);
  radio.setPALevel(RF24_PA_LOW);

  randomSeed(analogRead(0));
  drawMenu();
}

void loop() {
  pollButtons(); 
  switch (screen) {
    case SCR_MENU:   handleMenu(); break;
    case SCR_CLOCK:  handleClock(); break;
    case SCR_SNAKE:  handleSnake(); break;
    case SCR_CC1101: handleCC1101(); break;
    case SCR_NRF24:  handleNrf24(); break;
    case SCR_WIFI:   handleWifi(); break;
    case SCR_BLE:    handleBle(); break;
    case SCR_SYS:    handleSysInfo(); break;
    case SCR_ABOUT:  handleAbout(); break;
  }
}
