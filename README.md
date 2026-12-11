# Crypto Wallet Leaf

Firmware para la **LilyGO T4-S3** (AMOLED 2,41", 600×450) que muestra el valor de tus
carteras de **BTC, ETH y SOL** en USD: valor total, valor por activo, distribución y
gráficos (24H / 7D / 30D). Lee la **cantidad on-chain de tus direcciones públicas cada
5 minutos** (configurable) y se configura desde una **app local** por USB.

| Inicio | Detalle | Distribución |
|---|---|---|
| ![](screenshots/1-inicio.png) | ![](screenshots/2-detalle-btc.png) | ![](screenshots/3-distribucion.png) |

Las capturas son de la UI real (`src/ui.cpp`) renderizada con LVGL 8.4 en el host
(`test/render/`), con precios reales de Binance y saldos de ejemplo.

## Cómo funciona

```
 Configurador (Chrome/Edge)  ──USB──▶  T4-S3
   WiFi + direcciones públicas          ├─ core 1: UI LVGL + protocolo serie
                                        └─ core 0: tarea de red
                                             ├─ saldos on-chain cada 5 min
                                             │    BTC → mempool.space
                                             │    ETH → ethereum-rpc.publicnode.com
                                             │    SOL → api.mainnet-beta.solana.com
                                             ├─ precios cada 60 s  (Binance)
                                             └─ gráficos cada 15 min (Binance klines)
```

- Solo direcciones **públicas**; nunca se piden claves privadas ni semillas.
- Hasta 4 direcciones por moneda (se suman). Etiqueta opcional ("Ledger", "Phantom"…).
- Los últimos saldos se guardan en flash y se muestran al arrancar, antes de la primera lectura.
- HTTPS verificado contra un conjunto fijo de CAs raíz (`src/root_cas.h`).
- Limitaciones: solo la moneda nativa (no tokens ERC-20/SPL, ni staking); las xpub no
  están soportadas (añade direcciones individuales).

## 1. Flashear el firmware

Requiere [PlatformIO](https://platformio.org/).

```bash
git clone https://github.com/kyberis/cryptotracker.git && cd cryptotracker
pio run -e t4-s3 -t upload
pio device monitor        # opcional: ver logs
```

Si no detecta la placa: mantén **BOOT**, pulsa **RST**, suelta BOOT y vuelve a subir.

Sin WiFi ni wallets, el dispositivo muestra la pantalla de "Configura el dispositivo".

## 2. Configurar con la app local

```bash
cd configurator
node start.mjs            # abre http://localhost:5177
```

(También puedes abrir `configurator/index.html` directamente en Chrome.)

1. Pulsa **Conectar por USB** y elige el puerto del ESP32-S3.
2. **WiFi**: pulsa *Buscar* para listar redes de 2,4 GHz y escribe la contraseña.
3. **Wallets**: pega tus direcciones BTC (`bc1…`, `1…`, `3…`), ETH (`0x…`) y SOL.
   *Comprobar* valida el checksum y consulta el saldo actual desde tu navegador.
4. **Preferencias**: frecuencia de lectura (5 min por defecto), orientación, zona horaria y brillo.
5. **Guardar en el dispositivo**. El panel de estado muestra WiFi, saldos por wallet,
   la última lectura y la cuenta atrás hasta la siguiente.

Requiere un navegador con **Web Serial** (Chrome, Edge, Brave u Opera de escritorio).

## Uso del dispositivo

- Desliza ← → entre **Inicio**, **Detalle** y **Distribución**.
- Toca una tarjeta de activo para abrir su detalle; en el detalle cambia BTC/ETH/SOL arriba.
- 24H / 7D / 30D cambian el rango del gráfico.
- Mantén pulsado el valor total para forzar la lectura de saldos.
- El pie de página indica hace cuánto se leyeron los saldos y cuándo será la próxima lectura.

## Desarrollo

```
src/
  main.cpp          arranque, bucle UI, brillo, batería, anti burn-in
  net.cpp           tarea de red: WiFi, saldos, precios, gráficos
  parse.cpp         parsers y formato (puro, testeado en host)
  config_model.cpp  configuración + formato JSON del protocolo (puro, testeado)
  storage.cpp       persistencia NVS
  serial_cmd.cpp    protocolo USB con el configurador
  ui.cpp            interfaz LVGL 8 (sin dependencias de Arduino)
configurator/       app local (index.html + start.mjs, sin dependencias)
test/               tests Unity (pio test -e native) y arnés de capturas
```

- Tests: `pio test -e native`
- Capturas: `LVGL=<lvgl v8.4.0> ARDUINOJSON=<ArduinoJson/src> test/render/build.sh && test/render/shoot.sh`
- Raíces TLS: `pip install certifi && python3 scripts/gen_root_cas.py`

La librería LilyGo-AMOLED-Series está fijada en **v1.2.4** (última con LVGL 8.4; `master`
ya usa LVGL 9).
