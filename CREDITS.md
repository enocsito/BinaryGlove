# Credits, Data Sources & Open-Source Libraries

## Original Project & Inspiration

- **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)** — created by **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)).
  BinaryGlove builds upon the conceptual architecture of Gloveraille's open-source DIY Braille Bluetooth glove and its foundational Braille cell decoding on ESP32, extending it with:
  - Migration to **ESP32-S3 N16R8** with adaptive 12-channel capacitive touch sensing (no finger GND return).
  - Full **Spanish Braille** support (`ñ`, `áéíóúü`, Caps Lock, smart punctuation, and continuous backspace).
  - **On-device TinyML (`int8`) neural word prediction** with persistent personal learning in **SPIFFS** and asymmetric accent tolerance.
  - **Offline Spanish speech synthesis** over **I2S (`MAX98357A`)** + **eSpeak NG** with a Newlib Latin-1 `wctype` patch.

## Training Datasets

- **[wordfreq 3.1.1](https://github.com/rspeer/wordfreq)**, by Robyn Speer and contributors.
  Used to select the 5,000-word Spanish base vocabulary (filtering anglicisms, synthetic test names, and common unaccented typos). Frequency data is redistributed under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Original attributions are listed in the [wordfreq README](https://github.com/rspeer/wordfreq#license), including [Google Books Ngram Viewer](https://books.google.com/ngrams), the [Leeds Internet Corpus](http://corpus.leeds.ac.uk/list.html), [Wikipedia](https://www.wikipedia.org/), [ParaCrawl](https://paracrawl.eu/), [OpenSubtitles](https://www.opensubtitles.org/) via OPUS, and the [SUBTLEX](https://crr.ugent.be/programs-data/subtitle-frequencies) datasets by Marc Brysbaert et al.
- **[Tatoeba](https://tatoeba.org/en/downloads)**, Spanish sentences contributed by the Tatoeba community ([Spanish detailed export](https://downloads.tatoeba.org/exports/per_language/spa/spa_sentences_detailed.tsv.bz2)), licensed under [CC BY 2.0 France](https://creativecommons.org/licenses/by/2.0/fr/).
  [`training/generar_modelo.py`](training/generar_modelo.py) cleans the corpus, trains the 3-word-context Neural Probabilistic Language Model (NPLM with weight tying) in PyTorch, and exports `int8`-quantized weights to [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h), embedding the dataset SHA-256 hash and test metrics in the generated header.

## Libraries & Frameworks

- **[arduino-esp32](https://github.com/espressif/arduino-esp32)** (Espressif Systems `3.3.12`) — includes `SPIFFS` for persisting the personal learning profile in Flash.
- **[HijelHID_BLEKeyboard](https://github.com/HijelHub/HijelHID_BLEKeyboard)** (`0.6.0`) — Bluetooth Low Energy HID keyboard profile.
- **[NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino)** (`2.5.2`) — lightweight BLE stack for ESP32.
- **[BackgroundAudio](https://github.com/earlephilhower/BackgroundAudio)** (`1.4.4`) — non-blocking I2S playback integrated with **[eSpeak NG](https://github.com/espeak-ng/espeak-ng)**.
- **[PyTorch](https://pytorch.org/)** — offline training and quantization pipeline.
