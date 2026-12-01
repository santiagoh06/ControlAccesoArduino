// Control de acceso - Arduino Mega 2560
// Prueba 13: RFID, PIN, máquina de estados, puerta, ambiente y luz

#include <SPI.h>
#include <MFRC522.h>
#include <AsyncTaskLib.h>
#include "StateMachineLib.h"
#include <EEPROM.h>
#include <Keypad.h>
#include <LiquidCrystal.h>
#include <DHT.h>
#include <string.h>
#include <math.h>

// ============================================================
// PINES Y COMPONENTES
// ============================================================

// LCD: RS, E, D4, D5, D6, D7
LiquidCrystal lcd(32, 33, 34, 35, 36, 37);

// Lector RFID
const byte PIN_SELECCION = 53;
const byte PIN_RESET = 5;

MFRC522 lector(PIN_SELECCION, PIN_RESET);

// LED RGB y buzzer
const byte PIN_LED_VERDE = 30;
const byte PIN_LED_ROJO = 31;
const byte PIN_BUZZER = 8;
const byte PIN_VENTILADOR = 6;

// Teclado matricial
const byte FILAS = 4;
const byte COLUMNAS = 4;

char mapaTeclas[FILAS][COLUMNAS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

byte pinesFilas[FILAS] = {22, 23, 24, 25};
byte pinesColumnas[COLUMNAS] = {26, 27, 28, 29};

Keypad teclado(makeKeymap(mapaTeclas), pinesFilas, pinesColumnas,
               FILAS, COLUMNAS);

// Puerta: interruptor en Wokwi, sensor Hall en el montaje físico
const byte PIN_PUERTA = 38;
int lecturaAnteriorPuerta = -1;

// Temperatura y humedad: DHT22 en Wokwi
const byte PIN_DHT = 39;
DHT sensorAmbiente(PIN_DHT, DHT11);

// Sensor de luz: salida AO del módulo conectada a A0 del Mega
const byte PIN_LUZ = A0;

// Prueba 14: últimas lecturas para mostrar en el LCD
bool viendoAmbiente = false;
bool ambienteDisponible = false;
float ultimaTemperatura = 0;
float ultimaHumedad = 0;
int ultimaLuz = -1;

// ============================================================
// USUARIOS, CONTRASEÑAS Y TURNOS
// ============================================================

struct Usuario {
  byte uid[4];
  char nombre[12];
  char rol[12];
  char pin[5];
};

const byte CANTIDAD_USUARIOS = 3;
const byte MARCA_USUARIOS_V3 = 0xA3;

const Usuario usuariosIniciales[CANTIDAD_USUARIOS] = {
  {{0xE6, 0xC5, 0xD4, 0x38}, "Steven",   "Operario",    "1234"},
  {{0xA3, 0x72, 0xCA, 0x98}, "Sergio",   "Coordinador", "2468"},
  {{0x62, 0xEC, 0xA9, 0x00}, "Santiago", "Gerente",     "1357"}
};

Usuario usuarioActual;
byte indiceUsuarioActual = 0;

const byte MAX_INTENTOS = 3;
byte intentosFallidos[CANTIDAD_USUARIOS] = {0, 0, 0};

// Prueba 16: una posición por usuario, en el orden Steven, Sergio y Santiago.
bool presente[CANTIDAD_USUARIOS] = {false, false, false};

char pinIngresado[5];
byte digitosPIN = 0;

// Tiempos de prueba en Wokwi
const unsigned long DURACION_FRANJA = 20000UL;
const unsigned long DURACION_LED = 2000UL;
const unsigned long DURACION_BLOQUEO = 10000UL;

const char rolesPorFranja[3][12] = {
  "Operario",
  "Coordinador",
  "Gerente"
};

byte franjaActual = 0;
unsigned long inicioFranja = 0;
unsigned long inicioAviso = 0;

// ============================================================
// MEMORIA EEPROM
// ============================================================

// La posición 0 guarda la marca. Los usuarios empiezan en la 1.
int direccionUsuario(byte indice) {
  return 1 + indice * sizeof(Usuario);
}

void prepararEEPROM() {
  if (EEPROM.read(0) == MARCA_USUARIOS_V3) {
    Serial.println("EEPROM: usuarios ya registrados.");
    return;
  }

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    EEPROM.put(direccionUsuario(i), usuariosIniciales[i]);
  }

  EEPROM.update(0, MARCA_USUARIOS_V3);
  Serial.println("EEPROM: se guardaron los tres usuarios.");
}

