#include "Predictor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include "modelo_es.h"

namespace {

constexpr uint32_t PERFIL_MAGICO = 0x564C4742u;  // "BGLV"
constexpr uint16_t PERFIL_VERSION = 1;

// Hiperparámetros de adaptación online del usuario (dentro de la ESP32-S3).
constexpr float PESO_USUARIO_PREFIJO = 3.8f;
constexpr float PESO_OOV_USUARIO = 1.8f;
constexpr float PESO_USUARIO_SIGUIENTE = 0.65f;
constexpr float PESO_BIGRAMA_USUARIO = 2.4f;
constexpr float BONO_PREFIJO_EXACTO = 0.15f;
constexpr float PENALIZACION_CICLO_BIGRAMA = 5.5f;
constexpr float PENALIZACION_RECIENTE_CORTA = 1.6f;
constexpr float PENALIZACION_RECIENTE_LARGA = 0.55f;
constexpr size_t MAX_HISTORIAL_FRASE = 40;

bool esByteLetra(unsigned char c) {
  // El decodificador del guante emite ASCII en minúscula y letras españolas UTF-8.
  return (c >= 'a' && c <= 'z') || c >= 0x80;
}

bool esFinDeFrase(char c) {
  return std::strchr(".!?;:\n\r", c) != nullptr;
}

bool esSeparadorPalabra(const char* caracter) {
  if (!caracter || caracter[0] == '\0') {
    return false;
  }
  const unsigned char c = static_cast<unsigned char>(caracter[0]);
  return !esByteLetra(c) && c != '\b';
}

// Lee un código Unicode básico de UTF-8 (ASCII + bloque Latin-1 0xC3 0x80..0xBF).
uint16_t leerCp(const char* s, size_t& pos) {
  const auto b0 = static_cast<unsigned char>(s[pos]);
  if (b0 < 0x80) {
    ++pos;
    return b0;
  }
  if (b0 == 0xC3 && s[pos + 1] != '\0') {
    const auto b1 = static_cast<unsigned char>(s[pos + 1]);
    pos += 2;
    return static_cast<uint16_t>(0xC0 + (b1 - 0x80));
  }
  ++pos;
  while ((static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) {
    ++pos;
  }
  return b0;
}

// Quita tildes vocales (á,é,í,ó,ú,ü) manteniendo la ñ como letra distinta.
uint16_t quitarTilde(uint16_t cp) {
  switch (cp) {
    case 0xE1: return 'a';  // á
    case 0xE9: return 'e';  // é
    case 0xED: return 'i';  // í
    case 0xF3: return 'o';  // ó
    case 0xFA: return 'u';  // ú
    case 0xFC: return 'u';  // ü
    default: return cp;
  }
}

size_t contarCaracteresUtf8(const char* s, size_t bytes) {
  size_t cuenta = 0;
  for (size_t i = 0; i < bytes; ++i) {
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
      ++cuenta;
    }
  }
  return cuenta;
}

// Comparación asimétrica de prefijo:
// - Letra sin tilde en el prefijo coincide con su versión con o sin tilde (arbo -> árbol).
// - Letra con tilde explícita en el prefijo exige coincidencia exacta.
// - La ñ se mantiene separada de la n.
bool coincidePrefijo(const char* palabra, const std::string& prefijo, bool& exacto) {
  size_t posPal = 0;
  size_t posPre = 0;
  exacto = true;

  while (posPre < prefijo.size()) {
    if (palabra[posPal] == '\0') {
      return false;
    }
    const uint16_t cpPre = leerCp(prefijo.c_str(), posPre);
    const uint16_t cpPal = leerCp(palabra, posPal);
    if (cpPre == cpPal) {
      continue;
    }
    if (cpPre < 0x80 && quitarTilde(cpPal) == cpPre) {
      exacto = false;
      continue;
    }
    return false;
  }

  // Evita sugerir una palabra idéntica a la ya escrita, pero sí permite corregir tildes (arbol -> árbol).
  if (palabra[posPal] == '\0' && exacto) {
    return false;
  }
  return true;
}

bool igualSinTildes(const char* palabra, const std::string& consulta) {
  size_t posPal = 0;
  size_t posCon = 0;
  while (posCon < consulta.size() && palabra[posPal] != '\0') {
    const uint16_t cpCon = leerCp(consulta.c_str(), posCon);
    const uint16_t cpPal = leerCp(palabra, posPal);
    if (quitarTilde(cpCon) != quitarTilde(cpPal)) {
      return false;
    }
  }
  return posCon == consulta.size() && palabra[posPal] == '\0';
}

int buscarPalabra(const std::string& palabra) {
  for (uint16_t id = 0; id < modelo_es::TOTAL; ++id) {
    if (palabra == modelo_es::PALABRAS[id]) {
      return id;
    }
  }
  // Respaldo tolerante a tildes para el contexto (p. ej. "arbol" -> "árbol").
  for (uint16_t id = 0; id < modelo_es::TOTAL; ++id) {
    if (igualSinTildes(modelo_es::PALABRAS[id], palabra)) {
      return id;
    }
  }
  return -1;
}

void aplicarLayerNorm(float* x, size_t n, const float* gamma, const float* beta) {
  float media = 0.0f;
  for (size_t i = 0; i < n; ++i) {
    media += x[i];
  }
  media /= static_cast<float>(n);

  float var = 0.0f;
  for (size_t i = 0; i < n; ++i) {
    const float d = x[i] - media;
    var += d * d;
  }
  const float invStd = 1.0f / std::sqrt(var / static_cast<float>(n) + 1e-5f);
  for (size_t i = 0; i < n; ++i) {
    x[i] = (x[i] - media) * invStd * gamma[i] + beta[i];
  }
}

inline int32_t dotInt16Int8(const int16_t* a, const int8_t* b, size_t n) {
  int32_t acc = 0;
  size_t i = 0;
  for (; i + 4 <= n; i += 4) {
    acc += static_cast<int32_t>(a[i]) * static_cast<int32_t>(b[i]);
    acc += static_cast<int32_t>(a[i + 1]) * static_cast<int32_t>(b[i + 1]);
    acc += static_cast<int32_t>(a[i + 2]) * static_cast<int32_t>(b[i + 2]);
    acc += static_cast<int32_t>(a[i + 3]) * static_cast<int32_t>(b[i + 3]);
  }
  for (; i < n; ++i) {
    acc += static_cast<int32_t>(a[i]) * static_cast<int32_t>(b[i]);
  }
  return acc;
}

uint32_t calcularChecksum(const uint8_t* datos, size_t largo) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < largo; ++i) {
    h ^= datos[i];
    h *= 16777619u;
  }
  return h;
}

