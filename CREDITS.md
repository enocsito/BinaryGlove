# Créditos, fuentes de datos y bibliotecas

## Proyecto base e inspiración

- **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)** — creado por **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)).
  BinaryGlove toma como punto de partida la arquitectura conceptual del guante Braille Bluetooth de Gloveraille y su decodificación base de celdas Braille sobre ESP32, extendiéndolo con:
  - Migración a **ESP32-S3 N16R8** con sensado táctil capacitivo adaptativo en 12 canales (sin retorno GND en los dedos).
  - Soporte completo para **Braille en español** (`ñ`, `áéíóúü`, Bloq Mayús, puntuación inteligente y borrado continuo).
  - **Predictor neuronal TinyML (`int8`)** con aprendizaje personalizado local en **SPIFFS** y tolerancia asimétrica a tildes.
  - **Síntesis de voz offline en español** mediante **I2S (`MAX98357A`)** + **eSpeak NG** con parche `wctype` para el bloque Latin-1.

## Datos utilizados para entrenar el modelo TinyML

- **[wordfreq 3.1.1](https://github.com/rspeer/wordfreq)**, de Robyn Speer y colaboradores.
  Utilizado para seleccionar el vocabulario base de 5 000 palabras en español (filtrando anglicismos, nombres artificiales de prueba y errores frecuentes sin tilde). Los datos de frecuencia se redistribuyen bajo licencia [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Las atribuciones originales se detallan en el [README de wordfreq](https://github.com/rspeer/wordfreq#license), e incluyen [Google Books Ngram Viewer](https://books.google.com/ngrams), [Leeds Internet Corpus](http://corpus.leeds.ac.uk/list.html), [Wikipedia](https://www.wikipedia.org/), [ParaCrawl](https://paracrawl.eu/), [OpenSubtitles](https://www.opensubtitles.org/) vía OPUS y los repertorios [SUBTLEX](https://crr.ugent.be/programs-data/subtitle-frequencies) de Marc Brysbaert y colaboradores.
- **[Tatoeba](https://tatoeba.org/en/downloads)**, corpus de oraciones en español aportadas por sus colaboradores ([exportación detallada en español](https://downloads.tatoeba.org/exports/per_language/spa/spa_sentences_detailed.tsv.bz2)), publicado bajo licencia [CC BY 2.0 Francia](https://creativecommons.org/licenses/by/2.0/fr/).
  El script [`training/generar_modelo.py`](training/generar_modelo.py) filtra el corpus, entrena la red neuronal probabilística de lenguaje (NPLM de 3 palabras de contexto con *weight tying*) en PyTorch y exporta los pesos cuantizados a `int8` en [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h), registrando en su cabecera la huella SHA-256 de la exportación utilizada y las métricas de evaluación.

## Bibliotecas y frameworks

- **[arduino-esp32](https://github.com/espressif/arduino-esp32)** (Espressif Systems `3.3.12`) — incluye `SPIFFS` para persistencia del perfil personal en Flash.
- **[HijelHID_BLEKeyboard](https://github.com/HijelHub/HijelHID_BLEKeyboard)** (`0.6.0`) — perfil de teclado Bluetooth LE HID.
- **[NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino)** (`2.5.2`) — pila Bluetooth Low Energy ligera.
- **[BackgroundAudio](https://github.com/earlephilhower/BackgroundAudio)** (`1.4.4`) — reproducción I2S no bloqueante integrada con **[eSpeak NG](https://github.com/espeak-ng/espeak-ng)**.
- **[PyTorch](https://pytorch.org/)** — entrenamiento y cuantización offline del modelo neuronal.