// Prueba 15: perfiles térmicos de los usuarios
enum PreferenciaTermica {
  PREFIERE_FRESCO,
  PREFIERE_TEMPLADO,
  PREFIERE_CALIDO
};

// Mismo orden que usuariosIniciales: Steven, Sergio y Santiago.
const byte preferenciasIniciales[CANTIDAD_USUARIOS] = {
  PREFIERE_FRESCO,
  PREFIERE_TEMPLADO,
  PREFIERE_CALIDO
};

// Primer espacio libre después de los tres registros de usuario.
const int DIR_MARCA_PERFILES = 1 + CANTIDAD_USUARIOS * sizeof(Usuario);
const int DIR_PRIMER_PERFIL = DIR_MARCA_PERFILES + 1;
const byte MARCA_PERFILES = 0xB1;

// Prueba 18: contador de usos del PIN por usuario.
const byte MAX_USOS_PIN = 4;
const int DIR_PRIMER_CONTADOR = DIR_PRIMER_PERFIL + CANTIDAD_USUARIOS;
const int DIR_MARCA_USOS = DIR_PRIMER_CONTADOR + CANTIDAD_USUARIOS;
const byte MARCA_USOS = 0xC1;

char pinNuevo[5];
bool confirmandoPIN = false;

void prepararContadoresPIN() {
  if (EEPROM.read(DIR_MARCA_USOS) == MARCA_USOS) {
    return;
  }

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    EEPROM.update(DIR_PRIMER_CONTADOR + i, 0);
  }

  EEPROM.update(DIR_MARCA_USOS, MARCA_USOS);
}

byte usosPINActual() {
  return EEPROM.read(DIR_PRIMER_CONTADOR + indiceUsuarioActual);
}

bool debeCambiarPIN() {
  return usosPINActual() >= MAX_USOS_PIN;
}

void registrarUsoPIN() {
  byte usos = usosPINActual();

  if (usos < MAX_USOS_PIN) {
    usos++;
    EEPROM.update(DIR_PRIMER_CONTADOR + indiceUsuarioActual, usos);
  }

  Serial.print("Usos del PIN de ");
  Serial.print(usuarioActual.nombre);
  Serial.print(": ");
  Serial.print(usos);
  Serial.println(" de 4.");
}

void prepararPerfilesTermicos() {
  if (EEPROM.read(DIR_MARCA_PERFILES) == MARCA_PERFILES) {
    return;
  }

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    EEPROM.update(DIR_PRIMER_PERFIL + i, preferenciasIniciales[i]);
  }

  EEPROM.update(DIR_MARCA_PERFILES, MARCA_PERFILES);
}

void mostrarPerfilTermico() {
  byte preferencia = EEPROM.read(DIR_PRIMER_PERFIL + indiceUsuarioActual);

  Serial.print("Perfil termico de ");
  Serial.print(usuarioActual.nombre);
  Serial.print(": ");

  if (preferencia == PREFIERE_FRESCO) {
    Serial.println("Prefiere fresco");
  } else if (preferencia == PREFIERE_TEMPLADO) {
    Serial.println("Prefiere templado");
  } else if (preferencia == PREFIERE_CALIDO) {
    Serial.println("Prefiere calido");
  } else {
    Serial.println("Perfil desconocido");
  }
}

// ============================================================
// MÁQUINA DE ESTADOS DEL ACCESO
// ============================================================

enum EstadoAcceso {
  REPOSO,
  VALIDANDO_TARJETA,
  ESPERANDO_PIN,
  VALIDANDO_PIN,
  ACCESO_CONCEDIDO,
  ACCESO_DENEGADO,
  BLOQUEADO,
  CAMBIANDO_PIN
};

