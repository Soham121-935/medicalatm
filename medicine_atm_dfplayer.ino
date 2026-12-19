#include <TFT_eSPI.h>
#include <SPI.h>
#include <HardwareSerial.h>
#include <DFRobotDFPlayerMini.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <qrcode.h>

TFT_eSPI tft = TFT_eSPI();

// ========================================
// DFPLAYER MINI CONFIGURATION (ESP32-S3)
// GPIO 41 is the ESP32 RX input; GPIO 42 is TX output.
// Connect DFPlayer TX -> GPIO 41 and DFPlayer RX <- GPIO 42.
// ========================================

const int DFPLAYER_RX_PIN = 42;
const int DFPLAYER_TX_PIN = 41;

HardwareSerial dfPlayerSerial(1);
DFRobotDFPlayerMini dfPlayer;
bool dfPlayerReady = false;

void playAnnouncement(uint8_t trackNumber) {
  if (dfPlayerReady) {
    // Tracks are in /mp3/0001.mp3 ... /mp3/0014.mp3 on the SD card.
    dfPlayer.playMp3Folder(trackNumber);
  }
}

// ========================================
// DISPLAY CONFIGURATION
// ========================================

#define INVENTORY_W 240
#define BUTTON_W     80
#define DISPLAY_H   240

// ========================================
// TOUCH PINS
// ========================================

#define TOUCH_UP      4
#define TOUCH_DOWN    5
#define TOUCH_SUBMIT  1
#define TOUCH_BACK    2

// ========================================
// COLOURS
// ========================================

#define BG          0x0861
#define PANEL       0x10A3
#define CARD        0x1945
#define GREEN       0x07E0
#define BLUE        0x3D7F
#define WHITE       0xFFFF
#define YELLOW      0xFFE0
#define CYAN        0x07FF
#define RED         0xF800
#define GREY        0x8410
#define BLACK       0x0000

// ========================================
// MEDICINE DATABASE
// ========================================

const char* medicine[] = {
  "Paracetamol",
  "Cetirizine",
  "Vitamin C",
  "ORS"
};

long pricePaise[] = { 5000, 8000, 3500, 2500 };

const char* medicineId[] = { "para-500", "cet-10", "vit-c", "ors" };
const char* medicineSku[] = { "MED-001", "MED-002", "MED-003", "MED-004" };

int stock[] = {12, 8, 15, 6};

const int MEDICINE_COUNT = 4;

int selectedMedicine = 0;
int firstVisible = 0;

const int VISIBLE_ITEMS = 3;

// ========================================
// PAGE MANAGEMENT
// ========================================

enum Page {
  HOME,
  INVENTORY,
  DETAILS,
  PAYMENT,
  ORDER_STATUS
};

Page currentPage = HOME;

// ========================================
// MEDI•MATE CLOUD CONNECTION
// Set these values locally. Never commit real Wi-Fi or device credentials.
// The API host must be the deployed HTTPS origin (no trailing slash).
// ========================================
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* API_BASE_URL = "https://YOUR_PUBLIC_HOST";
const char* DEVICE_ID = "atm-pune-01";
const char* DEVICE_API_TOKEN = "REPLACE_WITH_DEVICE_API_TOKEN";
// Paste the PEM root certificate for your HTTPS host. Do not use setInsecure().
const char* SERVER_ROOT_CA = R"CERT(-----BEGIN CERTIFICATE-----
PASTE_YOUR_SERVER_ROOT_CA_PEM_HERE
-----END CERTIFICATE-----)CERT";
String activeOrderId = "";
String activePaymentUrl = "";
bool paymentReceived = false;
unsigned long lastCloudPoll = 0;
unsigned long lastWifiAttempt = 0;
const unsigned long cloudPollInterval = 4000;
const unsigned long wifiRetryInterval = 10000;
void drawCurrentPage();

bool createCloudOrder();
void pollCloudState();
void maintainWifi();
String formatPrice(int index) {
  return String("Rs. ") + String(pricePaise[index] / 100) + "." +
         (pricePaise[index] % 100 < 10 ? "0" : "") + String(pricePaise[index] % 100);
}

void drawRealQr(const String& text) {
  if (text.length() == 0) return;
  const uint8_t version = 8;
  uint8_t qrData[512];
  QRCode qr;
  qrcode_initText(&qr, qrData, version, ECC_LOW, text.c_str());
  const int moduleSize = 2;
  const int qrPixels = qr.size * moduleSize;
  const int left = (INVENTORY_W - qrPixels) / 2;
  const int top = 105;
  tft.fillRect(left - 4, top - 4, qrPixels + 8, qrPixels + 8, WHITE);
  for (uint8_t y = 0; y < qr.size; y++) {
    for (uint8_t x = 0; x < qr.size; x++) {
      if (qrcode_getModule(&qr, x, y)) {
        tft.fillRect(left + x * moduleSize, top + y * moduleSize,
                     moduleSize, moduleSize, BLACK);
      }
    }
  }
}

void maintainWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  unsigned long now = millis();
  if (now - lastWifiAttempt >= wifiRetryInterval) {
    lastWifiAttempt = now;
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.println("Connecting to configured Wi-Fi...");
  }
}

bool createCloudOrder() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Cannot create payment QR: Wi-Fi is offline");
    playAnnouncement(14);
    return false;
  }
  WiFiClientSecure client;
  client.setCACert(SERVER_ROOT_CA);
  HTTPClient http;
  http.setTimeout(4500);
  String url = String(API_BASE_URL) + "/api/device/orders";
  if (!http.begin(client, url)) return false;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Token", DEVICE_API_TOKEN);
  String payload = String("{\"itemId\":\"") + medicineId[selectedMedicine] + "\",\"quantity\":1}";
  int status = http.POST(payload);
  String response = http.getString();
  http.end();
  if (status != HTTP_CODE_CREATED) {
    Serial.printf("Cloud order failed: HTTP %d\n", status);
    playAnnouncement(8);
    return false;
  }
  DynamicJsonDocument doc(2048);
  if (deserializeJson(doc, response)) return false;
  activeOrderId = doc["orderId"].as<String>();
  activePaymentUrl = doc["payUrl"].as<String>();
  paymentReceived = false;
  Serial.println("Payment QR created for order " + activeOrderId);
  return activePaymentUrl.length() > 0;
}

void pollCloudState() {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClientSecure client;
  client.setCACert(SERVER_ROOT_CA);
  HTTPClient http;
  http.setTimeout(3500);
  String url = String(API_BASE_URL) + "/api/device/state?deviceId=" + DEVICE_ID + "&firmware=1.0.0";
  if (!http.begin(client, url)) return;
  http.addHeader("X-Device-Token", DEVICE_API_TOKEN);
  int status = http.GET();
  String response = http.getString();
  http.end();
  if (status != HTTP_CODE_OK) return;
  DynamicJsonDocument doc(4096);
  if (deserializeJson(doc, response)) return;
  for (JsonObject item : doc["inventory"].as<JsonArray>()) {
    const char* sku = item["sku"] | "";
    for (int i = 0; i < MEDICINE_COUNT; i++) {
      if (strcmp(sku, medicineSku[i]) == 0) {
        stock[i] = item["stock"] | stock[i];
        pricePaise[i] = item["price_paise"] | pricePaise[i];
      }
    }
  }
  JsonObject command = doc["dispense"];
  if (!command.isNull() && !paymentReceived) {
    activeOrderId = command["orderId"].as<String>();
    const char* commandItemId = command["itemId"] | "";
    for (int i = 0; i < MEDICINE_COUNT; i++) {
      if (strcmp(commandItemId, medicineId[i]) == 0) selectedMedicine = i;
    }
    paymentReceived = true;
    currentPage = ORDER_STATUS;
    playAnnouncement(4);
    drawCurrentPage();
    Serial.println("Payment verified; dispense command received.");
    Serial.println("Actuator confirmation is required before reporting dispense complete.");
  }
}

// ========================================
// DEBOUNCE CONFIGURATION
// ========================================

const unsigned long navigationDebounce = 50;
const unsigned long actionDebounce = 250;

unsigned long lastUpTime = 0;
unsigned long lastDownTime = 0;
unsigned long lastSubmitTime = 0;
unsigned long lastBackTime = 0;

bool previousUp = LOW;
bool previousDown = LOW;
bool previousSubmit = LOW;
bool previousBack = LOW;

// ========================================
// GRAPHICS
// ========================================

// Capsule graphic
void drawCapsule(int x, int y, int w, int h) {

  tft.fillRoundRect(x, y, w, h, h / 2, WHITE);

  tft.fillRoundRect(x + w / 2, y, w / 2, h,
                    h / 2, CYAN);

  tft.drawRoundRect(x, y, w, h, h / 2, WHITE);

  tft.drawLine(x + w / 2, y + 2,
               x + w / 2, y + h - 2, BG);
}

// Decorative circle
void drawGlowCircle(int x, int y, int radius,
                    uint16_t color) {

  tft.drawCircle(x, y, radius, color);
  tft.drawCircle(x, y, radius - 3, color);
}

