#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <EEPROM.h>

// WiFi credentials
const char* ssid = "home";
const char* password = "1234512345";

// Firebase configuration
const char* firebaseHost = "solar-tracker-51469-default-rtdb.asia-southeast1.firebasedatabase.app";

// NTP Client
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 10800, 60000); // UTC+3 for Yemen

// Motor control pins
#define MOTOR_EAST_PIN 12
#define MOTOR_WEST_PIN 14
#define MOTOR_STOP_PIN 27

// EEPROM addresses
#define EEPROM_SIZE 512
#define AUTO_MODE_ADDR 0
#define MORNING_START_ADDR 1
#define NIGHT_RETURN_ADDR 2
#define STEP_INTERVAL_ADDR 3
#define MOTOR_STEP_TIME_ADDR 4

// Timing constants (reduced for faster response)
#define COMMAND_CHECK_INTERVAL 1000    // 1 second instead of 4
#define SETTINGS_CHECK_INTERVAL 3000   // 3 seconds instead of 6
#define STATUS_UPDATE_INTERVAL 2000    // 2 seconds (same)
#define MOTOR_STOP_DELAY 50            // Reduced from 100ms

// Global variables
bool autoMode = true;
int morningStartHour = 7;
int nightReturnHour = 18;
int stepInterval = 30;
int motorStepTime = 30;

unsigned long lastStepTime = 0;
unsigned long lastStatusUpdate = 0;
unsigned long lastCommandCheck = 0;
unsigned long lastSettingsCheck = 0;
String currentDirection = "stop";
bool wifiConnected = false;
bool motorRunning = false;
unsigned long motorStartTime = 0;
unsigned long motorRunDuration = 0;

// Function declarations
void loadSettingsFromEEPROM();
void saveSettingsToEEPROM();
void checkFirebaseCommands();
void checkSettingsUpdates();
bool clearFirebaseValue(const String& path);
void executeCommand(String command);
void stopMotorImmediately();  // New function for immediate stop
void runAutoMode();
bool sendStatusToFirebase();
void updateSettingsFromJSON(JsonDocument &doc);
void connectToWiFi();
void manualTestSettings();
void handleMotorTimeout();    // New function for motor timeout control

void setup() {
  Serial.begin(115200);
  
  // Initialize motor control pins
  pinMode(MOTOR_EAST_PIN, OUTPUT);
  pinMode(MOTOR_WEST_PIN, OUTPUT);
  pinMode(MOTOR_STOP_PIN, OUTPUT);
  digitalWrite(MOTOR_EAST_PIN, LOW);
  digitalWrite(MOTOR_WEST_PIN, LOW);
  digitalWrite(MOTOR_STOP_PIN, HIGH); // Stop initially
  
  // Initialize EEPROM
  EEPROM.begin(EEPROM_SIZE);
  loadSettingsFromEEPROM();
  
  // Connect to WiFi
  connectToWiFi();
  
  // Initialize NTP client
  timeClient.begin();
  timeClient.update();
  
  // Manual test
  manualTestSettings();
  
  // Send initial status
  sendStatusToFirebase();
  
  Serial.println("Solar Tracker Started Successfully - Optimized Version");
}

void debugCurrentSettings() {
  Serial.println("=== CURRENT SETTINGS ===");
  Serial.printf("Auto Mode: %s\n", autoMode ? "ON" : "OFF");
  Serial.printf("Morning Start: %d:00\n", morningStartHour);
  Serial.printf("Night Return: %d:00\n", nightReturnHour);
  Serial.printf("Step Interval: %d minutes\n", stepInterval);
  Serial.printf("Motor Step Time: %d seconds\n", motorStepTime);
  Serial.printf("Current Time: %d:%d:%d\n", 
                timeClient.getHours(), 
                timeClient.getMinutes(), 
                timeClient.getSeconds());
  Serial.println("========================");
}

