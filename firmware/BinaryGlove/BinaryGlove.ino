#include <algorithm>
#include <cstring>
#include <BackgroundAudioSpeech.h>
#include <HijelHID_BLEKeyboard.h>
#include <SPIFFS.h>
#include <wctype.h>
#include "Predictor.h"

// Newlib en ESP32 solo trae locale "C" (ASCII), lo que hace que eSpeak NG
// trate á/é/í/ó/ú/ü/ñ como símbolos ("a acentuada r bol"). Al cubrir el bloque
// Latin-1 aquí, eSpeak NG reconoce letras españolas con tilde y ñ correctamente.
extern "C" int iswupper(wint_t c) {
  return (c >= 'A' && c <= 'Z') ||
         (c >= 0xC0 && c <= 0xD6) ||
         (c >= 0xD8 && c <= 0xDE);
}

extern "C" int iswlower(wint_t c) {
  return (c >= 'a' && c <= 'z') ||
         (c >= 0xDF && c <= 0xF6) ||
         (c >= 0xF8 && c <= 0xFF);
}

extern "C" int iswalpha(wint_t c) {
  return iswupper(c) || iswlower(c);
}

extern "C" int iswalnum(wint_t c) {
  return iswalpha(c) || (c >= '0' && c <= '9');
}

extern "C" wint_t towlower(wint_t c) {
  if ((c >= 'A' && c <= 'Z') ||
      (c >= 0xC0 && c <= 0xD6) ||
      (c >= 0xD8 && c <= 0xDE)) {
    return c + 0x20;
  }
  return c;
}

extern "C" wint_t towupper(wint_t c) {
  if ((c >= 'a' && c <= 'z') ||
      (c >= 0xE0 && c <= 0xF6) ||
      (c >= 0xF8 && c <= 0xFE)) {
    return c - 0x20;
  }
  return c;
}

HijelHID_BLEKeyboard bleKeyboard("BinaryGlove", "USF111", 100);
Predictor predictor;

// Mapeo horizontal (mano derecha palma al frente, dedos apuntando a la izquierda):
//   Puntas (izq):  GPIO 1, 5, 9   -> Braille Puntos 1, 2, 3 (P6, P7, P8)
//   Centro:        GPIO 2, 6, 10  -> Braille Puntos 4, 5, 6 (P9, P10, P11)
//   Base (der):    GPIO 4, 7, 11  -> Escritura: Letra/Esp, Núm/Borrar, Editar/Enter (P3, P4, P5)
//   Meñique:       GPIO 12, 13, 14 -> Predictor sin cambios (P0, P1, P2)
constexpr uint8_t P0 = 12;  // Pedir / siguiente sugerencia (Meñique punta)
constexpr uint8_t P1 = 13;  // Aceptar sugerencia (Meñique centro)
constexpr uint8_t P2 = 14;  // Descartar sugerencia (Meñique base)
constexpr uint8_t P3 = 4;   // Confirmar letra / espacio (Índice base)
constexpr uint8_t P4 = 7;   // Confirmar número / retroceso continuo (Medio base)
constexpr uint8_t P5 = 11;  // Editar / Enter (Anular base)
constexpr uint8_t P6 = 1;   // Punto 1 (Índice punta)
constexpr uint8_t P7 = 5;   // Punto 2 (Medio punta)
constexpr uint8_t P8 = 9;   // Punto 3 (Anular punta)
constexpr uint8_t P9 = 2;   // Punto 4 (Índice centro)
constexpr uint8_t P10 = 6;  // Punto 5 (Medio centro)
constexpr uint8_t P11 = 10; // Punto 6 (Anular centro)

