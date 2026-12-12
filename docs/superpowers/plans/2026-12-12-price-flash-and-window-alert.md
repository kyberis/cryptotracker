# Destello de precio + alerta por ventana (6 h) — Plan de implementación

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Que cada actualización de precio se note con un destello suave (verde si sube, naranja si baja, rojo si cae mucho entre actualizaciones) y que la alerta de caída compare contra el máximo de una ventana móvil (6 h por defecto) en lugar del cambio de 24 h. Todo se configura desde la app web.

**Architecture:** La lógica pura (clasificar el movimiento, calcular la caída desde el pico, niveles de alerta, `windowSize`) va en un módulo nuevo `src/price_signal.{h,cpp}`, testeado en host. `net.cpp` trae el pico de la ventana con el ticker de ventana móvil de Binance (`/api/v3/ticker?...&windowSize=6h`, campo `highPrice`) en la misma ronda de precios, antes de publicar. `main.cpp` detecta rondas nuevas por el cambio de `prices_at_ms` y dispara el destello (`ui_flash_price`) y la alerta. La config gana 3 campos editables en el configurador.

**Tech Stack:** C++17, Arduino-ESP32 2.0.17, LVGL 8.4, ArduinoJson 7, Unity (`pio test -e native`), configurador HTML/JS sin dependencias.

**Spec:** No hay documento aparte. El pedido del usuario, textual:

> "quiero agregar que cuando haya una actualizacion del precio y sea para arriba haya un destello muy suave que no moleste verde, cuando sea para negativo muy suave naranja, a menos que entre actualizaciones sea muy grande la bajada, ahi rojo, pero sin molestar, dar la sencacion de cambio de precio. y la alerta de 5% es en intervalos de 6hs, si el precio nuevo es 5% mas bajo de el precio en las ultimas 6 horas"
>
> "quiero que las alertas sean configurables desde la app web, ya sea activarlas o los rangos"

Decisiones ya tomadas:
- La referencia de la alerta es el **máximo** de la ventana (`highPrice` del ticker de ventana móvil), no el precio de apertura. Lo eligió el usuario.
- "Caída muy grande entre actualizaciones": por defecto **−0,5 %** entre dos rondas de precio consecutivas (~60 s). Se puede configurar.
- Lo que se configura en la app web: alerta activada o no y su porcentaje (`alert_drop_pct`, ya existe), la ventana (`alert_window_h`), el destello activado o no (`flash_enabled`) y el umbral rojo (`flash_red_pct`).

## Global Constraints

- `parse.cpp`, `config_model.cpp`, `price_signal.cpp` y `ui.cpp` no pueden depender de Arduino.
- El env `native` compila solo lo que lista `build_src_filter`: hay que agregar `+<price_signal.cpp>`.
- Un cambio de schema de config actualiza juntos `CwConfig`, `config_defaults`, `config_apply_json`, `config_to_json`, `test/test_config` y `configurator/index.html`. La config se guarda como JSON en NVS, así que no hace falta migración: un campo que falta toma su valor por defecto.
- Campos nuevos (nombres JSON exactos):
  - `alert_window_h`: uno de `1, 2, 4, 6, 12, 24`. Por defecto `6`.
  - `flash_enabled`: bool. Por defecto `true`.
  - `flash_red_pct`: número entre `0.1` y `10`. Por defecto `0.5`.
  - `alert_drop_pct` no cambia: `0..50`, 0 = apagada, por defecto 5.
- Colores del destello: verde `C_UP 0x34d399`, naranja `0xfb923c`, rojo `C_DN 0xf87171`. Un solo fade sin repetición, de `FLASH_PEAK_OPA = 56` (~22 % de mezcla) a 0 en `FLASH_MS = 1400` ms con `lv_anim_path_ease_out`.
- Texto en pantalla en español y ASCII (sin tildes): "en 6 h". El configurador va en inglés.
- No usar `git add -A`. `README.md` tiene cambios del usuario sin commitear. Se toca solo en la Task 6, y ahí se pregunta antes de incluirlo en el commit.

