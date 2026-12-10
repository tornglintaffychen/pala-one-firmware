#ifndef PALA_STORAGE_TAROT_H
#define PALA_STORAGE_TAROT_H

#include "src/pure/arduino_compat.h"  // uint8_t, size_t

// Tarot deck: /tarot/<n>.bin, exactly 3904 bytes each, same 250x122 1-bit
// LSB-first XBM format as /screensavers/. Slot = card number.
namespace Tarot {

constexpr int MAX_CARDS  = 78;
constexpr int CARD_BYTES = 3904;

void   ensureDir();
String cardPath(int slot);
bool   cardExists(int slot);
int    populatedCount();
int    firstFreeSlot();
bool   readCard(int slot, uint8_t out[CARD_BYTES]);
bool   installFromTemp(int slot, const String& tmpPath);
void   deleteCard(int slot);
void   clearAll();

// Random populated slot; no repeats until every card has been shown once.
// Returns -1 if the deck is empty.
int    pickRandom();

}  // namespace Tarot
#endif