// Detección táctil adaptativa por pin (funciona tanto con USB como con batería flotante).
constexpr float DELTA_TOQUE_MIN = 14000.0f;
constexpr float FACTOR_TOQUE_ACTIVAR = 0.35f;
constexpr float DELTA_SOLTAR_MIN = 8000.0f;
constexpr float FACTOR_TOQUE_SOLTAR = 0.20f;
constexpr uint32_t REBOTE_MS = 25;
constexpr uint32_t RETARDO_REPETICION_BORRADO_MS = 450;
constexpr uint32_t INTERVALO_REPETICION_BORRADO_MS = 110;
constexpr uint32_t TIEMPO_HOLD_CALIBRAR_MS = 3000;
constexpr uint32_t RETARDO_CALIBRAR_SOLTAR_MS = 300;
constexpr uint32_t COOLDOWN_AVISO_SIN_BLE_MS = 2500;
constexpr uint32_t INTERVALO_GUARDADO_MS = 15000;
constexpr const char* RUTA_PERFIL = "/perfil_usuario.bin";

// Los puntos se procesan antes que los controles si coinciden dos toques.
constexpr uint8_t PINES[] = {P6, P7, P8, P9, P10, P11, P3, P4, P5, P0, P1, P2};
struct EstadoToque {
  bool lectura = false;
  bool estable = false;
  uint32_t cambio = 0;
  float base = 0.0f;
};

struct MetricasSesion {
  uint32_t toquesTotales = 0;
  uint32_t caracteresManuales = 0;
  uint32_t caracteresCompletados = 0;
  uint32_t sugerenciasPedidas = 0;
  uint32_t sugerenciasAceptadas = 0;
  uint64_t inferenciaUsTotal = 0;
  uint32_t inferenciaUsMax = 0;
};

EstadoToque toques[sizeof(PINES) / sizeof(PINES[0])];
MetricasSesion metricas;
int alpha[6] = {};
bool bloqMayus = false;
bool spiffsListo = false;
uint32_t ultimoGuardadoMs = 0;
bool repitiendoBorrado = false;
uint32_t siguienteBorradoMs = 0;
bool comboCalibrarActivo = false;
uint32_t inicioComboCalibrarMs = 0;
bool recalibrarAlSoltarCombo = false;
bool calibracionPendiente = false;
uint32_t momentoCalibrarMs = 0;
uint32_t ultimoAvisoSinBleMs = 0;
bool ecoPalabraActivo = true;
bool escribiendoSugerencia = false;
bool espacioTrasSugerencia = false;
std::string palabraActualEco;
std::string fraseEscrita;
char bufferVoz[128] = {};

extern BackgroundAudioSpeech voz;
extern bool vozLista;

uint32_t leerTouchFiltrado(uint8_t pin) {
  // Mediana de 3 lecturas para eliminar picos aislados del elevador DC-DC (MT3608).
  uint32_t a = touchRead(pin);
  uint32_t b = touchRead(pin);
  uint32_t c = touchRead(pin);
  if (a > b) std::swap(a, b);
  if (b > c) std::swap(b, c);
  if (a > b) std::swap(a, b);
  return b;
}

void calibrarToques() {
  constexpr int MUESTRAS = 16;
  uint64_t sumas[sizeof(PINES) / sizeof(PINES[0])] = {};
  for (int m = 0; m < MUESTRAS; ++m) {
    for (size_t i = 0; i < sizeof(PINES) / sizeof(PINES[0]); ++i) {
      sumas[i] += leerTouchFiltrado(PINES[i]);
    }
    delay(3);
  }
  Serial.print("Calibracion tactil (reposo): ");
  for (size_t i = 0; i < sizeof(PINES) / sizeof(PINES[0]); ++i) {
    toques[i].base = static_cast<float>(sumas[i]) / static_cast<float>(MUESTRAS);
    toques[i].lectura = false;
    toques[i].estable = false;
    Serial.printf("G%u=%lu ", PINES[i], static_cast<unsigned long>(toques[i].base));
  }
  Serial.println();
}

bool hayPuntosActivos() {
  for (int punto : alpha) {
    if (punto != 0) {
      return true;
    }
  }
  return false;
}

