#include <BackgroundAudioSpeech.h>
#include <ESP32I2SAudio.h>
#include <SPIFFS.h>
#include <libespeak-ng/voice/es.h>

// Prueba de hardware y soldaduras para Binary Glove (ESP32-S3 N16R8)
// Verifica: 12 pines táctiles (sin GND), posibles puentes/cortos,
// MAX98357A por I2S (16, 17, 18), Flash 16MB, OPI PSRAM 8MB y SPIFFS.

struct InfoPin {
  uint8_t gpio;
  const char* dedo;
  const char* funcion;
  const char* voz;
};

constexpr InfoPin PINES[] = {
    {1,  "Indice",  "P6  - Punto 1",        "uno"},
    {2,  "Indice",  "P9  - Punto 4",        "dos"},
    {4,  "Indice",  "P3  - Confirmar letra","cuatro"},
    {5,  "Medio",   "P7  - Punto 2",        "cinco"},
    {6,  "Medio",   "P10 - Punto 5",        "seis"},
    {7,  "Medio",   "P4  - Numero / Borrar","siete"},
    {9,  "Anular",  "P8  - Punto 3",        "nueve"},
    {10, "Anular",  "P11 - Punto 6",        "diez"},
    {11, "Anular",  "P5  - Editar / Enter", "once"},
    {12, "Menique", "P0  - Sugerencia",     "doce"},
    {13, "Menique", "P1  - Aceptar",        "trece"},
    {14, "Menique", "P2  - Descartar",      "catorce"},
};

constexpr size_t NUM_PINES = sizeof(PINES) / sizeof(PINES[0]);
constexpr uint32_t UMBRAL_TOQUE = 125000;
constexpr uint32_t REBOTE_MS = 25;

ESP32I2SAudio audio(16, 17, 18);  // BCLK=16, LRC=17, DIN=18
BackgroundAudioSpeech voz(audio);

struct EstadoPin {
  bool lectura = false;
  bool estable = false;
  bool probado = false;
  uint32_t cambioMs = 0;
  uint32_t base = 0;
};

EstadoPin estados[NUM_PINES];
bool vozLista = false;
const char* frasePendiente = nullptr;
bool monitorContinuo = false;
uint32_t ultimoMonitorMs = 0;

void decir(const char* frase) {
  frasePendiente = frase;
}

void atenderVoz() {
  if (vozLista && frasePendiente && voz.done() && voz.speak(frasePendiente) != 0) {
    frasePendiente = nullptr;
  }
}

size_t contarProbados() {
  size_t n = 0;
  for (size_t i = 0; i < NUM_PINES; ++i) {
    if (estados[i].probado) ++n;
  }
  return n;
}

void imprimirInfoPlaca() {
  Serial.println("\n================ DIAGNOSTICO ESP32-S3 ================");
  Serial.printf("Flash detectada : %.2f MB\n", ESP.getFlashChipSize() / (1024.0f * 1024.0f));
  if (psramFound()) {
    Serial.printf("PSRAM detectada : %.2f MB (libre: %.2f MB)\n",
                  ESP.getPsramSize() / (1024.0f * 1024.0f),
                  ESP.getFreePsram() / (1024.0f * 1024.0f));
  } else {
    Serial.println("PSRAM detectada : NO (revisa Herramientas -> PSRAM -> OPI PSRAM)");
  }

  if (SPIFFS.begin(true)) {
    Serial.printf("SPIFFS          : OK (total %u KB, usado %u KB)\n",
                  static_cast<unsigned>(SPIFFS.totalBytes() / 1024),
                  static_cast<unsigned>(SPIFFS.usedBytes() / 1024));
  } else {
    Serial.println("SPIFFS          : ERROR (revisa Partition Scheme -> Huge APP 3MB/1MB SPIFFS)");
  }

  Serial.printf("Audio MAX98357A : %s (BCLK=16, LRC=17, DIN=18)\n",
                vozLista ? "OK" : "ERROR al iniciar");
  Serial.printf("Progreso tactil : %u/%u pines verificados\n",
                static_cast<unsigned>(contarProbados()),
                static_cast<unsigned>(NUM_PINES));
  Serial.println("Comandos Serial : v=ver valores, m=monitor continuo, a=audio, i=info, r=reiniciar lista");
  Serial.println("======================================================\n");
}

