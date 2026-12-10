#ifndef PALA_UI_SCREENS_TAROT_SCREEN_H
#define PALA_UI_SCREENS_TAROT_SCREEN_H

#include "src/ui/screen.h"

class TarotScreen : public Screen {
public:
  void onEnter() override;
  void onButton(const ButtonEvent &e) override;
  void draw() override;
  void onSleep() override;   // keep the card on the panel while asleep

private:
  bool haveCard_ = false;
  void nextCard();
  void drawEmpty();
};

extern TarotScreen g_tarotScreen;

#endif
