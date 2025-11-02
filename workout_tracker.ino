#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <FS.h>

// ========================
// Network configuration
// ========================
const char* ssid = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

ESP8266WebServer server(80);

// ========================
// Workout history storage
// ========================
constexpr size_t EEPROM_SIZE = 512;
constexpr uint8_t HISTORY_CAPACITY = 10;
constexpr uint8_t MAGIC_BYTE = 0xA5;
constexpr float MIN_DISTANCE_THRESHOLD_KM = 0.1f;

struct Workout {
  uint32_t timestamp;      // Unix time substitute (millis() or counter)
  uint32_t durationMs;     // Duration in milliseconds
  float distanceKm;        // Distance in kilometers
  float avgSpeedKmh;       // Average speed
  float maxSpeedKmh;       // Maximum speed
  uint16_t calories;       // Calories burned
  uint8_t avgWatts;        // Average power
  uint8_t _padding;        // Alignment padding (24 bytes total)
};

struct WorkoutHistory {
  uint8_t magic;           // Magic byte to validate data
  uint8_t count;           // Number of stored workouts
  uint8_t nextIndex;       // Next index for circular buffer write
  uint8_t checksum;        // XOR checksum over payload
  Workout workouts[HISTORY_CAPACITY];
};

WorkoutHistory history;
bool spiffsMounted = false;

// ========================
// Utility helpers
// ========================
uint8_t calculateChecksum(const WorkoutHistory& payload) {
  uint8_t sum = MAGIC_BYTE ^ payload.count ^ payload.nextIndex;
  const uint8_t* data = reinterpret_cast<const uint8_t*>(payload.workouts);
  for (size_t i = 0; i < sizeof(payload.workouts); i++) {
    sum ^= data[i];
  }
  return sum;
}

void persistHistory() {
  history.checksum = calculateChecksum(history);
  EEPROM.put(0, history);
  if (EEPROM.commit()) {
    Serial.println("History persisted to EEPROM");
  } else {
    Serial.println("EEPROM commit failed");
  }
}

void resetHistory() {
  history.magic = MAGIC_BYTE;
  history.count = 0;
  history.nextIndex = 0;
  memset(history.workouts, 0, sizeof(history.workouts));
  persistHistory();
  Serial.println("Workout history reset");
}

void loadHistory() {
  EEPROM.get(0, history);

  const bool magicOk = history.magic == MAGIC_BYTE;
  const bool countOk = history.count <= HISTORY_CAPACITY;
  const bool checksumOk = history.checksum == calculateChecksum(history);

  if (!magicOk || !countOk || !checksumOk) {
    Serial.println("EEPROM data invalid or empty. Reinitializing history...");
    resetHistory();
    return;
  }

  if (history.count < HISTORY_CAPACITY) {
    history.nextIndex = history.count;
  } else {
    history.nextIndex %= HISTORY_CAPACITY;
  }

  Serial.print("Loaded ");
  Serial.print(history.count);
  Serial.println(" workouts from EEPROM");
}

bool ensureSpiffsMounted() {
  if (spiffsMounted) {
    return true;
  }

  spiffsMounted = SPIFFS.begin();
  if (!spiffsMounted) {
    Serial.println("SPIFFS mount failed");
  }
  return spiffsMounted;
}

void streamFile(const char* path, const char* contentType) {
  if (!ensureSpiffsMounted()) {
    server.send(500, "text/plain", "SPIFFS mount failed");
    return;
  }

  File file = SPIFFS.open(path, "r");
  if (!file) {
    server.send(404, "text/plain", "File not found");
    return;
  }

  server.streamFile(file, contentType);
  file.close();
}

String extractJsonValue(const String& json, const char* key) {
  String pattern = String('"') + key + '"';
  int keyPos = json.indexOf(pattern);
  if (keyPos < 0) {
    return "";
  }

  int colonPos = json.indexOf(':', keyPos + pattern.length());
  if (colonPos < 0) {
    return "";
  }

  int start = colonPos + 1;
  while (start < json.length()) {
    char ch = json[start];
    if (ch != ' ' && ch != '\n' && ch != '\r' && ch != '\t') {
      break;
    }
    start++;
  }

  bool quoted = start < json.length() && json[start] == '"';
  if (quoted) {
    start++;
  }

  int end = start;
  while (end < json.length()) {
    char ch = json[end];
    if (quoted) {
      if (ch == '"') {
        break;
      }
    } else if (ch == ',' || ch == '}' || ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') {
      break;
    }
    end++;
  }

  String value = json.substring(start, end);
  value.trim();
  return value;
}

uint32_t extractJsonUint32(const String& json, const char* key, uint32_t fallback) {
  String value = extractJsonValue(json, key);
  if (value.isEmpty()) {
    return fallback;
  }
  return static_cast<uint32_t>(value.toInt());
}

uint16_t extractJsonUint16(const String& json, const char* key, uint16_t fallback) {
  String value = extractJsonValue(json, key);
  if (value.isEmpty()) {
    return fallback;
  }
  return static_cast<uint16_t>(value.toInt());
}

uint8_t extractJsonUint8(const String& json, const char* key, uint8_t fallback) {
  String value = extractJsonValue(json, key);
  if (value.isEmpty()) {
    return fallback;
  }
  int parsed = value.toInt();
  if (parsed < 0) parsed = 0;
  if (parsed > 255) parsed = 255;
  return static_cast<uint8_t>(parsed);
}

float extractJsonFloat(const String& json, const char* key, float fallback) {
  String value = extractJsonValue(json, key);
  if (value.isEmpty()) {
    return fallback;
  }
  return value.toFloat();
}