template <typename T>
void escribirPod(std::vector<uint8_t>& out, const T& val) {
  const auto* p = reinterpret_cast<const uint8_t*>(&val);
  out.insert(out.end(), p, p + sizeof(T));
}

template <typename T>
bool leerPod(const uint8_t* datos, size_t largo, size_t& pos, T& val) {
  if (pos + sizeof(T) > largo) {
    return false;
  }
  std::memcpy(&val, datos + pos, sizeof(T));
  pos += sizeof(T);
  return true;
}

}  // namespace

Predictor::Predictor() : conteoUsuario_(modelo_es::TOTAL, 0) {}

void Predictor::escribir(const char* caracter) {
  if (!caracter || caracter[0] == '\0') {
    return;
  }

  // Si llega un separador justo después de una palabra, aprender esa palabra en el dispositivo.
  if (esSeparadorPalabra(caracter) && !texto_.empty() &&
      esByteLetra(static_cast<unsigned char>(texto_.back()))) {
    const size_t finPal = texto_.size();
    const size_t iniPal = inicioPalabra(finPal);
    registrarPalabraCompletada(iniPal, finPal);
  }

  texto_ += caracter;
  if (texto_.size() > 512) {
    // Recorta por un límite de palabra para conservar texto UTF-8 íntegro.
    size_t corte = 128;
    while (corte < texto_.size() && esByteLetra(static_cast<unsigned char>(texto_[corte]))) {
      ++corte;
    }
    if (corte < texto_.size()) {
      texto_.erase(0, corte);
    } else {
      corte = 128;
      while ((static_cast<unsigned char>(texto_[corte]) & 0xC0) == 0x80) {
        ++corte;
      }
      texto_.erase(0, corte);
    }
  }
}

