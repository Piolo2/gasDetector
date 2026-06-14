/**
 * ESP32 Kitchen Context-Aware Safety System
 * 
 * Hardware Platform: ESP32 DOIT DEVKIT V1
 * Components:
 *  - MQ-2 Gas Sensor: Connected to D34 (Analog Input)
 *  - Flame Sensor (Analog): Connected to D35 (Analog Input)
 *  - PIR Motion Sensor: Connected to D25 (Digital Input)
 *  - 2-Channel Relay: Connected to D14 (Digital Output) -> Controls Exhaust/Cooling Fan
 *  - Warning LED: Connected to D13 (Digital Output)
 *  - Warning Buzzer: Connected to D27 (Digital Output)
 * 
 * Context-Aware Logic:
 *  1. Occupied (PIR = HIGH): Someone is in the kitchen. Thresholds are high (low sensitivity)
 *     to prevent false alarms from normal cooking heat/flames/smoke.
 *     - Gas threshold = 2000, Flame threshold = 800 (requires strong/close flame)
 *  2. Unoccupied (PIR = LOW): No one is in the kitchen. Thresholds are low (high sensitivity).
 *     Any small gas leak or flame immediately triggers a forced emergency alarm.
 *  3. Emergency Protocol: When gas or flame exceeds the active threshold:
 *     - Turn ON Relay (Exhaust Fan runs to clear gas/heat).
 *     - Sound continuous Buzzer alarm and LED.
 *     - Send push notifications to Blynk.
 */

// --- BLYNK CONFIGURATION ---
#define BLYNK_TEMPLATE_ID   "TMPL65EeGrL4m"
#define BLYNK_TEMPLATE_NAME "Quickstart Template"
#define BLYNK_AUTH_TOKEN    "oTcnqDIMfPJjwlOHwh5chd03bbqIwx9h"

// Debug output to Serial Monitor
#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// --- PIN DEFINITIONS ---
const int MQ2_PIN     = 34; // MQ-2 Analog output -> D34
const int FLAME_PIN   = 35; // Flame Sensor Analog output -> D35
const int PIR_PIN     = 25; // PIR Motion sensor digital output -> D25
const int RELAY_PIN   = 14; // 2-Channel Relay -> D14 (Controls Fan)
const int LED_PIN     = 13; // Red LED (UNSAFE indicator) -> D13
const int GREEN_LED_PIN = 33; // Green LED (SAFE indicator) -> D33
const int BUZZER_PIN  = 12; // Buzzer -> D12

// --- OLED CONFIGURATION ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_SDA 32
#define OLED_SCL 26
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// --- DYNAMIC THRESHOLDS ---
// Gas Sensor limits (Your sensor baseline fluctuates widely in clean air)
const int GAS_LIMIT_OCCUPIED   = 2300; // Low sensitivity when someone is cooking (Lowered for testing)
const int GAS_LIMIT_UNOCCUPIED = 2100; // High sensitivity when kitchen is empty (Lowered for testing)

// Flame Sensor limits (Analog values drop when flame is present)
const int FLAME_LIMIT_OCCUPIED   = 600;  // Low sensitivity (requires very strong flame/closeness)
const int FLAME_LIMIT_UNOCCUPIED = 1200; // High sensitivity (detects small sparks or distant fire)

// --- TIMING CONFIGURATIONS ---
const unsigned long NOTIFY_INTERVAL = 10000; // Rate limit push notifications (10 seconds for testing)
const unsigned long SYNC_INTERVAL   = 1000;  // Send data to Blynk every 1 second
const unsigned long WIFI_TIMEOUT    = 8000;  // WiFi connection timeout at boot (8 seconds)
const unsigned long OCCUPANCY_HOLD_TIME = 30000; // Keep system in OCCUPIED state for 30s after motion stops

// --- RELAY CONFIGURATION ---
#define RELAY_ACTIVE_LOW true

