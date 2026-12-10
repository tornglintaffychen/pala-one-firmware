#include "src/storage/tarot.h"

#include <cstring>
#include <esp_random.h>

#include "src/config.h"
#include "src/state.h"   // FS

namespace Tarot {

static constexpr const char* kDir = "/tarot";

// Survive deep sleep so "no repeats until the deck is used up" works across wakes.
static RTC_DATA_ATTR uint8_t s_seen[(MAX_CARDS + 7) / 8];
static RTC_DATA_ATTR int8_t  s_last = -1;

static inline bool seen(int i) { return s_seen[i >> 3] & (1 << (i & 7)); }
static inline void mark(int i) { s_seen[i >> 3] |= (1 << (i & 7)); }
static void resetShuffle() { memset(s_seen, 0, sizeof s_seen); s_last = -1; }

void ensureDir() { if (!FS.exists(kDir)) FS.mkdir(kDir); }

String cardPath(int slot) {
  char buf[24];
  snprintf(buf, sizeof(buf), "%s/%d.bin", kDir, slot);
  return String(buf);
}

bool cardExists(int slot) {
  if (slot < 0 || slot >= MAX_CARDS) return false;
  File f = FS.open(cardPath(slot), "r");
  if (!f) return false;
  bool ok = (f.size() == (size_t)CARD_BYTES);
  f.close();
  return ok;
}

int populatedCount() {
  int n = 0;
  for (int i = 0; i < MAX_CARDS; i++) if (cardExists(i)) n++;
  return n;
}

int firstFreeSlot() {
  for (int i = 0; i < MAX_CARDS; i++) if (!cardExists(i)) return i;
  return -1;
}

bool readCard(int slot, uint8_t out[CARD_BYTES]) {
  if (slot < 0 || slot >= MAX_CARDS) return false;
  File f = FS.open(cardPath(slot), "r");
  if (!f) return false;
  if (f.size() != (size_t)CARD_BYTES) { f.close(); return false; }
  size_t got = f.read(out, CARD_BYTES);
  f.close();
  return got == (size_t)CARD_BYTES;
}

bool installFromTemp(int slot, const String& tmpPath) {
  if (slot < 0 || slot >= MAX_CARDS) {
    if (FS.exists(tmpPath)) FS.remove(tmpPath);
    return false;
  }
  File t = FS.open(tmpPath, "r");
  bool good = t && t.size() == (size_t)CARD_BYTES;
  if (t) t.close();
  if (!good) {
    if (FS.exists(tmpPath)) FS.remove(tmpPath);
    return false;
  }
  ensureDir();
  String dst = cardPath(slot);
  if (FS.exists(dst)) FS.remove(dst);
  if (!FS.rename(tmpPath, dst)) {
    if (FS.exists(tmpPath)) FS.remove(tmpPath);
    return false;
  }
  resetShuffle();
  return true;
}

void deleteCard(int slot) {
  if (slot < 0 || slot >= MAX_CARDS) return;
  String p = cardPath(slot);
  if (FS.exists(p)) FS.remove(p);
  resetShuffle();
}

void clearAll() {
  for (int i = 0; i < MAX_CARDS; i++) {
    String p = cardPath(i);
    if (FS.exists(p)) FS.remove(p);
  }
  resetShuffle();
}

int pickRandom() {
  int all[MAX_CARDS], total = 0;
  for (int i = 0; i < MAX_CARDS; i++) if (cardExists(i)) all[total++] = i;
  if (total == 0) return -1;

  int pool[MAX_CARDS], n = 0;
  for (int k = 0; k < total; k++) if (!seen(all[k])) pool[n++] = all[k];

  if (n == 0) {                       // every card shown: reshuffle
    memset(s_seen, 0, sizeof s_seen);
    for (int k = 0; k < total; k++)
      if (!(total > 1 && all[k] == s_last)) pool[n++] = all[k];
  }

  int pick = pool[esp_random() % (uint32_t)n];
  mark(pick);
  s_last = (int8_t)pick;
  return pick;
}

}  // namespace Tarot