// ========================================
// MODERN SIDE STATUS PANEL
// ROTATION 2
// ========================================

void drawSidePanel() {

  tft.setRotation(2);

  tft.fillRect(0, 0, BUTTON_W, DISPLAY_H, PANEL);

  // Top decorative logo
  drawGlowCircle(40, 30, 18, CYAN);

  drawCapsule(27, 25, 26, 10);

  // Decorative separator
  tft.drawFastHLine(12, 65, 56, GREY);

  // Five-step progress indicator
  int activeStep = (int)currentPage;

  for (int i = 0; i < 5; i++) {

    int y = 88 + i * 30;

    uint16_t color =
      (i <= activeStep) ? GREEN : GREY;

    tft.fillCircle(40, y, 7, color);

    tft.drawCircle(40, y, 9, WHITE);

    if (i < 4) {
      tft.drawFastVLine(40, y + 9, 12, GREY);
    }
  }

  // Bottom decorative graphics
  tft.drawFastHLine(12, 205, 56, GREY);

  tft.drawCircle(40, 225, 8, GREEN);
  tft.fillCircle(40, 225, 3, GREEN);

  // Restore inventory orientation
  tft.setRotation(0);
}

// ========================================
// COMMON HEADER
// ========================================

void drawHeader(const char* title) {

  tft.fillRect(0, 0, INVENTORY_W, 40, PANEL);

  tft.setTextColor(CYAN);
  tft.setTextSize(2);

  tft.setCursor(10, 12);
  tft.print(title);

  tft.drawFastHLine(10, 40, 220, CYAN);
}

// ========================================
// HOME PAGE
// ========================================

void drawHomePage() {

  tft.setRotation(0);

  tft.fillRect(0, 0, INVENTORY_W, DISPLAY_H, BG);

  drawHeader("MEDICINE ATM");

  // Main capsule graphic
  drawCapsule(75, 72, 90, 36);

  drawGlowCircle(120, 90, 53, BLUE);

  tft.setTextColor(WHITE);
  tft.setTextSize(2);

  tft.setCursor(35, 145);
  tft.print("WELCOME!");

  tft.setTextColor(CYAN);
  tft.setTextSize(1);

  tft.setCursor(35, 174);
  tft.print("SMART MEDICINE DISPENSER");

  tft.fillRoundRect(35, 205, 170, 27, 6, GREEN);

  tft.setTextColor(BLACK);
  tft.setTextSize(2);

  tft.setCursor(67, 211);
  tft.print("START");
}

// ========================================
// INVENTORY PAGE
// SCROLLABLE MEDICINE LIST
// ========================================

void drawInventoryPage() {

  tft.setRotation(0);

  tft.fillRect(0, 0, INVENTORY_W, DISPLAY_H, BG);

  drawHeader("INVENTORY");

  tft.setTextColor(GREY);
  tft.setTextSize(1);

  tft.setCursor(12, 50);
  tft.print("SELECT YOUR MEDICINE");

  for (int i = 0; i < VISIBLE_ITEMS; i++) {

    int index = firstVisible + i;

    if (index >= MEDICINE_COUNT) break;

    int y = 70 + i * 49;

    uint16_t border =
      (index == selectedMedicine) ? YELLOW : GREY;

    uint16_t fill =
      (index == selectedMedicine) ? CARD : BG;

    tft.fillRoundRect(8, y, 224, 43, 6, fill);

    tft.drawRoundRect(8, y, 224, 43, 6, border);

    // Medicine name
    tft.setTextColor(WHITE);
    tft.setTextSize(2);

    tft.setCursor(16, y + 7);
    tft.print(medicine[index]);

    // Stock
    tft.setTextColor(CYAN);
    tft.setTextSize(1);

    tft.setCursor(16, y + 29);
    tft.print("AVAILABLE: ");

    tft.print(stock[index]);

    // Selection indicator
    if (index == selectedMedicine) {

      tft.fillCircle(216, y + 21, 5, YELLOW);
    }
  }

  // Scroll indicator
  tft.setTextColor(CYAN);
  tft.setTextSize(1);

  tft.setCursor(12, 222);

  tft.print("ITEM ");
  tft.print(selectedMedicine + 1);
  tft.print("/");
  tft.print(MEDICINE_COUNT);

  tft.drawRoundRect(150, 220, 78, 7, 3, GREY);

  int barWidth = (78 * VISIBLE_ITEMS) / MEDICINE_COUNT;

  int barPosition =
    (78 - barWidth) * selectedMedicine /
    (MEDICINE_COUNT - 1);

  tft.fillRoundRect(150 + barPosition, 220,
                    barWidth, 7, 3, CYAN);
}