void Predictor::borrar() {
  if (texto_.empty()) {
    return;
  }
  size_t inicio = texto_.size() - 1;
  while (inicio > 0 && (static_cast<unsigned char>(texto_[inicio]) & 0xC0) == 0x80) {
    --inicio;
  }
  texto_.resize(inicio);
}

void Predictor::reiniciar() {
  texto_.clear();
}

void Predictor::reiniciarAprendizaje() {
  std::fill(conteoUsuario_.begin(), conteoUsuario_.end(), 0);
  for (auto& b : bigramasUsuario_) {
    b = BigramaUsuario{};
  }
  for (auto& o : oovUsuario_) {
    o = PalabraOov{};
  }
  relojUso_ = 0;
  perfilModificado_ = true;
}

size_t Predictor::inicioPalabra(size_t fin) const {
  while (fin > 0 && esByteLetra(static_cast<unsigned char>(texto_[fin - 1]))) {
    --fin;
  }
  return fin;
}

void Predictor::incrementarBigramaUsuario(uint16_t anterior, uint16_t siguiente) {
  ++relojUso_;
  int libre = -1;
  int masViejo = 0;
  uint16_t menorUso = 0xFFFF;

  for (size_t i = 0; i < MAX_BIGRAMAS_USUARIO; ++i) {
    auto& b = bigramasUsuario_[i];
    if (b.conteo > 0 && b.anterior == anterior && b.siguiente == siguiente) {
      if (b.conteo < 65000) {
        ++b.conteo;
      }
      b.uso = relojUso_;
      return;
    }
    if (b.conteo == 0 && libre < 0) {
      libre = static_cast<int>(i);
    }
    if (b.conteo > 0 && b.uso < menorUso) {
      menorUso = b.uso;
      masViejo = static_cast<int>(i);
    }
  }

  const int destino = (libre >= 0) ? libre : masViejo;
  bigramasUsuario_[destino] = BigramaUsuario{anterior, siguiente, 1, relojUso_};
}

uint16_t Predictor::buscarBigramaUsuario(uint16_t anterior, uint16_t siguiente) const {
  for (size_t i = 0; i < MAX_BIGRAMAS_USUARIO; ++i) {
    const auto& b = bigramasUsuario_[i];
    if (b.conteo > 0 && b.anterior == anterior && b.siguiente == siguiente) {
      return b.conteo;
    }
  }
  return 0;
}

void Predictor::incrementarOovUsuario(const std::string& palabra) {
  if (palabra.size() < 2 || palabra.size() >= MAX_LARGO_OOV) {
    return;
  }
  ++relojUso_;
  int libre = -1;
  int menosUsado = 0;
  uint32_t menorPrioridad = 0xFFFFFFFFu;

  for (size_t i = 0; i < MAX_OOV_USUARIO; ++i) {
    auto& o = oovUsuario_[i];
    if (o.conteo > 0 && palabra == o.palabra) {
      if (o.conteo < 65000) {
        ++o.conteo;
      }
      o.uso = relojUso_;
      return;
    }
    if (o.conteo == 0 && libre < 0) {
      libre = static_cast<int>(i);
    }
    if (o.conteo > 0) {
      const uint32_t prio = (static_cast<uint32_t>(o.conteo) << 16) | o.uso;
      if (prio < menorPrioridad) {
        menorPrioridad = prio;
        menosUsado = static_cast<int>(i);
      }
    }
  }

  const int destino = (libre >= 0) ? libre : menosUsado;
  std::memset(oovUsuario_[destino].palabra, 0, MAX_LARGO_OOV);
  std::memcpy(oovUsuario_[destino].palabra, palabra.c_str(), palabra.size());
  oovUsuario_[destino].conteo = 1;
  oovUsuario_[destino].uso = relojUso_;
}