enum MotivoDenegacion {
  TARJETA_DESCONOCIDA,
  FUERA_DE_TURNO,
  PIN_INCORRECTO
};

MotivoDenegacion motivo = TARJETA_DESCONOCIDA;

StateMachine maquina(8, 16);  // 7 estados y 13 transiciones
byte estadoSolicitado = REPOSO;

// Condiciones que consulta la máquina para elegir la transición.
bool pideReposo()         { return estadoSolicitado == REPOSO; }
bool pideValidarTarjeta() { return estadoSolicitado == VALIDANDO_TARJETA; }
bool pideEsperarPIN()     { return estadoSolicitado == ESPERANDO_PIN; }
bool pideValidarPIN()     { return estadoSolicitado == VALIDANDO_PIN; }
bool pideConceder()       { return estadoSolicitado == ACCESO_CONCEDIDO; }
bool pideDenegar()        { return estadoSolicitado == ACCESO_DENEGADO; }
bool pideBloquear()       { return estadoSolicitado == BLOQUEADO; }
bool pideCambiarPIN()     {return estadoSolicitado == CAMBIANDO_PIN; }

void cambiarEstado(byte nuevoEstado) {
  estadoSolicitado = nuevoEstado;
  maquina.Update();
}

// ============================================================
// PANTALLA LCD
// ============================================================

void mostrarMensaje(const char primera[], const char segunda[]) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(primera);
  lcd.setCursor(0, 1);
  lcd.print(segunda);
}

void mostrarRol() {
  mostrarMensaje("Rol habilitado:", rolesPorFranja[franjaActual]);
}

void mostrarPantallaAmbiente() {
  lcd.clear();
  lcd.setCursor(0, 0);

  if (ambienteDisponible) {
    lcd.print("T:");
    lcd.print(ultimaTemperatura, 1);
    lcd.print("C H:");
    lcd.print(ultimaHumedad, 0);
    lcd.print('%');
  } else {
    lcd.print("DHT sin lectura");
  }

  lcd.setCursor(0, 1);
  lcd.print("Luz:");

  if (ultimaLuz >= 0) {
    lcd.print(ultimaLuz);
  } else {
    lcd.print("--");
  }

  lcd.setCursor(9, 1);
  lcd.print("*:Salir");
}

void mostrarPantallaPIN() {
  if (presente[indiceUsuarioActual]) {
    mostrarMensaje(usuarioActual.nombre, "Salida D: ");
  } else {
    mostrarMensaje(usuarioActual.nombre, "Entrada #: ");
  }

  for (byte i = 0; i < digitosPIN; i++) {
    lcd.print('*');
  }
}

bool estaEnTurno() {
  return strcmp(usuarioActual.rol, rolesPorFranja[franjaActual]) == 0;
}

// ============================================================
// ACCIONES AL ENTRAR EN CADA ESTADO
// ============================================================

void entrarReposo() {
  viendoAmbiente = false;
  
  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, LOW);
  digitosPIN = 0;
  mostrarRol();
}

void entrarEsperandoPIN() {
  digitalWrite(PIN_LED_ROJO, LOW);
  digitosPIN = 0;
  mostrarPantallaPIN();
}

void mostrarPresentes() {
  byte cantidad = 0;
  Serial.print("Presentes: ");

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    if (presente[i]) {
      Usuario usuario;
      EEPROM.get(direccionUsuario(i), usuario);

      if (cantidad > 0) {
        Serial.print(", ");
      }

      Serial.print(usuario.nombre);
      cantidad++;
    }
  }

  if (cantidad == 0) {
    Serial.print("ninguno");
  }

  Serial.print(" | Total: ");
  Serial.println(cantidad);
}