void medirBaselines() {
  Serial.println("Midiendo reposo de los 12 pines (no toques los sensores)...");
  bool algunaAlerta = false;
  for (size_t i = 0; i < NUM_PINES; ++i) {
    uint64_t suma = 0;
    for (int s = 0; s < 5; ++s) {
      suma += touchRead(PINES[i].gpio);
      delay(5);
    }
    estados[i].base = static_cast<uint32_t>(suma / 5);

    const char* alerta = "OK";
    if (estados[i].base >= UMBRAL_TOQUE) {
      alerta = "ALERTA: ya supera umbral (posible corto o contacto)";
      algunaAlerta = true;
    } else if (estados[i].base < 5000) {
      alerta = "ALERTA: lectura muy baja (revisa soldadura/pin)";
      algunaAlerta = true;
    }
    Serial.printf("  GPIO %2u | %-7s | %-21s | reposo=%7lu | %s\n",
                  PINES[i].gpio, PINES[i].dedo, PINES[i].funcion,
                  static_cast<unsigned long>(estados[i].base), alerta);
  }
  if (!algunaAlerta) {
    Serial.println("Reposo OK en los 12 pines. Toca cada sensor uno por uno.");
  }
}

void imprimirLecturasCrudas() {
  Serial.print("VALORES: ");
  for (size_t i = 0; i < NUM_PINES; ++i) {
    const uint32_t val = touchRead(PINES[i].gpio);
    Serial.printf("G%u=%lu%s ", PINES[i].gpio, static_cast<unsigned long>(val),
                  val >= UMBRAL_TOQUE ? "*" : "");
  }
  Serial.println();
}

void imprimirFaltantes() {
  Serial.print("Faltan por probar: ");
  bool alguno = false;
  for (size_t i = 0; i < NUM_PINES; ++i) {
    if (!estados[i].probado) {
      if (alguno) Serial.print(", ");
      Serial.printf("GPIO%u(%s)", PINES[i].gpio, PINES[i].dedo);
      alguno = true;
    }
  }
  if (!alguno) Serial.print("NINGUNO - TODOS LOS 12 PINES OK!");
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(1200);

  voz.setVoice(voice_es);
  voz.setGain(0.5f);
  vozLista = voz.begin();

  imprimirInfoPlaca();
  medirBaselines();
  decir("Prueba de hardware lista");
}

void loop() {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c == 'v') {
      imprimirLecturasCrudas();
    } else if (c == 'm') {
      monitorContinuo = !monitorContinuo;
      Serial.printf("Monitor continuo: %s\n", monitorContinuo ? "ACTIVADO" : "DESACTIVADO");
    } else if (c == 'a') {
      Serial.println("Reproduciendo prueba de audio...");
      decir("Audio funcionando correctamente");
    } else if (c == 'i') {
      imprimirInfoPlaca();
      imprimirFaltantes();
    } else if (c == 'r') {
      for (size_t i = 0; i < NUM_PINES; ++i) estados[i].probado = false;
      Serial.println("Lista de pines probados reiniciada (0/12).");
      medirBaselines();
    }
  }

  const uint32_t ahora = millis();
  int activosAhora = 0;
  int nuevoToque = -1;

  for (size_t i = 0; i < NUM_PINES; ++i) {
    const uint32_t val = touchRead(PINES[i].gpio);
    const bool contacto = val >= UMBRAL_TOQUE;
    EstadoPin& st = estados[i];

    if (contacto != st.lectura) {
      st.lectura = contacto;
      st.cambioMs = ahora;
    }
    if (contacto != st.estable && (ahora - st.cambioMs) >= REBOTE_MS) {
      st.estable = contacto;
      if (contacto) {
        st.probado = true;
        nuevoToque = static_cast<int>(i);
        const size_t total = contarProbados();
        Serial.printf("[TOQUE] GPIO %2u | %-7s | %-21s | val=%7lu (base=%6lu) | %u/%u\n",
                      PINES[i].gpio, PINES[i].dedo, PINES[i].funcion,
                      static_cast<unsigned long>(val),
                      static_cast<unsigned long>(st.base),
                      static_cast<unsigned>(total),
                      static_cast<unsigned>(NUM_PINES));
        if (total == NUM_PINES) {
          Serial.println(">>> TODOS LOS 12 PINES TACTILES VERIFICADOS CORRECTAMENTE <<<");
          decir("Todos los pines funcionan");
        } else {
          decir(PINES[i].voz);
        }
      }
    }
    if (st.estable) {
      ++activosAhora;
    }
  }

  // Si al tocar un pad se activan varios pines a la vez, avisa de posible puente de soldadura.
  if (nuevoToque >= 0 && activosAhora > 1) {
    Serial.print("  [AVISO] Varios pines activos a la vez:");
    for (size_t i = 0; i < NUM_PINES; ++i) {
      if (estados[i].estable) {
        Serial.printf(" GPIO%u", PINES[i].gpio);
      }
    }
    Serial.println(" (revisa si hay puente/corto entre pines vecinos)");
  }

  if (monitorContinuo && (ahora - ultimoMonitorMs) >= 500) {
    ultimoMonitorMs = ahora;
    imprimirLecturasCrudas();
  }

  atenderVoz();
  delay(2);
}