void loop() {
  timeClient.update();
  
  // Check WiFi connection
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi disconnected! Reconnecting...");
    wifiConnected = false;
    connectToWiFi();
  } else if (!wifiConnected) {
    wifiConnected = true;
    Serial.println("WiFi reconnected!");
  }
  
  // Check for commands from Firebase every 1 second (faster response)
  if (millis() - lastCommandCheck > COMMAND_CHECK_INTERVAL) {
    checkFirebaseCommands();
    lastCommandCheck = millis();
  }

  // Check for settings updates every 3 seconds
  if (millis() - lastSettingsCheck > SETTINGS_CHECK_INTERVAL) {
    checkSettingsUpdates();
    lastSettingsCheck = millis();
  }
  
  // Handle motor timeout (NEW - for safety)
  handleMotorTimeout();
  
  // Auto mode logic
  if (autoMode && !motorRunning) {  // Only run auto mode when motor is not manually controlled
    runAutoMode();
  }

  // Update status every 2 seconds
  if (millis() - lastStatusUpdate > STATUS_UPDATE_INTERVAL) {
    sendStatusToFirebase();
    lastStatusUpdate = millis();
  }
  
  delay(100); // Reduced delay for more responsive loop
}

void handleMotorTimeout() {
  if (motorRunning && (millis() - motorStartTime > motorRunDuration)) {
    Serial.println("Motor timeout - stopping motor");
    stopMotorImmediately();
  }
}

void stopMotorImmediately() {
  // Immediate stop without delays
  digitalWrite(MOTOR_EAST_PIN, LOW);
  digitalWrite(MOTOR_WEST_PIN, LOW);
  digitalWrite(MOTOR_STOP_PIN, HIGH);
  
  // Brief pulse for stop pin (optional, depends on your motor controller)
  delay(MOTOR_STOP_DELAY);
  digitalWrite(MOTOR_STOP_PIN, LOW);
  
  currentDirection = "stop";
  motorRunning = false;
  Serial.println("Motor STOPPED IMMEDIATELY");
  
  // Update status immediately
  sendStatusToFirebase();
}

void connectToWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  
  Serial.print("Connecting to WiFi");
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    Serial.print(".");
    delay(1000);
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.print("Connected with IP: ");
    Serial.println(WiFi.localIP());
    wifiConnected = true;
  } else {
    Serial.println(" Failed to connect to WiFi!");
    wifiConnected = false;
  }
}

void loadSettingsFromEEPROM() {
  autoMode = EEPROM.read(AUTO_MODE_ADDR);
  morningStartHour = EEPROM.read(MORNING_START_ADDR);
  nightReturnHour = EEPROM.read(NIGHT_RETURN_ADDR);
  stepInterval = EEPROM.read(STEP_INTERVAL_ADDR);
  motorStepTime = EEPROM.read(MOTOR_STEP_TIME_ADDR);
  
  // Validate loaded values
  if (morningStartHour > 23) morningStartHour = 7;
  if (nightReturnHour > 23) nightReturnHour = 18;
  if (stepInterval == 0 || stepInterval > 60) stepInterval = 30;
  if (motorStepTime < 20 || motorStepTime > 255) motorStepTime = 30;
  
  Serial.println("=== Settings loaded from EEPROM ===");
  Serial.printf("Auto Mode: %s\n", autoMode ? "ON" : "OFF");
  Serial.printf("Morning Start: %d:00\n", morningStartHour);
  Serial.printf("Night Return: %d:00\n", nightReturnHour);
  Serial.printf("Step Interval: %d minutes\n", stepInterval);
  Serial.printf("Motor Step Time: %d seconds\n", motorStepTime);
  Serial.println("===================================");
}

void saveSettingsToEEPROM() {
  EEPROM.write(AUTO_MODE_ADDR, autoMode);
  EEPROM.write(MORNING_START_ADDR, morningStartHour);
  EEPROM.write(NIGHT_RETURN_ADDR, nightReturnHour);
  EEPROM.write(STEP_INTERVAL_ADDR, stepInterval);
  EEPROM.write(MOTOR_STEP_TIME_ADDR, motorStepTime);
  EEPROM.commit();
  Serial.println("Settings saved to EEPROM");
}