#if RELAY_ACTIVE_LOW
  #define RELAY_ON  LOW
  #define RELAY_OFF HIGH
#else
  #define RELAY_ON  HIGH
  #define RELAY_OFF LOW
#endif

// --- WIFI CREDENTIALS ---
const char ssid[] = "LAPTOP-NQ199VFM 1956";
const char pass[] = "0K28\\51d"; // Backslash escaped as \\ for C++ compatibility

// --- SYSTEM STATES ---
enum SystemState {
  STATE_SAFE_OCCUPIED,
  STATE_SAFE_UNOCCUPIED,
  STATE_GAS_LEAK_OCCUPIED,
  STATE_GAS_LEAK_UNOCCUPIED,
  STATE_FIRE_OCCUPIED,
  STATE_FIRE_UNOCCUPIED
};

// Helper to check if state is any danger state
bool isDangerState(SystemState s) {
  return s == STATE_GAS_LEAK_OCCUPIED || s == STATE_GAS_LEAK_UNOCCUPIED ||
         s == STATE_FIRE_OCCUPIED || s == STATE_FIRE_UNOCCUPIED;
}
bool isGasLeakState(SystemState s) {
  return s == STATE_GAS_LEAK_OCCUPIED || s == STATE_GAS_LEAK_UNOCCUPIED;
}
bool isFireState(SystemState s) {
  return s == STATE_FIRE_OCCUPIED || s == STATE_FIRE_UNOCCUPIED;
}

// --- GLOBAL VARIABLES ---
int currentGasLevel = 0;
int currentFlameLevel = 0;
bool isMotionDetected = false;
SystemState currentState = STATE_SAFE_UNOCCUPIED;
SystemState lastState = STATE_SAFE_UNOCCUPIED;

// Current active thresholds (adjusted dynamically by PIR)
int activeGasThreshold = GAS_LIMIT_UNOCCUPIED;
int activeFlameThreshold = FLAME_LIMIT_UNOCCUPIED;

// --- NOISE FILTER (Moving Average) ---
// Smooths out electrical noise from charger/power supply interference
const int FILTER_SAMPLES = 10;
int gasReadings[FILTER_SAMPLES];
int gasReadIndex = 0;
long gasReadTotal = 0;
bool filterReady = false; // True after first 10 samples are collected

// Timers for non-blocking execution
unsigned long lastBlynkSyncTime = 0;
unsigned long lastWiFiCheckTime = 0;
unsigned long lastNotificationTime = 0;
unsigned long lastMotionTime = 0; // Timestamp of the last detected motion
unsigned long lastDebugPrintTime = 0; // For periodic debug output
unsigned long lastOLEDUpdateTime = 0; // Throttle OLED refreshes

unsigned long lastBuzzerToggleTime = 0;
bool buzzerState = false;

// --- FUNCTION PRODECLARATIONS ---
void readSensors();
void updateSafetyLogic();
void handleIndicators();
void updateOLED();
void syncToBlynk();
void manageConnections();
void connectWiFiNonBlocking();
const char* getStateText(SystemState state);

void setup() {
  // Initialize Serial Monitor
  Serial.begin(115200);
  Serial.println("\n=== ESP32 Context-Aware Kitchen Safety System Starting ===");

  // Configure Output Pins
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  
  // Initialize outputs in safe state
  digitalWrite(RELAY_PIN, RELAY_OFF);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(GREEN_LED_PIN, HIGH);  // Green LED ON = Safe at startup
  digitalWrite(BUZZER_PIN, LOW);

  // Configure Input Pins
  pinMode(MQ2_PIN, INPUT);
  pinMode(FLAME_PIN, INPUT);
  pinMode(PIR_PIN, INPUT);

  // Initialize OLED (using custom I2C pins D32 and D26)
  Wire.begin(OLED_SDA, OLED_SCL);
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) { 
    Serial.println(F("SSD1306 allocation failed"));
  } else {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(0, 20);
    display.println("System Initializing...");
    display.display();
    delay(2000);
  }

  // Configure Blynk (does not block)
  Blynk.config(BLYNK_AUTH_TOKEN);

  // Non-blocking initial WiFi connection
  connectWiFiNonBlocking();
}