void entrarConcedido() {
  Serial.print("PIN correcto para ");
  Serial.println(usuarioActual.nombre);

  if (presente[indiceUsuarioActual]) {
    presente[indiceUsuarioActual] = false;

    Serial.print("Salida aceptada: ");
    Serial.println(usuarioActual.nombre);
    mostrarMensaje("Salida aceptada", usuarioActual.nombre);
  } else {
    presente[indiceUsuarioActual] = true;

    Serial.print("Entrada registrada: ");
    Serial.println(usuarioActual.nombre);
    mostrarPerfilTermico();
    mostrarMensaje("Bienvenido", usuarioActual.nombre);
  }

  mostrarPresentes();
  registrarUsoPIN();

  digitalWrite(PIN_LED_VERDE, HIGH);
  tone(PIN_BUZZER, 1500, 300);
  inicioAviso = millis();
}

void entrarDenegado() {
  if (motivo == PIN_INCORRECTO) {
    byte intentos = intentosFallidos[indiceUsuarioActual];

    Serial.print("PIN incorrecto. Intento ");
    Serial.print(intentos);
    Serial.println(" de 3.");

    mostrarMensaje("PIN incorrecto", "Intento ");
    lcd.print(intentos);
    lcd.print(" de 3");
  } else if (motivo == FUERA_DE_TURNO) {
    Serial.print("Fuera de turno para el rol ");
    Serial.println(usuarioActual.rol);
    mostrarMensaje("Fuera de turno", usuarioActual.rol);
  } else {
    Serial.println("Tarjeta desconocida.");
    mostrarMensaje("Tarjeta", "desconocida");
  }

  digitalWrite(PIN_LED_ROJO, HIGH);
  tone(PIN_BUZZER, 350, 300);

  inicioAviso = millis();
}

void entrarBloqueado() {
  Serial.println("Acceso bloqueado por 10 segundos.");
  mostrarMensaje("Acceso bloqueado", "Espere 10 s");

  digitalWrite(PIN_LED_ROJO, HIGH);
  tone(PIN_BUZZER, 350, 1000);

  inicioAviso = millis();
}

void mostrarCambioPIN(const char mensaje[]) {
  mostrarMensaje(mensaje, "PIN: ");

  for (byte i = 0; i < digitosPIN; i++) {
    lcd.print('*');
  }
}

void entrarCambioPIN() {
  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, LOW);

  confirmandoPIN = false;
  digitosPIN = 0;
  mostrarCambioPIN("Nuevo PIN y #");
  Serial.println("Cambio obligatorio. Escribe un PIN nuevo de 4 digitos.");
}

void leerCambioPIN(char tecla) {
  if (tecla == 'D') {
    Serial.println("Cambio pendiente. Presenta tu tarjeta para continuar.");
    cambiarEstado(REPOSO);
    return;
  }

  if (tecla == '*') {
    digitosPIN = 0;
  } else if (tecla >= '0' && tecla <= '9') {
    if (digitosPIN < 4) {
      pinIngresado[digitosPIN] = tecla;
      digitosPIN++;
    }
  } else if (tecla == '#') {
    if (digitosPIN < 4) {
      mostrarCambioPIN("Faltan digitos");
      return;
    }

    pinIngresado[4] = '\0';
    digitosPIN = 0;

    if (!confirmandoPIN) {
      if (strcmp(pinIngresado, usuarioActual.pin) == 0) {
        mostrarCambioPIN("Use otro PIN");
        return;
      }

      strcpy(pinNuevo, pinIngresado);
      confirmandoPIN = true;
      mostrarCambioPIN("Repita PIN y #");
      return;
    }

    if (strcmp(pinIngresado, pinNuevo) != 0) {
      confirmandoPIN = false;
      mostrarCambioPIN("Distintos. Nuevo");
      return;
    }

    strcpy(usuarioActual.pin, pinNuevo);
    EEPROM.put(direccionUsuario(indiceUsuarioActual), usuarioActual);
    EEPROM.update(DIR_PRIMER_CONTADOR + indiceUsuarioActual, 0);

    Serial.print("PIN actualizado para ");
    Serial.println(usuarioActual.nombre);
    cambiarEstado(REPOSO);
    return;
  } else {
    return;
  }

  if (confirmandoPIN) {
    mostrarCambioPIN("Repita PIN y #");
  } else {
    mostrarCambioPIN("Nuevo PIN y #");
  }
}

