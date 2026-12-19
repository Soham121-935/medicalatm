#include <TFT_eSPI.h>
#include <SPI.h>
#include <HardwareSerial.h>
#include <DFRobotDFPlayerMini.h>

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

const char* price[] = {
  "Rs. 50",
  "Rs. 80",
  "Rs. 35",
  "Rs. 25"
};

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
  tft.print(price[selectedMedicine]);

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
  tft.print(price[selectedMedicine]);

  // QR placeholder
  tft.fillRoundRect(65, 112, 110, 110, 5, WHITE);

  // Decorative QR-style pattern
  tft.fillRect(75, 122, 25, 25, BLACK);
  tft.fillRect(79, 126, 17, 17, WHITE);
  tft.fillRect(83, 130, 9, 9, BLACK);

  tft.fillRect(140, 122, 25, 25, BLACK);
  tft.fillRect(144, 126, 17, 17, WHITE);
  tft.fillRect(148, 130, 9, 9, BLACK);

  tft.fillRect(75, 187, 25, 25, BLACK);
  tft.fillRect(79, 191, 17, 17, WHITE);
  tft.fillRect(83, 195, 9, 9, BLACK);

  tft.fillRect(115, 130, 7, 7, BLACK);
  tft.fillRect(125, 150, 7, 7, BLACK);
  tft.fillRect(110, 170, 7, 7, BLACK);
  tft.fillRect(130, 185, 7, 7, BLACK);
  tft.fillRect(155, 165, 7, 7, BLACK);

  tft.setTextColor(YELLOW);
  tft.setTextSize(1);

  tft.setCursor(75, 228);
  tft.print("DEMO QR - NOT PAYABLE");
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
  tft.print("PAYMENT");

  tft.setCursor(40, 160);
  tft.print("PENDING");

  tft.setTextColor(WHITE);
  tft.setTextSize(1);

  tft.setCursor(20, 195);
  tft.print("Awaiting verification.");

  tft.setCursor(20, 215);
  tft.print("No medicine dispensed.");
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

      currentPage = PAYMENT;
      playAnnouncement(3); // Scan the QR code to complete payment.
      break;

    case PAYMENT:

      currentPage = ORDER_STATUS;

      Serial.println("PAYMENT NOT VERIFIED");
      playAnnouncement(9); // Wait while payment is verified.
      break;

    case ORDER_STATUS:

      currentPage = HOME;
      selectedMedicine = 0;
      firstVisible = 0;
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
}