void loop() {
  // 1. Read all sensors (always runs)
  readSensors();

  // 2. Perform context check and run safety thresholds
  updateSafetyLogic();

  // 3. Drive buzzer, LED, and fan relay based on active state
  handleIndicators();

  // Update OLED display 5 times a second (every 200ms) to prevent flickering
  if (millis() - lastOLEDUpdateTime >= 200) {
    lastOLEDUpdateTime = millis();
    updateOLED();
  }

  // 4. Manage background WiFi/Blynk connections
  manageConnections();

  // 5. Run Blynk background process if connected
  if (Blynk.connected()) {
    Blynk.run();
  }

  // 6. Periodically sync data to Blynk Cloud
  if (millis() - lastBlynkSyncTime >= SYNC_INTERVAL) {
    lastBlynkSyncTime = millis();
    syncToBlynk();
  }
}

/**
 * Reads sensor analog and digital inputs.
 */
void readSensors() {
  // Read raw sensor values
  int rawGasLevel   = analogRead(MQ2_PIN);
  currentFlameLevel = analogRead(FLAME_PIN);
  isMotionDetected  = (digitalRead(PIR_PIN) == HIGH);

  // --- Moving Average Filter for Gas Sensor ---
  // Smooths out noise spikes caused by charger/power supply interference
  gasReadTotal -= gasReadings[gasReadIndex];   // Remove oldest reading
  gasReadings[gasReadIndex] = rawGasLevel;      // Store new reading
  gasReadTotal += rawGasLevel;                  // Add new reading to total
  gasReadIndex = (gasReadIndex + 1) % FILTER_SAMPLES; // Advance index
  
  if (!filterReady && gasReadIndex == 0) {
    filterReady = true; // Buffer is full after first 10 samples
  }
  
  // Use averaged value (or raw if buffer not yet full)
  currentGasLevel = filterReady ? (gasReadTotal / FILTER_SAMPLES) : rawGasLevel;
  
  // Update motion timestamp if movement is active
  if (isMotionDetected) {
    lastMotionTime = millis();
  }

  // Print debug info every 1 second so you can see actual sensor values
  if (millis() - lastDebugPrintTime >= 1000) {
    lastDebugPrintTime = millis();
    Serial.print("[DEBUG] Gas: ");
    Serial.print(currentGasLevel);
    Serial.print(" (raw: ");
    Serial.print(rawGasLevel);
    Serial.print(", threshold: ");
    Serial.print(activeGasThreshold);
    Serial.print(") | Flame: ");
    Serial.print(currentFlameLevel);
    Serial.print(" (threshold: ");
    Serial.print(activeFlameThreshold);
    Serial.print(") | PIR: ");
    Serial.print(isMotionDetected ? "MOTION" : "none");
    Serial.print(" | State: ");
    Serial.println(getStateText(currentState));
  }
}

/**
 * Context-Aware Safety Logic:
 *  1. Check human presence (PIR).
 *  2. Load appropriate threshold limits (Occupied vs Unoccupied).
 *  3. Compare readings against active thresholds.
 */
