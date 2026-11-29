#pragma once
// Il grafico delle ultime 24 ore dentro la card: temperatura e setpoint a gradini, le fasce della caldaia accesa sullo
// sfondo. I dati li chiede all'app (permissions.ha_commands), una domanda alla volta. Tutti gli oggetti nascono in
// make(), dentro open() della card; dopo si spostano e si nascondono soltanto.
#include "history_logic.h"
#include "thermo_logic.h"
#include "esphome/core/hal.h"
#include "esphome/components/smart_display/plugin_api.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace esphome::thermo_dial {

class HistoryChart {
 public:
  static constexpr int GRID = 6, HOURS = 4, SEGMENTS = 8, BANDS = 40, MAX_REQUESTS = 60;
  static constexpr uint32_t REPLY_MS = 15000, FRESH_S = 60;

  void make(tessera::Plugin *plugin, lv_obj_t *parent, int w, int h) {
    namespace ui = tessera::ui;
    using tessera::Font;
    plugin_ = plugin;
    w_ = w;
    h_ = h;
    line_h_ = ui::line_height(Font::BODY);
    for (auto &b : bands_) {
      b = ui::block(parent, theme::TRACK);
      lv_obj_set_style_radius(b, 0, 0);
    }
    for (int i = 0; i < GRID; ++i) {
      grid_[i] = ui::block(parent, theme::LINE);
      y_text_[i] = ui::label(parent, Font::BODY, theme::MUTED);
    }
    for (auto &l : x_text_) l = ui::label(parent, Font::BODY, theme::MUTED);
    for (auto &l : set_line_) l = make_line(parent, ui::px(2));
    for (auto &l : now_line_) l = make_line(parent, ui::px(3));
    for (int i = 0; i < 3; ++i) {
      swatch_[i] = ui::block(parent, theme::TRACK);
      legend_[i] = ui::label(parent, Font::BODY, theme::MUTED);
    }
    status_ = ui::label(parent, Font::BODY, theme::MUTED);
    lv_obj_set_width(status_, w_);
    lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(status_, 0, (h_ - line_h_) / 2);
    draw();
  }

  // La vista si apre: chiede i dati, a meno che quelli che ha non siano di meno di un minuto fa.
  void load(const char *climate, const char *heating) {
    const uint32_t now = tessera::epoch();
    if (busy() || (phase_ == Phase::DONE && now && now - (uint32_t) end_ < FRESH_S)) return;
    std::snprintf(climate_, sizeof climate_, "%s", climate);
    std::snprintf(heating_, sizeof heating_, "%s", heating);
    samples_.clear();
    switching_.clear();
    heat_failed_ = false;
    requests_ = 0;
    asked_ = 0;
    if (!now) {
      phase_ = Phase::FAILED;
    } else {
      end_ = now;
      start_ = end_ - WINDOW_S;
      pager_.begin(start_, end_);
      phase_ = Phase::CLIMATE;
      ask();
    }
    draw();
  }

  // La risposta a una domanda; quelle di altre domande non contano.
  void on_message(JsonObjectConst message) {
    if (!asked_ || (message["re"] | 0u) != asked_) return;
    asked_ = 0;
    const bool ok = message["ok"] | false;
    if (phase_ == Phase::CLIMATE) {
      if (ok && message["result"]["at"].is<JsonArrayConst>()) {
        take_climate(message["result"]);
      } else {
        phase_ = Phase::FAILED;
      }
    } else if (phase_ == Phase::HEAT_START) {
      if (ok && message["result"].is<JsonObjectConst>()) {
        const char *first = message["result"]["first"] | "";
        switching_.start_on = std::string(first) == "on";
        log_cursor_ = start_ + 1;
        phase_ = Phase::HEAT_LOG;
        ask();
      } else {
        fail_heating();
      }
    } else if (phase_ == Phase::HEAT_LOG) {
      if (ok && message["result"].is<JsonArrayConst>()) {
        take_log(message["result"].as<JsonArrayConst>());
      } else {
        fail_heating();
      }
    }
    dirty_ = true;
  }

  // Una volta al secondo: la domanda senza risposta, e il disegno quando qualcosa è cambiato.
  void tick() {
    if (asked_ && expired(millis(), asked_at_, REPLY_MS)) {
      asked_ = 0;
      if (phase_ == Phase::CLIMATE) {
        phase_ = Phase::FAILED;
        dirty_ = true;
      } else {
        fail_heating();
      }
    }
    if (dirty_) draw();
  }

