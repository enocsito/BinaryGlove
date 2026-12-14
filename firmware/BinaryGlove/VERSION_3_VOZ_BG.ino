#include <BackgroundAudioSpeech.h>
#include <ESP32I2SAudio.h>
#include <libespeak-ng/voice/es.h>

// Pines, voz y ganancia del sketch de audio probado.
ESP32I2SAudio audio(16, 17, 18);  // BCLK, LRC, DIN
BackgroundAudioSpeech voz(audio);

bool vozLista = false;
const char* frasePendiente = nullptr;

void iniciarVoz() {
  voz.setVoice(voice_es);
  voz.setGain(0.65f);
  vozLista = voz.begin();
  if (vozLista) {
    voz.setPitch(65);  // Debe ir después de begin() para que eSpeak NG aplique el tono.
  } else {
    Serial.println("No se pudo iniciar el audio");
  }
}

void programarVoz(const char* frase) {
  frasePendiente = frase;
}

void atenderVoz() {
  // Conserva solo la última petición durante la reproducción.
  if (vozLista && frasePendiente && voz.done() && voz.speak(frasePendiente) != 0) {
    frasePendiente = nullptr;
  }
}