void Predictor::registrarPalabraCompletada(size_t iniPal, size_t finPal) {
  const std::string palabra = texto_.substr(iniPal, finPal - iniPal);
  // Evitar inflar letras sueltas (a, y, o, e).
  if (contarCaracteresUtf8(palabra.c_str(), palabra.size()) < 2) {
    return;
  }

  const int idActual = buscarPalabra(palabra);
  if (idActual >= 0) {
    if (conteoUsuario_[idActual] < 65000) {
      ++conteoUsuario_[idActual];
    }
    perfilModificado_ = true;

    // Buscar la palabra anterior dentro de la misma frase para aprender el par del usuario.
    size_t finPrev = iniPal;
    while (finPrev > 0 && !esByteLetra(static_cast<unsigned char>(texto_[finPrev - 1]))) {
      const char c = texto_[finPrev - 1];
      if (esFinDeFrase(c) || (c >= '0' && c <= '9')) {
        return;
      }
      --finPrev;
    }
    if (finPrev > 0 && esByteLetra(static_cast<unsigned char>(texto_[finPrev - 1]))) {
      const size_t iniPrev = inicioPalabra(finPrev);
      const std::string palPrev = texto_.substr(iniPrev, finPrev - iniPrev);
      const int idPrev = buscarPalabra(palPrev);
      if (idPrev >= 0) {
        incrementarBigramaUsuario(static_cast<uint16_t>(idPrev),
                                  static_cast<uint16_t>(idActual));
      }
    }
  } else {
    incrementarOovUsuario(palabra);
    perfilModificado_ = true;
  }
}

