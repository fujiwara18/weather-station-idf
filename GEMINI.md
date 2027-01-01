# Weather Station ESP32 (ESP-IDF v5 + C++)

Przenośna, działająca w trybie offline-first stacja pogodowa na ESP32 z lokalnym rejestratorem danych w pamięci Flash (SPIFFS), panelem WWW przez SoftAP, synchronizacją na żądanie do bazy PostgreSQL (Supabase) oraz publicznym dashboardem na GitHub Pages.

## 1. Sprzęt i pinout (ESP32 DevKit, 4 MB Flash)
- **Magistrala I2C (`I2C_NUM_0`)**: `SDA = GPIO 21`, `SCL = GPIO 22`, 400 kHz, współdzielona przez muteks FreeRTOS (`I2cBus::Lock` RAII).
  - **OLED 0.96" SSD1306 (128x64)**: adres `0x3C`, zasilanie `3V3`.
  - **BME280** (temp., wilgotność, ciśnienie): adres `0x76` (fallback `0x77`), zasilanie `3V3`, tryb Forced Mode.
- **DHT11** (czujnik porównawczy + fallback): `GPIO 4`, zasilanie `3V3`. Pracuje **równolegle** z BME280 (oba odczytywane co 2 s).
- **MQ-135** (jakość powietrza): `GPIO 34` (`ADC1_CHANNEL_6`) przez dzielnik napięcia `10 kΩ / 10 kΩ` (`dividerRatio = 2.0f`). ADC1 wybrane celowo, ponieważ radio Wi-Fi blokuje ADC2. Baza czystego powietrza skalibrowana w terenie: `328 mV` (zapisana w NVS).

## 2. Środowisko i budowanie
- Framework: **ESP-IDF v5.x**, język **C++** (bez Arduino).
- Skrypt pomocniczy (gitignored): `./dev.sh` (build + flash + monitor), `./dev.sh menu` (`menuconfig`).
- Własna tablica partycji: `partitions.csv` (`nvs` 24 KB, `factory` 2 MB, `storage` SPIFFS ~1.9 MB).
- `main/web/index.html` jest osadzany bezpośrednio w binarce przez `EMBED_TXTFILES` w `main/CMakeLists.txt`.

## 3. Struktura projektu
- `main/main.cpp` — inicjalizacja systemu, taski FreeRTOS (`sensor_task` 6144 B / priorytet 5, `display_task` 4096 B / priorytet 4), kolejka `g_sensorQueue`.
  - `sensor_task` co 2 s odczytuje niezależnie **najpierw BME280 (I2C), potem DHT11 (GPIO 4)**. Główne pola `SensorData` (`temperatureC`, `humidityPct`, `pressureHpa`, `hasPressure`, `envValid`) pochodzą z BME280; gdy BME280 zawiedzie, `temperatureC`/`humidityPct`/`envValid` są wypełniane awaryjnie z DHT11 (SPIFFS, OLED i Supabase bez zmian). Wynik DHT11 zawsze trafia do `dhtTemperatureC`/`dhtHumidityPct`/`dhtValid`, stan BME280 do `bmeValid`.
  - `display_task` dopisuje w logu odczyt DHT11, gdy oba czujniki są aktywne.
- `main/common/`
  - `Types.hpp` — `SensorData` (w tym pola diagnostyczne `bmeValid`, `dhtValid`, `dhtTemperatureC`, `dhtHumidityPct` — tylko RAM/JSON, **nie trafiają do CSV ani Supabase**), `AirQualityLevel`, przelicznik jakości powietrza względem bazy `baselineMv`.
  - `I2cBus.{hpp,cpp}` — sterownik `driver/i2c_master.h` + RAII muteks `I2cBus::Lock`.
  - `HistoryBuffer.hpp` — wątkowo bezpieczny bufor kołowy 60 ostatnich próbek w RAM.
  - `CalibrationStore.{hpp,cpp}` — trwały zapis w NVS (namespace `"weather"`): baza MQ-135 (`mq_base_mv`) i aktywna lokalizacja (`location`).
  - `FlashLogger.{hpp,cpp}` — rejestrator SPIFFS (`/spiffs/logs.csv`, atomowe przejście do `/spiffs/sync.csv` na czas wysyłki, kasowanie dopiero po potwierdzeniu HTTP 2xx).