// ========================================
// MEDICINE DETAILS PAGE
// ========================================

void drawDetailsPage() {

  tft.setRotation(0);

  tft.fillRect(0, 0, INVENTORY_W, DISPLAY_H, BG);

  drawHeader("MEDICINE INFO");

  // Medicine graphic
  drawCapsule(88, 55, 64, 26);

  // Name
  tft.setTextColor(CYAN);
  tft.setTextSize(2);

  tft.setCursor(12, 98);
  tft.print(medicine[selectedMedicine]);

  // Price card
  tft.fillRoundRect(10, 132, 220, 38, 6, CARD);

  tft.setTextColor(WHITE);
  tft.setTextSize(2);

  tft.setCursor(20, 143);
  tft.print("PRICE: ");

  tft.setTextColor(GREEN);
  tft.print(formatPrice(selectedMedicine));

  // Stock
  tft.setTextColor(WHITE);
  tft.setTextSize(2);

  tft.setCursor(20, 184);
  tft.print("STOCK: ");

  tft.setTextColor(CYAN);
  tft.print(stock[selectedMedicine]);

  tft.setTextColor(YELLOW);
  tft.setTextSize(1);

  tft.setCursor(20, 220);
  tft.print("SUBMIT TO CONTINUE");
}

// ========================================
// PAYMENT PAGE
// ========================================

void drawPaymentPage() {

  tft.setRotation(0);

  tft.fillRect(0, 0, INVENTORY_W, DISPLAY_H, BG);

  drawHeader("PAYMENT");

  tft.setTextColor(WHITE);
  tft.setTextSize(2);

  tft.setCursor(15, 53);
  tft.print("TOTAL AMOUNT");

  tft.setTextColor(GREEN);

  tft.setCursor(65, 78);
  tft.print(formatPrice(selectedMedicine));

  // A real order URL returned by the server, not a decorative/demo QR.
  if (activePaymentUrl.length() > 0) {
    drawRealQr(activePaymentUrl);
  } else {
    tft.setTextColor(YELLOW);
    tft.setTextSize(1);
    tft.setCursor(43, 150);
    tft.print("CONNECTING TO SERVER...");
  }

  tft.setTextColor(YELLOW);
  tft.setTextSize(1);

  tft.setCursor(70, 228);
  tft.print("SCAN TO PAY SECURELY");
}

// ========================================
// ORDER STATUS PAGE
// ========================================

void drawOrderStatusPage() {

  tft.setRotation(0);

  tft.fillRect(0, 0, INVENTORY_W, DISPLAY_H, BG);

  drawHeader("ORDER STATUS");

  drawGlowCircle(120, 85, 30, YELLOW);

  tft.setTextColor(YELLOW);
  tft.setTextSize(2);

  tft.setCursor(40, 135);
  tft.print(paymentReceived ? "PAYMENT" : "PAYMENT");

  tft.setCursor(40, 160);
  tft.print(paymentReceived ? "RECEIVED" : "PENDING");

  tft.setTextColor(WHITE);
  tft.setTextSize(1);

  tft.setCursor(20, 195);
  tft.print(paymentReceived ? "Payment verified; order queued." : "Awaiting verification.");

  tft.setCursor(20, 215);
  tft.print(paymentReceived ? "Actuator must be configured." : "No medicine dispensed yet.");
}

// ========================================
// PAGE DISPLAY MANAGER
// ========================================

void drawCurrentPage() {

  switch (currentPage) {

    case HOME:
      drawHomePage();
      break;

    case INVENTORY:
      drawInventoryPage();
      break;

    case DETAILS:
      drawDetailsPage();
      break;

    case PAYMENT:
      drawPaymentPage();
      break;

    case ORDER_STATUS:
      drawOrderStatusPage();
      break;
  }

  // Always update side graphics
  drawSidePanel();
}

// ========================================
// SUBMIT ACTION
// ========================================

