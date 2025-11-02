# ESP8266 Workout History Setup

## Описание

Этот проект реализует хранение истории тренировок в энергонезависимой памяти EEPROM ESP8266.

## Структура данных

### Workout Structure
```cpp
struct Workout {
  uint32_t timestamp;      // Unix time или счётчик
  uint32_t durationMs;     // длительность в миллисекундах
  float distanceKm;        // дистанция в километрах
  float avgSpeedKmh;       // средняя скорость км/ч
  float maxSpeedKmh;       // максимальная скорость км/ч
  uint16_t calories;       // калории
  uint8_t avgWatts;        // средняя мощность в ваттах
  uint8_t _padding;        // выравнивание
};
```

### EEPROM Layout
- **Magic Byte** (1 байт): 0xA5 для валидации данных
- **Count** (1 байт): количество сохранённых тренировок (0-10)
- **NextIndex** (1 байт): индекс для следующей записи (циклический буфер)
- **Checksum** (1 байт): XOR всех данных для проверки целостности
- **Workouts Array** (10 записей по ~24 байта)

Общий размер: ~250 байт

## API Endpoints

### GET /api/history
Возвращает массив JSON с последними тренировками (до 10 записей).

**Ответ:**
```json
[
  {
    "timestamp": 1234567890,
    "durationMs": 3600000,
    "distanceKm": 15.5,
    "avgSpeedKmh": 25.3,
    "maxSpeedKmh": 38.7,
    "calories": 450,
    "avgWatts": 180
  }
]
```

### POST /api/clear_history
Очищает всю историю тренировок из EEPROM.

**Ответ:**
```json
{
  "success": true,
  "message": "History cleared"
}
```

### POST /api/save_workout
Сохраняет новую тренировку в EEPROM.

**Тело запроса:**
```json
{
  "durationMs": 3600000,
  "distanceKm": 15.5,
  "avgSpeedKmh": 25.3,
  "maxSpeedKmh": 38.7,
  "calories": 450,
  "avgWatts": 180
}
```

### POST /api/reset
Автоматически сохраняет тренировку при сбросе (если дистанция > 0.1 км).

## Установка

### Требования
- Arduino IDE 1.8.x или выше
- ESP8266 Board Package (версия 3.0.0+)
- Библиотеки (встроенные):
  - ESP8266WiFi
  - ESP8266WebServer
  - EEPROM
  - FS (SPIFFS)

### Шаги установки

1. **Настройка Arduino IDE**
   - Откройте `Файл` → `Настройки`
   - В поле "Дополнительные ссылки для Менеджера плат" добавьте:
     ```
     http://arduino.esp8266.com/stable/package_esp8266com_index.json
     ```
   - Откройте `Инструменты` → `Плата` → `Менеджер плат`
   - Установите "esp8266" от ESP8266 Community

2. **Настройка WiFi**
   - Откройте `workout_tracker.ino`
   - Измените строки:
     ```cpp
     const char* ssid = "YOUR_WIFI_SSID";
     const char* password = "YOUR_WIFI_PASSWORD";
     ```

3. **Загрузка файлов в SPIFFS**
   - Создайте папку `data` в директории проекта
   - Скопируйте в неё файлы:
     - `index.html`
     - `styles.css`
     - `script.js`
   - Установите плагин [ESP8266FS](https://github.com/esp8266/arduino-esp8266fs-plugin)
   - Выберите `Инструменты` → `ESP8266 Sketch Data Upload`

4. **Загрузка скетча**
   - Подключите ESP8266 к компьютеру
   - Выберите правильную плату в `Инструменты` → `Плата` (например, "NodeMCU 1.0")
   - Выберите правильный порт в `Инструменты` → `Порт`
   - Нажмите кнопку "Загрузить"

5. **Проверка работы**
   - Откройте `Инструменты` → `Монитор порта` (115200 baud)
   - После подключения к WiFi появится IP-адрес
   - Откройте браузер и перейдите по этому IP-адресу

## Использование

### Циклический буфер
Система хранит до 10 последних тренировок. Когда буфер заполнен, новые записи перезаписывают самые старые (FIFO - First In, First Out).

### Валидация данных
- **Magic Byte**: проверяет, что EEPROM инициализирован правильно
- **Checksum**: XOR всех байт данных для обнаружения повреждений
- **Минимальная дистанция**: тренировки с дистанцией < 0.1 км не сохраняются

### Timestamp
По умолчанию используется `millis()` для получения относительного времени c момента старта устройства. При необходимости можно передать поле `timestamp` в теле запроса или заменить реализацией с NTP/RTC.

## Пример интеграции с веб-интерфейсом

```javascript
// Загрузка истории
async function loadWorkoutHistory() {
  const response = await fetch('/api/history');
  const workouts = await response.json();
  console.log('Loaded workouts:', workouts);
  return workouts;
}

// Сохранение тренировки
async function saveWorkout(workout) {
  const response = await fetch('/api/save_workout', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(workout)
  });
  const result = await response.json();
  return result.success;
}

// Очистка истории
async function clearHistory() {
  const response = await fetch('/api/clear_history', {
    method: 'POST'
  });
  const result = await response.json();
  return result.success;
}
```

## Отладка

### Последовательный порт
Все операции логируются в Serial Monitor:
- Загрузка истории при старте
- Сохранение новых тренировок
- Очистка истории
- Подключение к WiFi и IP-адрес

### Коды ошибок
- "EEPROM data invalid or empty" - EEPROM не инициализирован или повреждён
- "Distance too small, not saving workout" - дистанция меньше 0.1 км
- "SPIFFS mount failed" - ошибка монтирования файловой системы

## Технические детали

### Размеры структур
- `Workout`: 24 байта (с выравниванием)
- `WorkoutHistory`: 4 + 240 = 244 байта
- Выделено EEPROM: 512 байт

### Производительность
- Запись в EEPROM: ~3-5 мс
- Чтение из EEPROM: ~1-2 мс
- Лимит циклов записи EEPROM: ~100,000 циклов

### Рекомендации
- Не сохраняйте тренировки слишком часто (износ EEPROM)
- Используйте автосохранение только при завершении тренировки
- Регулярно проверяйте checksum для обнаружения повреждений

## Лицензия

MIT License - свободное использование и модификация.
