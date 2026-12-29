# ESP32 Home Controller

Firmware untuk **Wemos D1 mini ESP32** (ESP-WROOM-32, USB micro, flash 4 MB, tanpa PSRAM).
Mengendalikan hingga 8 relay dan 1 fan (iTag single-button BLE), mendukung sensor ruangan dan sensor LED independen (DHT11, DHT22, atau NTC untuk cutoff termal LED),
serta OLED dan matriks WS2812B opsional, selain MQTT lewat WSS.

Firmware ini dibuat khusus untuk board tersebut. Jika board diganti, daftar pin di `src/gpio_map.cpp` harus diubah lalu dibuild ulang.

## Build (GitHub Actions)

Build dijalankan di GitHub Actions (`.github/workflows/build.yml`). Hasilnya artifact `esp32-home-controller`:

- `full-flash-4MB.bin`: image lengkap 4 MB berisi bootloader, partisi OTA, firmware dan LittleFS. Gunakan untuk instalasi bersih atau jika NVS lama boleh dihapus.
- `ota-migration-4MB`: migrasi satu kali dari firmware/partisi lama ke dua slot OTA; mempertahankan NVS dan konfigurasi yang tersimpan.
- `firmware-app-only.bin`: belum dibuat oleh workflow saat ini. Update OTA dari WebUI memakai `full-flash-4MB.bin` (4 MB), karena parser OTA mengambil aplikasi dan LittleFS dari image tersebut.

Build lokal (opsional):

```
pio run                 # firmware
pio run -t buildfs      # LittleFS berisi data/
```

Framework: Arduino-ESP32 3.3.x lewat pioarduino (platformio.ini dipin ke rilis 55.03.312).
Partisi 4 MB menyediakan dua slot aplikasi OTA masing-masing 1.5 MiB, OTA metadata 8 KiB, LittleFS 768 KiB, NVS, PHY init, dan core dump 128 KiB. Pengaturan rollback OTA, core dump, full default root CA bundle, serta MQTT WebSocket/WSS diterapkan melalui `sdkconfig.custom` dan diverifikasi oleh CI.

## OTA firmware update

Setelah migrasi partisi satu kali, firmware aplikasi dapat diperbarui lewat WebUI tanpa USB:

1. Buka Config dan login memakai PIN perangkat.
2. Masuk ke System → Firmware update.
3. Pilih artifact `full-flash-4MB` dari GitHub Actions dan gunakan file `full-flash-4MB.bin`.
4. Tekan Upload firmware. Jangan memutus daya atau WiFi selama proses.
5. Perangkat memverifikasi image, restart, lalu mengonfirmasi startup. Jika startup baru gagal sebelum konfirmasi, bootloader mengembalikan firmware sebelumnya.

OTA hanya mengganti aplikasi firmware. File WebUI di LittleFS tidak ikut berubah pada upload aplikasi-only.

### Migrasi OTA satu kali

Firmware yang sudah terpasang sebelumnya memakai satu slot aplikasi dan belum dapat menerima OTA. Untuk mengaktifkan OTA, lakukan satu kali migrasi melalui USB memakai artifact `ota-migration-4MB` dari GitHub Actions. **Catatan: workflow saat ini tidak lagi membuat artifact `ota-migration-4MB`. Perangkat dengan layout lama belum bisa di-migrasi dengan prosedur ini sampai paket migrasi dipulihkan.** Ekstrak artifact tersebut, masuk ke mode download, lalu jalankan:

```bash
python -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 write-flash -z 0x1000 ota-bootloader.bin 0x8000 ota-partitions.bin 0x40000 ota-firmware.bin 0x340000 ota-littlefs.bin
```

Sesuaikan port jika berbeda. **Jangan menjalankan `erase-flash` untuk migrasi ini.** Perintah sengaja tidak menulis area NVS di alamat `0x9000`, sehingga konfigurasi WiFi, MQTT, dan perangkat tetap tersimpan. Setelah migrasi berhasil, pembaruan aplikasi berikutnya dapat dilakukan melalui WebUI.