## Review Focus

1. **Primera ronda de precios después de arrancar o despertar.** No hay precio de red previo, así que no debe haber destello (y menos rojo contra un precio de flash de hace horas). Test: `classify_move(0, p, …) == MOVE_NONE` en la Task 2; en `main.cpp` el previo arranca en 0.
2. **Ronda fallida, o ticker de ventana que falla.** Si el precio no cambia, no hay destello. Sin pico válido (`peak_ok == false` o pico ≤ 0) no hay alerta, nunca un "−100 %". Test: `drop_from_peak_pct(0, p) == 0` en la Task 2.
3. **Alerta que se repite cada minuto en el mismo nivel** mientras la ventana se desliza. Test: `next_alert_level(1, -5.3, 5) == 1` (sin subida de nivel, no dispara) en la Task 2.
4. **El usuario cambia el umbral o la ventana en la app web.** Se resetean los niveles de alerta para que el nuevo umbral se evalúe de cero. Lo hace `on_config_saved` en la Task 4.
5. **Precio por encima del pico** (carrera entre `/ticker/24hr` y `/ticker?windowSize`). La caída se recorta a 0. Test: `drop_from_peak_pct(100, 101) == 0` en la Task 2.

---

### Task 1: Campos nuevos de config

**Files:**
- Modify: `src/config_model.h`, `src/config_model.cpp`
- Test: `test/test_config/test_main.cpp`

**Interfaces:**
- Produces: `CwConfig::alert_window_h` (`uint8_t`), `CwConfig::flash_enabled` (`bool`), `CwConfig::flash_red_pct` (`float`), con los nombres JSON y rangos de Global Constraints. Cambiar el comentario de `alert_drop_pct` a "...when a held coin falls N% below its high over the last `alert_window_h` hours".

- [ ] **Step 1: Escribir los tests que fallan** en `test/test_config/test_main.cpp` y registrarlos con `RUN_TEST`:

```cpp
static void test_alert_window() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_EQUAL(6, c.alert_window_h);
    char err[64]; JsonDocument in;
    deserializeJson(in, R"({"alert_window_h":12})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(12, c.alert_window_h);
    deserializeJson(in, R"({"alert_window_h":5})");          // not in {1,2,4,6,12,24}
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_EQUAL(12, c.alert_window_h);
    JsonDocument out; config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_EQUAL(12, out["alert_window_h"].as<int>());
}

static void test_flash() {
    CwConfig c; config_defaults(c);
    TEST_ASSERT_TRUE(c.flash_enabled);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.5f, c.flash_red_pct);
    char err[64]; JsonDocument in;
    deserializeJson(in, R"({"flash_enabled":false,"flash_red_pct":1})");
    TEST_ASSERT_TRUE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_FALSE(c.flash_enabled);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, c.flash_red_pct);
    deserializeJson(in, R"({"flash_red_pct":0.05})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    deserializeJson(in, R"({"flash_red_pct":11})");
    TEST_ASSERT_FALSE(config_apply_json(c, in.as<JsonVariantConst>(), err, sizeof err));
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, c.flash_red_pct);
    JsonDocument out; config_to_json(c, out.to<JsonObject>(), false);
    TEST_ASSERT_FALSE(out["flash_enabled"].as<bool>());
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 1.0f, out["flash_red_pct"].as<float>());
}
```

Si los tests existentes usan otro patrón para crear `JsonDocument` o pasar el variant, copiar ese patrón.

- [ ] **Step 2: Correrlos y confirmar que fallan**
Run: `pio test -e native -f test_config`
Expected: falla de compilación (`no member named 'alert_window_h'`).

- [ ] **Step 3: Implementar** los defaults, la validación y la serialización. Seguir el estilo de `alert_drop_pct` y `font_size` en `config_model.cpp`:
  - `flash_red_pct` se acepta si `in["flash_red_pct"].is<float>()` o `is<int>()`.
  - Mensajes de error: `"alert_window_h must be 1,2,4,6,12 or 24"`, `"flash_red_pct must be 0.1..10"`, `"flash_enabled must be bool"`.
  - La validación sigue siendo atómica: validar todo antes de escribir nada, como ya hace el archivo.

