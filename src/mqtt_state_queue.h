#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

template <std::size_t Capacity>
class MqttPendingStateQueue {
 public:
  bool update(std::size_t index, const char* suffix, const char* payload) {
    if (index >= Capacity || !suffix || !payload) return false;
    Slot& slot = slots_[index];
    copyText(slot.suffix, sizeof(slot.suffix), suffix);
    copyText(slot.payload, sizeof(slot.payload), payload);
    ++slot.revision;
    slot.pending = true;
    return true;
  }

  bool beginSend(std::size_t index, char* suffix, std::size_t suffixSize,
                 char* payload, std::size_t payloadSize, std::uint32_t& revision) {
    if (index >= Capacity || !suffix || !payload || suffixSize == 0 || payloadSize == 0) return false;
    Slot& slot = slots_[index];
    if (!slot.pending || slot.sending) return false;
    copyText(suffix, suffixSize, slot.suffix);
    copyText(payload, payloadSize, slot.payload);
    revision = slot.revision;
    slot.sending = true;
    return true;
  }

  bool finishSend(std::size_t index, std::uint32_t revision, bool accepted) {
    if (index >= Capacity || !slots_[index].sending) return false;
    Slot& slot = slots_[index];
    slot.sending = false;
    if (accepted && slot.revision == revision) slot.pending = false;
    return slot.pending;
  }

  bool isPending(std::size_t index) const {
    return index < Capacity && slots_[index].pending;
  }

  std::size_t pendingCount() const {
    std::size_t count = 0;
    for (const Slot& slot : slots_) {
      if (slot.pending) ++count;
    }
    return count;
  }

 private:
  struct Slot {
    char suffix[16] = {};
    char payload[4] = {};
    std::uint32_t revision = 0;
    bool pending = false;
    bool sending = false;
  };

  static void copyText(char* destination, std::size_t capacity, const char* source) {
    std::size_t i = 0;
    while (i + 1 < capacity && source[i] != '\0') {
      destination[i] = source[i];
      ++i;
    }
    destination[i] = '\0';
  }

  Slot slots_[Capacity] = {};
};