## Flash dari PC

Pilih prosedur berdasarkan apakah konfigurasi lama perlu dipertahankan.

### A. ESP32 sudah terpasang firmware lama dan konfigurasi harus dipertahankan

1. Unduh dan ekstrak artifact `ota-migration-4MB`.
2. Hubungkan ESP32 melalui USB dan masuk ke mode download.
3. Jalankan perintah berikut dari folder hasil ekstrak:

```bash
python -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 write-flash -z 0x1000 ota-bootloader.bin 0x8000 ota-partitions.bin 0x40000 ota-firmware.bin 0x340000 ota-littlefs.bin
```

Ganti port jika berbeda. **Jangan jalankan `erase-flash` dan jangan flash `full-flash-4MB.bin` untuk prosedur ini.** Paket migrasi sengaja melewati NVS pada `0x9000`, sehingga konfigurasi WiFi, MQTT, relay, dan pengaturan lain tetap ada.

### B. Instalasi bersih atau konfigurasi lama boleh dihapus

1. Unduh artifact `full-flash-4MB`.
2. Masuk ke mode download melalui USB.
3. Jika memang ingin menghapus semua konfigurasi lama, jalankan `python -m esptool --port /dev/ttyUSB0 erase-flash`.
4. Flash image lengkap:

```bash
python -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 write-flash -z 0x0 full-flash-4MB.bin
```

Image ini sudah berisi firmware dengan dukungan OTA. Setelah perangkat boot dan konfigurasi siap, update aplikasi selanjutnya dapat dilakukan melalui Config → System → Firmware update menggunakan `full-flash-4MB.bin`.

Belum ada validasi fisik untuk migrasi partisi, upload OTA, rollback, atau alarm buzzer pada perangkat Anda. CI hanya memvalidasi build dan pengujian host.

## Pertama kali

1. Tanpa WiFi tersimpan, perangkat membuka AP `ESP32-Setup-XXXX`. Password AP default **`11111111`**.
2. Sambungkan ke AP, buka `http://192.168.4.1`.
3. Tab **Config**, masukkan PIN default **`123456`**.
4. Isi WiFi, MQTT, relay, fan, sensor, iTag. Ganti PIN di bagian **Security**. Password AP bisa diganti di bagian WiFi.
5. Simpan. Perangkat restart dan masuk ke WiFi rumah.

## Pin board (Wemos D1 mini ESP32)

Dropdown GPIO di WebUI hanya berisi pin berikut:

**4, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33** (13 pin)

GPIO16/17 otomatis disembunyikan dan ditolak bila PSRAM terdeteksi karena dapat
dipakai oleh memori PSRAM pada varian ESP32 tertentu.

Pin yang tidak tersedia dan tidak muncul di dropdown:

| Pin | Alasan |
|---|---|
| 0 | Factory reset (tahan ke GND) |
| 1, 3 | TX/RX serial |
| 2, 5, 12, 13, 14, 15 | Strapping / JTAG, bisa mengganggu boot |
| 6–11 | Flash internal |
| 34–39 | Input-only, tanpa pull-up internal (tidak bisa jadi tombol) |

Kapasitas GPIO dihitung dari fungsi yang benar-benar diaktifkan. Tombol fisik relay bersifat opsional, sehingga relay dapat berjalan tanpa tombol jika pin dibutuhkan untuk fungsi lain. Satu input PIR dapat dibagikan ke beberapa relay.

Aturan validasi (dicek di firmware saat simpan dan saat boot):