- [ ] **Step 4: Correr los tests**
Run: `pio test -e native -f test_config`
Expected: todos pasan.

- [ ] **Step 5: Commit**
```bash
git add src/config_model.h src/config_model.cpp test/test_config/test_main.cpp
git commit -m "Config: alert window, price flash toggle and red threshold"
```

---

### Task 2: Lógica pura `price_signal`

**Files:**
- Create: `src/price_signal.h`, `src/price_signal.cpp`
- Modify: `platformio.ini` (`build_src_filter = +<parse.cpp> +<config_model.cpp> +<price_signal.cpp>`)
- Test: `test/test_signal/test_main.cpp` (nuevo; mismo esqueleto que `test/test_parse/test_main.cpp`)

**Interfaces (namespace `cw`):**
- `enum PriceMove : uint8_t { MOVE_NONE, MOVE_UP, MOVE_DOWN, MOVE_BIG_DOWN };`
- `PriceMove classify_move(double prev, double now, double big_drop_pct);`
  - Si `prev <= 0`, `now <= 0` o `now == prev`: `MOVE_NONE`.
  - Si `now > prev`: `MOVE_UP`.
  - Si `(now/prev - 1)*100 <= -big_drop_pct`: `MOVE_BIG_DOWN`.
  - Si no: `MOVE_DOWN`.
- `double drop_from_peak_pct(double peak, double price);`
  - Devuelve `(price/peak - 1)*100` recortado a `<= 0`.
  - Si `peak <= 0` o `price <= 0`, devuelve `0`.
- `int8_t next_alert_level(int8_t level, double drop_pct, double step);`
  - Devuelve 0 (rearmada) si `drop_pct > -(step - 1)`.
  - Si no, `max(level, (int8_t)(-drop_pct / step))`.
  - Quien la llama dispara la alerta cuando el resultado es mayor que `level`.
  - Mismas reglas que el `check_drop_alerts` actual.
- `void fmt_window_size(uint8_t hours, char *buf, size_t n);`
  - `6` da `"6h"`; `24` da `"1d"` (Binance no acepta `24h`).

- [ ] **Step 1: Escribir los tests que fallan**

```cpp
static void test_classify() {
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(0, 100, 0.5));      // first round after boot
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(100, 0, 0.5));
    TEST_ASSERT_EQUAL(MOVE_NONE, classify_move(100, 100, 0.5));
    TEST_ASSERT_EQUAL(MOVE_UP, classify_move(100, 100.01, 0.5));
    TEST_ASSERT_EQUAL(MOVE_DOWN, classify_move(100, 99.6, 0.5));
    TEST_ASSERT_EQUAL(MOVE_BIG_DOWN, classify_move(100, 99.5, 0.5)); // exactly at threshold
    TEST_ASSERT_EQUAL(MOVE_BIG_DOWN, classify_move(100, 97, 0.5));
}
static void test_drop_from_peak() {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -5.0, drop_from_peak_pct(100, 95));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(0, 95));        // no reference: no alert
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(100, 0));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, drop_from_peak_pct(100, 101));     // above peak: clamp
}
static void test_alert_level() {
    TEST_ASSERT_EQUAL(0, next_alert_level(0, -3.9, 5));
    TEST_ASSERT_EQUAL(1, next_alert_level(0, -5.0, 5));
    TEST_ASSERT_EQUAL(1, next_alert_level(1, -5.3, 5));   // same level: caller must not refire
    TEST_ASSERT_EQUAL(2, next_alert_level(1, -10.2, 5));
    TEST_ASSERT_EQUAL(2, next_alert_level(2, -4.5, 5));   // still below -(N-1)%: stays armed-off
    TEST_ASSERT_EQUAL(0, next_alert_level(2, -3.9, 5));   // recovered: re-arm
}
static void test_window_size() {
    char b[8];
    fmt_window_size(6, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("6h", b);
    fmt_window_size(1, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("1h", b);
    fmt_window_size(24, b, sizeof b); TEST_ASSERT_EQUAL_STRING("1d", b);
}
```

