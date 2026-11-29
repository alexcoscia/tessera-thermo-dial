# Thermo dial

A tile for a climate entity with the target large, and keys to step it and change its mode. A tap on the tile opens
a card with a dial you drag, like Home Assistant's thermostat card.

## Set up

1. In Tessera, open **Plugins**, choose **Thermo dial** and tick your screens. Each screen builds once.
2. In Layout, place the **Thermo dial** tile from 1x2 up (the keys sit at the bottom).
3. Choose the `climate.*` entity in the tile's inspector.
4. Make sure the screen may perform Home Assistant actions. Tessera turns this on for a screen it added to Home Assistant;
   for a screen added by hand, tick **Allow the device to perform Home Assistant actions** in the ESPHome integration's
   options for that device.

## What it shows

- The tile: the name, the target as a number in the middle, and the keys - , mode and + below. The mode key shows only
  when the entity offers two modes or more.
- A tap on the tile, anywhere but a key, opens the card: the dial with the target large in the middle, "Now 19.8°"
  and what the thermostat is doing under it. The ring is amber while heating, blue while cooling and grey when idle or
  off.

## The chart

The chart key on the card (a small line chart, top right) shows the last 24 hours; the back key returns to the dial.

- **Actual** is the thermostat's `current_temperature`, **Target** its `temperature`, both as stepped lines. A break in a
  line means Home Assistant had no value then (a range thermostat has no single target, so no target line).
- **Heating** shades the hours the tile's **Heating signal** was on. Choose it in the tile's inspector: a switch, binary
  sensor or input boolean that is on while the heating runs, such as the boiler's switch. It shows what that entity did,
  not the thermostat's `hvac_action`. Without it there is no band. When its history cannot be read in full, the legend
  says so and no band is drawn.
- The data is asked when the chart opens (and again when it is opened more than a minute later). It does not move by
  itself while it is open.
- It needs Home Assistant's recorder, and the logbook for the heating signal.

### What it may read

The chart asks Home Assistant through the Tessera app, with two commands named in the manifest:
`history/history_during_period` and `logbook/get_events`. The permission is for the command, not for one entity; the
plugin asks them only for the tile's thermostat and its heating signal.

## Good to know

- Dragging the dial changes the number only; Home Assistant gets one `climate.set_temperature` when you let go. The
  - and + keys send one after 600 ms without another tap.
- If Home Assistant does not report the new target within 5 seconds, the number goes back to the real one.
- Range and step come from the entity (`min_temp`, `max_temp`, `target_temp_step`).
- An unavailable thermostat shows a dash, and its keys and dial do nothing.

## Boards

Tried on a real screen: the Waveshare ESP32-S3-Touch-LCD-7B (7 inch, 1024x600), with a real `climate` entity: the
keys, the card and dragging its dial. Drawn by the plugin bench on the CYD, a 4-inch Guition, a 4.3-inch Waveshare and a
10-inch Guition P4, light and dark.
