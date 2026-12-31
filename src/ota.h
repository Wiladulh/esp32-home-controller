#pragma once
#include <Arduino.h>
namespace Ota {
void init();
bool beginUpload();
bool writeChunk(size_t index, const uint8_t* data, size_t length);
bool finishUpload();
const char* lastError();
void abortUpload();
void expireStalledUpload(uint32_t nowMs);  // loop task: aborts an upload idle for 30 s
bool isPendingVerification();
bool confirmRunningImage();
bool rollbackRunningImage();  // false when no rollback could be started; true never returns
}