- [ ] **Step 2: Correrlos y confirmar que fallan**
Run: `pio test -e native -f test_signal`
Expected: falla de compilación (falta `price_signal.h`).

- [ ] **Step 3: Implementar** `src/price_signal.{h,cpp}` con las firmas de arriba y agregar el archivo a `build_src_filter`.

- [ ] **Step 4: Correr la suite nativa completa**
Run: `pio test -e native`
Expected: `test_parse`, `test_config` y `test_signal` pasan.

- [ ] **Step 5: Commit**
```bash
git add src/price_signal.h src/price_signal.cpp test/test_signal/test_main.cpp platformio.ini
git commit -m "price_signal: move classification, drop from window peak, alert levels"
```

---

### Task 3: Pico de la ventana en la ronda de precios

**Files:**
- Modify: `src/state.h`, `src/net.cpp`

**Interfaces:**
- Consumes: `CwConfig::alert_window_h` y `alert_drop_pct` (Task 1), `fmt_window_size` (Task 2), `parse_tickers` (existente; el ticker de ventana usa el mismo JSON, `highPrice` cae en `Ticker::high`).
- Produces: en `AssetState`, `double peak_win;` (máximo de la ventana en USD) y `bool peak_ok;` (si vino en la última ronda).

- [ ] **Step 1: Cambiar `round_prices(bool tls_verify)` por `round_prices(const CwConfig &cfg)`**. Después de parsear el ticker de 24 h, y antes de setear `prices_at_ms` y llamar a `publish()`:
  - Si `cfg.alert_drop_pct > 0`, pedir `/api/v3/ticker?symbols=%5B%22BTCUSDT%22,%22ETHUSDT%22,%22SOLUSDT%22%5D&windowSize=<fmt_window_size(cfg.alert_window_h)>` a la misma `base` que respondió.
  - Por cada asset, `peak_ok = t6[a].ok && t6[a].high > 0`, y `peak_win = t6[a].high`.
  - Si la llamada falla o la alerta está apagada, `peak_ok = false` en todos.
  - Hacer el HTTPS fuera del `Lock`. Sacar el `Lock l;` del bloque actual para que ambos resultados se escriban juntos bajo un solo lock.
  - Log en caso de falla: `CW_LOG("[PRICE] window %s -> %d\n", base, code);`.

- [ ] **Step 2: Compilar para el dispositivo**
Run: `pio run -e t4-s3`
Expected: `SUCCESS`.

- [ ] **Step 3: Verificar el endpoint a mano** (el mismo que va a usar el firmware)
Run: `curl -s 'https://data-api.binance.vision/api/v3/ticker?symbols=%5B%22BTCUSDT%22,%22ETHUSDT%22,%22SOLUSDT%22%5D&windowSize=1d' | head -c 300`
Expected: un array JSON con `highPrice` (confirma también que `1d` es válido).

- [ ] **Step 4: Commit**
```bash
git add src/state.h src/net.cpp
git commit -m "net: fetch rolling-window high with each price round"
```

---

### Task 4: Alerta por caída desde el pico de la ventana

**Files:**
- Modify: `src/main.cpp`, `src/ui.h`, `src/ui.cpp`, `test/render/render_main.cpp`

**Interfaces:**
- Consumes: `AssetState::peak_win` y `peak_ok` (Task 3); `drop_from_peak_pct` y `next_alert_level` (Task 2).
- Produces: `void ui_show_drop_alert(cw::Asset a, double drop_pct, uint8_t window_h, uint32_t ms);`. La línea de precio pasa a decir `"<precio>  -  en <window_h> h"`, por ejemplo `"$57,830.00  -  en 6 h"`.