- GPIO tidak dikunci permanen ke satu fungsi; pemetaan ditentukan konfigurasi aktif.
- Satu GPIO tidak boleh dipakai oleh fungsi yang saling bertentangan (misalnya output relay sekaligus input PIR).
- Satu GPIO PIR boleh dipakai bersama oleh beberapa relay; hold time tetap dapat berbeda per relay.
- Tombol fisik relay opsional. Jika dipasang, tombol menggunakan INPUT_PULLUP dan momentary ke GND.
- Jadwal harian per relay memiliki satu waktu ON dan OFF; rentang lintas tengah malam didukung (misalnya 18:00–06:00).
- PIR aktif-HIGH; deteksi dipertahankan selama hold time setelah gerakan terakhir.
- Dalam mode otomatis, relay ON jika jadwal berada dalam rentang ON atau PIR masih mendeteksi gerakan.
- Perintah manual dari WebUI, MQTT, atau tombol fisik mengalahkan jadwal dan PIR. Status manual dipertahankan sampai jadwal benar-benar berganti ON ke OFF atau OFF ke ON berikutnya; evaluasi loop/menit biasa tidak membatalkannya.
- Saat batas jadwal berikutnya tercapai, override manual dihapus dan kendali otomatis mengambil alih.
- Jika jadwal tidak diaktifkan untuk relay, tidak ada batas jadwal untuk menghapus override. Perintah manual akan tetap mengunci PIR sampai perangkat restart atau jadwal diaktifkan dan mencapai batas berikutnya.
- Jadwal hanya dijalankan setelah waktu NTP valid, memakai zona WIB yang sudah dikonfigurasi firmware.
- Jika NTP belum valid setelah boot, output otomatis tetap OFF sampai waktu valid; firmware tidak menebak jam atau memulihkan override tanpa timestamp yang sah. Perintah manual saat NTP belum valid berlaku selama perangkat tetap hidup, tetapi tidak dapat dipulihkan setelah kehilangan daya sebelum sinkronisasi waktu. Alarm lokal juga dilewati pada hari tersebut bila menit jadwal terlewat saat NTP belum valid.
- Jika konfigurasi tidak valid, firmware masuk safe mode: relay tidak diaktifkan dan pesan error tampil di serial.

## Wiring

- Relay: output GPIO ke input relay. Default active-high (ON = pin HIGH). Bisa diubah per relay.
- Tombol relay: opsional, momentary ke GND. Firmware memakai INPUT_PULLUP, jadi tekan = LOW.
- PIR: output digital sensor ke GPIO input yang dipilih. Output PIR harus kompatibel dengan level logika 3.3 V ESP32; jangan masukkan 5 V ke GPIO. Jika memakai GPIO tanpa pull-up internal, sediakan bias eksternal yang sesuai.

## Factory reset

Di board ini tidak ada tombol reset khusus. Caranya:

1. Tunggu sampai board selesai boot (serial: `WebUI ready.`).
2. Hubungkan **GPIO0 ke GND** dan tahan **5 detik**.
3. Config dihapus, PIN kembali ke 123456, AP password kembali ke 11111111, perangkat restart.

Catatan: jika GPIO0 ke GND saat board dinyalakan atau di-reset, ESP32 masuk mode flash (download) dan firmware tidak berjalan. Hubungkan setelah boot.

Alternatif: tombol **Factory reset** di tab Config (perlu PIN).

## Dashboard dan Config

- **Dashboard** (tanpa PIN): status MQTT, iTag, suhu dan kelembapan, tombol relay besar, tombol kecepatan fan, kontrol LED Clock, kontrol Stop untuk alarm lokal, dan metrik round-trip WebUI/status API.
- **LED Clock** (opsional, default OFF): matriks WS2812B dengan tampilan HH:MM saja, titik dua merah berkedip, brightness minimum 5%, thermal cutoff 75°C, mode Manual/Automatic/Smooth Gradient, dan kecepatan gradasi 1–10. Smooth Gradient bergerak kontinu; mode Automatic lama tetap berupa pergantian warna diskret. Pengaturan dashboard tersimpan otomatis setelah 5 detik tanpa perubahan. Batas 256 LED; gunakan catu daya 5 V eksternal yang sesuai dan ground bersama ESP32.
- **Config** (PIN 6 digit): semua pengaturan, termasuk mapping GPIO, WiFi, password AP, MQTT, iTag, sensor, PIN, dan factory reset.

