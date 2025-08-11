#include <EEPROM.h>

// --- Pin Definitions ---
#define VOLTAGE_SENSOR_PIN 36       // Analog input for voltage sensing (input only)
#define CONTINUITY_SENSOR_PIN 35    // Analog input for continuity sensing (input only)

#define RELAY_POWER_PIN 16           // Relay for main circuit path
#define RELAY_PATH_PIN 17           // Relay for backup circuit path

#define GREEN_LED 13                // System OK
#define RED_LED 12                  // Power Failure detected
#define BLUE_LED 4                  //Path Failure detected
#define YELLOW_LED 14               // Rerouting in progress

#define BUZZER 27                   // Buzzer indicator
#define RESET_BUTTON 23             // GPIO for input button

//---Thresholds---
float voltageThreshold = 1.5f;     // Below this = power failure (~<40%)
float voltageUpperThreshold = 3.0f; // Above this = open circuit (~>85%)


int continuityThreshold = 500;       // Analog value below this = broken path

// --- Variables ---
float voltageReading = 0.0;
int continuityReading = 0;

bool powerFailure = false;
bool pathFailure = false;
int faultCount = 0;

// --- Setup ---
void setup() {
  Serial.begin(115200);
  EEPROM.begin(20); // Allocate EEPROM space for 20 bytes

  pinMode(RELAY_POWER_PIN, OUTPUT);
  pinMode(RELAY_PATH_PIN, OUTPUT);

  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  pinMode(BLUE_LED, OUTPUT);
  pinMode(YELLOW_LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  digitalWrite(RELAY_POWER_PIN, HIGH);   // Main path ON
  digitalWrite(RELAY_PATH_PIN, LOW);  // Backup OFF
  digitalWrite(GREEN_LED, HIGH);        // Normal
  pinMode(RESET_BUTTON, INPUT_PULLUP);  // Active LOW---not-pressed=high, pressed=low

  faultCount = EEPROM.read(0);
}

// --- Loop ---
void loop() {
  checkPowerSupply();
  checkContinuity();
  handleIndicatorsAndRelays();
  delay(1000); // 1-second cycle

  // Serial Commands
  if (Serial.available()) {
    char cmd = Serial.read();
    if (cmd == 'v') {
      Serial.print("Current Fault Count: ");
      Serial.println(faultCount);
    } else if (cmd == 'r') {
      resetEEPROM();
    } else if (cmd == 'l') {
      showFaultLog();
    }
  }

  // Button Reset
  if (digitalRead(RESET_BUTTON) == LOW) {
    delay(50); // Debounce
    if (digitalRead(RESET_BUTTON) == LOW) {
      resetEEPROM();
      while (digitalRead(RESET_BUTTON) == LOW); // Wait until released
    }
  }
}

// --- Power Check ---
void checkPowerSupply() {
  int rawValue = analogRead(VOLTAGE_SENSOR_PIN);
  voltageReading = (rawValue * 3.3f) / 4095.0f;   //ESP32 ADC 12-bit, 3.3V reference

  Serial.print("\nRaw voltage: ");
  Serial.println(rawValue);
  Serial.print("Voltage: ");
  Serial.println(voltageReading);

  powerFailure = (voltageReading < voltageThreshold || voltageReading > voltageUpperThreshold);
}


// --- Continuity Check ---
void checkContinuity() {
  continuityReading = analogRead(CONTINUITY_SENSOR_PIN);
  Serial.print("Continuity: ");
  Serial.println(continuityReading);

  pathFailure = (continuityReading < continuityThreshold);
}

// --- Indicators and Relay Control ---
void handleIndicatorsAndRelays() {
  if (!powerFailure && !pathFailure) {
    //Normal operation
    digitalWrite(GREEN_LED, HIGH);
    digitalWrite(RED_LED, LOW);
    digitalWrite(BLUE_LED, LOW);
    digitalWrite(YELLOW_LED, LOW);
    digitalWrite(BUZZER, LOW);

    // Power Main ON, Path Main ON
    digitalWrite(RELAY_POWER_PIN, HIGH);    // Power: Main ON
    digitalWrite(RELAY_PATH_PIN, HIGH);  // Path: Main ON (shared relay logic—see below if using active LOW relays)
  } 
  else {
    //Failure detected
    digitalWrite(GREEN_LED, LOW);

    if(powerFailure)
      digitalWrite(RED_LED, HIGH);
    if(pathFailure)
      digitalWrite(BLUE_LED, HIGH);

    //Strong beep
    digitalWrite(BUZZER, HIGH);
    delay(700);
    digitalWrite(BUZZER, LOW);

    //Rerouting (yellow blinking)
    for (int i = 0; i < 4; i++) {
      digitalWrite(YELLOW_LED, HIGH);
      delay(300);
      digitalWrite(YELLOW_LED, LOW);
      delay(300);
    }

    //Reroute based on failure type

    // Relay 1 --> Power path
    if (powerFailure) {
      digitalWrite(RELAY_POWER_PIN, LOW);  // Power backup ON
    } else {
      digitalWrite(RELAY_POWER_PIN, HIGH); // Power main ON
    }

    // Relay 2 --> Signal path
    if (pathFailure) {
      digitalWrite(RELAY_PATH_PIN, LOW); // Path backup ON
    } else {
      digitalWrite(RELAY_PATH_PIN, HIGH); // Path main ON
    }

    //rerouting done indication
    digitalWrite(RED_LED, LOW);
    digitalWrite(BLUE_LED, LOW);
    digitalWrite(YELLOW_LED, HIGH); // solid yellow
    digitalWrite(BUZZER, HIGH);
    delay(200);
    digitalWrite(BUZZER, LOW);

    // Log fault
    if (powerFailure && pathFailure)
      logFaultToEEPROM('B');
    else if (powerFailure)
      logFaultToEEPROM('P');
    else if (pathFailure)
      logFaultToEEPROM('C');
    //P' for power failure, 'C' for continuity failure, 'B' for both

    delay(1000); // Give relays time
  }
}


// --- EEPROM Logging ---
void logFaultToEEPROM(char faultType) {
  faultCount++;
  EEPROM.write(0, faultCount);

  for (int i = 4; i > 0; i--) {
    EEPROM.write(1 + i, EEPROM.read(1 + i - 1));                         // Shift fault types
    EEPROM.write(6 + (i * 2), EEPROM.read(6 + ((i - 1) * 2)));           // Timestamp MSB --Each timestamp is stored in 2 bytes starting at address 6
    EEPROM.write(6 + (i * 2) + 1, EEPROM.read(6 + ((i - 1) * 2) + 1));   // Timestamp LSB--MSB and LSB are handled separately
  }

  EEPROM.write(1, faultType);   //saving newest fault type at address 1

  unsigned long seconds = millis() / 1000;    //getting the number of seconds since ESP32 booted
  EEPROM.write(6, (seconds >> 8) & 0xFF);    // MSB  --saving the new timestamp at EEPROM addresses 6–7
  EEPROM.write(7, seconds & 0xFF);           // LSB--16-bit value into two bytes (MSB,LSB)

  EEPROM.commit();

  Serial.print("Logged Fault #");
  Serial.println(faultCount);
}

// --- Show EEPROM Log ---
void showFaultLog() {
  Serial.print("Total Faults: ");
  Serial.println(EEPROM.read(0));
  Serial.println("Recent Faults (Type | Time in sec):");

  for (int i = 0; i < 5; i++) {
    char type = EEPROM.read(1 + i);
    int time = (EEPROM.read(6 + (i * 2)) << 8) | EEPROM.read(7 + (i * 2));
    if (type != 0xFF) {
      Serial.print(i + 1);
      Serial.print(". ");
      Serial.print(type);
      Serial.print(" | ");
      Serial.println(time);
    }
  }
}

// --- Reset EEPROM ---
void resetEEPROM() {
  faultCount = 0;
  EEPROM.write(0, 0);
  for (int i = 1; i < 20; i++) EEPROM.write(i, 0xFF); // Clear all log entries
  EEPROM.commit();
  Serial.println("EEPROM reset complete.");
}
