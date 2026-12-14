// Decodificación del archivo functions(2).ino.
void update_letter(int pin) {
  switch (pin) {
    case P6: alpha[0] = 1; break;
    case P7: alpha[1] = 1; break;
    case P8: alpha[2] = 1; break;
    case P9: alpha[3] = 1; break;
    case P10: alpha[4] = 1; break;
    case P11: alpha[5] = 1; break;
  }
}

void init_alpha() {
  for (int& punto : alpha) {
    punto = 0;
  }
}

void print_letter(char t) {
  long n = 0;
  for (int punto : alpha) {
    n = n * 10 + punto;
  }
  init_alpha();
  descartarSugerencia();

  if (t == 'e') {
    if (n == 0) {
      enviarCaracter("\n");
    }
    return;
  }

  if (t == 'a') {
    if (n == 101) {  // Puntos 4 y 6
      bloqMayus = !bloqMayus;
      const char* aviso = bloqMayus ? "Mayúsculas activadas" : "Mayúsculas desactivadas";
      Serial.println(aviso);
      programarVoz(aviso);
      return;
    }

    const char* letra = nullptr;

    switch (n) {
      case 110111: letra = "ñ"; break;  // Puntos 12456
      case 111011: letra = "á"; break;  // Puntos 12356
      case  11101: letra = "é"; break;  // Puntos 2346
      case   1100: letra = "í"; break;  // Puntos 34
      case   1101: letra = "ó"; break;  // Puntos 346
      case  11111: letra = "ú"; break;  // Puntos 23456
      case 110011: letra = "ü"; break;  // Puntos 1256
    }

    if (letra != nullptr) {
      enviarCaracter(letra);
      return;
    }
  }

  char c;

  switch (n) {
    case 100000: c = t == 'a' ? 'a' : '1'; break;
    case 110000: c = t == 'a' ? 'b' : '2'; break;
    case 100100: c = t == 'a' ? 'c' : '3'; break;
    case 100110: c = t == 'a' ? 'd' : '4'; break;
    case 100010: c = t == 'a' ? 'e' : '5'; break;
    case 110100: c = t == 'a' ? 'f' : '6'; break;
    case 110110: c = t == 'a' ? 'g' : '7'; break;
    case 110010: c = t == 'a' ? 'h' : '8'; break;
    case 10100: c = t == 'a' ? 'i' : '9'; break;
    case 10110: c = t == 'a' ? 'j' : '0'; break;
    case 101000: c = 'k'; break;
    case 111000: c = 'l'; break;
    case 101100: c = 'm'; break;
    case 101110: c = 'n'; break;
    case 101010: c = 'o'; break;
    case 111100: c = 'p'; break;
    case 111110: c = 'q'; break;
    case 111010: c = 'r'; break;
    case 11100: c = 's'; break;
    case 11110: c = 't'; break;
    case 101001: c = 'u'; break;
    case 111001: c = 'v'; break;
    case 10111: c = 'w'; break;
    case 101101: c = 'x'; break;
    case 101111: c = 'y'; break;
    case 101011: c = 'z'; break;
    case 11001: c = '?'; break;
    case 11010: c = '!'; break;
    case 10000: c = '\''; break;
    case 1111: c = '#'; break;
    case 1: c = '.'; break;
    case 10010: c = ':'; break;

    case 1100: c = '/'; break;


    default: c = ' '; break;
  }

  char texto[] = {(c == ' ' && t == 'n') ? '\b' : c, '\0'};
  enviarCaracter(texto);
}