- [ ] **Step 1: Reescribir `check_drop_alerts()`.** Mantener las guardas (`alert_drop_pct`, `prices_at_ms` nuevo, `price_ok`, wallet configurada). Por asset:
  - Si `!peak_ok`, saltear el asset sin tocar su nivel.
  - `d = drop_from_peak_pct(as.peak_win, as.price)`.
  - `nl = next_alert_level(g_alert_level[a], d, step)`.
  - Si `nl > g_alert_level[a]`, es candidata a disparar. Mostrar la peor, como hoy.
  - Siempre guardar `g_alert_level[a] = nl`.
  - Log: `"[ALERT] %s %.2f%% vs %uh high\n"`.

- [ ] **Step 2: Resetear los niveles al guardar config.** En `on_config_saved` (o donde `loop()` procesa `g_cfg_changed`), hacer `memset(g_alert_level, 0, sizeof g_alert_level)`.

- [ ] **Step 3: Actualizar la firma de `ui_show_drop_alert`** y sus llamadas:
  - `on_test_alert` pasa `g_cfg.alert_window_h`.
  - `render_main.cpp` (escena `alert`) pasa `6`.

- [ ] **Step 4: Compilar y ver la escena**
Run: `pio run -e t4-s3 && LVGL=<lvgl v8.4.0> ARDUINOJSON=<ArduinoJson/src> test/render/build.sh && test/render/shoot.sh`
Expected: compila. La captura de la escena `alert` muestra "en 6 h".

- [ ] **Step 5: Commit**
```bash
git add src/main.cpp src/ui.h src/ui.cpp test/render/render_main.cpp
git commit -m "Alert: drop from rolling-window high instead of 24h change"
```

---

### Task 5: Destello suave en cada actualización de precio

**Files:**
- Modify: `src/ui.h`, `src/ui.cpp`, `src/main.cpp`, `test/render/render_main.cpp`

**Interfaces:**
- Consumes: `classify_move` y `PriceMove` (Task 2); `CwConfig::flash_enabled` y `flash_red_pct` (Task 1).
- Produces: `void ui_flash_price(cw::Asset a, cw::PriceMove m);` (en `ui.h`, que incluye `price_signal.h`).

- [ ] **Step 1: Implementar `ui_flash_price` en `ui.cpp`.**
  - Con `MOVE_NONE` no hace nada.
  - Color según el movimiento: UP verde `C_UP`, DOWN naranja `0xfb923c`, BIG_DOWN rojo `C_DN`.
  - Anima el fondo de `d_tiles[a].card` con `lv_color_mix(color, C_CARD, v)` en el selector `0` (nunca en `LV_STATE_PRESSED`). `v` va de `FLASH_PEAK_OPA` a 0.
  - Si `s_det_asset == a`, anima también el color de texto de `t_price` con `lv_color_mix(color, C_TX, v)`.
  - Antes de arrancar cada animación, `lv_anim_del(obj, cb)`.
  - Un solo fade: `lv_anim_set_time(FLASH_MS)`, `lv_anim_path_ease_out`, sin playback ni repeat.
  - En `ready_cb`, restaurar exactamente `C_CARD` y `C_TX`.
  - Guardar el color del destello por objeto con `lv_anim_set_user_data` y leerlo en un `custom_exec_cb`.
  - Si `render_detail()` cambia de asset mientras hay un destello, restaurar `t_price` a `C_TX`: borrar su animación al principio de `render_detail`.

- [ ] **Step 2: Disparo en `main.cpp`.**
  - Agregar `static double g_flash_prev[cw::ASSET_COUNT];` (arranca en 0).
  - Agregar `static uint32_t g_flash_prices_at;`.
  - Agregar `check_price_flash()`, que se llama junto a `check_drop_alerts()`:
    - Sale si `!g_state.prices_at_ms` o si `prices_at_ms == g_flash_prices_at`.
    - Por asset con `price_ok`, si `g_cfg.flash_enabled`, hace `ui_flash_price(a, classify_move(g_flash_prev[a], price, g_cfg.flash_red_pct))`.
    - Siempre actualiza `g_flash_prev[a] = price`.
  - Va en una función aparte para que no quede detrás del `return` de `alert_drop_pct == 0`.
  - Llamarla con `if (!splash)`. Durante el splash igual actualizar `g_flash_prev` (o sea, llamarla siempre y saltear solo `ui_flash_price` si `splash`), así la primera ronda después del splash compara contra un precio de red real.