const char* sugerencias[Predictor::MAX_SUGERENCIAS] = {};
size_t totalSugerencias = 0;
size_t sugerenciaActual = 0;
size_t largoPrefijo = 0;

void iniciarVoz();
void programarVoz(const char* frase);
void atenderVoz();
void update_letter(int pin);
void print_letter(char modo);
void init_alpha();

void cargarPerfilUsuario() {
  spiffsListo = SPIFFS.begin(true);
  if (!spiffsListo) {
    Serial.println("No se pudo iniciar SPIFFS para el aprendizaje local.");
    return;
  }
  File archivo = SPIFFS.open(RUTA_PERFIL, FILE_READ);
  if (!archivo) {
    Serial.println("Perfil personal nuevo (sin historial guardado aún).");
    return;
  }
  const size_t largo = archivo.size();
  if (largo > 0 && largo <= 65536) {
    std::vector<uint8_t> datos(largo);
    if (archivo.read(datos.data(), largo) == largo &&
        predictor.cargarPerfil(datos.data(), datos.size())) {
      Serial.printf("Perfil personal cargado (%u bytes). %s\n",
                    static_cast<unsigned>(largo),
                    predictor.resumenAprendizaje().c_str());
    } else {
      Serial.println("Perfil guardado incompatible; se iniciará uno limpio.");
    }
  }
  archivo.close();
}

void guardarPerfilUsuario(bool forzar = false) {
  if (!spiffsListo || !predictor.hayCambiosPerfil()) {
    return;
  }
  const uint32_t ahora = millis();
  if (!forzar && (ahora - ultimoGuardadoMs) < INTERVALO_GUARDADO_MS) {
    return;
  }
  const std::vector<uint8_t> datos = predictor.serializarPerfil();
  File archivo = SPIFFS.open(RUTA_PERFIL, FILE_WRITE);
  if (!archivo) {
    Serial.println("Error al abrir SPIFFS para guardar perfil.");
    return;
  }
  const size_t escritos = archivo.write(datos.data(), datos.size());
  archivo.close();
  if (escritos == datos.size()) {
    predictor.marcarPerfilGuardado();
    ultimoGuardadoMs = ahora;
  }
}

void descartarSugerencia() {
  totalSugerencias = 0;
  sugerenciaActual = 0;
  largoPrefijo = 0;
  programarVoz(nullptr);
}

void silenciarVoz() {
  programarVoz(nullptr);
  if (vozLista && !voz.done()) {
    voz.pause();
    delay(25);  // Deja concluir cualquier frame activo en la tarea I2S antes de abortar.
    voz.flush();
    voz.unpause();
  }
}

void hablarAhora(const char* frase) {
  if (!frase || frase[0] == '\0') {
    silenciarVoz();
    return;
  }
  std::strncpy(bufferVoz, frase, sizeof(bufferVoz) - 1);
  bufferVoz[sizeof(bufferVoz) - 1] = '\0';
  silenciarVoz();
  programarVoz(bufferVoz);
}

bool esPuntuacionCierre(const char* caracter) {
  return caracter && caracter[0] != '\0' && caracter[1] == '\0' &&
         std::strchr(".,?!:;", caracter[0]) != nullptr;
}

