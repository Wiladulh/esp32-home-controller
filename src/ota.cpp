#include "ota.h"
#include <Update.h>
#include <atomic>
#include <cstring>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <new>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
constexpr size_t FLASH_IMAGE_SIZE = 0x400000;
constexpr size_t APP_IMAGE_OFFSET = 0x40000;
constexpr size_t APP_SLOT_SIZE = 0x180000;
constexpr size_t FS_IMAGE_OFFSET = 0x340000;
constexpr size_t FS_IMAGE_SIZE = 0x60000;
constexpr size_t PARTITION_TABLE_OFFSET = 0x8000;
constexpr size_t PARTITION_TABLE_SIZE = 0x1000;
constexpr size_t FS_WRITE_BUFFER_SIZE = 4096;
std::atomic<bool> uploadActive{false};
// Serialises upload state between the web task (chunks, abort) and the loop task (idle expiry).
SemaphoreHandle_t uploadMutex = nullptr;
uint32_t lastChunkMs = 0;
constexpr uint32_t UPLOAD_IDLE_TIMEOUT_MS = 30000;

struct UploadLock {
  UploadLock() { xSemaphoreTake(uploadMutex, portMAX_DELAY); }
  ~UploadLock() { xSemaphoreGive(uploadMutex); }
  UploadLock(const UploadLock&) = delete;
  UploadLock& operator=(const UploadLock&) = delete;
};
const esp_partition_t* targetApp = nullptr;
const esp_partition_t* targetFs = nullptr;
size_t receivedBytes = 0, appBytes = 0, fsBytes = 0, fsWriteOffset = 0, fsBufferUsed = 0;
// Upload buffers come from the heap only while an upload runs. As static arrays they took 8 KB
// of RAM permanently, which the ESP8266-sized budget and the WebUI heap checks both care about.
uint8_t* fsBuffer = nullptr;
uint8_t* partitionTable = nullptr;
bool bootloaderMagicValid = false, appMagicValid = false, fsHasData = false;
const char* uploadError = nullptr;

bool overlaps(size_t a, size_t b, size_t c, size_t d) { return a < d && b > c; }

void resetUploadState() {
  targetApp = nullptr; targetFs = nullptr;
  receivedBytes = appBytes = fsBytes = fsWriteOffset = fsBufferUsed = 0;
  bootloaderMagicValid = appMagicValid = fsHasData = false;
  if (partitionTable) memset(partitionTable, 0xFF, PARTITION_TABLE_SIZE);
}

bool allocateUploadBuffers() {
  if (!fsBuffer) fsBuffer = new (std::nothrow) uint8_t[FS_WRITE_BUFFER_SIZE];
  if (!partitionTable) partitionTable = new (std::nothrow) uint8_t[PARTITION_TABLE_SIZE];
  return fsBuffer && partitionTable;
}

void freeUploadBuffers() {
  delete[] fsBuffer;
  delete[] partitionTable;
  fsBuffer = nullptr;
  partitionTable = nullptr;
}

void capturePartitionTable(size_t index, const uint8_t* data, size_t length) {
  if (!partitionTable) return;
  const size_t end = index + length;
  if (!overlaps(index, end, PARTITION_TABLE_OFFSET, PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE)) return;
  const size_t from = index > PARTITION_TABLE_OFFSET ? index : PARTITION_TABLE_OFFSET;
  const size_t to = end < PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE ? end : PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE;
  memcpy(partitionTable + from - PARTITION_TABLE_OFFSET, data + from - index, to - from);
}

bool hasPartition(const char* name, uint8_t type, uint8_t subtype, uint32_t offset, uint32_t size) {
  if (!partitionTable) return false;
  for (size_t pos = 0; pos + 32 <= PARTITION_TABLE_SIZE; pos += 32) {
    const uint16_t magic = static_cast<uint16_t>(partitionTable[pos]) |
                           (static_cast<uint16_t>(partitionTable[pos + 1]) << 8);
    if (magic == 0xFFFF || magic == 0xEBEB) break;
    if (magic != 0x50AA) return false;
    const uint8_t entryType = partitionTable[pos + 2], entrySubtype = partitionTable[pos + 3];
    const uint32_t entryOffset = static_cast<uint32_t>(partitionTable[pos + 4]) |
        (static_cast<uint32_t>(partitionTable[pos + 5]) << 8) |
        (static_cast<uint32_t>(partitionTable[pos + 6]) << 16) |
        (static_cast<uint32_t>(partitionTable[pos + 7]) << 24);
    const uint32_t entrySize = static_cast<uint32_t>(partitionTable[pos + 8]) |
        (static_cast<uint32_t>(partitionTable[pos + 9]) << 8) |
        (static_cast<uint32_t>(partitionTable[pos + 10]) << 16) |
        (static_cast<uint32_t>(partitionTable[pos + 11]) << 24);
    char label[17]{}; memcpy(label, partitionTable + pos + 12, 16);
    if (strcmp(label, name) == 0)
      return entryType == type && entrySubtype == subtype && entryOffset == offset && entrySize == size;
  }
  return false;
}