- [ ] **Step 3: Agregar una escena `flash` a `render_main.cpp`.** Llama a `ui_flash_price(BTC, MOVE_UP)`, `(ETH, MOVE_DOWN)` y `(SOL, MOVE_BIG_DOWN)`, más un `lv_timer_handler()`, para capturar el primer cuadro.

- [ ] **Step 4: Compilar y ver la captura**
Run: `pio run -e t4-s3 && test/render/build.sh && CW_SCENE=flash test/render/shoot.sh` (usar como se elija escena en `render_main.cpp`).
Expected: compila. En la captura las 3 tarjetas tienen un tinte leve verde, naranja y rojo, y los textos siguen legibles.

- [ ] **Step 5: Probar en el dispositivo**
Run: `pio run -e t4-s3 -t upload && pio device monitor`
Expected:
  - Unos 60 s después del primer `[PRICE]` las tarjetas destellan suave y se apagan en ~1,4 s.
  - En el primer round de red no hay destello.
  - Con `flash_enabled=false` (Task 6 o serial `{"cmd":"set","config":{"flash_enabled":false}}`) no hay destello.

- [ ] **Step 6: Commit**
```bash
git add src/ui.h src/ui.cpp src/main.cpp test/render/render_main.cpp
git commit -m "UI: subtle green/orange/red flash on each price update"
```

---

### Task 6: Configurador y documentación

**Files:**
- Modify: `configurator/index.html`, `README.md`

**Interfaces:**
- Consumes: los campos JSON de la Task 1.

- [ ] **Step 1: Configurador.** En *Preferences*:
  - Renombrar el label a `Price-drop alert` y dejar el select `alertDrop`.
  - Agregar `alertWindow`, con label `Alert window` y opciones `1, 2, 4, 6 (default), 12, 24` mostradas como `Last 6 h` y así.
  - Agregar `flashEnabled`, un checkbox con label `Flash on price updates`.
  - Agregar `flashRed`, con label `Red flash when a single update drops` y opciones `0.3`, `0.5 (default)`, `1`, `2` mostradas como `-0.5% or more`.
  - Cargarlos donde hoy se carga `alertDrop` (`cfg.alert_window_h ?? 6`, `cfg.flash_enabled ?? true`, `cfg.flash_red_pct ?? 0.5`). Si llega un valor fuera de la lista, agregar la opción, como hace `alertDrop`.
  - Mandarlos donde hoy se arma `alert_drop_pct` (`+value`, `checked`).
  - Deshabilitar `alertWindow` cuando `alertDrop` está en `0`, y `flashRed` cuando `flashEnabled` está desmarcado.

- [ ] **Step 2: Verificar a mano**
Run: `cd configurator && node start.mjs`, conectar el dispositivo, cambiar los cuatro valores, *Save to device*, recargar y *Connect* otra vez.
Expected: los valores persisten, y `get` por serial devuelve `alert_window_h`, `flash_enabled` y `flash_red_pct`.

- [ ] **Step 3: README.** Actualizar:
  - En *Features*, la alerta pasa a ser "falls N % below its high over the last 6 h (configurable)" y se suma el destello.
  - La fila `Price-drop alert (24h)` de la tabla de *Preferences*, más filas para la ventana y el destello.
  - En *Using the device*, la viñeta de la alerta (que diga "6 h high", sin "24 h") y una viñeta para el destello.
  - La tabla de config JSON, con las 3 filas nuevas.
  - La descripción de `test_alert`.
  - En *Repository layout*, sumar `price_signal.cpp` y `test_signal/`.

- [ ] **Step 4: Commit.** `README.md` ya tenía cambios del usuario sin commitear: **antes de `git add README.md` preguntar** si se incluyen en este commit.
```bash
git add configurator/index.html
git commit -m "Configurator: alert window and price flash settings"
```