bool esLetraParaEco(const char* caracter) {
  if (!caracter || caracter[0] == '\0') {
    return false;
  }
  const unsigned char c = static_cast<unsigned char>(caracter[0]);
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

void borrarUltimoUtf8(std::string& s) {
  if (s.empty()) {
    return;
  }
  size_t inicio = s.size() - 1;
  while (inicio > 0 && (static_cast<unsigned char>(s[inicio]) & 0xC0) == 0x80) {
    --inicio;
  }
  s.resize(inicio);
}

void imprimirMetricas() {
  const uint32_t totalChars = metricas.caracteresManuales + metricas.caracteresCompletados;
  const float ksr = totalChars > 0
                        ? (100.0f * static_cast<float>(metricas.caracteresCompletados) /
                           static_cast<float>(totalChars))
                        : 0.0f;
  const float tasaAcept = metricas.sugerenciasPedidas > 0
                              ? (100.0f * static_cast<float>(metricas.sugerenciasAceptadas) /
                                 static_cast<float>(metricas.sugerenciasPedidas))
                              : 0.0f;
  const float msProm = metricas.sugerenciasPedidas > 0
                           ? (static_cast<float>(metricas.inferenciaUsTotal) /
                              (1000.0f * static_cast<float>(metricas.sugerenciasPedidas)))
                           : 0.0f;
  const float msMax = static_cast<float>(metricas.inferenciaUsMax) / 1000.0f;

  Serial.println("\n=== Metricas Binary Glove (sesion actual) ===");
  Serial.printf("Toques totales        : %lu\n", static_cast<unsigned long>(metricas.toquesTotales));
  Serial.printf("Sugerencias pedidas   : %lu | Aceptadas: %lu (%.1f%%)\n",
                static_cast<unsigned long>(metricas.sugerenciasPedidas),
                static_cast<unsigned long>(metricas.sugerenciasAceptadas),
                tasaAcept);
  Serial.printf("Caracteres manuales   : %lu | Por TinyML: %lu (ahorro KSR: %.1f%%)\n",
                static_cast<unsigned long>(metricas.caracteresManuales),
                static_cast<unsigned long>(metricas.caracteresCompletados),
                ksr);
  Serial.printf("Inferencia TinyML     : promedio %.2f ms | max %.2f ms\n", msProm, msMax);
  Serial.printf("Eco de palabra        : %s\n", ecoPalabraActivo ? "ACTIVADO" : "DESACTIVADO");
  Serial.println("===========================================");
}

// Envía un carácter UTF-8 completo. isPaired espera la autenticación del host.
bool enviarCaracter(const char* caracter) {
  if (!bleKeyboard.isPaired()) {
    const uint32_t ahora = millis();
    if (!escribiendoSugerencia && (ahora - ultimoAvisoSinBleMs) >= COOLDOWN_AVISO_SIN_BLE_MS) {
      ultimoAvisoSinBleMs = ahora;
      hablarAhora("Sin Bluetooth");
    }
    return false;
  }

  // Puntuación inteligente: si se aceptó una sugerencia (con espacio final) y ahora llega
  // un signo de cierre (.,?!:;), elimina primero ese espacio sobrante.
  if (!escribiendoSugerencia && espacioTrasSugerencia && esPuntuacionCierre(caracter)) {
    if (bleKeyboard.print("\b") != 0) {
      predictor.borrar();
      borrarUltimoUtf8(fraseEscrita);
      Serial.print('\b');
      delay(8);
    }
  }
  espacioTrasSugerencia = false;

  char mayuscula[3] = {};
  if (bloqMayus) {
    const auto inicial = static_cast<unsigned char>(caracter[0]);
    if (inicial >= 'a' && inicial <= 'z') {
      mayuscula[0] = static_cast<char>(inicial - 'a' + 'A');
    } else if (inicial == 0xC3) {
      // Á, É, Í, Ó, Ú, Ü y Ñ comparten el primer byte con sus minúsculas.
      const auto segundo = static_cast<unsigned char>(caracter[1]);
      switch (segundo) {
        case 0xA1: case 0xA9: case 0xAD: case 0xB1: case 0xB3: case 0xBA: case 0xBC:
          mayuscula[0] = caracter[0];
          mayuscula[1] = static_cast<char>(segundo - 0x20);
          break;
      }
    }
  }
  const char* salida = mayuscula[0] ? mayuscula : caracter;
  if (bleKeyboard.print(salida) == 0) {
    return false;
  }

  if (caracter[0] == '\b') {
    predictor.borrar();
    borrarUltimoUtf8(palabraActualEco);
    borrarUltimoUtf8(fraseEscrita);
  } else {
    predictor.escribir(caracter);
    if (caracter[0] == '\n') {
      fraseEscrita.clear();
    } else {
      fraseEscrita += caracter;
      if (fraseEscrita.size() > 96) {
        size_t corte = fraseEscrita.find(' ', fraseEscrita.size() - 80);
        if (corte != std::string::npos && corte + 1 < fraseEscrita.size()) {
          fraseEscrita.erase(0, corte + 1);
        } else {
          size_t idx = fraseEscrita.size() - 80;
          while (idx < fraseEscrita.size() &&
                 (static_cast<unsigned char>(fraseEscrita[idx]) & 0xC0) == 0x80) {
            ++idx;
          }
          fraseEscrita.erase(0, idx);
        }
      }
    }
    if (!escribiendoSugerencia) {
      ++metricas.caracteresManuales;
      if (esLetraParaEco(caracter)) {
        if (palabraActualEco.size() < 48) {
          palabraActualEco += caracter;
        }
      } else {
        if (ecoPalabraActivo && (caracter[0] == ' ' || caracter[0] == '\n') &&
            palabraActualEco.size() >= 2) {
          hablarAhora(palabraActualEco.c_str());
        }
        palabraActualEco.clear();
      }
    }
  }
  Serial.print(salida);
  return true;
}

void pedirSugerencia() {
  if (totalSugerencias == 0) {
    std::string contexto;
    std::string prefijo;
    const uint32_t t0 = micros();
    totalSugerencias = predictor.sugerir(sugerencias, contexto, prefijo);
    const uint32_t dtUs = micros() - t0;
    ++metricas.sugerenciasPedidas;
    metricas.inferenciaUsTotal += dtUs;
    if (dtUs > metricas.inferenciaUsMax) {
      metricas.inferenciaUsMax = dtUs;
    }
    largoPrefijo = prefijo.size();
    sugerenciaActual = 0;
    Serial.printf("\nContexto: [%s] | Prefijo: [%s] (%.2f ms)\n",
                  contexto.c_str(), prefijo.c_str(), static_cast<float>(dtUs) / 1000.0f);
  } else {
    sugerenciaActual = (sugerenciaActual + 1) % totalSugerencias;
  }
  if (totalSugerencias == 0) {
    Serial.println("\nSin sugerencias para lo escrito");
    hablarAhora("Sin sugerencias");
    return;
  }

  const char* palabra = sugerencias[sugerenciaActual];
  Serial.printf("\nSugerencia %u/%u: %s\n",
                static_cast<unsigned>(sugerenciaActual + 1),
                static_cast<unsigned>(totalSugerencias), palabra);
  hablarAhora(palabra);
}

void aceptarSugerencia() {
  if (totalSugerencias == 0) {
    return;
  }
  if (!bleKeyboard.isPaired()) {
    Serial.println("\nConecta el teclado Bluetooth antes de aceptar.");
    hablarAhora("Sin Bluetooth");
    return;
  }

  const std::string teclas = predictor.completar(sugerencias[sugerenciaActual], largoPrefijo);
  descartarSugerencia();
  palabraActualEco.clear();

  escribiendoSugerencia = true;
  bool completa = true;
  int32_t deltaNetoChars = 0;
  for (size_t i = 0; i < teclas.size();) {
    char caracter[5] = {};
    size_t largo = 0;
    do {
      caracter[largo++] = teclas[i++];
    } while (i < teclas.size() && (static_cast<unsigned char>(teclas[i]) & 0xC0) == 0x80
             && largo < sizeof(caracter) - 1);

    if (!enviarCaracter(caracter)) {
      Serial.println("\nSe interrumpió la escritura de la sugerencia.");
      completa = false;
      break;
    }
    if (caracter[0] == '\b') {
      --deltaNetoChars;
      delay(8);
    } else {
      ++deltaNetoChars;
    }
  }
  escribiendoSugerencia = false;

  if (completa) {
    ++metricas.sugerenciasAceptadas;
    if (deltaNetoChars > 0) {
      metricas.caracteresCompletados += static_cast<uint32_t>(deltaNetoChars);
    }
    if (!teclas.empty() && teclas.back() == ' ') {
      espacioTrasSugerencia = true;
    }
  }
}

void procesarToque(uint8_t pin) {
  ++metricas.toquesTotales;
  switch (pin) {
    case P0: pedirSugerencia(); break;
    case P1: aceptarSugerencia(); break;
    case P2:
      if (totalSugerencias > 0 || (vozLista && !voz.done())) {
        descartarSugerencia();
        silenciarVoz();
      } else {
        // Sin sugerencia activa ni voz en curso: releer en voz alta lo escrito en la frase actual.
        size_t ini = fraseEscrita.find_first_not_of(" \t\r\n");
        if (ini == std::string::npos) {
          Serial.println("\n[Releer] (nada escrito)");
          hablarAhora("Nada escrito");
        } else {
          const std::string textoLeer = fraseEscrita.substr(ini);
          Serial.printf("\n[Releer]: %s\n", textoLeer.c_str());
          hablarAhora(textoLeer.c_str());
        }
      }
      break;
    case P3: print_letter('a'); break;
    case P4: print_letter('n'); break;
    case P5: print_letter('e'); break;
    default:
      descartarSugerencia();
      update_letter(pin);
      break;
  }
}

void atenderSerial() {
  while (Serial.available() > 0) {
    const int cmd = Serial.read();
    if (cmd == 't') {
      hablarAhora("hola");
    } else if (cmd == 's') {
      Serial.println(predictor.resumenAprendizaje(15).c_str());
    } else if (cmd == 'r') {
      predictor.reiniciarAprendizaje();
      guardarPerfilUsuario(true);
      Serial.println("Aprendizaje personal reiniciado.");
      hablarAhora("Perfil reiniciado");
    } else if (cmd == 'c') {
      calibrarToques();
      hablarAhora("Sensores calibrados");
    } else if (cmd == 'v') {
      Serial.print("Touch (val/base): ");
      for (size_t i = 0; i < sizeof(PINES) / sizeof(PINES[0]); ++i) {
        const uint32_t val = leerTouchFiltrado(PINES[i]);
        Serial.printf("G%u=%lu/%lu ", PINES[i],
                      static_cast<unsigned long>(val),
                      static_cast<unsigned long>(toques[i].base));
      }
      Serial.println();
    } else if (cmd == 'e') {
      ecoPalabraActivo = !ecoPalabraActivo;
      Serial.printf("Eco de palabra: %s\n", ecoPalabraActivo ? "ACTIVADO" : "DESACTIVADO");
      hablarAhora(ecoPalabraActivo ? "Eco activado" : "Eco desactivado");
    } else if (cmd == 'm') {
      imprimirMetricas();
    } else if (cmd == 'M') {
      metricas = MetricasSesion{};
      Serial.println("Metricas de sesion reiniciadas.");
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(800);
  // Iniciar BLE primero para reservar SRAM interna contigua antes de I2S DMA / eSpeak / SPIFFS.
  bleKeyboard.setLogLevel(HIDLogLevel::Normal);
  bleKeyboard.setKeyboardLayout(HIDLayout_Spanish_LatAm);
  bleKeyboard.begin();
  iniciarVoz();
  cargarPerfilUsuario();
  calibrarToques();
  Serial.printf("Heap libre interno: %u bytes | PSRAM libre: %u bytes\n",
                static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(ESP.getFreePsram()));
  Serial.println("BinaryGlove listo. Serial: t=voz, s=aprendido, r=reiniciar, v=touch, c=calibrar, e=eco, m=metricas.");
  programarVoz("Guante listo");
}

void loop() {
  static bool conectadoAntes = false;
  const bool conectado = bleKeyboard.isPaired();
  if (conectadoAntes != conectado) {
    guardarPerfilUsuario(true);
    predictor.reiniciar();
    descartarSugerencia();
    init_alpha();
    repitiendoBorrado = false;
    espacioTrasSugerencia = false;
    palabraActualEco.clear();
    fraseEscrita.clear();
    conectadoAntes = conectado;
    Serial.println(conectado ? "BLE conectado" : "BLE desconectado");
    hablarAhora(conectado ? "Bluetooth conectado" : "Bluetooth desconectado");
  }

  atenderSerial();

  bool p0Estable = false;
  bool p2Estable = false;

  for (size_t i = 0; i < sizeof(PINES) / sizeof(PINES[0]); ++i) {
    const uint8_t pin = PINES[i];
    const uint32_t valor = leerTouchFiltrado(pin);
    const uint32_t ahora = millis();
    EstadoToque& estado = toques[i];

    const float umbralActivar = std::max(DELTA_TOQUE_MIN, estado.base * FACTOR_TOQUE_ACTIVAR);
    const float umbralSoltar = std::max(DELTA_SOLTAR_MIN, estado.base * FACTOR_TOQUE_SOLTAR);
    const float delta = static_cast<float>(valor) - estado.base;
    const bool contacto = estado.estable ? (delta >= umbralSoltar) : (delta >= umbralActivar);

    // Seguimiento lento de la línea base en reposo (se adapta si se desconecta el USB).
    if (!estado.estable && !contacto) {
      if (delta < 0.0f) {
        estado.base += 0.05f * delta;
      } else if (delta < umbralSoltar) {
        estado.base += 0.004f * delta;
      }
    }

    if (contacto != estado.lectura) {
      estado.lectura = contacto;
      estado.cambio = ahora;
    }
    if (contacto != estado.estable && ahora - estado.cambio >= REBOTE_MS) {
      estado.estable = contacto;
      if (contacto) {
        if (pin == P4) {
          // Solo activar repetición continua si P4 se pulsó como retroceso (sin puntos activos).
          repitiendoBorrado = !hayPuntosActivos();
          siguienteBorradoMs = ahora + RETARDO_REPETICION_BORRADO_MS;
        } else {
          repitiendoBorrado = false;
        }
        procesarToque(pin);
      } else if (pin == P4) {
        repitiendoBorrado = false;
      }
    }

    if (pin == P0) p0Estable = estado.estable;
    if (pin == P2) p2Estable = estado.estable;
  }

  // Recalibración manual segura: solo manteniendo P0 (GPIO12) + P2 (GPIO14) juntos durante 3 s.
  if (p0Estable && p2Estable) {
    if (!comboCalibrarActivo) {
      comboCalibrarActivo = true;
      inicioComboCalibrarMs = millis();
      recalibrarAlSoltarCombo = false;
    } else if (!recalibrarAlSoltarCombo &&
               (millis() - inicioComboCalibrarMs) >= TIEMPO_HOLD_CALIBRAR_MS) {
      recalibrarAlSoltarCombo = true;
      guardarPerfilUsuario(true);
      Serial.println("Perfil guardado. Suelta GPIO12 y GPIO14 para recalibrar sensores...");
      hablarAhora("Suelta para calibrar");
    }
  } else {
    comboCalibrarActivo = false;
    if (recalibrarAlSoltarCombo && !p0Estable && !p2Estable) {
      recalibrarAlSoltarCombo = false;
      calibracionPendiente = true;
      momentoCalibrarMs = millis() + RETARDO_CALIBRAR_SOLTAR_MS;
    }
  }

  if (calibracionPendiente && static_cast<int32_t>(millis() - momentoCalibrarMs) >= 0) {
    calibracionPendiente = false;
    calibrarToques();
    hablarAhora("Sensores calibrados");
  }

  if (repitiendoBorrado && static_cast<int32_t>(millis() - siguienteBorradoMs) >= 0) {
    descartarSugerencia();
    enviarCaracter("\b");
    siguienteBorradoMs = millis() + INTERVALO_REPETICION_BORRADO_MS;
  }
  guardarPerfilUsuario(false);
  atenderVoz();
  delay(1);
}