bool extractJsonBool(const String& json, const char* key, bool fallback) {
  String value = extractJsonValue(json, key);
  if (value.isEmpty()) {
    return fallback;
  }
  value.toLowerCase();
  if (value == "true" || value == "1") {
    return true;
  }
  if (value == "false" || value == "0") {
    return false;
  }
  return fallback;
}

void populateWorkoutFromJson(Workout& workout, const String& body) {
  const uint32_t providedTimestamp = extractJsonUint32(body, "timestamp", 0);
  workout.timestamp = providedTimestamp > 0 ? providedTimestamp : millis();
  workout.durationMs = extractJsonUint32(body, "durationMs", 0);
  workout.distanceKm = extractJsonFloat(body, "distanceKm", 0.0f);
  workout.avgSpeedKmh = extractJsonFloat(body, "avgSpeedKmh", 0.0f);
  workout.maxSpeedKmh = extractJsonFloat(body, "maxSpeedKmh", 0.0f);
  workout.calories = extractJsonUint16(body, "calories", 0);
  workout.avgWatts = extractJsonUint8(body, "avgWatts", 0);
  workout._padding = 0;
}

void saveWorkout(const Workout& workout) {
  history.workouts[history.nextIndex] = workout;
  history.nextIndex = (history.nextIndex + 1) % HISTORY_CAPACITY;
  if (history.count < HISTORY_CAPACITY) {
    history.count++;
  }
  persistHistory();
}

bool persistWorkoutFromRequest(const String& body, bool forceSave, const char* source) {
  Workout workout{};
  populateWorkoutFromJson(workout, body);

  if (!forceSave && workout.distanceKm < MIN_DISTANCE_THRESHOLD_KM) {
    Serial.println("Workout ignored: distance below threshold");
    return false;
  }

  saveWorkout(workout);

  Serial.print("Workout saved from ");
  Serial.print(source);
  Serial.print(": distance = ");
  Serial.print(workout.distanceKm, 2);
  Serial.print(" km, duration = ");
  Serial.print(workout.durationMs / 1000);
  Serial.println(" s");
  return true;
}

// ========================
// HTTP Handlers
// ========================
void handleRoot() {
  streamFile("/index.html", "text/html");
}

void handleStyles() {
  streamFile("/styles.css", "text/css");
}

void handleScripts() {
  streamFile("/script.js", "application/javascript");
}

void handleGetHistory() {
  String response;
  response.reserve(256);
  response += "[";

  uint8_t start = 0;
  if (history.count == HISTORY_CAPACITY) {
    start = history.nextIndex;
  }

  for (uint8_t i = 0; i < history.count; i++) {
    uint8_t index = (start + i) % HISTORY_CAPACITY;
    const Workout& workout = history.workouts[index];

    if (i > 0) {
      response += ',';
    }

    response += '{';
    response += "\"timestamp\":";
    response += String(workout.timestamp);
    response += ",\"durationMs\":";
    response += String(workout.durationMs);
    response += ",\"distanceKm\":";
    response += String(workout.distanceKm, 2);
    response += ",\"avgSpeedKmh\":";
    response += String(workout.avgSpeedKmh, 2);
    response += ",\"maxSpeedKmh\":";
    response += String(workout.maxSpeedKmh, 2);
    response += ",\"calories\":";
    response += String(workout.calories);
    response += ",\"avgWatts\":";
    response += String(workout.avgWatts);
    response += '}';
  }

  response += ']';

  server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  server.send(200, "application/json", response);
}

void handleClearHistory() {
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain", "Method Not Allowed");
    return;
  }

  resetHistory();
  server.send(200, "application/json", "{\"success\":true,\"message\":\"History cleared\"}");
}

void handleSaveWorkout() {
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain", "Method Not Allowed");
    return;
  }

  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"success\":false,\"message\":\"Empty body\"}");
    return;
  }

  const String body = server.arg("plain");
  const bool done = extractJsonBool(body, "done", false);

  if (persistWorkoutFromRequest(body, done, "save_workout")) {
    server.send(200, "application/json", "{\"success\":true,\"message\":\"Workout saved\"}");
  } else {
    server.send(200, "application/json", "{\"success\":false,\"message\":\"Workout skipped\"}");
  }
}

void handleReset() {
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain", "Method Not Allowed");
    return;
  }

  if (!server.hasArg("plain")) {
    server.send(200, "application/json", "{\"success\":true}");
    return;
  }

  const String body = server.arg("plain");
  const bool done = extractJsonBool(body, "done", false);
  const bool saved = persistWorkoutFromRequest(body, done, "reset");

  if (!saved) {
    Serial.println("Workout not stored during reset (conditions not met)");
  }

  server.send(200, "application/json", "{\"success\":true}");
}

// ========================
// Arduino lifecycle
// ========================
void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println();
  Serial.println("Workout history service booting...");

  if (!EEPROM.begin(EEPROM_SIZE)) {
    Serial.println("EEPROM init failed");
  }

  loadHistory();

  if (ensureSpiffsMounted()) {
    Serial.println("SPIFFS mounted successfully");
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  Serial.print("Connected! IP address: ");
  Serial.println(WiFi.localIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/styles.css", HTTP_GET, handleStyles);
  server.on("/script.js", HTTP_GET, handleScripts);
  server.on("/api/history", HTTP_GET, handleGetHistory);
  server.on("/api/clear_history", HTTP_POST, handleClearHistory);
  server.on("/api/save_workout", HTTP_POST, handleSaveWorkout);
  server.on("/api/reset", HTTP_POST, handleReset);

  server.begin();
  Serial.println("HTTP server started");
}

void loop() {
  server.handleClient();
}