// ============================================================
// TRANSICIONES ENTRE ESTADOS
// ============================================================

void configurarMaquina() {
  maquina.AddTransition(REPOSO, VALIDANDO_TARJETA, pideValidarTarjeta);

  maquina.AddTransition(VALIDANDO_TARJETA, ESPERANDO_PIN, pideEsperarPIN);
  maquina.AddTransition(VALIDANDO_TARJETA, ACCESO_DENEGADO, pideDenegar);

  maquina.AddTransition(ESPERANDO_PIN, VALIDANDO_PIN, pideValidarPIN);
  maquina.AddTransition(ESPERANDO_PIN, REPOSO, pideReposo);

  maquina.AddTransition(VALIDANDO_PIN, ACCESO_CONCEDIDO, pideConceder);
  maquina.AddTransition(VALIDANDO_PIN, ACCESO_DENEGADO, pideDenegar);
  maquina.AddTransition(VALIDANDO_PIN, BLOQUEADO, pideBloquear);
  maquina.AddTransition(VALIDANDO_PIN, REPOSO, pideReposo);

  maquina.AddTransition(ACCESO_CONCEDIDO, REPOSO, pideReposo);

  maquina.AddTransition(ACCESO_DENEGADO, ESPERANDO_PIN, pideEsperarPIN);
  maquina.AddTransition(ACCESO_DENEGADO, REPOSO, pideReposo);

  maquina.AddTransition(BLOQUEADO, REPOSO, pideReposo);

  maquina.SetOnEntering(REPOSO, entrarReposo);
  maquina.SetOnEntering(ESPERANDO_PIN, entrarEsperandoPIN);
  maquina.SetOnEntering(ACCESO_CONCEDIDO, entrarConcedido);
  maquina.SetOnEntering(ACCESO_DENEGADO, entrarDenegado);
  maquina.SetOnEntering(BLOQUEADO, entrarBloqueado);
  maquina.AddTransition(ACCESO_CONCEDIDO, CAMBIANDO_PIN, pideCambiarPIN);
  maquina.AddTransition(VALIDANDO_PIN, CAMBIANDO_PIN, pideCambiarPIN);
  maquina.AddTransition(CAMBIANDO_PIN, REPOSO, pideReposo);

  maquina.SetOnEntering(CAMBIANDO_PIN, entrarCambioPIN);

  maquina.SetState(REPOSO, false, true);
}

// ============================================================
// CAMBIO AUTOMÁTICO DE TURNO
// ============================================================

void actualizarHorario() {
  if (millis() - inicioFranja < DURACION_FRANJA) {
    return;
  }

  inicioFranja += DURACION_FRANJA;
  franjaActual++;

  if (franjaActual == 3) {
    franjaActual = 0;
  }

  Serial.print("Rol habilitado: ");
  Serial.println(rolesPorFranja[franjaActual]);

  byte estado = maquina.GetState();

  if ((estado == ESPERANDO_PIN || estado == VALIDANDO_PIN) && !presente[indiceUsuarioActual]) {
    Serial.println("Cambio de turno. Presenta una tarjeta.");
    cambiarEstado(REPOSO);
  } else if (estado == REPOSO && !viendoAmbiente) {
    mostrarRol();
  }
}

// ============================================================
// LECTURA Y VALIDACIÓN DE LA TARJETA RFID
// ============================================================

void validarTarjeta() {
  actualizarHorario();

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    EEPROM.get(direccionUsuario(i), usuarioActual);

    if (lector.uid.size == sizeof(usuarioActual.uid) &&
        memcmp(lector.uid.uidByte, usuarioActual.uid,
               sizeof(usuarioActual.uid)) == 0) {
      indiceUsuarioActual = i;

      if (presente[i] || estaEnTurno()) {
        Serial.print("Usuario reconocido: ");
        Serial.print(usuarioActual.nombre);
        Serial.print(" | ");
        Serial.println(usuarioActual.rol);
        if (presente[i]) {
          Serial.println("Salida: escribe tu PIN y pulsa D.");
        } else {
          Serial.println("Entrada: escribe tu PIN y pulsa #.");
        }

        cambiarEstado(ESPERANDO_PIN);
      } else {
        motivo = FUERA_DE_TURNO;
        cambiarEstado(ACCESO_DENEGADO);
      }
      return;
    }
  }

  motivo = TARJETA_DESCONOCIDA;
  cambiarEstado(ACCESO_DENEGADO);
}

