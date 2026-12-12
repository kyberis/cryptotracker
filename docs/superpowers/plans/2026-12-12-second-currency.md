# Segunda moneda junto al total — Plan de implementación

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Mostrar el valor total del portafolio también en una segunda moneda configurable, en letra más chica, al lado del total en la moneda principal.

**Architecture:** Nuevo campo de config `currency2`. `net.cpp` trae una segunda cotización (`fx2`) en cada ronda de precios con el mismo mecanismo que `fx`, y la guarda en flash para el arranque instantáneo. `ui.cpp` pone el total y una etiqueta chica en una fila.

**Tech Stack:** C++17, Arduino-ESP32, LVGL 8.4, ArduinoJson 7, Unity, configurador HTML/JS.

**Spec:** Pedido del usuario, textual: "quiero ademas que al lado del valor total del portafolio en la moneda configurada, aparezca en mas pequeno el valor en otra moneda, una segunda moneda configurable, ahora esta usd, la otra seria euro".

## Global Constraints

- `currency2` en JSON: un código de `fiat_code` (`USD EUR GBP ARS BRL MXN COP`) o `""` (apagada). Por defecto `"EUR"`. En el struct es `uint8_t currency2`, con `CW_CURRENCY2_OFF = 255`.
- La segunda moneda se oculta si:
  - está apagada,
  - es igual a la moneda que se está mostrando (incluido el caso de USD como fallback mientras falta `fx`),
  - todavía no hay `fx2`,
  - o el total se muestra como `--`.
- Formato: `fmt_money` con el prefijo de la moneda 2. 0 decimales desde 100, 2 debajo de 100, y la forma compacta (`M`) que ya aplica `fmt_money`. Fuente `FS(20)`, color `C_TX2`, alineada a la base del total.
- Las fuentes son solo ASCII: el euro se muestra como `EUR 54,468` (`fiat_prefix`).
- Un cambio de schema actualiza juntos `CwConfig`, `config_apply_json`, `config_to_json`, `test_config` y el configurador.
- `README.md` sigue sin commitearse (tiene cambios previos del usuario).

## Review Focus

1. **`currency` == `currency2`.** Se oculta la segunda, sin duplicar el mismo valor. Lo resuelve la lógica de visibilidad de la Task 2.
2. **Se cambia `currency2` en la app web.** `fx2_ok = false` hasta que llegue la nueva cotización; nunca un número convertido con la tasa vieja (Task 2, `net_task`).
3. **Arranque sin WiFi.** `fx2` se restaura de flash solo si `fx2c` coincide con `currency2` (Task 2).
4. **Totales enormes en ARS/COP en vertical (450 px).** Total + segunda deben caber. Se verifica con render vertical y `CW_CUR=ARS` (Task 2).
5. **`currency2: ""` apaga la segunda moneda, y un código inválido se rechaza.** Test en la Task 1.

---

### Task 1: Campo `currency2`

**Files:** Modify `src/config_model.h`, `src/config_model.cpp`. Test: `test/test_config/test_main.cpp`.

**Interfaces:** Produces `CwConfig::currency2` (`uint8_t`, `cw::Fiat` o `CW_CURRENCY2_OFF`).

- [ ] Test `test_currency2`:
  - el valor por defecto es `EUR`;
  - `{"currency2":"USD"}` da `USD`;
  - `{"currency2":""}` da `CW_CURRENCY2_OFF`, y `get` devuelve `""`;
  - `{"currency2":"XXX"}` falla y no cambia nada.
- [ ] Correrlo (`pio test -e native -f test_config`) y confirmar que falla por compilación.
- [ ] Implementar.
- [ ] Correrlo y confirmar que pasa.
- [ ] Commit.

### Task 2: `fx2` + etiqueta en el dashboard

**Files:** Modify `src/state.h`, `src/net.cpp`, `src/ui.cpp`, `src/serial_cmd.cpp`.

**Interfaces:** Consumes `currency2` (Task 1). Produces `PortfolioState::fx2` (`double`, moneda 2 por USD) y `fx2_ok` (`bool`); `status` suma `currency2` y `fx2` (0 si no se conoce).

- [ ] `net.cpp`:
  - Extraer `static bool fetch_fx(Fiat f, bool tls, double &out)` de `round_fx`. Para USD da `out = 1` sin pedir nada.
  - `round_fx` llena `fx` y además `fx2` si `currency2 != OFF`.
  - `save_prices` y `restore_prices` guardan y restauran `fx2`/`fx2c` igual que `fx`/`fxc`.
  - En `net_task`, si `old.currency2 != cfg.currency2`, poner `fx2_ok = false` y publicar.
- [ ] `ui.cpp`:
  - Meter `d_total` y una etiqueta nueva `d_total2` en una fila flex (`LV_FLEX_ALIGN_START`, alineadas a la base, gap 12).
  - `d_total` sigue siendo clickeable con long-press.
  - En `render_dashboard`, mostrar u ocultar `d_total2` según Global Constraints.
- [ ] Verificar:
  - `pio run -e t4-s3` termina en SUCCESS;
  - render de `dash` en horizontal y vertical con USD y con `CW_CUR=ARS:1450`: el total y la segunda moneda se leen sin superponerse.
- [ ] Commit.

### Task 3: Configurador + docs + deploy

**Files:** Modify `configurator/index.html`, `README.md` (sin commitear).

- [ ] Select `currency2` con label `Second currency (next to total)`: `Off` (valor `""`) más las 7 monedas. Se carga con `cfg.currency2 ?? 'EUR'` y se manda en save.
- [ ] Verificar: `node --check` sobre el script, y `set`/`get` por serial con `currency2`.
- [ ] README: fila en *Preferences*, campo JSON, `status` (`currency2`, `fx2`) y *Features*.
- [ ] `pio run -e t4-s3 -t upload`, y verificar en el log serial que no hay `[FX] … failed`.
- [ ] Commit (sin `README.md`).