size_t Predictor::evaluarCandidatas(const uint16_t ctxIds[3],
                                    const std::vector<uint16_t>& historialFrase,
                                    const std::string& prefijo,
                                    const char* (&resultados)[MAX_SUGERENCIAS]) const {
  using namespace modelo_es;

  // 1) Concatenar embeddings de las 3 palabras de contexto [w_{t-3}, w_{t-2}, w_{t-1}].
  float entrada[CONTEXTO * DIM_EMB];
  for (size_t c = 0; c < CONTEXTO; ++c) {
    const uint16_t id = ctxIds[c];
    const int8_t* fila = &EMB[static_cast<size_t>(id) * DIM_EMB];
    const float escala = ESCALA_EMB[id];
    float* dst = &entrada[c * DIM_EMB];
    for (size_t j = 0; j < DIM_EMB; ++j) {
      dst[j] = static_cast<float>(fila[j]) * escala;
    }
  }

  // 2) Capa oculta 1: Linear(192 -> 192) + LayerNorm + SiLU.
  float h1[DIM_OCULTA];
  constexpr size_t DIM_IN = CONTEXTO * DIM_EMB;
  for (size_t i = 0; i < DIM_OCULTA; ++i) {
    const int8_t* fila = &W1[i * DIM_IN];
    float acc = 0.0f;
    for (size_t j = 0; j < DIM_IN; ++j) {
      acc += static_cast<float>(fila[j]) * entrada[j];
    }
    h1[i] = acc * ESCALA_W1[i] + B1[i];
  }
  aplicarLayerNorm(h1, DIM_OCULTA, LN1_G, LN1_B);
  for (size_t i = 0; i < DIM_OCULTA; ++i) {
    h1[i] = h1[i] / (1.0f + std::exp(-h1[i]));
  }

  // 3) Capa oculta 2: Linear(192 -> 64) + LayerNorm.
  float h2[DIM_EMB];
  for (size_t i = 0; i < DIM_EMB; ++i) {
    const int8_t* fila = &W2[i * DIM_OCULTA];
    float acc = 0.0f;
    for (size_t j = 0; j < DIM_OCULTA; ++j) {
      acc += static_cast<float>(fila[j]) * h1[j];
    }
    h2[i] = acc * ESCALA_W2[i] + B2[i];
  }
  aplicarLayerNorm(h2, DIM_EMB, LN2_G, LN2_B);

  // Cuantizar h2 dinámicamente a int16 [-127, 127] para acelerar el producto punto en int32.
  float maxAbs = 1e-6f;
  for (size_t i = 0; i < DIM_EMB; ++i) {
    const float a = std::fabs(h2[i]);
    if (a > maxAbs) {
      maxAbs = a;
    }
  }
  const float escalaH2 = maxAbs / 127.0f;
  const float invEscalaH2 = 127.0f / maxAbs;
  int16_t h2q[DIM_EMB];
  for (size_t i = 0; i < DIM_EMB; ++i) {
    const float q = std::round(h2[i] * invEscalaH2);
    h2q[i] = static_cast<int16_t>(std::max(-127.0f, std::min(127.0f, q)));
  }

  // 4) Evaluar candidatas del vocabulario neuronal + adaptación personal + anti-bucles.
  struct Candidata {
    float puntaje = -1e30f;
    const char* palabra = nullptr;
  };
  Candidata mejores[MAX_SUGERENCIAS];
  size_t cantidad = 0;

  auto insertar = [&](float puntaje, const char* palabra) {
    for (size_t i = 0; i < cantidad; ++i) {
      if (mejores[i].palabra == palabra || std::strcmp(mejores[i].palabra, palabra) == 0) {
        return;
      }
    }
    size_t pos = cantidad;
    if (cantidad < MAX_SUGERENCIAS) {
      ++cantidad;
    } else if (puntaje <= mejores[MAX_SUGERENCIAS - 1].puntaje) {
      return;
    } else {
      pos = MAX_SUGERENCIAS - 1;
    }
    while (pos > 0 && puntaje > mejores[pos - 1].puntaje) {
      mejores[pos] = mejores[pos - 1];
      --pos;
    }
    mejores[pos] = Candidata{puntaje, palabra};
  };

  const bool conPrefijo = !prefijo.empty();
  const uint16_t idAnterior = ctxIds[2];
  const size_t nHist = historialFrase.size();

  for (uint16_t id = 0; id < TOTAL; ++id) {
    bool exacto = true;
    if (conPrefijo) {
      if (!coincidePrefijo(PALABRAS[id], prefijo, exacto)) {
        continue;
      }
    } else if (id == idAnterior) {
      // Nunca repetir la misma palabra inmediatamente seguida en predicción libre.
      continue;
    }

    const int32_t dot = dotInt16Int8(h2q, &EMB[static_cast<size_t>(id) * DIM_EMB], DIM_EMB);
    float puntaje = static_cast<float>(dot) * (escalaH2 * ESCALA_EMB[id]) + B_SALIDA[id];

    // Adaptación online del usuario (frecuencia personal + bigramas personales).
    const uint16_t uCnt = conteoUsuario_[id];
    if (uCnt > 0) {
      const float factor = conPrefijo ? PESO_USUARIO_PREFIJO : PESO_USUARIO_SIGUIENTE;
      puntaje += factor * std::log1p(static_cast<float>(uCnt));
    }
    if (idAnterior < TOTAL) {
      const uint16_t bCnt = buscarBigramaUsuario(idAnterior, id);
      if (bCnt > 0) {
        puntaje += PESO_BIGRAMA_USUARIO * std::log1p(static_cast<float>(bCnt));
      }
    }

    if (conPrefijo && exacto) {
      puntaje += BONO_PREFIJO_EXACTO;
    }

    // Protección contra ciclos repetitivos en predicción de siguiente palabra.
    if (!conPrefijo && nHist > 0) {
      bool cicloDetectado = false;
      for (size_t k = 1; k < nHist; ++k) {
        if (historialFrase[k - 1] == idAnterior && historialFrase[k] == id) {
          cicloDetectado = true;
          break;
        }
      }
      if (cicloDetectado) {
        puntaje -= PENALIZACION_CICLO_BIGRAMA;
      } else {
        for (size_t dist = 0; dist < nHist; ++dist) {
          if (historialFrase[nHist - 1 - dist] == id) {
            puntaje -= (dist < 6) ? PENALIZACION_RECIENTE_CORTA : PENALIZACION_RECIENTE_LARGA;
            break;
          }
        }
      }
    }

    insertar(puntaje, PALABRAS[id]);
  }

  // 5) Palabras personales fuera del vocabulario base (OOV) aprendidas tras >= 2 usos.
  if (conPrefijo) {
    const float baseOov = (cantidad > 0) ? (mejores[cantidad - 1].puntaje - 0.5f) : 0.0f;
    for (size_t i = 0; i < MAX_OOV_USUARIO; ++i) {
      const auto& o = oovUsuario_[i];
      if (o.conteo < 2) {
        continue;
      }
      bool exacto = true;
      if (!coincidePrefijo(o.palabra, prefijo, exacto)) {
        continue;
      }
      const float puntaje = baseOov + PESO_OOV_USUARIO * std::log1p(static_cast<float>(o.conteo))
                            + (exacto ? BONO_PREFIJO_EXACTO : 0.0f);
      insertar(puntaje, o.palabra);
    }
  }

  for (size_t i = 0; i < cantidad; ++i) {
    resultados[i] = mejores[i].palabra;
  }
  return cantidad;
}