void submitAction() {

  switch (currentPage) {

    case HOME:

      currentPage = INVENTORY;
      playAnnouncement(2); // Please select your required medicine.
      break;

    case INVENTORY:

      if (stock[selectedMedicine] > 0) {
        currentPage = DETAILS;
      }

      else {
        Serial.println("OUT OF STOCK");
        playAnnouncement(7); // This medicine is unavailable.
      }

      break;

    case DETAILS:

      if (createCloudOrder()) {
        currentPage = PAYMENT;
        playAnnouncement(3); // Scan the live QR to complete payment.
      }
      break;

    case PAYMENT:

      // The touchscreen cannot approve payment. Wait for a captured payment
      // command from the server; only the device polling API advances this flow.
      Serial.println("WAITING FOR SERVER PAYMENT VERIFICATION");
      playAnnouncement(9); // Wait while payment is verified.
      break;

    case ORDER_STATUS:

      currentPage = HOME;
      selectedMedicine = 0;
      firstVisible = 0;
      activeOrderId = "";
      activePaymentUrl = "";
      paymentReceived = false;
      playAnnouncement(10); // Thank you for using Medicine ATM.
      break;
  }

  drawCurrentPage();
}

// ========================================
// BACK ACTION
// ========================================

void backAction() {

  switch (currentPage) {

    case HOME:
      break;

    case INVENTORY:

      currentPage = HOME;
      break;

    case DETAILS:

      currentPage = INVENTORY;
      break;

    case PAYMENT:

      currentPage = DETAILS;
      activeOrderId = "";
      activePaymentUrl = "";
      break;

    case ORDER_STATUS:

      currentPage = PAYMENT;
      break;
  }

  drawCurrentPage();
}

// ========================================
// INVENTORY SCROLLING
// ========================================

void changeSelection(int direction) {

  if (currentPage != INVENTORY) {
    return;
  }

  selectedMedicine += direction;

  if (selectedMedicine < 0) {
    selectedMedicine = MEDICINE_COUNT - 1;
  }

  if (selectedMedicine >= MEDICINE_COUNT) {
    selectedMedicine = 0;
  }

  // Automatically scroll to selected item
  if (selectedMedicine < firstVisible) {
    firstVisible = selectedMedicine;
  }

  if (selectedMedicine >= firstVisible + VISIBLE_ITEMS) {
    firstVisible = selectedMedicine - VISIBLE_ITEMS + 1;
  }

  drawCurrentPage();

  Serial.print("Selected: ");
  Serial.println(medicine[selectedMedicine]);
}

// ========================================
// SETUP
// ========================================

void setup() {

  Serial.begin(115200);

  // Use UART1 so the DFPlayer does not interfere with the USB/serial monitor.
  dfPlayerSerial.begin(9600, SERIAL_8N1, DFPLAYER_RX_PIN, DFPLAYER_TX_PIN);

  if (dfPlayer.begin(dfPlayerSerial)) {
    dfPlayerReady = true;
    dfPlayer.volume(22); // DFPlayer volume range is 0-30.
    playAnnouncement(1); // Welcome announcement.
    Serial.println("DFPlayer Mini ready");
  } else {
    Serial.println("DFPlayer Mini not detected; continuing without audio");
  }

  pinMode(TOUCH_UP, INPUT);
  pinMode(TOUCH_DOWN, INPUT);
  pinMode(TOUCH_SUBMIT, INPUT);
  pinMode(TOUCH_BACK, INPUT);

  tft.init();

  tft.setRotation(0);
  tft.fillScreen(BLACK);

  currentPage = HOME;

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiAttempt = millis();
  drawCurrentPage();

  Serial.println("========================");
  Serial.println("MEDICINE ATM READY");
  Serial.println("========================");
}

// ========================================
// LOOP - INDEPENDENT DEBOUNCE
// ========================================

void loop() {

  unsigned long currentTime = millis();

  bool up = digitalRead(TOUCH_UP);
  bool down = digitalRead(TOUCH_DOWN);
  bool submit = digitalRead(TOUCH_SUBMIT);
  bool back = digitalRead(TOUCH_BACK);

  // UP - 50 ms
  if (up && !previousUp &&
      currentTime - lastUpTime >= navigationDebounce) {

    changeSelection(-1);
    lastUpTime = currentTime;
  }

  // DOWN - 50 ms
  if (down && !previousDown &&
      currentTime - lastDownTime >= navigationDebounce) {

    changeSelection(1);
    lastDownTime = currentTime;
  }

  // SUBMIT - 250 ms
  if (submit && !previousSubmit &&
      currentTime - lastSubmitTime >= actionDebounce) {

    submitAction();
    lastSubmitTime = currentTime;
  }

  // BACK - 250 ms
  if (back && !previousBack &&
      currentTime - lastBackTime >= actionDebounce) {

    backAction();
    lastBackTime = currentTime;
  }

  previousUp = up;
  previousDown = down;
  previousSubmit = submit;
  previousBack = back;

  maintainWifi();
  if (currentTime - lastCloudPoll >= cloudPollInterval) {
    lastCloudPoll = currentTime;
    pollCloudState();
  }
}
