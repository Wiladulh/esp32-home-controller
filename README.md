# ESP32 Home Controller

Firmware untuk **Wemos D1 mini ESP32** (ESP-WROOM-32, USB micro, flash 4 MB, tanpa PSRAM).
Mengendalikan hingga 8 relay dan 1 fan (iTag single-button BLE), mendukung sensor ruangan dan sensor LED independen (DHT11, DHT22, atau DS18B20),
serta OLED dan matriks WS2812B opsional, selain MQTT lewat WSS.

Firmware ini dibuat khusus untuk board tersebut. Jika board diganti, daftar pin di `src/gpio_map.cpp` harus diubah lalu dibuild ulang.

## Build (GitHub Actions)

Build dijalankan di GitHub Actions (`.github/workflows/build.yml`). Hasilnya artifact `esp32-home-controller`:

- `full-flash-4MB.bin`: firmware + bootloader + partisi + LittleFS (WebUI). Flash file ini ke alamat `0x0`.
- `firmware-app-only.bin`: hanya aplikasi, untuk referensi.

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
3. Pilih artifact `firmware-app-only.bin` dari GitHub Actions.
4. Tekan Upload firmware. Jangan memutus daya atau WiFi selama proses.
5. Perangkat memverifikasi image, restart, lalu mengonfirmasi startup. Jika startup baru gagal sebelum konfirmasi, bootloader mengembalikan firmware sebelumnya.

OTA hanya mengganti aplikasi firmware. File WebUI di LittleFS tidak ikut berubah pada upload aplikasi-only.

### Migrasi OTA satu kali

Firmware yang sudah terpasang sebelumnya memakai satu slot aplikasi dan belum dapat menerima OTA. Untuk mengaktifkan OTA, lakukan satu kali migrasi melalui USB memakai artifact `ota-migration-4MB` dari GitHub Actions. Ekstrak artifact tersebut, masuk ke mode download, lalu jalankan:

```bash
python -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 write-flash -z 0x1000 ota-bootloader.bin 0x8000 ota-partitions.bin 0x40000 ota-firmware.bin 0x340000 ota-littlefs.bin
```

Sesuaikan port jika berbeda. **Jangan menjalankan `erase-flash` untuk migrasi ini.** Perintah sengaja tidak menulis area NVS di alamat `0x9000`, sehingga konfigurasi WiFi, MQTT, dan perangkat tetap tersimpan. Setelah migrasi berhasil, pembaruan aplikasi berikutnya dapat dilakukan melalui WebUI.


## Flash dari PC

Firmware terakhir `full-flash-4MB.bin` sudah berhasil diuji dengan prosedur berikut pada ESP32 melalui port `/dev/ttyUSB0`.

### 1. Masuk ke mode flashing

1. Hubungkan ESP32 ke komputer melalui USB.
2. Hubungkan sementara pin **IO0 ke GND** menggunakan jumper.
3. Tunggu sekitar **3 detik**, kemudian lepaskan jumper IO0 dari GND.

### 2. Hapus firmware lama (direkomendasikan)

Jalankan perintah berikut:

```bash
python -m esptool --port /dev/ttyUSB0 erase_flash
```

Tunggu sampai proses penghapusan selesai.

### 3. Tulis firmware lengkap

Pastikan file `full-flash-4MB.bin` berada di direktori kerja terminal, lalu jalankan:

```bash
python -m esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 write-flash -z 0x0 full-flash-4MB.bin
```

Tunggu sampai esptool menyatakan proses penulisan berhasil. File ini adalah image lengkap untuk flash 4 MB; tulis mulai alamat `0x0`.

### 4. Periksa log serial

Jalankan serial monitor:

```bash
python -m serial.tools.miniterm /dev/ttyUSB0 115200
```

Periksa pesan startup ESP32. Jika belum ada keluaran, tekan tombol **EN/RESET** pada board.

**Catatan:**
- Pastikan `/dev/ttyUSB0` adalah port ESP32 yang benar. Sesuaikan nama port jika berbeda.
- Penghapusan flash menghapus seluruh isi flash, termasuk konfigurasi dan data NVS yang tersimpan.
- Perintah di atas mengikuti prosedur yang telah berhasil diuji. Pada versi esptool yang lebih baru, `erase_flash` dapat menampilkan peringatan deprecated; peringatan tersebut tidak mengubah prosedur yang telah Anda validasi.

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
- Jika konfigurasi tidak valid, firmware masuk safe mode: relay tidak diaktifkan dan pesan error tampil di serial.

## Wiring

- Relay: output GPIO ke input relay. Default active-high (ON = pin HIGH). Bisa diubah per relay.
- Tombol relay: opsional, momentary ke GND. Firmware memakai INPUT_PULLUP, jadi tekan = LOW.
- PIR: output digital sensor ke GPIO input yang dipilih. Output PIR harus kompatibel dengan level logika 3.3 V ESP32; jangan masukkan 5 V ke GPIO. Jika memakai GPIO tanpa pull-up internal, sediakan bias eksternal yang sesuai.
- DS18B20 membutuhkan pull-up 4.7 kΩ di jalur data.