## Runtime task and GPIO ownership

Sensor acquisition runs on a low-priority Core 0 task and transfers the latest reading through a one-entry overwrite queue. MQTT sensor publication stays in the loop. WebUI/MQTT relay commands enter a bounded 16-entry queue (up to 8 applied per loop iteration); fan commands enter an 8-entry queue (up to 4 applied per iteration). Async callbacks use zero-wait enqueue operations and never write relay/fan GPIO directly. Queue-full requests are rejected. Relay/fan direct setters, scheduler/PIR actions, iTag click handling, alarm output, displays, and NVS writes remain loop-owned.

## WebUI performance

WebUI tidak lagi bergantung pada Google Fonts/CDN. `index.html` dikirim dengan gzip bila browser mendukungnya, memakai header `Vary: Accept-Encoding` dan `Cache-Control: public, max-age=60` untuk warm-load singkat. Dashboard menampilkan round-trip status/config API; payload status juga menyertakan waktu build JSON server-side. Angka aktual bergantung pada WiFi, browser, TLS/MQTT load, dan kondisi heap perangkat.

## MQTT

Host broker MQTT kosong secara default. Isi host, scheme, port, dan path milik Anda sendiri di Config sebelum MQTT digunakan. Firmware tidak mencoba menghubungkan MQTT jika host kosong. Prefix topik diatur di Config. Isi `set/set` akan menghasilkan topik `set/set/relay1` dan `set/set/fan1`; slash pemisah ditambahkan otomatis sehingga prefix tidak perlu diakhiri slash. Perubahan default ini tidak menghapus konfigurasi broker yang sudah tersimpan di NVS pada perangkat yang pernah dikonfigurasi.

| Topik | Arah | Payload |
|---|---|---|
| `{prefix}/r1/set` … `{prefix}/r8/set` | status relay (retained, dipublish firmware) dan perintah relay | status: `on` / `off`; perintah: `on` / `off` (juga `1` / `0`) |
| `{prefix}/relay1` … `{prefix}/relay8` | perintah relay (kompatibilitas lama) | sama dengan `/set` |
| `{prefix}/f1/set` … `{prefix}/f3/set` | status fan (retained, dipublish firmware) dan perintah fan | status: `on` untuk speed yang aktif, `off` untuk yang lain; perintah: `on` memilih speed tersebut, `off` menghentikan fan hanya jika speed itu sedang aktif |
| `{prefix}/fan1` … `{prefix}/fan3` | perintah fan (kompatibilitas lama) | sama dengan `/set` |

Client MQTT yang hanya punya satu kolom topic bisa memakai `{prefix}/r1/set` untuk membaca status dan mengirim perintah. Kirim perintah tanpa retain. Pesan retained diabaikan. Echo status yang baru saja dipublish firmware disaring selama 500 ms; perintah manual same-state di luar jendela echo tetap dicatat sebagai manual override dan dipersistenkan. Perintah untuk output yang sama yang datang kurang dari 500 ms setelah perintah sebelumnya tetap dibatasi.
| `{prefix}/sensor/temp` | sensor (retained) | angka desimal, °C |
| `{prefix}/sensor/humidity` | sensor (retained) | angka desimal, % (DHT22 saja) |
| `{prefix}/status` | LWT (retained) | `online` / `offline` |

Status relay/fan dipublish sebagai retained, sehingga pembaca yang baru tersambung langsung melihat keadaan terakhir. Pesan perintah retained dari broker diabaikan firmware agar perintah lama tidak dijalankan ulang saat reconnect. Status yang baru dipublish disaring sebagai self-echo selama 500 ms; perintah same-state setelah jendela tersebut tetap dicatat sebagai manual override.

Di aplikasi Android (mqtt), aktifkan TLS/SSL dan WebSocket.

