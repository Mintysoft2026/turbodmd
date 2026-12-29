# Other people's work in TurboDMD

The firmware files contain all of this. The full licence texts are in `turbodmd-vX.Y.Z-licences.txt`, which comes with every [release](https://github.com/Mintysoft2026/turbodmd/releases) and is made by `tools/licences.py`. The notices of the separate parts of ESP-IDF are on Espressif's own page, linked below. The exact versions are in `.github/workflows/release.yml`.

| Work | By | Licence |
|---|---|---|
| [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32) 3.0.7 | Espressif Systems and contributors | LGPL-2.1-or-later |
| [ESP-IDF](https://github.com/espressif/esp-idf) libraries that come with that core | Espressif Systems and others, [listed here](https://docs.espressif.com/projects/esp-idf/en/v5.1.4/esp32/COPYRIGHT.html) | Apache-2.0, with parts under BSD, MIT and similar licences. Espressif supplies the Wi-Fi and radio parts in compiled form only |
| [ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA) 3.1.3 | mrcodetastic | MIT |
| [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) 2.0.1 | Adafruit Industries | BSD |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) 1.17.4 | Adafruit Industries | MIT |
| [ArduinoJson](https://arduinojson.org/) 7.4.2 | Benoit Blanchon | MIT |
| [PubSubClient](https://github.com/knolleary/pubsubclient) 2.8 | Nick O'Leary | MIT |
| Press Start 2P font (as "Arcade") | The Press Start 2P Project Authors (CodeMan38) | SIL Open Font License 1.1 |
| Silkscreen font | The Silkscreen Project Authors (Jason Kottke) | SIL Open Font License 1.1 |
| VT323 font (as "Terminal") | The VT323 Project Authors (Peter Hull) | SIL Open Font License 1.1 |
| Root certificates in `roots.h` | Mozilla CA store | MPL-2.0 |

The font tables in `fonts.h` made from those three fonts stay under the SIL Open Font License.

The installer page also loads [ESP Web Tools](https://esphome.github.io/esp-web-tools/) (Apache-2.0) from its own address.

## Information from other services

Weather data by [Open-Meteo.com](https://open-meteo.com/) (CC BY 4.0). Football data provided by the Football-Data.org API. Their names, and any other product names mentioned, belong to their owners.
