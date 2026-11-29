#pragma once
#include "esphome/core/component.h"
#include "esphome/components/smart_display/plugin_api.h"

namespace esphome::thermo_dial {

class DialTile;
class DialCard;

// The plugin: an ESPHome component and a tessera::Plugin. It registers its tile type in setup(), and drives the
// waiting of its tiles (the pause after - and +, the wait for Home Assistant) from on_interval, as the plugin rules
// ask: a tile owns no timer of its own.
class ThermoDial : public Component, public tessera::Plugin {
 public:
  static constexpr int MAX_TILES = 16;
  void setup() override;
  float get_setup_priority() const override { return setup_priority::LATE; }
  void on_interval(uint32_t now_ms) override;
  // The app's answers go to the open card, which asked for its chart.
  void on_message(JsonObjectConst message) override;
  void card_here(DialCard *card);
  void card_gone(DialCard *card);
  // The heating signal each tile chose: a card gets no options of its own.
  void remember_heating(int tile, const char *climate, const char *heating);
  const char *heating_of(int tile, const char *climate) const;
  // A tile made / gone. attach() is false when MAX_TILES are already there: that tile then sends at once.
  bool attach(DialTile *tile);
  void detach(DialTile *tile);

 private:
  DialTile *tiles_[MAX_TILES]{};
  DialCard *card_{};
  struct Heating {
    int tile = -1;
    char climate[96]{}, heating[96]{};
  };
  Heating heating_[MAX_TILES]{};
};

}  // namespace esphome::thermo_dial