bool validPartitionTable() {
  return partitionTable && hasPartition("nvs", 1, 2, 0x9000, 0x7000) &&
         hasPartition("otadata", 1, 0, 0x31000, 0x2000) &&
         hasPartition("ota_0", 0, 0x10, 0x40000, APP_SLOT_SIZE) &&
         hasPartition("ota_1", 0, 0x11, 0x1C0000, APP_SLOT_SIZE) &&
         hasPartition("littlefs0", 1, 0x82, 0x340000, FS_IMAGE_SIZE) &&
         hasPartition("littlefs1", 1, 0x82, 0x3A0000, FS_IMAGE_SIZE);
}

bool flushFsBuffer() {
  if (!fsBufferUsed) return true;
  const size_t padded = (fsBufferUsed + 3U) & ~static_cast<size_t>(3U);
  if (padded > fsBufferUsed) memset(fsBuffer + fsBufferUsed, 0xFF, padded - fsBufferUsed);
  if (esp_partition_write(targetFs, fsWriteOffset, fsBuffer, padded) != ESP_OK) return false;
  fsWriteOffset += padded; fsBufferUsed = 0;
  return true;
}

bool writeFsBytes(const uint8_t* data, size_t length) {
  if (!fsBuffer) return false;
  while (length) {
    const size_t take = length < FS_WRITE_BUFFER_SIZE - fsBufferUsed ? length : FS_WRITE_BUFFER_SIZE - fsBufferUsed;
    memcpy(fsBuffer + fsBufferUsed, data, take);
    fsBufferUsed += take; fsBytes += take; data += take; length -= take;
    if (fsBufferUsed == FS_WRITE_BUFFER_SIZE && !flushFsBuffer()) return false;
  }
  return true;
}
}

namespace Ota {
void init() {
  if (!uploadMutex) uploadMutex = xSemaphoreCreateMutex();
}

const char* lastError() { return uploadError; }

bool beginUpload() {
  UploadLock lock;
  uploadError = nullptr;
  bool expected = false;
  if (!uploadActive.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
    uploadError = "Another firmware upload is already active.";
    return false;
  }
  lastChunkMs = millis();
  if (!allocateUploadBuffers()) {
    freeUploadBuffers(); uploadActive.store(false, std::memory_order_release);
    uploadError = "Not enough free memory to allocate OTA buffers.";
    return false;
  }
  resetUploadState();
  targetApp = esp_ota_get_next_update_partition(nullptr);
  if (!targetApp || targetApp->size != APP_SLOT_SIZE) {
    resetUploadState(); freeUploadBuffers(); uploadActive.store(false, std::memory_order_release);
    uploadError = "Inactive application partition is unavailable or has an unexpected size.";
    return false;
  }
  const char* label = targetApp->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 ? "littlefs0" : "littlefs1";
  targetFs = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, label);
  if (!targetFs || targetFs->size != FS_IMAGE_SIZE) {
    uploadError = "Matching inactive LittleFS partition is unavailable or has an unexpected size.";
  } else if (esp_partition_erase_range(targetFs, 0, targetFs->size) != ESP_OK) {
    uploadError = "Could not erase the inactive LittleFS partition.";
  } else if (!Update.begin(targetApp->size, U_FLASH)) {
    uploadError = "Could not start writing the inactive application partition.";
  }
  if (uploadError) {
    Update.abort(); resetUploadState(); freeUploadBuffers(); uploadActive.store(false, std::memory_order_release);
    return false;
  }
  return true;
}