## Factory reset

Di board ini tidak ada tombol reset khusus. Caranya:

1. Tunggu sampai board selesai boot (serial: `WebUI ready.`).
2. Hubungkan **GPIO0 ke GND** dan tahan **5 detik**.
3. Config dihapus, PIN kembali ke 123456, AP password kembali ke 11111111, perangkat restart.

Catatan: jika GPIO0 ke GND saat board dinyalakan atau di-reset, ESP32 masuk mode flash (download) dan firmware tidak berjalan. Hubungkan setelah boot.

Alternatif: tombol **Factory reset** di tab Config (perlu PIN).

## Dashboard dan Config

- **Dashboard** (tanpa PIN): status MQTT, iTag, suhu dan kelembapan, tombol relay besar, tombol kecepatan fan, serta kontrol warna/kecerahan LED Clock jika modul aktif.
- **LED Clock** (opsional, default OFF): matriks WS2812B dengan ukuran dan GPIO yang dapat diatur, tampilan HH/MM/SS → DD/MM/YY, durasi per halaman, mode warna Manual/Automatic, dan jadwal aktif. Cuaca dan warna berbasis cuaca tidak didukung. Batas awal 256 LED; gunakan catu daya 5 V eksternal yang sesuai dan ground bersama ESP32. Detail: `docs/LED_CLOCK_SPEC.md`.
- **Config** (PIN 6 digit): semua pengaturan, termasuk mapping GPIO, WiFi, password AP, MQTT, iTag, sensor, PIN, dan factory reset.

## MQTT

Host broker MQTT kosong secara default. Isi host, scheme, port, dan path milik Anda sendiri di Config sebelum MQTT digunakan. Firmware tidak mencoba menghubungkan MQTT jika host kosong. Prefix topik diatur di Config. Isi `set/set` akan menghasilkan topik `set/set/relay1` dan `set/set/fan1`; slash pemisah ditambahkan otomatis sehingga prefix tidak perlu diakhiri slash. Perubahan default ini tidak menghapus konfigurasi broker yang sudah tersimpan di NVS pada perangkat yang pernah dikonfigurasi.

| Topik | Arah | Payload |
|---|---|---|
| `{prefix}/r1/set` … `{prefix}/r8/set` | status relay (retained, dipublish firmware) dan perintah relay | status: `on` / `off`; perintah: `on` / `off` (juga `1` / `0`) |
| `{prefix}/relay1` … `{prefix}/relay8` | perintah relay (kompatibilitas lama) | sama dengan `/set` |
| `{prefix}/f1/set` … `{prefix}/f3/set` | status fan (retained, dipublish firmware) dan perintah fan | status: `on` untuk speed yang aktif, `off` untuk yang lain; perintah: `on` memilih speed tersebut, `off` menghentikan fan hanya jika speed itu sedang aktif |
| `{prefix}/fan1` … `{prefix}/fan3` | perintah fan (kompatibilitas lama) | sama dengan `/set` |

Client MQTT yang hanya punya satu kolom topic bisa memakai `{prefix}/r1/set` untuk membaca status dan mengirim perintah. Kirim perintah tanpa retain. Pesan retained di topic perintah diabaikan saat boot, dan status yang sama dengan kondisi output saat ini diabaikan. Perintah untuk output yang sama yang datang kurang dari 500 ms setelah perintah sebelumnya juga diabaikan, dan tercatat di log serial.
| `{prefix}/sensor/temp` | sensor (retained) | angka desimal, °C |
| `{prefix}/sensor/humidity` | sensor (retained) | angka desimal, % (DHT22 saja) |
| `{prefix}/status` | LWT (retained) | `online` / `offline` |

Status relay/fan dipublish sebagai retained, sehingga pembaca yang baru tersambung langsung melihat keadaan terakhir. Pesan perintah retained dari broker diabaikan firmware agar perintah lama tidak dijalankan ulang saat reconnect.

Di aplikasi Android (mqtt), aktifkan TLS/SSL dan WebSocket.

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
src/sensor.*      DHT22 / DS18B20
src/presence.*    shared PIR input and per-relay hold state
src/schedule.*    daily schedule engine (WIB) and override arbitration
src/mqtt.*        esp_mqtt (WSS/WS/TCP)
src/web.*         AsyncWebServer + JSON API + auth PIN
src/led_clock.*   WS2812B clock, date, color and schedule
src/led_clock_logic.h pure matrix mapping and schedule helpers
src/main.cpp      boot, WiFi STA/AP, NTP, factory reset, loop
data/index.html   WebUI (Inggris): Dashboard + Config
```
