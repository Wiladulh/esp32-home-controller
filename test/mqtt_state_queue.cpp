#include <cassert>
#include <cstdint>
#include <cstring>
#include "mqtt_state_queue.h"

int main() {
  MqttPendingStateQueue<3> queue;
  char suffix[4] = {};
  char payload[4] = {};
  std::uint32_t revision = 0;

  assert(queue.pendingCount() == 0);
  assert(queue.update(0, "r1", "on"));
  assert(queue.update(0, "r1", "off"));
  assert(queue.pendingCount() == 1);
  assert(queue.beginSend(0, suffix, sizeof(suffix), payload, sizeof(payload), revision));
  assert(std::strcmp(suffix, "r1") == 0);
  assert(std::strcmp(payload, "off") == 0);
  assert(!queue.finishSend(0, revision, false));
  assert(queue.isPending(0));

  assert(queue.beginSend(0, suffix, sizeof(suffix), payload, sizeof(payload), revision));
  assert(std::strcmp(payload, "off") == 0);
  assert(queue.update(0, "r1", "on"));
  assert(queue.finishSend(0, revision, true));
  assert(queue.beginSend(0, suffix, sizeof(suffix), payload, sizeof(payload), revision));
  assert(std::strcmp(payload, "on") == 0);
  assert(!queue.finishSend(0, revision, true));
  assert(queue.pendingCount() == 0);

  assert(queue.update(0, "r1", "on"));
  assert(queue.update(1, "r2", "off"));
  assert(queue.update(2, "f1", "on"));
  assert(queue.pendingCount() == 3);
  assert(!queue.update(3, "r4", "off"));
  assert(!queue.beginSend(3, suffix, sizeof(suffix), payload, sizeof(payload), revision));
  return 0;
}