  void draw() {
    namespace ui = tessera::ui;
    using tessera::Font;
    dirty_ = false;
    incomplete_ = false;
    hide_all();
    const Axis axis = axis_of(samples_);
    if (phase_ != Phase::DONE || !axis.valid) {
      const char *key = busy() || phase_ == Phase::EMPTY ? "chart_loading" : phase_ == Phase::FAILED ? "chart_error" : "chart_none";
      ui::set_text(status_, plugin_->text(key));
      lv_obj_set_pos(status_, 0, (h_ - line_h_) / 2);
      show(status_);
      return;
    }
    const int gap = ui::px(6);
    draw_legend(gap);
    const int left = ui::text_width("-88\xC2\xB0", Font::BODY) + gap;
    const int top = line_h_ + gap + line_h_ / 2;
    const int bottom = h_ - line_h_ - gap;
    const int pw = std::max(1, w_ - left - ui::px(2)), ph = std::max(1, bottom - top);
    auto y_of = [&](int t) { return top + ph - (int) std::lround((double) (t - axis.lo) / (axis.hi - axis.lo) * ph); };
    auto x_of = [&](double at) {
      return left + (int) std::lround(std::min(std::max(at, 0.0), WINDOW_S) / WINDOW_S * (pw - 1));
    };
    draw_bands(left, top, pw, ph);
    // Le righe dei gradi: non più di GRID, a passi interi.
    const int degrees = (axis.hi - axis.lo) / 10;
    int every = std::max(1, (degrees + GRID - 2) / (GRID - 1));
    // Su un vetro basso le scritte non devono toccarsi.
    while (every < degrees && ph * every / degrees < line_h_) ++every;
    for (int i = 0, t = axis.lo; i < GRID && t <= axis.hi; ++i, t += every * 10) {
      const int y = y_of(t);
      lv_obj_set_size(grid_[i], pw, 1);
      lv_obj_set_pos(grid_[i], left, y);
      show(grid_[i]);
      char text[16];
      std::snprintf(text, sizeof text, "%d\xC2\xB0", t / 10);
      ui::set_text(y_text_[i], text);
      lv_obj_set_width(y_text_[i], left - gap);
      lv_obj_set_style_text_align(y_text_[i], LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(y_text_[i], 0, y - line_h_ / 2);
      show(y_text_[i]);
    }
    draw_hours(left, pw, bottom + gap, x_of);
    const bool whole_set = draw_series(set_line_, set_points_, true, x_of, y_of);
    const bool whole_now = draw_series(now_line_, now_points_, false, x_of, y_of);
    // Qualcosa non ci è stato: lo dice una riga in cima al grafico.
    if (!whole_set || !whole_now || samples_.full || switching_.full) incomplete_ = true;
    if (incomplete_) {
      ui::set_text(status_, plugin_->text("chart_partial"));
      lv_obj_set_pos(status_, 0, top);
      show(status_);
    }
  }

  void theme_changed() { draw(); }

 private:
  enum class Phase { EMPTY, CLIMATE, HEAT_START, HEAT_LOG, DONE, FAILED };

  bool busy() const { return phase_ == Phase::CLIMATE || phase_ == Phase::HEAT_START || phase_ == Phase::HEAT_LOG; }

  static void show(lv_obj_t *o) { lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); }
  static void hide(lv_obj_t *o) { lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }

  static lv_obj_t *make_line(lv_obj_t *parent, int width) {
    lv_obj_t *line = lv_line_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_pos(line, 0, 0);
    return line;
  }

  void hide_all() {
    for (auto *o : bands_) hide(o);
    for (auto *o : grid_) hide(o);
    for (auto *o : y_text_) hide(o);
    for (auto *o : x_text_) hide(o);
    for (auto *o : set_line_) hide(o);
    for (auto *o : now_line_) hide(o);
    for (auto *o : swatch_) hide(o);
    for (auto *o : legend_) hide(o);
    hide(status_);
  }