void leerTarjeta() {
  if (maquina.GetState() != REPOSO) return;
  if (!lector.PICC_IsNewCardPresent()) return;
  if (!lector.PICC_ReadCardSerial()) return;
  
  viendoAmbiente = false;
  cambiarEstado(VALIDANDO_TARJETA);

  Serial.print("UID leido: ");

  for (byte i = 0; i < lector.uid.size; i++) {
    if (i > 0) Serial.print(':');
    if (lector.uid.uidByte[i] < 0x10) Serial.print('0');
    Serial.print(lector.uid.uidByte[i], HEX);
  }

  Serial.println();
  validarTarjeta();
  lector.PICC_HaltA();
}

// ============================================================
// TECLADO Y VALIDACIÓN DEL PIN
// ============================================================

void validarPIN() {
  actualizarHorario();

  // Si venció el turno, actualizarHorario() ya canceló el ingreso.
  if (maquina.GetState() != VALIDANDO_PIN) return;

  pinIngresado[digitosPIN] = '\0';

  if (strcmp(pinIngresado, usuarioActual.pin) == 0) {
    intentosFallidos[indiceUsuarioActual] = 0;

  if (debeCambiarPIN()) {
    Serial.println("Cambio pendiente. Actualiza tu PIN y presenta la tarjeta de nuevo.");
    cambiarEstado(CAMBIANDO_PIN);
  } else {
    cambiarEstado(ACCESO_CONCEDIDO);
  }
  } else {
    intentosFallidos[indiceUsuarioActual]++;

    if (intentosFallidos[indiceUsuarioActual] >= MAX_INTENTOS) {
      cambiarEstado(BLOQUEADO);
    } else {
      motivo = PIN_INCORRECTO;
      cambiarEstado(ACCESO_DENEGADO);
    }
  }
}

void leerTeclado() {
    char tecla = teclado.getKey();

  if (tecla == NO_KEY) {
    return;
  }

  if (maquina.GetState() == CAMBIANDO_PIN) {
  leerCambioPIN(tecla);
  return;
  }

  if (maquina.GetState() == REPOSO) {
    if (tecla == 'A') {
      viendoAmbiente = true;
      mostrarPantallaAmbiente();
    } else if (tecla == '*' && viendoAmbiente) {
      viendoAmbiente = false;
      mostrarRol();
    }

    return;
  }

  if (maquina.GetState() != ESPERANDO_PIN) {
    return;
  }

  if (tecla == '*') {
    digitosPIN = 0;
    mostrarPantallaPIN();
    Serial.println("PIN borrado. Escribelo de nuevo.");
  } else if (tecla == '#' || tecla == 'D') {
  if (presente[indiceUsuarioActual] && tecla == '#') {
    mostrarMensaje("Ya esta dentro", "D: salir con PIN");
    return;
  }

  if (!presente[indiceUsuarioActual] && tecla == 'D') {
    mostrarMensaje("Esta fuera", "#: confirmar");
    return;
  }

  if (digitosPIN == 4) {
      cambiarEstado(VALIDANDO_PIN);
      validarPIN();
    } else {
      mostrarMensaje("PIN incompleto", "Faltan digitos");
      Serial.println("Completa los 4 digitos.");
    }
  } else if (tecla >= '0' && tecla <= '9' && digitosPIN < 4) {
    pinIngresado[digitosPIN] = tecla;
    digitosPIN++;
    mostrarPantallaPIN();
  }
}

// ============================================================
// DURACIÓN DE LOS AVISOS Y DEL BLOQUEO
// ============================================================