void checkFirebaseCommands() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }
  
  HTTPClient http;
  
  // Check for commands with timeout
  String url = "https://" + String(firebaseHost) + "/devices/solar_tracker_1/commands.json";
  http.begin(url);
  http.setTimeout(5000); // Reduced timeout to 5 seconds
  
  int httpCode = http.GET();
  
  if (httpCode == 200) {
    String payload = http.getString();
    
    // Check if payload is not empty and not "null"
    if (payload.length() > 0 && payload != "null") {
      JsonDocument doc;
      DeserializationError error = deserializeJson(doc, payload);
      
      if (!error) {
        // Check for move command
        if (doc["move"].is<String>()) {
          String command = doc["move"].as<String>();
          if (command == "east" || command == "west" || command == "stop") {
            Serial.println("Command received: " + command);
            executeCommand(command);
            // Clear the command after execution
            clearFirebaseValue("/devices/solar_tracker_1/commands/move");
          }
        }
        
        // Check for time sync command
        if (doc["setTime"].is<JsonObject>()) {
          Serial.println("Time sync command received");
          clearFirebaseValue("/devices/solar_tracker_1/commands/setTime");
        }
      } else {
        Serial.println("JSON parsing error: " + String(error.c_str()));
      }
    }
  } else if (httpCode > 0) {
    Serial.printf("Command check failed. HTTP code: %d\n", httpCode);
  } else {
    Serial.printf("Command check failed. Error: %s\n", http.errorToString(httpCode).c_str());
  }
  
  http.end();
}

void checkSettingsUpdates() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }
  
  HTTPClient http;
  String url = "https://" + String(firebaseHost) + "/devices/solar_tracker_1/status.json";
  http.begin(url);
  http.setTimeout(5000); // Reduced timeout
  
  int httpCode = http.GET();
  
  if (httpCode == 200) {
    String payload = http.getString();
    
    if (payload.length() > 0 && payload != "null") {
      JsonDocument doc;
      DeserializationError error = deserializeJson(doc, payload);
      
      if (!error) {
        updateSettingsFromJSON(doc);
      } else {
        Serial.println("Settings JSON error: " + String(error.c_str()));
      }
    }
  }
  http.end();
}

void updateSettingsFromJSON(JsonDocument &doc) {
  bool settingsChanged = false;
  
  // Handle autoMode - check both boolean and integer types
  if (doc["autoMode"].is<bool>()) {
    bool newAutoMode = doc["autoMode"].as<bool>();
    if (newAutoMode != autoMode) {
      autoMode = newAutoMode;
      settingsChanged = true;
      Serial.printf("Auto Mode updated to: %s\n", autoMode ? "ON" : "OFF");
    }
  } else if (doc["autoMode"].is<int>()) {
    int newAutoMode = doc["autoMode"].as<int>();
    bool boolAutoMode = (newAutoMode != 0);
    if (boolAutoMode != autoMode) {
      autoMode = boolAutoMode;
      settingsChanged = true;
      Serial.printf("Auto Mode updated to: %s\n", autoMode ? "ON" : "OFF");
    }
  }
  
  if (doc["morningStartHour"].is<int>()) {
    int newMorningStart = doc["morningStartHour"].as<int>();
    if (newMorningStart != morningStartHour) {
      morningStartHour = newMorningStart;
      settingsChanged = true;
    }
  }
  
  if (doc["nightReturnHour"].is<int>()) {
    int newNightReturn = doc["nightReturnHour"].as<int>();
    if (newNightReturn != nightReturnHour) {
      nightReturnHour = newNightReturn;
      settingsChanged = true;
    }
  }
  
  if (doc["stepInterval"].is<int>()) {
    int newStepInterval = doc["stepInterval"].as<int>();
    if (newStepInterval != stepInterval) {
      stepInterval = newStepInterval;
      settingsChanged = true;
    }
  }
  
  if (doc["motorStepTime"].is<int>()) {
    int newMotorStepTime = doc["motorStepTime"].as<int>();
    if (newMotorStepTime != motorStepTime) {
      motorStepTime = newMotorStepTime;
      settingsChanged = true;
    }
  }
  
  if (settingsChanged) {
    saveSettingsToEEPROM();
    Serial.println("Settings updated and saved to EEPROM");
    sendStatusToFirebase();
  }
}