  // ---- Le domande ----
  void ask() {
    if (++requests_ > MAX_REQUESTS) {
      if (phase_ == Phase::CLIMATE) phase_ = Phase::FAILED;
      else fail_heating();
      return;
    }
    JsonDocument request;
    JsonObject data = request["data"].to<JsonObject>();
    const bool log = phase_ == Phase::HEAT_LOG;
    request["ask"] = log ? "logbook/get_events" : "history/history_during_period";
    double from = pager_.cursor, to = pager_.span_end;
    if (phase_ == Phase::HEAT_START) from = start_, to = start_ + 1;
    if (log) from = log_cursor_, to = end_;
    data["start_time"] = iso_utc(from);
    data["end_time"] = iso_utc(to);
    data["entity_ids"].to<JsonArray>().add((const char *) (phase_ == Phase::CLIMATE ? climate_ : heating_));
    if (!log) data["significant_changes_only"] = false;
    if (phase_ == Phase::HEAT_START) data["no_attributes"] = true;
    asked_ = tessera::send(plugin_, request.as<JsonObjectConst>());
    asked_at_ = millis();
    if (!asked_) {
      if (phase_ == Phase::CLIMATE) phase_ = Phase::FAILED;
      else fail_heating();
    }
  }

  static int temperature(JsonVariantConst v) { return v.is<float>() ? tenths(v.as<double>()) : NO_TEMP; }

  void take_climate(JsonObjectConst result) {
    JsonArrayConst at = result["at"], now = result["now"], set = result["set"];
    const int n = (int) at.size(), row = Pager::split_row(n);
    const auto verdict = pager_.judge(n, (int) now.size(), (int) set.size(), row > 0 ? at[row].as<double>() : 0);
    if (verdict == Pager::Verdict::AGAIN) return ask();
    if (verdict == Pager::Verdict::GAP) {
      samples_.add((float) (pager_.cursor - start_), NO_TEMP, NO_TEMP);
    } else {
      for (int i = 0; i < n; ++i) {
        const double since = std::max(0.0, at[i].as<double>() - start_);
        samples_.add((float) since, temperature(now[i]), temperature(set[i]));
      }
    }
    pager_.advance();
    if (!pager_.done()) return ask();
    if (heating_[0]) {
      phase_ = Phase::HEAT_START;
      ask();
    } else {
      phase_ = Phase::DONE;
    }
  }

  // Una pagina del logbook: avanti finché porta eventi nuovi.
  void take_log(JsonArrayConst events) {
    int fresh = 0;
    for (JsonObjectConst e : events) {
      const double when = e["when"] | 0.0;
      const char *state = e["state"] | "";
      if (when < log_cursor_ || when > end_ || !*state) continue;
      switching_.add((float) (when - start_), std::string(state) == "on");
      log_cursor_ = when + 0.001;
      ++fresh;
    }
    if (fresh) return ask();
    phase_ = Phase::DONE;
  }

  // Senza tutta la storia della caldaia le fasce mentirebbero: restano le due temperature, e la legenda lo dice.
  void fail_heating() {
    heat_failed_ = true;
    switching_.clear();
    phase_ = Phase::DONE;
    dirty_ = true;
  }

  // ---- Il disegno ----
  void draw_legend(int gap) {
    namespace ui = tessera::ui;
    using tessera::Font;
    const char *words[3] = {plugin_->text("legend_now"), plugin_->text("legend_set"),
                            plugin_->text(heat_failed_ ? "legend_heat_failed" : "legend_heat")};
    const int count = heating_[0] ? 3 : 2;
    const int mark = std::max(4, ui::px(14));
    int total = 0;
    for (int i = 0; i < count; ++i) total += mark + gap + ui::text_width(words[i], Font::BODY);
    const int between = std::min(ui::px(20), std::max(gap, (w_ - total) / std::max(1, count - 1)));
    total += between * (count - 1);
    int x = std::max(0, (w_ - total) / 2);
    for (int i = 0; i < count; ++i) {
      const int tw = ui::text_width(words[i], Font::BODY) + ui::px(2);
      const bool line = i < 2;
      lv_obj_set_size(swatch_[i], mark, line ? std::max(2, ui::px(i ? 2 : 4)) : mark);
      lv_obj_set_pos(swatch_[i], x, line ? (line_h_ - std::max(2, ui::px(i ? 2 : 4))) / 2 : (line_h_ - mark) / 2);
      if (i == 2) paint_band(swatch_[i]);
      else ui::set_fill(swatch_[i], i ? tessera::Tone::ACCENT : tessera::Tone::NORMAL, theme::INK);
      ui::set_text(legend_[i], words[i]);
      lv_obj_set_width(legend_[i], std::max(1, std::min(tw, w_ - x - mark - gap)));
      lv_obj_set_pos(legend_[i], x + mark + gap, 0);
      show(swatch_[i]);
      show(legend_[i]);
      x += mark + gap + tw + between;
    }
  }