void revisarAvisos() {
  byte estado = maquina.GetState();
  unsigned long tiempoPasado = millis() - inicioAviso;

  if (estado == BLOQUEADO && tiempoPasado >= DURACION_BLOQUEO) {
    intentosFallidos[indiceUsuarioActual] = 0;
    Serial.println("Bloqueo terminado. Presenta una tarjeta.");
    cambiarEstado(REPOSO);

  } else if (estado == ACCESO_CONCEDIDO && tiempoPasado >= DURACION_LED) {
    if (debeCambiarPIN()) {
      cambiarEstado(CAMBIANDO_PIN);
    } else {
      cambiarEstado(REPOSO);
    }

  } else if (estado == ACCESO_DENEGADO && tiempoPasado >= DURACION_LED) {
    actualizarHorario();

    if (motivo == PIN_INCORRECTO &&
        (presente[indiceUsuarioActual] || estaEnTurno())) {
      cambiarEstado(ESPERANDO_PIN);
    } else {
      cambiarEstado(REPOSO);
    }
  }
}

// ============================================================
// SENSORES: PUERTA, TEMPERATURA, HUMEDAD Y LUZ
// ============================================================

// Prueba 11: informa la posición inicial y cada cambio de la puerta.
void revisarPuerta() {
  int lecturaActual = digitalRead(PIN_PUERTA);

  if (lecturaActual == lecturaAnteriorPuerta) {
    return;
  }

  lecturaAnteriorPuerta = lecturaActual;

  if (lecturaActual == HIGH) {
    Serial.println("Puerta cerrada.");
  } else {
    Serial.println("Puerta abierta.");
  }
}


float calcularPMV(float temperatura, float humedad) {
  const float metabolismo = 58.15;       // 1,0 met en W/m²
  const float aislamiento = 0.155 * 0.5; // 0,5 clo en m²·K/W
  const float areaRopa = 1.0 + 1.29 * aislamiento;
  const float velocidadAire = 0.10;      // m/s

  float presionVapor = humedad * 10.0 *
      exp(16.6536 - 4030.183 / (temperatura + 235.0));

  float temperaturaPiel = 35.7 - 0.028 * metabolismo;

  // Buscamos la temperatura de la superficie de la ropa.
  float inferior = min(temperatura, temperaturaPiel);
  float superior = max(temperatura, temperaturaPiel);
  float perdidaPorRopa = 0;

  for (byte i = 0; i < 20; i++) {
    float temperaturaRopa = (inferior + superior) / 2.0;
    float diferencia = temperaturaRopa - temperatura;

    float conveccionNatural = 2.38 * pow(fabs(diferencia), 0.25);
    float conveccionForzada = 12.1 * sqrt(velocidadAire);
    float conveccion = max(conveccionNatural, conveccionForzada);

    float radiacion = 3.96e-8 *
        (pow(temperaturaRopa + 273.0, 4) - pow(temperatura + 273.0, 4));

    perdidaPorRopa = areaRopa * (radiacion + conveccion * diferencia);

    if (temperaturaRopa + aislamiento * perdidaPorRopa > temperaturaPiel) {
      superior = temperaturaRopa;
    } else {
      inferior = temperaturaRopa;
    }
  }

  float perdidaPiel = 0.00305 * (5733.0 - 6.99 * metabolismo - presionVapor);
  float respiracionHumeda = 0.000017 * metabolismo * (5867.0 - presionVapor);
  float respiracionSeca = 0.0014 * metabolismo * (34.0 - temperatura);

  // Para la actividad elegida de 1,0 met, el término de sudoración es cero.
  float balance = metabolismo - perdidaPiel - respiracionHumeda
                - respiracionSeca - perdidaPorRopa;

  return (0.303 * exp(-0.036 * metabolismo) + 0.028) * balance;
}


