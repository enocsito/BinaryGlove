<div align="center">

[English](README.md) · **Español**

# BinaryGlove

**Guante Braille inteligente con teclado BLE HID, predictor neuronal TinyML (`int8`) y síntesis de voz offline en español para ESP32-S3**

[![MCU](https://img.shields.io/badge/MCU-ESP32--S3%20N16R8-1E3A5F?style=flat-square&logo=espressif&logoColor=white)](#hardware-y-pinout)
[![TinyML](https://img.shields.io/badge/TinyML-NPLM%20int8%20(403.7%20KB)-0D9488?style=flat-square)](#modelo-neuronal-tinyml-y-resultados)
[![BLE HID](https://img.shields.io/badge/Conectividad-Bluetooth%20LE%20HID-2563EB?style=flat-square&logo=bluetooth&logoColor=white)](#características-principales)
[![Audio](https://img.shields.io/badge/Voz%20Offline-I2S%20MAX98357A%20%2B%20eSpeak%20NG-7C3AED?style=flat-square)](#arquitectura-del-sistema)
[![Base](https://img.shields.io/badge/Basado%20en-Gloveraille-475569?style=flat-square&logo=github)](https://github.com/NaitMalekYoussef/Gloveraille)

[Características](#características-principales) ·
[Arquitectura](#arquitectura-del-sistema) ·
[Hardware y Pinout](#hardware-y-pinout) ·
[TinyML y Resultados](#modelo-neuronal-tinyml-y-resultados) ·
[Instalación](#instalación-y-carga-del-firmware) ·
[Créditos](#créditos-y-atribuciones)

</div>

---

## Descripción general

**BinaryGlove** es un guante de tecnología asistiva 100 % autónomo basado en la **ESP32-S3** que permite escribir en **Braille en español** sobre cualquier computadora, tableta o teléfono mediante **Bluetooth Low Energy (BLE HID)** sin instalar software adicional.

A diferencia de un teclado Braille convencional, todo el procesamiento inteligente ocurre **localmente dentro de la ESP32-S3 sin conexión a internet**:

- **Predicción y autocompletado neuronal (`TinyML int8`)** con ventana de contexto de 3 palabras y vocabulario limpio de 5 000 palabras en español.
- **Aprendizaje personalizado persistente en Flash (`SPIFFS`)** que memoriza el vocabulario propio del usuario (incluyendo palabras fuera de vocabulario y bigramas frecuentes).
- **Retroalimentación por voz offline en español** a través de un amplificador I2S **MAX98357A** y **eSpeak NG** (anuncia sugerencias, eco de palabras y relectura de frase).
- **Detección táctil capacitiva adaptativa** en 12 canales independientes (el pulgar actúa como selector sin necesidad de retorno a GND en los dedos), estable tanto por USB como con batería Li-ion 18650.

> **Crédito al proyecto original:** BinaryGlove está inspirado y construido sobre la base del proyecto de código abierto **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)** creado por **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)). Consulta la sección de [Créditos y atribuciones](#créditos-y-atribuciones) para más detalles.

---

## Características principales

| Módulo | Capacidades |
|---|---|
| **Entrada Braille en español** | Alfabeto completo (`a–z`, `ñ`, `áéíóúü`), números (`0–9`), signos de puntuación, **Bloq Mayús**, borrado continuo y puntuación inteligente (elimina espacio sobrante antes de `.,?!:;`). |
| **Sensado táctil adaptativo** | 12 canales capacitivos con filtro de mediana de 3 muestras, calibración inicial (16 lecturas), histéresis dinámica, antirrebote de `25 ms`, seguimiento lento de línea base y recalibración manual sin PC (`GPIO12 + GPIO14` durante `3 s`). |
| **Predictor TinyML (`int8`)** | Red neuronal probabilística de lenguaje (NPLM, `375 048` parámetros) cuantizada a `int8` (`403.7 KB` en Flash), tolerancia asimétrica a tildes (autocorrección UTF-8 al aceptar), protección anti-bucles y latencia media de `30.76 ms`. |
| **Aprendizaje local (SPIFFS)** | Guarda automáticamente en `/perfil_usuario.bin` (con cabecera `"BGLV"` y checksum FNV-1a de 32 bits) unigramas dispersos, hasta `256` bigramas personales (LRU) y `64` palabras OOV (sugeridas tras ≥ 2 usos). |
| **Voz offline I2S** | Síntesis no bloqueante en español (`voice_es`) con **eSpeak NG** sobre **MAX98357A**, incluyendo parche `wctype` Latin-1 para pronunciar correctamente `áéíóúüñ`, eco de palabra al escribir y relectura de frase actual. |
| **Teclado BLE HID** | Emparejamiento directo como **`BinaryGlove`** (distribución *Español Latinoamérica*) usando `NimBLE` + `HijelHID_BLEKeyboard`. |

---

## Arquitectura del sistema

### Arquitectura general de hardware y firmware

<p align="center">
  <img src="docs/assets/es/arquitectura_sistema.png" alt="Arquitectura del sistema BinaryGlove en ESP32-S3" width="100%">
</p>

### Diagrama de bloques funcionales y alimentación

<p align="center">
  <img src="docs/assets/es/diagrama_bloques.svg" alt="Diagrama general de bloques de BinaryGlove" width="100%">
</p>

---

## Hardware y pinout

### Lista de componentes (BOM)

- **Microcontrolador:** ESP32-S3 DevKit N16R8 (`16 MB` Flash / `8 MB` OPI PSRAM)
- **Audio I2S:** Amplificador clase D **MAX98357A** + bocina de `4–8 Ω` (`1 W`, conectada entre `SPK+` y `SPK−`, nunca a `GND`)
- **Alimentación autónoma:** Batería Li-ion **18650** (`3.7 V`) + módulo cargador/protección **TP4056** (USB-C) + interruptor deslizante ON/OFF + elevador DC-DC **MT3608** regulado a `5 V`
- **Interfaz táctil:** Guante de mano derecha con 12 contactos conductivos (puntas, centros y bases de índice, medio, anular y meñique; pulgar descubierto)

### Mapa visual de pines y conexiones

<p align="center">
  <img src="docs/assets/es/pinout_guante.png" alt="Pinout del guante BinaryGlove y amplificador MAX98357A" width="92%">
</p>

> También disponible como vista vectorial interactiva en [`docs/pinout_guante.html`](docs/pinout_guante.html).

### Plano técnico del prototipo

<p align="center">
  <img src="docs/assets/es/plano_tecnico_guante.svg" alt="Plano técnico del guante BinaryGlove" width="100%">
</p>

### Tabla de asignación de GPIO

Sosteniendo la mano derecha en horizontal (palma hacia ti, dedos apuntando a la izquierda):

| Función | GPIO | Ubicación física |
|---|---:|---|
| Puntos Braille **1, 2 y 3** | `1`, `5`, `9` | Puntas: índice, medio y anular |
| Puntos Braille **4, 5 y 6** | `2`, `6`, `10` | Centro: índice, medio y anular |
| Confirmar letra / Espacio (sin puntos) | `4` | Base del índice |
| Alternar **Bloq Mayús** | `2` + `10` → `4` | Marcar puntos 4 y 6, luego confirmar |
| Confirmar número / Borrar (mantener para borrado continuo) | `7` | Base del medio |
| Editar combinación pendiente / Enter (sin puntos) | `11` | Base del anular |
| Pedir o recorrer hasta 3 sugerencias | `12` | Punta del meñique |
| Aceptar sugerencia actual | `13` | Centro del meñique |
| Descartar sugerencia / Silenciar voz / Releer frase | `14` | Base del meñique |
| Guardar perfil en SPIFFS y recalibrar sensores (mantener `3 s`) | `12` + `14` | Punta + base del meñique |
| Bus I2S MAX98357A (`BCLK`, `LRC/WS`, `DIN`) | `16`, `17`, `18` | Salida de audio digital |

---

## Modelo neuronal TinyML y resultados

El predictor embebido en [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h) es una **red neuronal probabilística de lenguaje (NPLM)** entrenada en PyTorch sobre **399 541 oraciones limpias en español de Tatoeba** (`92 %` entrenamiento / `4 %` validación / `4 %` prueba, semilla `42`) y cuantizada simétricamente por fila a **`int8`**:

```text
Contexto [w_{t-3}, w_{t-2}, w_{t-1}]
  └─► Embeddings compartidos (5 000 × 64, weight tying) ──► Concat (192)
        └─► Linear(192 → 192) → LayerNorm → SiLU
              └─► Linear(192 → 64) → LayerNorm
                    └─► Cuantización dinámica h2 (int16) × Embeddings (int8) + sesgo ──► Top-3
```

### Impacto de la cuantización `float32` → `int8`

<p align="center">
  <img src="docs/assets/es/tinyml_cuantizacion.png" alt="Impacto de la cuantización simétrica int8 en ESP32-S3" width="95%">
</p>

| Métrica (predicción sin prefijo, 5 000 clases) | `float32` (PC) | `int8` (ESP32-S3) | Diferencia |
|---|---:|---:|---:|
| Tamaño de pesos en Flash | `1 465.0 KB` | **`403.7 KB`** | **3.63× menor (−72.4 %)** |
| Perplejidad | `77.71` | **`77.73`** | `+0.02` (+0.026 %) |
| Exactitud Top-1 | `18.47 %` | **`18.48 %`** | `+0.01 pp` |
| Exactitud Top-3 | `32.17 %` | **`32.15 %`** | `−0.02 pp` |

### Validación experimental en hardware real (ESP32-S3)

<p align="center">
  <img src="docs/assets/es/resultados_hardware.png" alt="Validación experimental de BinaryGlove en hardware ESP32-S3" width="100%">
</p>

En prueba pareada de 8 frases en español (`260–261` caracteres) ejecutada directamente sobre la ESP32-S3:
- **Reducción de esfuerzo motriz:** de `1 288` a **`607` toques capacitivos** (**−52.9 %**; de `4.95` a `2.33` toques/carácter).
- **Ahorro de pulsaciones (KSR):** **`68.3 %`** de caracteres completados por el predictor.
- **Velocidad de escritura:** de `3.71 WPM` a **`10.44 WPM`** (**2.80× más rápido**, −64.3 % de tiempo).
- **Latencia de inferencia TinyML:** **`30.76 ms`** media con prefijo (`67.45 ms` máx. en sesión; `69.48 ms` sin prefijo), muy por debajo del umbral interactivo de `150 ms`.

---

## Estructura del repositorio

```text
BinaryGlove/
├── README.md                          # Documentación principal (Inglés)
├── README.es.md                       # Documentación en español
├── CREDITS.md                         # Créditos, licencias de corpus y bibliotecas
├── firmware/
│   ├── BinaryGlove/                   # Sketch principal de Arduino (compilar carpeta completa)
│   │   ├── BinaryGlove.ino            # Punto de entrada: BLE HID, touch adaptativo, voz, SPIFFS y telemetría
│   │   ├── functions.ino              # Decodificador Braille español, Bloq Mayús y puntuación
│   │   ├── VERSION_3_VOZ_BG.ino       # Síntesis de voz offline I2S (MAX98357A + eSpeak NG)
│   │   ├── Predictor.h                # Interfaz del motor TinyML y perfil de usuario
│   │   ├── Predictor.cpp              # Inferencia int8 (dotInt16Int8), tolerancia a tildes y aprendizaje local
│   │   └── modelo_es.h                # Pesos cuantizados y vocabulario de 5 000 palabras (autogenerado)
│   └── Prueba_Hardware/
│       └── Prueba_Hardware.ino        # Sketch de diagnóstico (soldaduras, cortos, I2S, Flash, PSRAM, SPIFFS)
├── training/
│   ├── generar_modelo.py              # Pipeline en PyTorch para entrenar, evaluar y exportar modelo_es.h
│   └── requirements.txt               # Dependencias de Python
└── docs/
    ├── glove_pinout.html              # Esquema vectorial interactivo de pinout (Inglés)
    ├── pinout_guante.html             # Esquema vectorial interactivo de pinout (Español)
    └── assets/                        # Diagramas técnicos y gráficas de evaluación (EN + es/)
```

---

## Instalación y carga del firmware

### 1. Requisitos en Arduino IDE

1. En el **Gestor de placas**, instala **`esp32` by Espressif Systems `3.3.12`**.
2. Selecciona la placa **ESP32S3 Dev Module** (N16R8) con los siguientes parámetros:
   - **Flash Size:** `16MB`
   - **PSRAM:** `OPI PSRAM`
   - **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)` *(el binario compilado ocupa ~2.18 MB, ≈ 72.7 % de `app0`)*
   - **USB CDC On Boot:** `Enabled` *(si usas el puerto USB nativo para el Monitor Serie)*
3. En el **Gestor de bibliotecas**, instala:
   - **`HijelHID_BLEKeyboard`** `0.6.0`
   - **`NimBLE-Arduino`** `2.5.2`
   - **`BackgroundAudio`** `1.4.4`
   *(SPIFFS viene incluido en el core de ESP32.)*

### 2. Diagnóstico inicial del hardware (opcional)

Antes de cargar el firmware principal, puedes flashear [`firmware/Prueba_Hardware/Prueba_Hardware.ino`](firmware/Prueba_Hardware/Prueba_Hardware.ino) para verificar los 12 pads táctiles, descartar cortos entre pines vecinos y probar el bus I2S, la Flash, la PSRAM y SPIFFS.

### 3. Carga del firmware principal y emparejamiento

1. Abre [`firmware/BinaryGlove/BinaryGlove.ino`](firmware/BinaryGlove/BinaryGlove.ino) en Arduino IDE manteniendo todos los archivos de `firmware/BinaryGlove/` en la misma carpeta.
2. Compila y carga en la ESP32-S3.
3. Empareja el dispositivo Bluetooth **`BinaryGlove`** desde tu PC, tableta o teléfono.
4. Selecciona la distribución de teclado **Español (Latinoamérica)** en el dispositivo receptor para que `ñ` y signos coincidan correctamente.

> **Nota de inicialización:** En `setup()`, BLE se inicializa antes que I2S/eSpeak NG y SPIFFS para reservar SRAM interna contigua y evitar fragmentación de memoria.

---

## Comandos del Monitor Serie (`115200 baud`)

| Comando | Acción |
|---|---|
| `t` | Ejecuta una prueba de voz offline («hola»). |
| `s` | Muestra hasta las 15 palabras más aprendidas del perfil personal en SPIFFS. |
| `r` | Reinicia el perfil personal almacenado en SPIFFS. |
| `v` | Imprime las lecturas táctiles filtradas actuales (`valor / base`) de los 12 pines. |
| `c` | Recalibra al instante las líneas base táctiles. |
| `e` | Activa o desactiva el eco de voz al finalizar cada palabra manual (activo por defecto). |
| `m` / `M` | Muestra (`m`) o reinicia (`M`) las métricas de sesión (toques, sugerencias, latencia TinyML y ahorro KSR %). |

---

## Reentrenamiento del modelo TinyML

Si deseas reentrenar o modificar el vocabulario/hiperparámetros y regenerar [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h):

```bash
pip install -r training/requirements.txt
python training/generar_modelo.py --epocas 8
```

El script descarga automáticamente el corpus español de Tatoeba si no existe en `training/` (o acepta `--corpus RUTA` para un archivo local), evalúa `float32` vs `int8` y sobrescribe `firmware/BinaryGlove/modelo_es.h`.

---

## Créditos y atribuciones

- **Proyecto base:** Este repositorio toma como referencia e inspiración directa a **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)**, creado por **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)). Agradecemos enormemente su trabajo pionero en tecnología asistiva de código abierto para escritura Braille mediante guante Bluetooth.
- **Datos y bibliotecas:** El entrenamiento utiliza frecuencias de **[wordfreq](https://github.com/rspeer/wordfreq)** (`CC BY-SA 4.0`) y oraciones en español de **[Tatoeba](https://tatoeba.org/en/downloads)** (`CC BY 2.0 Francia`), junto con **NimBLE-Arduino**, **HijelHID_BLEKeyboard** y **BackgroundAudio / eSpeak NG**. Consulta el detalle completo de licencias en [`CREDITS.md`](CREDITS.md).