bool writeChunk(size_t index, const uint8_t* data, size_t length) {
  UploadLock lock;
  if (!uploadActive.load(std::memory_order_acquire) || !targetApp || !targetFs || !data ||
      !length || index != receivedBytes || receivedBytes > FLASH_IMAGE_SIZE ||
      length > FLASH_IMAGE_SIZE - receivedBytes) {
    uploadError = "Upload chunks arrived out of order or exceeded the 4 MiB image size.";
    return false;
  }
  const size_t end = index + length;
  if (overlaps(index, end, 0x1000, 0x1001)) bootloaderMagicValid = data[0x1000 - index] == 0xE9;
  capturePartitionTable(index, data, length);
  if (overlaps(index, end, APP_IMAGE_OFFSET, APP_IMAGE_OFFSET + APP_SLOT_SIZE)) {
    const size_t from = index > APP_IMAGE_OFFSET ? index : APP_IMAGE_OFFSET;
    const size_t to = end < APP_IMAGE_OFFSET + APP_SLOT_SIZE ? end : APP_IMAGE_OFFSET + APP_SLOT_SIZE;
    const uint8_t* p = data + from - index; const size_t n = to - from;
    if (!appBytes) appMagicValid = p[0] == 0xE9;
    if (!appMagicValid) {
      uploadError = "Invalid ESP32 application image signature.";
      return false;
    }
    if (Update.write(const_cast<uint8_t*>(p), n) != n) {
      uploadError = "Flash write failed while writing the application partition.";
      return false;
    }
    appBytes += n;
  }
  if (overlaps(index, end, FS_IMAGE_OFFSET, FS_IMAGE_OFFSET + FS_IMAGE_SIZE)) {
    const size_t from = index > FS_IMAGE_OFFSET ? index : FS_IMAGE_OFFSET;
    const size_t to = end < FS_IMAGE_OFFSET + FS_IMAGE_SIZE ? end : FS_IMAGE_OFFSET + FS_IMAGE_SIZE;
    const uint8_t* p = data + from - index; const size_t n = to - from;
    for (size_t i = 0; i < n; ++i) if (p[i] != 0xFF) { fsHasData = true; break; }
    if (!writeFsBytes(p, n)) {
      uploadError = "Flash write failed while writing the LittleFS partition.";
      return false;
    }
  }
  receivedBytes += length;
  lastChunkMs = millis();
  return true;
}

bool finishUpload() {
  UploadLock lock;
  if (!uploadActive.load(std::memory_order_acquire)) return false;
  if (receivedBytes != FLASH_IMAGE_SIZE) uploadError = "Image size mismatch: expected exactly 4 MiB.";
  else if (appBytes != APP_SLOT_SIZE) uploadError = "Application partition data is incomplete.";
  else if (fsBytes != FS_IMAGE_SIZE || fsWriteOffset != FS_IMAGE_SIZE || fsBufferUsed)
    uploadError = "LittleFS partition data is incomplete.";
  else if (!bootloaderMagicValid) uploadError = "Invalid bootloader image signature.";
  else if (!appMagicValid) uploadError = "Invalid ESP32 application image signature.";
  else if (!fsHasData) uploadError = "LittleFS image is empty.";
  else if (!validPartitionTable()) uploadError = "Partition table does not match the expected OTA layout.";

  bool ok = false;
  if (!uploadError) {
    if (!Update.end(true)) uploadError = "ESP32 rejected the application image while finalizing OTA.";
    else if (!Update.isFinished()) uploadError = "ESP32 did not finish writing the application image.";
    else ok = true;
  }
  if (!ok) Update.abort();
  resetUploadState(); freeUploadBuffers(); uploadActive.store(false, std::memory_order_release);
  if (ok) uploadError = nullptr;
  return ok;
}

void abortLocked() {
  if (uploadActive.exchange(false, std::memory_order_acq_rel)) Update.abort();
  resetUploadState();
  freeUploadBuffers();
}

void abortUpload() {
  UploadLock lock;
  abortLocked();
}

// Called from the loop task. Never waits: if a chunk is being written, the check is skipped
// and runs again on the next tick. An upload that sends nothing for UPLOAD_IDLE_TIMEOUT_MS is
// aborted, which frees its buffers and the single upload slot.
void expireStalledUpload(uint32_t nowMs) {
  if (!uploadMutex || xSemaphoreTake(uploadMutex, 0) != pdTRUE) return;
  if (uploadActive.load(std::memory_order_acquire) &&
      static_cast<int32_t>(nowMs - lastChunkMs) >= static_cast<int32_t>(UPLOAD_IDLE_TIMEOUT_MS)) {
    Serial.println("[ota] upload stalled; aborted and buffers released");
    abortLocked();
  }
  xSemaphoreGive(uploadMutex);
}

bool isPendingVerification() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (!running) return false;
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  return esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}
bool confirmRunningImage() {
  if (!isPendingVerification()) return true;
  return esp_ota_mark_app_valid_cancel_rollback() == ESP_OK;
}
// Returns only when the rollback could not be started (no previous image to return to, or the
// running image is not pending verification). On success the call reboots and never returns.
bool rollbackRunningImage() {
  if (!isPendingVerification()) return false;
  return esp_ota_mark_app_invalid_rollback_and_reboot() == ESP_OK;
}
}
