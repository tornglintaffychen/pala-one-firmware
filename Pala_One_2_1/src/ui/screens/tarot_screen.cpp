#include "src/ui/screens/tarot_screen.h"

#include "src/config.h"
#include "src/hal/display.h"
#include "src/hal/input.h"     // resetInputFrontend()
#include "src/state.h"
#include "src/storage/tarot.h"
#include "src/ui/font.h"
#include "src/ui/screens/library_screen.h"
#include "src/ui/sleep.h"
#include "src/ui/widgets.h"

TarotScreen g_tarotScreen;

static uint8_t s_card[Tarot::CARD_BYTES];

void TarotScreen::nextCard() {
  int slot = Tarot::pickRandom();
  haveCard_ = (slot >= 0) && Tarot::readCard(slot, s_card);
  draw();
}

void TarotScreen::onEnter() { nextCard(); }

void TarotScreen::onButton(const ButtonEvent &e) {
  if (!e.any()) return;
  if (e.kind == ButtonEvent::Triple || e.kind == ButtonEvent::Long) {
    resetInputFrontend();            // don't leak the exit gesture into the menu
    nextScreen = &g_libraryScreen;
    return;
  }
  if (e.kind == ButtonEvent::Short || e.kind == ButtonEvent::Double) nextCard();
}

void TarotScreen::drawEmpty() {
  prepareMenuFrame();
  int y = drawSectionHeader(D_MENU_TAROT);
  Font::useBody();
  u8g2.setCursor(MARGIN_X, y);
  u8g2.print(D_TAROT_EMPTY_L1);
  y += 14;
  u8g2.setCursor(MARGIN_X, y);
  u8g2.print(D_TAROT_EMPTY_L2);
  display.update();
}

void TarotScreen::draw() {
  if (!haveCard_) { drawEmpty(); return; }
  // Same sequence Sleep::drawSleepScreen() uses for screensavers.
  display.fastmodeOff();
  beginPageCanvas();
  gfx.fillScreen(1);
  gfx.drawXBitmap(0, 0, s_card, SCREEN_W, SCREEN_H, 0);
  display.update();
}

void TarotScreen::onSleep() {
  if (haveCard_) Sleep::setHoldFrame(true);
}
