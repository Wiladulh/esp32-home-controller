#pragma once
#include <Arduino.h>
namespace Ota {
void init();
bool beginUpload(size_t totalSize);
bool writeChunk(size_t index, const uint8_t* data, size_t length);
bool finishUpload();
void abortUpload();
bool isPendingVerification();
bool confirmRunningImage();
void rollbackRunningImage();
}