- `main/sensors/`
  - `IEnvSensor.hpp` — wspólny interfejs czujników środowiskowych (`init`, `read`, `name`).
  - `Bme280Sensor.{hpp,cpp}` — główny czujnik I2C (auto-probe `0x76`/`0x77`, pełna kompensacja Bosch).
  - `Dht11Sensor.{hpp,cpp}` — czujnik porównawczy odczytywany równolegle z BME280 oraz awaryjny fallback T/H, gdy BME280 nie odpowiada.
  - `Mq135Sensor.{hpp,cpp}` — odczyt ADC1 z kalibracją napięcia.
- `main/display/OledDisplay.{hpp,cpp}` — lekki sterownik SSD1306/SH1106 (page addressing, czcionka 5x7).
- `main/web/`
  - `WifiAp.{hpp,cpp}` — domyślnie czysty SoftAP (`Stacja-Pogodowa-ESP32`, `192.168.4.1`), na czas synchronizacji przełączany w `AP+STA` (`connectSta` / `disconnectSta`).
  - `WebServer.{hpp,cpp}` — `esp_http_server`: `GET /`, `GET /api/data`, `GET /api/logs.csv`, `POST /api/calibrate` (wymaga body `"zapisz"`), `POST /api/time` (`settimeofday`), `POST /api/location`, `POST /api/log-now`, `POST /api/sync`.
    - `GET /api/data`: `latest` zawiera dodatkowo `bmeValid`, `dhtValid`, `dhtT`, `dhtH`; każdy punkt `history` — `dhtValid`, `dhtT`, `dhtH`.
  - `SupabaseSync.{hpp,cpp}` — asynchroniczny task HTTPS (stos 10240 B, `esp_crt_bundle_attach`), wysyłka paczek po 25 rekordów do `/rest/v1/measurements` z nagłówkiem `x-device-key`.
  - `Secrets.hpp` — **GITIGNORED** (dane Wi-Fi STA oraz klucze Supabase).
  - `index.html` — lokalny panel WWW offline (HTML5 Canvas, brak zewnętrznych CDN):
    - wykres z prawą, fioletową (`#c084fc`) osią ciśnienia w hPa (max/środek/min) obok osi `0–100%`; prawy margines `padR` liczony dynamicznie (`measureText`), aby etykiety `%` i `hPa` nie nachodziły na siebie,
    - opcjonalna seria „Temp DHT11” (przerywana, `#f472b6`) w tej samej skali co temperatura BME280; autoskalowanie `tMin`/`tMax` obejmuje obie serie,
    - karta „Porównanie czujników: BME280 vs DHT11” (T/H obu czujników, `ΔT`/`ΔH` = BME280 − DHT11 z kolorowaniem rozjazdu).
- `docs/index.html` — publiczny dashboard hostowany na GitHub Pages (`https://fujiwara18.github.io/weather-station-idf/`), korzysta z Chart.js i publicznego klucza Supabase (tylko `SELECT`, stronicowanie po 1000 rekordów, filtry okresów).

## 4. Baza danych (Supabase PostgreSQL)
- Tabela: `public.measurements` (`id`, `recorded_at`, `uploaded_at`, `location`, `temp_c`, `humidity_pct`, `pressure_hpa`, `has_pressure`, `air_quality_pct`, `mq135_mv`, `env_valid`).
- RLS włączony: rola `anon` ma `GRANT SELECT, INSERT`, ale polityka `INSERT` wymaga nagłówka `x-device-key`.

## 5. Zasady dla agenta (ważne!)
1. **Bezpieczeństwo sekretów:** Nigdy nie usuwaj `main/web/Secrets.hpp` z `.gitignore`, nie commituj go i nie umieszczaj `SUPABASE_DEVICE_KEY` ani haseł Wi-Fi w `docs/index.html` ani w logach.
2. **Współbieżność I2C:** Każda operacja na magistrali I2C musi odbywać się pod blokadą `I2cBus::Lock`. Nie trzymaj blokady podczas `vTaskDelay`.
3. **Offline-first:** Lokalny panel `main/web/index.html` musi działać w 100% bez internetu (zero zewnętrznych skryptów/fontów). Nie kasuj lokalnych logów z SPIFFS przed potwierdzeniem HTTP 2xx z Supabase.
4. **Spójność C++ / ESP-IDF v5:** Używaj nowoczesnego API ESP-IDF v5 (`driver/i2c_master.h`, `esp_adc/adc_oneshot.h`), unikaj niepotrzebnych alokacji w pętlach tasków.
5. **Weryfikacja:** Po zmianach w kodzie firmware weryfikuj kompilację (`idf.py build`) i pamiętaj o aktualizacji tego pliku `GEMINI.md`, jeśli dojdzie nowy moduł, pin lub tabela w bazie.