bool clearFirebaseValue(const String& path) {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }
  
  HTTPClient http;
  String url = "https://" + String(firebaseHost) + path + ".json";
  http.begin(url);
  http.setTimeout(5000); // Reduced timeout
  
  bool success = (http.sendRequest("PUT", "\"\"") == 200);
  http.end();
  
  return success;
}

void executeCommand(String command) {
  Serial.printf("Executing command: %s\n", command.c_str());
  
  // For stop command, execute immediately without any delay
  if (command == "stop") {
    stopMotorImmediately();
    return;
  }
  
  // Stop any currently running motor first
  stopMotorImmediately();
  
  if (command == "east") {
    digitalWrite(MOTOR_EAST_PIN, HIGH);
    currentDirection = "east";
    motorRunning = true;
    motorStartTime = millis();
    motorRunDuration = 300000; // 5 minutes maximum safety timeout
    Serial.println("Moving EAST");
  } else if (command == "west") {
    digitalWrite(MOTOR_WEST_PIN, HIGH);
    currentDirection = "west";
    motorRunning = true;
    motorStartTime = millis();
    motorRunDuration = 300000; // 5 minutes maximum safety timeout
    Serial.println("Moving WEST");
  }
  
  // Update status immediately after command execution
  sendStatusToFirebase();
}

void runAutoMode() {
  int currentHour = timeClient.getHours();
  int currentMinute = timeClient.getMinutes();
  
  // Check if it's time for the next step
  unsigned long currentTime = millis();
  if (currentTime - lastStepTime > (stepInterval * 60000UL)) {
    
    Serial.printf("Auto Mode: Hour=%d, Morning=%d, Night=%d\n", 
                  currentHour, morningStartHour, nightReturnHour);
    
    // Morning: move east to follow sun
    if (currentHour >= morningStartHour && currentHour < 12) {
      Serial.println("Auto: Moving EAST (Morning)");
      executeCommand("east");
      delay(motorStepTime * 1000);
      executeCommand("stop");
    }
    // Afternoon: move west to follow sun
    else if (currentHour >= 12 && currentHour < nightReturnHour) {
      Serial.println("Auto: Moving WEST (Afternoon)");
      executeCommand("west");
      delay(motorStepTime * 1000);
      executeCommand("stop");
    }
    // Night: return to morning position
    else if (currentHour >= nightReturnHour || currentHour < morningStartHour) {
      Serial.println("Auto: Returning to EAST position (Night)");
      executeCommand("east");
      delay(motorStepTime * 1000);
      executeCommand("stop");
    }
    
    lastStepTime = currentTime;
  }
}

bool sendStatusToFirebase() {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }
  
  HTTPClient http;
  String url = "https://" + String(firebaseHost) + "/devices/solar_tracker_1/status.json";
  
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(5000); // Reduced timeout
  
  String currentTime = String(timeClient.getHours()) + ":" + 
                      String(timeClient.getMinutes()) + ":" + 
                      String(timeClient.getSeconds());
  
  JsonDocument doc;
  doc["currentTime"] = currentTime;
  doc["autoMode"] = autoMode;
  doc["morningStartHour"] = morningStartHour;
  doc["nightReturnHour"] = nightReturnHour;
  doc["stepInterval"] = stepInterval;
  doc["motorStepTime"] = motorStepTime;
  doc["currentDirection"] = currentDirection;
  doc["wifiStrength"] = WiFi.RSSI();
  doc["lastUpdate"] = millis();
  
  String jsonString;
  serializeJson(doc, jsonString);
  
  int httpCode = http.PUT(jsonString);
  
  bool success = (httpCode == 200);
  
  if (!success) {
    Serial.printf("Failed to send status. HTTP code: %d\n", httpCode);
  }
  
  http.end();
  return success;
}

void manualTestSettings() {
  Serial.println("=== MANUAL SETTINGS TEST ===");
  Serial.printf("Current AutoMode: %s\n", autoMode ? "ON" : "OFF");
  Serial.printf("Current Morning Start: %d\n", morningStartHour);
  Serial.printf("Current Night Return: %d\n", nightReturnHour);
  Serial.printf("Current Step Interval: %d\n", stepInterval);
  Serial.printf("Current Motor Step Time: %d\n", motorStepTime);
  Serial.println("=============================");
}