size_t Predictor::sugerir(const char* (&resultados)[MAX_SUGERENCIAS],
                          std::string& contexto, std::string& prefijo) const {
  using namespace modelo_es;

  const size_t fin = texto_.size();
  const size_t inicio = inicioPalabra(fin);
  prefijo = texto_.substr(inicio);
  contexto.clear();

  // Recorrer hacia atrás dentro de la frase actual para obtener el historial y las 3 palabras previas.
  std::vector<uint16_t> historialReverso;
  std::vector<std::string> palabrasContexto;
  size_t cursor = inicio;

  while (cursor > 0 && historialReverso.size() < MAX_HISTORIAL_FRASE) {
    while (cursor > 0 && !esByteLetra(static_cast<unsigned char>(texto_[cursor - 1]))) {
      const char c = texto_[cursor - 1];
      if (esFinDeFrase(c) || (c >= '0' && c <= '9')) {
        cursor = 0;
        break;
      }
      --cursor;
    }
    if (cursor == 0) {
      break;
    }
    const size_t iniPal = inicioPalabra(cursor);
    const std::string pal = texto_.substr(iniPal, cursor - iniPal);
    const int id = buscarPalabra(pal);
    historialReverso.push_back(id >= 0 ? static_cast<uint16_t>(id) : ID_UNK);
    if (palabrasContexto.size() < CONTEXTO) {
      palabrasContexto.push_back(pal);
    }
    cursor = iniPal;
  }

  std::vector<uint16_t> historialFrase(historialReverso.rbegin(), historialReverso.rend());

  uint16_t ctxIds[CONTEXTO] = {ID_BOS, ID_BOS, ID_BOS};
  const size_t nHist = historialFrase.size();
  for (size_t i = 0; i < CONTEXTO && i < nHist; ++i) {
    ctxIds[CONTEXTO - 1 - i] = historialFrase[nHist - 1 - i];
  }

  // Construir texto legible del contexto para el Monitor serie (p. ej. "buenos" o "quiero ir a").
  for (size_t i = palabrasContexto.size(); i > 0; --i) {
    if (!contexto.empty()) {
      contexto += ' ';
    }
    contexto += palabrasContexto[i - 1];
  }

  size_t cantidad = evaluarCandidatas(ctxIds, historialFrase, prefijo, resultados);

  // Si el prefijo ya es una palabra completa sin autocompletados, úsalo como contexto.
  if (cantidad == 0 && !prefijo.empty()) {
    const int idCompleta = buscarPalabra(prefijo);
    if (idCompleta >= 0) {
      uint16_t ctxSiguiente[CONTEXTO] = {ctxIds[1], ctxIds[2], static_cast<uint16_t>(idCompleta)};
      historialFrase.push_back(static_cast<uint16_t>(idCompleta));
      if (!contexto.empty()) {
        contexto += ' ';
      }
      contexto += prefijo;
      prefijo.clear();
      cantidad = evaluarCandidatas(ctxSiguiente, historialFrase, prefijo, resultados);
    }
  }

  return cantidad;
}