void updateSafetyLogic() {
  // Determine if kitchen is occupied (either active motion, or within the hold time buffer)
  bool isOccupied = isMotionDetected || (millis() - lastMotionTime < OCCUPANCY_HOLD_TIME);

  // Step A: Determine occupancy context and adjust thresholds
  if (isOccupied) {
    activeGasThreshold = GAS_LIMIT_OCCUPIED;
    activeFlameThreshold = FLAME_LIMIT_OCCUPIED;
  } else {
    activeGasThreshold = GAS_LIMIT_UNOCCUPIED;
    activeFlameThreshold = FLAME_LIMIT_UNOCCUPIED;
  }

  // Step B: Compare readings against current active thresholds
  // 1. Fire alarm check (Analog reads LOWER value for strong light)
  if (currentFlameLevel < activeFlameThreshold) {
    currentState = isOccupied ? STATE_FIRE_OCCUPIED : STATE_FIRE_UNOCCUPIED;
  }
  // 2. Gas leak alarm check
  else if (currentGasLevel > activeGasThreshold) {
    currentState = isOccupied ? STATE_GAS_LEAK_OCCUPIED : STATE_GAS_LEAK_UNOCCUPIED;
  }
  // 3. Safe states (depends on occupancy)
  else {
    currentState = isOccupied ? STATE_SAFE_OCCUPIED : STATE_SAFE_UNOCCUPIED;
  }

  // Log state transition changes to Serial Monitor
  if (currentState != lastState) {
    Serial.print("\n[CONTEXT CHANGE] ");
    Serial.print(getStateText(lastState));
    Serial.print(" -> ");
    Serial.println(getStateText(currentState));
    
    Serial.print("Active Thresholds: Gas Limit = ");
    Serial.print(activeGasThreshold);
    Serial.print(" | Flame Limit = ");
    Serial.println(activeFlameThreshold);

    // Turn off outputs immediately when leaving warning states
    if (!isDangerState(currentState)) {
      digitalWrite(RELAY_PIN, RELAY_OFF);
      digitalWrite(LED_PIN, LOW);
      digitalWrite(BUZZER_PIN, LOW);
    }

    // Send occupancy state change notifications to Blynk
    if (Blynk.connected()) {
      if (currentState == STATE_SAFE_UNOCCUPIED && lastState != STATE_SAFE_UNOCCUPIED) {
        Serial.println("[Blynk Alert] Kitchen Unoccupied. Sending event.");
        Blynk.logEvent("kitchen_unoccupied", "Kitchen Unoccupied: No human presence detected.");
      }
    }
    
    lastState = currentState;
  }
}

/**
 * Drives hardware warning devices based on active state.
 */
void handleIndicators() {
  if (isDangerState(currentState)) {
    // UNSAFE: Emergency alert
    digitalWrite(RELAY_PIN, RELAY_ON);
    digitalWrite(LED_PIN, HIGH);       // Red LED ON
    digitalWrite(GREEN_LED_PIN, LOW);  // Green LED OFF
    
    // Determine alarm speed based on hazard type
    unsigned long toggleInterval = 300; // Default
    if (isFireState(currentState)) {
      toggleInterval = 100; // Mabilis na tunog (toot-toot-toot) para sa FIRE
    } else if (isGasLeakState(currentState)) {
      toggleInterval = 300; // Katamtamang bilis (3x ng flame) para sa GAS
    }
    
    // Pulsing Buzzer Alarm
    if (millis() - lastBuzzerToggleTime >= toggleInterval) {
      lastBuzzerToggleTime = millis();
      buzzerState = !buzzerState;
      digitalWrite(BUZZER_PIN, buzzerState ? HIGH : LOW);
    }
    
  } else {
    // SAFE: Normal operation
    digitalWrite(RELAY_PIN, RELAY_OFF);
    digitalWrite(LED_PIN, LOW);        // Red LED OFF
    digitalWrite(GREEN_LED_PIN, HIGH); // Green LED ON
    
    // Ensure buzzer is completely OFF
    digitalWrite(BUZZER_PIN, LOW);
    buzzerState = false;
  }
}

/**
 * Sends telemetry to Blynk.
 *  - V0: Gas level reading (integer)
 *  - V3: System Status String (SAFE (Occupied), SAFE (Unoccupied), FIRE DETECTED!, GAS LEAK!)
 */