  static void paint_band(lv_obj_t *o) {
    tessera::ui::set_fill(o, tessera::Tone::BUSY, theme::TRACK);
    lv_obj_set_style_bg_opa(o, LV_OPA_40, 0);
  }

  void draw_bands(int left, int top, int pw, int ph) {
    if (!heating_[0] || heat_failed_) return;
    Band found[BANDS];
    bool lost = false;
    const int n = bands(switching_, WINDOW_S, pw, found, BANDS, &lost);
    if (lost) incomplete_ = true;
    for (int i = 0; i < n; ++i) {
      lv_obj_set_size(bands_[i], found[i].w, ph);
      lv_obj_set_pos(bands_[i], left + found[i].x, top);
      paint_band(bands_[i]);
      show(bands_[i]);
    }
  }

  template<typename X> void draw_hours(int left, int pw, int y, X x_of) {
    namespace ui = tessera::ui;
    using tessera::Font;
    // La prima ora tonda divisibile per sei, nel fuso dello schermo; poi una ogni sei ore.
    uint32_t t = (uint32_t) start_;
    auto local = tessera::local_time(t);
    t += 3600 - (local.minute * 60 + local.second);
    for (int i = 0; i < 6 && tessera::local_time(t).hour % 6; ++i) t += 3600;
    for (int i = 0; i < HOURS; ++i, t += 6 * 3600) {
      if (t > (uint32_t) end_) break;
      const std::string text = tessera::clock_text(t);
      const int tw = ui::text_width(text, Font::BODY) + ui::px(2);
      const int x = std::min(std::max(left, x_of(t - start_) - tw / 2), left + pw - tw);
      ui::set_text(x_text_[i], text);
      lv_obj_set_width(x_text_[i], tw);
      lv_obj_set_pos(x_text_[i], x, y);
      show(x_text_[i]);
    }
  }

  // Una serie a gradini: ogni valore vale fino al cambio seguente. Dove manca, la linea si interrompe. Falso se i
  // pezzi sono più di SEGMENTS e qualcuno è rimasto fuori.
  template<typename X, typename Y>
  bool draw_series(lv_obj_t **lines, tessera::List<lv_point_precise_t> &points, bool set, X x_of, Y y_of) {
    // Quanto serve e non di più (PSRAM dove c'è), preso tutto subito: LVGL tiene i puntatori a questi punti.
    points.clear();
    points.reserve(2 * samples_.n);
    int segment = 0, first = 0, used = 0;
    bool whole = true;
    auto close = [&]() {
      if (used - first < 2) {
        points.resize(first);
        used = first;
        return;
      }
      if (segment < SEGMENTS) {
        lv_obj_t *line = lines[segment++];
        lv_line_set_points(line, points.data() + first, used - first);
        lv_obj_set_style_line_color(line, set ? tessera::ui::tone_color(tessera::Tone::ACCENT, theme::INK)
                                              : tessera::ui::color(theme::INK), 0);
        show(line);
      } else {
        whole = false;
      }
      first = used;
    };
    for (int i = 0; i < samples_.n; ++i) {
      const int value = set ? samples_.v[i].set : samples_.v[i].now;
      if (value == NO_TEMP) {
        close();
        continue;
      }
      const double until = i + 1 < samples_.n ? samples_.v[i + 1].at : WINDOW_S;
      const auto y = (lv_value_precise_t) y_of(value);
      points.push_back({(lv_value_precise_t) x_of(samples_.v[i].at), y});
      points.push_back({(lv_value_precise_t) x_of(until), y});
      used += 2;
    }
    close();
    return whole;
  }

  tessera::Plugin *plugin_{};
  Phase phase_ = Phase::EMPTY;
  Pager pager_;
  Samples samples_;
  Switching switching_;
  double start_ = 0, end_ = 0, log_cursor_ = 0;
  uint32_t asked_ = 0, asked_at_ = 0;
  int requests_ = 0, w_ = 0, h_ = 0, line_h_ = 0;
  bool heat_failed_ = false, incomplete_ = false, dirty_ = false;
  char climate_[96]{}, heating_[96]{};
  lv_obj_t *bands_[BANDS]{}, *grid_[GRID]{}, *y_text_[GRID]{}, *x_text_[HOURS]{};
  lv_obj_t *set_line_[SEGMENTS]{}, *now_line_[SEGMENTS]{}, *swatch_[3]{}, *legend_[3]{}, *status_{};
  tessera::List<lv_point_precise_t> set_points_, now_points_;
};

}  // namespace esphome::thermo_dial