## Alarm buzzer lokal

Alarm dijalankan sepenuhnya oleh ESP32 dan dikonfigurasi pada Config → System. Atur GPIO buzzer, jenis active/passive, polaritas active buzzer, pola normal/rapid/long/retro 8-bit, waktu WIB, hari, durasi, dan frekuensi untuk buzzer passive. GPIO buzzer memakai daftar pin yang sama dengan relay, sensor, OLED, dan WS2812B; pin yang sudah dipakai fungsi aktif dinonaktifkan di dropdown dan konflik tetap ditolak firmware saat menyimpan. Alarm default nonaktif dan tidak mengklaim GPIO apa pun sampai Anda mengaktifkannya dan memilih pin.

Alarm hanya berjalan setelah waktu sistem valid dari NTP. Jika NTP belum valid pada menit alarm, alarm hari itu dilewati; firmware tidak menebak waktu atau menjalankan alarm susulan. Pola normal/rapid/long memakai pulsa digital/PWM; pola retro 8-bit adalah melodi game-style orisinal (bukan transkripsi soundtrack) yang memerlukan buzzer passive. Melodi berulang sampai durasi alarm habis. Alarm dapat dihentikan dari Dashboard. Hari pemicu disimpan di NVS agar restart tidak memicu alarm yang sama dua kali pada hari yang sama. Gunakan transistor/driver eksternal bila arus buzzer melebihi kemampuan GPIO 3,3 V.

## iTag (fan)

- 1 klik: fan ON/OFF.
- 2 klik saat ON: naik kecepatan, kembali ke 1 setelah maksimum.
- 3 klik atau lebih: diabaikan.
- Scan di tab Config, pilih iTag, simpan.
- Jika perilaku klik tidak sesuai, buka "Learn mode: show raw bytes" untuk melihat byte notifikasi mentah.

## Keamanan

- Endpoint dashboard (`/api/status`, `/api/relay`, `/api/fan`) tanpa PIN, sesuai kebutuhan rumah.
- Endpoint config (`/api/config`, `/api/factory-reset`, `/api/ble/*`) memakai PIN dan session token.
- PIN 6 digit. Session token berakhir setelah 5 menit tidak aktif. Token server disimpan di RAM ESP32; salinannya hanya berada di variabel JavaScript selama halaman terbuka, tidak disimpan ke `localStorage` atau `sessionStorage`.
- 5 PIN salah berturut-turut = lockout 5 menit (di RAM, reset saat reboot; reboot dapat menghapus lockout).
- Semua POST berbody JSON wajib `Content-Type: application/json`. Browser lintas situs dibatasi oleh preflight CORS yang tidak diizinkan; ini bukan autentikasi dan tidak melindungi perangkat dari klien lain pada jaringan lokal.
- Password AP default 11111111. Ganti jika perangkat dipasang di rumah yang ramai.
- Setiap perangkat sebaiknya memakai PIN unik saat dipasang di rumah lain.

## Struktur

```
src/config.*      config struct, NVS (read back after save), JSON
src/gpio_map.*    profil board (13 pin), validasi pin
src/relay.*       relay + debounce tombol + manual override
src/fan.*         fan interlock 500 ms, cycle speed, klik iTag
src/itag.*        NimBLE: scan, connect, notify, grouping klik
src/sensor.*      DHT11 / DHT22 / NTC
src/presence.*    shared PIR input and per-relay hold state
src/schedule.*    daily schedule engine (WIB) and override arbitration
src/mqtt.*        esp_mqtt (WSS/WS/TCP)
src/web.*         AsyncWebServer + JSON API + auth PIN
src/led_clock.*   WS2812B clock, date, color and schedule
src/led_clock_logic.h pure matrix mapping and schedule helpers
src/main.cpp      boot, WiFi STA/AP, NTP, factory reset, loop
data/index.html   WebUI (Inggris): Dashboard + Config
```