std::string Predictor::completar(const char* sugerencia, size_t largoPrefijo) const {
  if (!sugerencia) {
    return {};
  }

  std::string teclas;
  if (largoPrefijo > 0) {
    const size_t inicio = inicioPalabra(texto_.size());
    if (texto_.size() - inicio != largoPrefijo) {
      return {};
    }
    const std::string prefijoActual = texto_.substr(inicio);
    bool exacto = true;
    if (!coincidePrefijo(sugerencia, prefijoActual, exacto)) {
      return {};
    }

    // Hallar el prefijo UTF-8 idéntico byte a byte para enviar solo los '\b' mínimos si faltó tilde.
    size_t posPre = 0;
    size_t posSug = 0;
    while (posPre < prefijoActual.size() && sugerencia[posSug] != '\0') {
      size_t sigPre = posPre;
      size_t sigSug = posSug;
      const uint16_t cpPre = leerCp(prefijoActual.c_str(), sigPre);
      const uint16_t cpSug = leerCp(sugerencia, sigSug);
      if (cpPre != cpSug) {
        break;
      }
      posPre = sigPre;
      posSug = sigSug;
    }

    const size_t retrocesos = contarCaracteresUtf8(prefijoActual.c_str() + posPre,
                                                   prefijoActual.size() - posPre);
    teclas.append(retrocesos, '\b');
    teclas += sugerencia + posSug;
    teclas += ' ';
    return teclas;
  }

  if (!texto_.empty() && std::strchr(" \t\n\r", texto_.back()) == nullptr) {
    teclas += ' ';
  }
  teclas += sugerencia;
  teclas += ' ';
  return teclas;
}

std::vector<uint8_t> Predictor::serializarPerfil() const {
  std::vector<uint8_t> cuerpo;
  escribirPod(cuerpo, PERFIL_MAGICO);
  escribirPod(cuerpo, PERFIL_VERSION);
  escribirPod(cuerpo, modelo_es::TOTAL);
  escribirPod(cuerpo, relojUso_);

  // 1) Unigramas del usuario (formato disperso: solo conteos > 0).
  uint16_t nUnigramas = 0;
  for (uint16_t id = 0; id < modelo_es::TOTAL; ++id) {
    if (conteoUsuario_[id] > 0) {
      ++nUnigramas;
    }
  }
  escribirPod(cuerpo, nUnigramas);
  for (uint16_t id = 0; id < modelo_es::TOTAL; ++id) {
    if (conteoUsuario_[id] > 0) {
      escribirPod(cuerpo, id);
      escribirPod(cuerpo, conteoUsuario_[id]);
    }
  }

  // 2) Bigramas del usuario.
  uint16_t nBigramas = 0;
  for (const auto& b : bigramasUsuario_) {
    if (b.conteo > 0) {
      ++nBigramas;
    }
  }
  escribirPod(cuerpo, nBigramas);
  for (const auto& b : bigramasUsuario_) {
    if (b.conteo > 0) {
      escribirPod(cuerpo, b);
    }
  }

  // 3) Palabras personales fuera de vocabulario (OOV).
  uint16_t nOov = 0;
  for (const auto& o : oovUsuario_) {
    if (o.conteo > 0) {
      ++nOov;
    }
  }
  escribirPod(cuerpo, nOov);
  for (const auto& o : oovUsuario_) {
    if (o.conteo > 0) {
      escribirPod(cuerpo, o);
    }
  }

  const uint32_t checksum = calcularChecksum(cuerpo.data(), cuerpo.size());
  escribirPod(cuerpo, checksum);
  return cuerpo;
}