void controlarVentilador(float pmv) {
  byte cantidadPresentes = 0;
  float sumaUmbrales = 0;

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    if (presente[i]) {
      byte preferencia = EEPROM.read(DIR_PRIMER_PERFIL + i);

      if (preferencia == PREFIERE_FRESCO) {
        sumaUmbrales += 0.2;
      } else if (preferencia == PREFIERE_CALIDO) {
        sumaUmbrales += 0.8;
      } else {
        sumaUmbrales += 0.5;
      }

      cantidadPresentes++;
    }
  }

  Serial.print("PMV: ");
  Serial.print(pmv, 2);

  if (cantidadPresentes == 0) {
    analogWrite(PIN_VENTILADOR, 0);
    Serial.println(" | Sin personas | Ventilador: APAGADO");
    return;
  }

  float umbralGrupo = sumaUmbrales / cantidadPresentes;
  byte potencia = 0;

  Serial.print(" | Umbral del grupo: ");
  Serial.print(umbralGrupo, 2);

  if (pmv > umbralGrupo + 0.5) {
    potencia = 255;
    Serial.print(" | Ventilador: ALTO");
  } else if (pmv > umbralGrupo) {
    potencia = 128;
    Serial.print(" | Ventilador: MEDIO");
  } else {
    Serial.print(" | Ventilador: APAGADO");
  }

  analogWrite(PIN_VENTILADOR, potencia);
  Serial.print(" | PWM: ");
  Serial.println(potencia);
}


// Prueba 12: temperatura en grados Celsius y humedad en porcentaje.
void leerAmbiente() {
  float temperatura = sensorAmbiente.readTemperature();
  float humedad = sensorAmbiente.readHumidity();

  if (isnan(temperatura) || isnan(humedad)) {
    ambienteDisponible = false;
    Serial.println("No se pudo leer el sensor de ambiente.");
    analogWrite(PIN_VENTILADOR, 0);
    Serial.println("Ventilador apagado: falta una lectura valida.");
    return;
  }
  
  ultimaTemperatura = temperatura;
  ultimaHumedad = humedad;
  ambienteDisponible = true;

  Serial.print("Temperatura: ");
  Serial.print(temperatura, 1);
  Serial.print(" C | Humedad: ");
  Serial.print(humedad, 1);
  Serial.println(" %");
  float pmv = calcularPMV(temperatura, humedad);
  controlarVentilador(pmv);
}


// Prueba 13: lectura analógica del sensor de luz.
void leerLuz() {
  ultimaLuz = analogRead(PIN_LUZ);

  Serial.print("Luz (lectura analogica): ");
  Serial.println(ultimaLuz);

  if (maquina.GetState() == REPOSO && viendoAmbiente) {
    mostrarPantallaAmbiente();
  }
}

// ============================================================
// TAREAS PERIÓDICAS
// ============================================================

AsyncTask tareaHorario(50, true, actualizarHorario);
AsyncTask tareaRFID(50, true, leerTarjeta);
AsyncTask tareaTeclado(20, true, leerTeclado);
AsyncTask tareaIndicadores(20, true, revisarAvisos);
AsyncTask tareaPuerta(50, true, revisarPuerta);
AsyncTask tareaAmbiente(2000, true, leerAmbiente);
AsyncTask tareaLuz(2000, true, leerLuz);

// ============================================================
// INICIALIZACIÓN Y CICLO PRINCIPAL
// ============================================================

void setup() {
  Serial.begin(9600);
  SPI.begin();
  lector.PCD_Init();
  lcd.begin(16, 2);

  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_ROJO, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_PUERTA, INPUT_PULLUP);
  pinMode(PIN_VENTILADOR, OUTPUT);
  analogWrite(PIN_VENTILADOR, 0);
  sensorAmbiente.begin();

  prepararEEPROM();
  prepararPerfilesTermicos();
  prepararContadoresPIN();
  inicioFranja = millis();
  configurarMaquina();

  Serial.println("Presenta una tarjeta.");
  Serial.print("Rol habilitado: ");
  Serial.println(rolesPorFranja[franjaActual]);

  tareaHorario.Start();
  tareaRFID.Start();
  tareaTeclado.Start();
  tareaIndicadores.Start();
  tareaPuerta.Start();
  tareaAmbiente.Start();
  tareaLuz.Start();
}

void loop() {
  tareaHorario.Update();
  tareaRFID.Update();
  tareaTeclado.Update();
  tareaIndicadores.Update();
  tareaPuerta.Update();
  tareaAmbiente.Update();
  tareaLuz.Update();
}
