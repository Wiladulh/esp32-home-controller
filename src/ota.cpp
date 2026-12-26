#include "ota.h"
#include <Update.h>
#include <atomic>
#include <esp_ota_ops.h>
#include <esp_partition.h>

namespace {
std::atomic<bool> uploadActive{false};
const esp_partition_t* targetPartition = nullptr;
size_t bytesWritten = 0;
}

namespace Ota {

void init() {}

bool beginUpload() {
  bool expected = false;
  if (!uploadActive.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return false;

  targetPartition = esp_ota_get_next_update_partition(nullptr);
  bytesWritten = 0;
  if (!targetPartition || !Update.begin(targetPartition->size, U_FLASH)) {
    Update.abort();
    targetPartition = nullptr;
    uploadActive.store(false, std::memory_order_release);
    return false;
  }
  return true;
}

bool writeChunk(const uint8_t* data, size_t length) {
  if (!uploadActive.load(std::memory_order_acquire) || !targetPartition || !data || length == 0) return false;
  if (bytesWritten == 0 && data[0] != 0xE9) {
    abortUpload();
    return false;
  }
  if (bytesWritten > targetPartition->size || length > targetPartition->size - bytesWritten) {
    abortUpload();
    return false;
  }
  const size_t written = Update.write(const_cast<uint8_t*>(data), length);
  if (written != length) {
    abortUpload();
    return false;
  }
  bytesWritten += written;
  return true;
}

bool finishUpload() {
  if (!uploadActive.load(std::memory_order_acquire)) return false;
  const bool ok = Update.end(true) && Update.isFinished();
  targetPartition = nullptr;
  bytesWritten = 0;
  uploadActive.store(false, std::memory_order_release);
  return ok;
}

void abortUpload() {
  if (uploadActive.exchange(false, std::memory_order_acq_rel)) Update.abort();
  targetPartition = nullptr;
  bytesWritten = 0;
}

bool isPendingVerification() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (!running) return false;
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  return esp_ota_get_state_partition(running, &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

bool confirmRunningImage() {
  if (!isPendingVerification()) return true;
  return esp_ota_mark_app_valid_cancel_rollback() == ESP_OK;
}

void rollbackRunningImage() {
  if (isPendingVerification()) esp_ota_mark_app_invalid_rollback_and_reboot();
}

}
