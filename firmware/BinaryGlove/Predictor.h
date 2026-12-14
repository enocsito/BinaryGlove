#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

class Predictor {
 public:
  static constexpr size_t MAX_SUGERENCIAS = 3;
  static constexpr size_t MAX_BIGRAMAS_USUARIO = 256;
  static constexpr size_t MAX_OOV_USUARIO = 64;
  static constexpr size_t MAX_LARGO_OOV = 28;

  Predictor();

  void escribir(const char* caracter);
  void borrar();
  void reiniciar();
  void reiniciarAprendizaje();

  size_t sugerir(const char* (&resultados)[MAX_SUGERENCIAS],
                 std::string& contexto, std::string& prefijo) const;
  std::string completar(const char* sugerencia, size_t largoPrefijo) const;

  // Persistencia del aprendizaje local del usuario (sin acoplar a Arduino/SPIFFS).
  bool hayCambiosPerfil() const { return perfilModificado_; }
  void marcarPerfilGuardado() { perfilModificado_ = false; }
  std::vector<uint8_t> serializarPerfil() const;
  bool cargarPerfil(const uint8_t* datos, size_t largo);

  // Diagnóstico para el Monitor serie (palabras más aprendidas del usuario).
  std::string resumenAprendizaje(size_t maxElementos = 10) const;

 private:
  struct BigramaUsuario {
    uint16_t anterior = 0;
    uint16_t siguiente = 0;
    uint16_t conteo = 0;
    uint16_t uso = 0;
  };

  struct PalabraOov {
    char palabra[MAX_LARGO_OOV] = {};
    uint16_t conteo = 0;
    uint16_t uso = 0;
  };

  size_t inicioPalabra(size_t fin) const;
  void registrarPalabraCompletada(size_t inicioPalabraActual, size_t finPalabraActual);
  void incrementarBigramaUsuario(uint16_t anterior, uint16_t siguiente);
  void incrementarOovUsuario(const std::string& palabra);
  uint16_t buscarBigramaUsuario(uint16_t anterior, uint16_t siguiente) const;

  size_t evaluarCandidatas(const uint16_t ctxIds[3],
                           const std::vector<uint16_t>& historialFrase,
                           const std::string& prefijo,
                           const char* (&resultados)[MAX_SUGERENCIAS]) const;

  std::string texto_;
  std::vector<uint16_t> conteoUsuario_;
  BigramaUsuario bigramasUsuario_[MAX_BIGRAMAS_USUARIO] = {};
  PalabraOov oovUsuario_[MAX_OOV_USUARIO] = {};
  uint16_t relojUso_ = 0;
  bool perfilModificado_ = false;
};