bool Predictor::cargarPerfil(const uint8_t* datos, size_t largo) {
  if (!datos || largo < 16) {
    return false;
  }
  const size_t largoCuerpo = largo - sizeof(uint32_t);
  uint32_t checksumEsperado = 0;
  std::memcpy(&checksumEsperado, datos + largoCuerpo, sizeof(uint32_t));
  if (calcularChecksum(datos, largoCuerpo) != checksumEsperado) {
    return false;
  }

  size_t pos = 0;
  uint32_t magico = 0;
  uint16_t version = 0;
  uint16_t totalVocab = 0;
  uint16_t reloj = 0;
  if (!leerPod(datos, largoCuerpo, pos, magico) ||
      !leerPod(datos, largoCuerpo, pos, version) ||
      !leerPod(datos, largoCuerpo, pos, totalVocab) ||
      !leerPod(datos, largoCuerpo, pos, reloj)) {
    return false;
  }
  if (magico != PERFIL_MAGICO || version != PERFIL_VERSION || totalVocab != modelo_es::TOTAL) {
    return false;
  }

  std::vector<uint16_t> nuevosConteos(modelo_es::TOTAL, 0);
  uint16_t nUnigramas = 0;
  if (!leerPod(datos, largoCuerpo, pos, nUnigramas)) {
    return false;
  }
  for (uint16_t i = 0; i < nUnigramas; ++i) {
    uint16_t id = 0, cnt = 0;
    if (!leerPod(datos, largoCuerpo, pos, id) || !leerPod(datos, largoCuerpo, pos, cnt) ||
        id >= modelo_es::TOTAL) {
      return false;
    }
    nuevosConteos[id] = cnt;
  }

  std::vector<BigramaUsuario> nuevosBigramas(MAX_BIGRAMAS_USUARIO);
  uint16_t nBigramas = 0;
  if (!leerPod(datos, largoCuerpo, pos, nBigramas) || nBigramas > MAX_BIGRAMAS_USUARIO) {
    return false;
  }
  for (uint16_t i = 0; i < nBigramas; ++i) {
    if (!leerPod(datos, largoCuerpo, pos, nuevosBigramas[i])) {
      return false;
    }
  }

  std::vector<PalabraOov> nuevosOov(MAX_OOV_USUARIO);
  uint16_t nOov = 0;
  if (!leerPod(datos, largoCuerpo, pos, nOov) || nOov > MAX_OOV_USUARIO) {
    return false;
  }
  for (uint16_t i = 0; i < nOov; ++i) {
    if (!leerPod(datos, largoCuerpo, pos, nuevosOov[i])) {
      return false;
    }
    nuevosOov[i].palabra[MAX_LARGO_OOV - 1] = '\0';
  }

  conteoUsuario_.swap(nuevosConteos);
  std::memcpy(bigramasUsuario_, nuevosBigramas.data(), sizeof(bigramasUsuario_));
  std::memcpy(oovUsuario_, nuevosOov.data(), sizeof(oovUsuario_));
  relojUso_ = reloj;
  perfilModificado_ = false;
  return true;
}

std::string Predictor::resumenAprendizaje(size_t maxElementos) const {
  std::vector<std::pair<uint16_t, const char*>> lista;
  for (uint16_t id = 0; id < modelo_es::TOTAL; ++id) {
    if (conteoUsuario_[id] > 0) {
      lista.push_back({conteoUsuario_[id], modelo_es::PALABRAS[id]});
    }
  }
  for (const auto& o : oovUsuario_) {
    if (o.conteo > 0) {
      lista.push_back({o.conteo, o.palabra});
    }
  }
  std::sort(lista.begin(), lista.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });

  std::ostringstream out;
  out << "Palabras aprendidas (" << lista.size() << "): ";
  if (lista.empty()) {
    out << "(ninguna aún)";
    return out.str();
  }
  const size_t limite = std::min(maxElementos, lista.size());
  for (size_t i = 0; i < limite; ++i) {
    if (i > 0) {
      out << ", ";
    }
    out << lista[i].second << "(" << lista[i].first << ")";
  }
  return out.str();
}