void syncToBlynk() {
  if (Blynk.connected()) {
    // 1. Push raw gas reading
    Blynk.virtualWrite(V0, currentGasLevel);
    
    // 2. Push state status string
    Blynk.virtualWrite(V3, getStateText(currentState));

    // 3. Log Blynk Push Events (Rate limited to prevent spam)
    if (isDangerState(currentState)) {
      if (millis() - lastNotificationTime >= NOTIFY_INTERVAL) {
        lastNotificationTime = millis();
        
        if (isFireState(currentState)) {
          Serial.println("[Blynk Alert] Fire detected! Sending push alert.");
          Blynk.logEvent("fire_alert", String("UNSAFE: ") + getStateText(currentState) + " Flame: " + String(currentFlameLevel));
        } 
        else if (isGasLeakState(currentState)) {
          Serial.println("[Blynk Alert] Gas leak detected! Sending push alert.");
          Blynk.logEvent("gas_alert", String("UNSAFE: ") + getStateText(currentState) + " Level: " + String(currentGasLevel));
        }
      }
    }
  }
}

/**
 * Maps system state enum to status display string.
 */
const char* getStateText(SystemState state) {
  switch (state) {
    case STATE_FIRE_OCCUPIED:        return "UNSAFE - FIRE (Occupied)";
    case STATE_FIRE_UNOCCUPIED:      return "UNSAFE - FIRE (Unoccupied)";
    case STATE_GAS_LEAK_OCCUPIED:    return "UNSAFE - GAS LEAK (Occupied)";
    case STATE_GAS_LEAK_UNOCCUPIED:  return "UNSAFE - GAS LEAK (Unoccupied)";
    case STATE_SAFE_OCCUPIED:        return "SAFE (Occupied)";
    case STATE_SAFE_UNOCCUPIED:      return "SAFE (Unoccupied)";
    default:                         return "SAFE";
  }
}

/**
 * Performs non-blocking boot Wi-Fi connection.
 */
void connectWiFiNonBlocking() {
  Serial.print("Connecting to Hotspot: ");
  Serial.println(ssid);
  
  WiFi.begin(ssid, pass);
  unsigned long startAttempt = millis();
  
  // Spend a maximum of 8s attempting connection. Keeps safety logic running.
  while (WiFi.status() != WL_CONNECTED && (millis() - startAttempt < WIFI_TIMEOUT)) {
    delay(200);
    Serial.print(".");
    
    // Safety thresholds work even while connecting
    readSensors();
    updateSafetyLogic();
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] Connected to Hotspot!");
  } else {
    Serial.println("\n[WiFi] Timeout. Running in OFFLINE mode.");
  }
}

/**
 * WiFi/Blynk background checker.
 */
void manageConnections() {
  if (millis() - lastWiFiCheckTime >= 15000) {
    lastWiFiCheckTime = millis();
    
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WiFi] Offline. Reconnecting...");
      WiFi.begin(ssid, pass);
    } 
    else if (!Blynk.connected()) {
      Serial.println("[Blynk] Offline. Reconnecting...");
      Blynk.connect(1000); 
    }
  }
}

/**
 * Updates the OLED screen with current status.
 */
void updateOLED() {
  display.clearDisplay();
  
  // Top Banner: State
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(0, 0);
  if (isDangerState(currentState)) {
    display.println("=== ALARM ACTIVE ===");
  } else {
    display.println("=== SYSTEM SAFE ===");
  }
  
  // Status Text
  display.setCursor(0, 16);
  display.print("Status: ");
  display.println(getStateText(currentState));
  
  // Sensor Readings
  display.setCursor(0, 36);
  display.print("Gas Lvl: ");
  display.print(currentGasLevel);
  display.print(" / ");
  display.println(activeGasThreshold);
  
  display.setCursor(0, 48);
  display.print("Flame:   ");
  display.print(currentFlameLevel);
  display.print(" / ");
  display.println(activeFlameThreshold);
  
  display.display();
}

