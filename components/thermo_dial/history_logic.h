#pragma once
// Logica pura del grafico delle 24 ore: nessun ESPHome, nessun LVGL (tests/test_logic.cpp).
//
// Una risposta all'app è al massimo di circa 3 KB: le liste più lunghe vengono tagliate in fondo, tutte alla stessa
// lunghezza (192, 96, 48...). Lo storico del termostato si chiede quindi a finestre, e quello della caldaia si legge
// dal logbook, che dà gli stati come testo, una pagina dopo l'altra.
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

namespace esphome::thermo_dial {

constexpr int NO_TEMP = INT16_MIN;
constexpr double WINDOW_S = 24 * 3600;

// "2026-11-29T10:15:30.250Z"
inline std::string iso_utc(double epoch) {
  long long ms = (long long) std::llround(epoch * 1000.0);
  const time_t seconds = (time_t) (ms / 1000);
  struct tm utc;
  gmtime_r(&seconds, &utc);
  char day[24], out[40];
  std::strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &utc);
  std::snprintf(out, sizeof out, "%s.%03dZ", day, (int) (ms % 1000));
  return out;
}

// Un cambio del termostato: da `at` (secondi dall'inizio del grafico) valgono questi decimi di grado.
struct Sample {
  float at;
  int16_t now, set;
};

struct Samples {
  static constexpr int MAX = 480;
  Sample v[MAX];
  int n = 0;
  bool full = false;
  void clear() { n = 0, full = false; }
  void add(float at, int now, int set) {
    // La prima riga di ogni finestra ripete lo stato di quel momento: se non cambia niente non occupa posto.
    if (n && v[n - 1].now == now && v[n - 1].set == set) return;
    if (n == MAX) {
      full = true;
      return;
    }
    v[n++] = {at, (int16_t) now, (int16_t) set};
  }
};

// Se una lista di questa lunghezza può essere stata tagliata dall'app.
inline bool maybe_cut(int n) { return n == 48 || n == 96 || n == 192; }

// Le finestre del termostato, da `start` a `end`. Ogni risposta dice se la finestra è buona o va ristretta. Si divide
// sull'orario di una riga: così si arriva alla singola riga senza temperature, e il buco ha i suoi veri confini.
struct Pager {
  enum class Verdict { TAKE, AGAIN, GAP };
  static constexpr int DEPTH = 24;
  double cursor = 0, span_end = 0, end = 0;
  double later[DEPTH]{};   // le fini delle finestre divise: dopo un pezzo si riparte dall'altro, non da capo
  int depth = 0;
  void begin(double from, double to) {
    cursor = from;
    depth = 0;
    span_end = end = to;
  }
  bool done() const { return cursor >= end - 0.5; }
  // La riga (da 0) al cui orario chiudere la finestra più stretta: a tre quarti di una lista tagliata, che resta quasi
  // piena, a metà di una disallineata. -1 se non c'è niente da dividere.
  static int split_row(int n_at) { return n_at < 2 ? -1 : maybe_cut(n_at) ? n_at * 3 / 4 : n_at / 2; }
  // `n_at` orari, `n_now` temperature, `n_set` setpoint; `split` l'orario della riga split_row(n_at).
  // TAKE: i dati sono interi e allineati, da usare. AGAIN: richiedere la finestra, ora più stretta. GAP: qui non ci
  // sono temperature. Dopo TAKE e GAP si chiama advance().
  Verdict judge(int n_at, int n_now, int n_set, double split) {
    if (!maybe_cut(n_at) && n_now == n_at && n_set == n_at) return Verdict::TAKE;
    // Si può stringere solo se l'orario sta dentro la finestra: righe dello stesso istante non si separano.
    if (split_row(n_at) > 0 && split > cursor + 0.001 && split < span_end - 0.001) {
      if (depth < DEPTH) later[depth++] = span_end;
      span_end = split;
      return Verdict::AGAIN;
    }
    return Verdict::GAP;
  }
  void advance() {
    cursor = span_end;
    span_end = depth ? later[--depth] : end;
  }
};

// La caldaia: i momenti in cui si è accesa o spenta.
struct Switching {
  static constexpr int MAX = 160;
  struct Event {
    float at;
    bool on;
  } v[MAX];
  int n = 0;
  bool start_on = false, full = false;
  void clear() { n = 0, start_on = false, full = false; }
  bool state() const { return n ? v[n - 1].on : start_on; }
  void add(float at, bool on) {
    if (on == state()) return;
    if (n == MAX) {
      full = true;
      return;
    }
    v[n++] = {at, on};
  }
};

// Un tratto acceso, in pixel: [x, x + w).
struct Band {
  int x, w;
};

// I tratti accesi di `s` su `width` pixel per `span` secondi, al massimo `max`. Due tratti che si toccano diventano uno;
// quando non c'è più posto l'ultimo NON si allunga sopra lo spento: i tratti in più si perdono e lo dice `lost`.
inline int bands(const Switching &s, double span, int width, Band *out, int max, bool *lost = nullptr) {
  int count = 0;
  if (lost) *lost = false;
  if (span <= 0 || width <= 0 || max <= 0) return 0;
  bool on = s.start_on;
  double since = 0;
  auto close = [&](double until) {
    int a = (int) std::floor(since / span * width), b = (int) std::ceil(until / span * width);
    a = std::min(std::max(a, 0), width - 1);
    b = std::min(std::max(b, a + 1), width);
    if (count && a <= out[count - 1].x + out[count - 1].w) {
      out[count - 1].w = std::max(out[count - 1].w, b - out[count - 1].x);
    } else if (count < max) {
      out[count++] = {a, b - a};
    } else if (lost) {
      *lost = true;
    }
  };
  for (int i = 0; i < s.n; ++i) {
    if (on) close(s.v[i].at);
    on = s.v[i].on;
    since = s.v[i].at;
  }
  if (on) close(span);
  return count;
}

// L'asse delle temperature in decimi: gradi interi, almeno quattro, con un po' d'aria sopra e sotto.
struct Axis {
  int lo = 150, hi = 250;
  bool valid = false;
};

inline int floor_degree(int t) { return (t >= 0 ? t / 10 : -((-t + 9) / 10)) * 10; }

inline Axis axis_of(const Samples &s) {
  int lo = INT_MAX, hi = INT_MIN;
  for (int i = 0; i < s.n; ++i) {
    for (int t : {(int) s.v[i].now, (int) s.v[i].set}) {
      if (t == NO_TEMP) continue;
      lo = std::min(lo, t);
      hi = std::max(hi, t);
    }
  }
  Axis a;
  if (lo > hi) return a;
  a.lo = floor_degree(lo - 3);
  a.hi = floor_degree(hi + 3 + 9);
  while (a.hi - a.lo < 40) {
    a.hi += 10;
    if (a.hi - a.lo < 40) a.lo -= 10;
  }
  a.valid = true;
  return a;
}

}  // namespace esphome::thermo_dial
