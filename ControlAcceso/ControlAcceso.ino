// ============================================================
// CONTROL DE ACCESO - ARDUINO MEGA 2560
// Prueba 20: confirmar el paso al cerrar la puerta y activar el servo.
// ============================================================

#include <SPI.h>
#include <MFRC522.h>
#include <AsyncTaskLib.h>
#include "StateMachineLib.h"
#include <EEPROM.h>
#include <Keypad.h>
#include <LiquidCrystal.h>
#include <DHT.h>
#include <Servo.h>
#include <string.h>
#include <math.h>

// ============================================================
// CONFIGURACION DEL MONTAJE FISICO
// ============================================================

const byte PUERTA_CERRADA = HIGH;
const bool SANTIAGO_USA_7_BYTES = false;

const byte RELE_ENCENDIDO = HIGH;
const byte RELE_APAGADO = LOW;

const unsigned long DURACION_FRANJA = 20000UL;
const unsigned long DURACION_LED = 2000UL;
const unsigned long DURACION_BLOQUEO = 10000UL;
const unsigned long PLAZO_PUERTA = 15000UL;

// El servo se activa después de confirmar el cierre con el Hall.
const byte PIN_SERVO = 3;
const byte ANGULO_REPOSO = 10;
const byte ANGULO_ACTIVO = 180;
const unsigned long DURACION_SERVO = 2000UL;

Servo servoPuerta;
bool servoActivo = false;
unsigned long inicioServo = 0;  

// ============================================================
// PINES Y COMPONENTES
// ============================================================

// LCD: RS, E, D4, D5, D6, D7.
LiquidCrystal lcd(32, 33, 34, 35, 36, 37);

const byte PIN_SELECCION = 53;
const byte PIN_RESET = 5;
MFRC522 lector(PIN_SELECCION, PIN_RESET);

const byte PIN_LED_VERDE = 42;
const byte PIN_LED_ROJO = 43;
const byte PIN_BUZZER = 8;
const byte PIN_VENTILADOR = 6;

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

const byte PIN_PUERTA = 38;
const byte PIN_DHT = 39;
const byte PIN_LUZ = A0;

DHT sensorAmbiente(PIN_DHT, DHT11);

bool viendoAmbiente = false;
bool ambienteDisponible = false;
float ultimaTemperatura = 0;
float ultimaHumedad = 0;
float ultimoPMV = 0;
int ultimaLuz = -1;

// El Hall se consulta cada 50 ms. Se aceptan dos lecturas iguales.
int muestraAnterior = -1;
int lecturaEstablePuerta = -1;

// Indica que se vio la puerta abierta durante la autorización actual.
bool aperturaConfirmada = false;
unsigned long inicioEsperaPuerta = 0;

// ============================================================
// USUARIOS, TARJETAS Y TURNOS
// ============================================================

struct Usuario {
  byte uid[4];
  char nombre[12];
  char rol[12];
  char pin[5];
};

const byte CANTIDAD_USUARIOS = 3;
const byte INDICE_SANTIAGO = 2;
const byte MARCA_USUARIOS_V4 = 0xA4;

const Usuario usuariosIniciales[CANTIDAD_USUARIOS] = {
  {{0x50, 0x02, 0x5C, 0xFA}, "Steven",   "Operario",    "1234"},
  {{0x0D, 0x7C, 0x84, 0x5B}, "Sergio",   "Coordinador", "2468"},
  {{0x53, 0x2E, 0x7C, 0x2E}, "Santiago", "Gerente",     "1357"}
};

const byte UID_SANTIAGO_7[] = {
  0x04, 0x48, 0xA6, 0xA2, 0x85, 0x32, 0x80
};

Usuario usuarioActual;
byte indiceUsuarioActual = 0;

const byte MAX_INTENTOS = 3;
const byte MAX_USOS_PIN = 4;

byte intentosFallidos[CANTIDAD_USUARIOS] = {0, 0, 0};
bool presente[CANTIDAD_USUARIOS] = {false, false, false};

char pinIngresado[5];
char pinNuevo[5];
byte digitosPIN = 0;
bool confirmandoPIN = false;

const char rolesPorFranja[3][12] = {
  "Operario",
  "Coordinador",
  "Gerente"
};

byte franjaActual = 0;
unsigned long inicioFranja = 0;
unsigned long inicioAviso = 0;

// ============================================================
// EEPROM: USUARIOS, PERFILES TERMICOS Y USOS DEL PIN
// ============================================================

enum PreferenciaTermica {
  PREFIERE_FRESCO,
  PREFIERE_TEMPLADO,
  PREFIERE_CALIDO
};

const byte preferenciasIniciales[CANTIDAD_USUARIOS] = {
  PREFIERE_FRESCO,
  PREFIERE_TEMPLADO,
  PREFIERE_CALIDO
};

const int DIR_MARCA_PERFILES = 1 + CANTIDAD_USUARIOS * sizeof(Usuario);
const int DIR_PRIMER_PERFIL = DIR_MARCA_PERFILES + 1;
const byte MARCA_PERFILES = 0xB1;

const int DIR_PRIMER_CONTADOR = DIR_PRIMER_PERFIL + CANTIDAD_USUARIOS;
const int DIR_MARCA_USOS = DIR_PRIMER_CONTADOR + CANTIDAD_USUARIOS;
const byte MARCA_USOS = 0xC1;

int direccionUsuario(byte indice) {
  return 1 + indice * sizeof(Usuario);
}

bool prepararEEPROM() {
  byte marca = EEPROM.read(0);

  if (marca == 0xA3 || marca == MARCA_USUARIOS_V4) {
    for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
      Usuario guardado;
      EEPROM.get(direccionUsuario(i), guardado);

      if (strncmp(guardado.nombre, usuariosIniciales[i].nombre,
                  sizeof(guardado.nombre)) != 0 ||
          strncmp(guardado.rol, usuariosIniciales[i].rol,
                  sizeof(guardado.rol)) != 0 ||
          guardado.pin[4] != '\0') {
        return false;
      }

      for (byte j = 0; j < 4; j++) {
        if (guardado.pin[j] < '0' || guardado.pin[j] > '9') {
          return false;
        }
      }
    }

    Serial.println("EEPROM: usuarios y claves conservados.");
    return true;
  }

  if (marca != 0xFF) {
    return false;
  }

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    EEPROM.put(direccionUsuario(i), usuariosIniciales[i]);
  }

  EEPROM.update(0, MARCA_USUARIOS_V4);
  Serial.println("EEPROM: se guardaron los tres usuarios.");
  return true;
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
  Serial.print(" de ");
  Serial.print(MAX_USOS_PIN);
  Serial.println(".");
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
// MAQUINA DE ESTADOS
// ============================================================

enum EstadoAcceso {
  REPOSO,
  VALIDANDO_TARJETA,
  ESPERANDO_PIN,
  VALIDANDO_PIN,
  ACCESO_CONCEDIDO,
  ACCESO_DENEGADO,
  BLOQUEADO,
  CAMBIANDO_PIN,
  ESPERANDO_CIERRE
};

enum MotivoDenegacion {
  TARJETA_DESCONOCIDA,
  FUERA_DE_TURNO,
  PIN_INCORRECTO
};

MotivoDenegacion motivo = TARJETA_DESCONOCIDA;

StateMachine maquina(9, 18);
byte estadoSolicitado = REPOSO;

bool pideReposo()         { return estadoSolicitado == REPOSO; }
bool pideValidarTarjeta() { return estadoSolicitado == VALIDANDO_TARJETA; }
bool pideEsperarPIN()     { return estadoSolicitado == ESPERANDO_PIN; }
bool pideValidarPIN()     { return estadoSolicitado == VALIDANDO_PIN; }
bool pideEsperarCierre()  { return estadoSolicitado == ESPERANDO_CIERRE; }
bool pideConceder()       { return estadoSolicitado == ACCESO_CONCEDIDO; }
bool pideDenegar()        { return estadoSolicitado == ACCESO_DENEGADO; }
bool pideBloquear()       { return estadoSolicitado == BLOQUEADO; }
bool pideCambiarPIN()     { return estadoSolicitado == CAMBIANDO_PIN; }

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

void mostrarAsteriscos() {
  for (byte i = 0; i < digitosPIN; i++) {
    lcd.print('*');
  }
}

void mostrarPantallaPIN() {
  if (presente[indiceUsuarioActual]) {
    mostrarMensaje(usuarioActual.nombre, "Salida D: ");
  } else {
    mostrarMensaje(usuarioActual.nombre, "Entrada #: ");
  }

  mostrarAsteriscos();
}

void mostrarCambioPIN(const char mensaje[]) {
  mostrarMensaje(mensaje, "PIN: ");
  mostrarAsteriscos();
}

bool estaEnTurno() {
  return strcmp(usuarioActual.rol, rolesPorFranja[franjaActual]) == 0;
}

// ============================================================
// PERSONAS PRESENTES
// ============================================================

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

// ============================================================
// ACCIONES DE LOS ESTADOS
// ============================================================

void entrarReposo() {
  viendoAmbiente = false;
  aperturaConfirmada = false;
  digitosPIN = 0;

  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, LOW);
  mostrarRol();
}

void entrarEsperandoPIN() {
  digitalWrite(PIN_LED_ROJO, LOW);
  digitosPIN = 0;
  mostrarPantallaPIN();
}

// PIN correcto: mostrar la instrucción y esperar al Hall.
void entrarEsperandoCierre() {
  inicioEsperaPuerta = millis();

  int lecturaActual = digitalRead(PIN_PUERTA);
  muestraAnterior = lecturaActual;

  aperturaConfirmada = lecturaEstablePuerta != -1 &&
                       lecturaEstablePuerta != PUERTA_CERRADA &&
                       lecturaActual != PUERTA_CERRADA;

  Serial.print("PIN valido para ");
  Serial.println(usuarioActual.nombre);

  if (aperturaConfirmada) {
    mostrarMensaje(usuarioActual.nombre, "Cierre la puerta");
  } else {
    mostrarMensaje(usuarioActual.nombre, "Abra la puerta");
  }

  mostrarPresentes();
}

// Solo se ejecuta cuando el Hall confirma el cierre autorizado.
void entrarConcedido() {
  // Dar la orden al servo en cuanto se confirma el movimiento.
  servoPuerta.write(ANGULO_ACTIVO);
  inicioServo = millis();
  servoActivo = true;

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
  digitalWrite(PIN_LED_ROJO, LOW);
  tone(PIN_BUZZER, 1500, 300);
  inicioAviso = millis();

  if (ambienteDisponible) {
    controlarVentilador(ultimoPMV);
  }
}

void entrarDenegado() {
  if (motivo == PIN_INCORRECTO) {
    byte intentos = intentosFallidos[indiceUsuarioActual];

    Serial.print("PIN incorrecto. Intento ");
    Serial.print(intentos);
    Serial.print(" de ");
    Serial.println(MAX_INTENTOS);

    mostrarMensaje("PIN incorrecto", "Intento ");
    lcd.print(intentos);
    lcd.print(" de ");
    lcd.print(MAX_INTENTOS);
  } else if (motivo == FUERA_DE_TURNO) {
    Serial.print("Fuera de turno para el rol ");
    Serial.println(usuarioActual.rol);
    mostrarMensaje("Fuera de turno", usuarioActual.rol);
  } else {
    Serial.println("Tarjeta desconocida.");
    mostrarMensaje("Tarjeta", "desconocida");
  }

  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, HIGH);
  tone(PIN_BUZZER, 350, 300);
  inicioAviso = millis();
}

void entrarBloqueado() {
  Serial.println("Acceso bloqueado por 10 segundos.");
  mostrarMensaje("Acceso bloqueado", "Espere 10 s");

  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, HIGH);
  tone(PIN_BUZZER, 350, 1000);
  inicioAviso = millis();
}

void entrarCambioPIN() {
  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO, LOW);

  confirmandoPIN = false;
  digitosPIN = 0;

  mostrarCambioPIN("Nuevo PIN y #");
  Serial.println("Cambio obligatorio. Escribe un PIN nuevo de 4 digitos.");
}

// ============================================================
// TRANSICIONES
// ============================================================

void configurarMaquina() {
  maquina.AddTransition(REPOSO, VALIDANDO_TARJETA, pideValidarTarjeta);

  maquina.AddTransition(VALIDANDO_TARJETA, ESPERANDO_PIN, pideEsperarPIN);
  maquina.AddTransition(VALIDANDO_TARJETA, ACCESO_DENEGADO, pideDenegar);

  maquina.AddTransition(ESPERANDO_PIN, VALIDANDO_PIN, pideValidarPIN);
  maquina.AddTransition(ESPERANDO_PIN, REPOSO, pideReposo);

  maquina.AddTransition(VALIDANDO_PIN, ESPERANDO_CIERRE, pideEsperarCierre);
  maquina.AddTransition(VALIDANDO_PIN, ACCESO_DENEGADO, pideDenegar);
  maquina.AddTransition(VALIDANDO_PIN, BLOQUEADO, pideBloquear);
  maquina.AddTransition(VALIDANDO_PIN, REPOSO, pideReposo);
  maquina.AddTransition(VALIDANDO_PIN, CAMBIANDO_PIN, pideCambiarPIN);

  maquina.AddTransition(ESPERANDO_CIERRE, ACCESO_CONCEDIDO, pideConceder);
  maquina.AddTransition(ESPERANDO_CIERRE, REPOSO, pideReposo);

  maquina.AddTransition(ACCESO_CONCEDIDO, REPOSO, pideReposo);
  maquina.AddTransition(ACCESO_CONCEDIDO, CAMBIANDO_PIN, pideCambiarPIN);

  maquina.AddTransition(ACCESO_DENEGADO, ESPERANDO_PIN, pideEsperarPIN);
  maquina.AddTransition(ACCESO_DENEGADO, REPOSO, pideReposo);

  maquina.AddTransition(BLOQUEADO, REPOSO, pideReposo);
  maquina.AddTransition(CAMBIANDO_PIN, REPOSO, pideReposo);

  maquina.SetOnEntering(REPOSO, entrarReposo);
  maquina.SetOnEntering(ESPERANDO_PIN, entrarEsperandoPIN);
  maquina.SetOnEntering(ESPERANDO_CIERRE, entrarEsperandoCierre);
  maquina.SetOnEntering(ACCESO_CONCEDIDO, entrarConcedido);
  maquina.SetOnEntering(ACCESO_DENEGADO, entrarDenegado);
  maquina.SetOnEntering(BLOQUEADO, entrarBloqueado);
  maquina.SetOnEntering(CAMBIANDO_PIN, entrarCambioPIN);

  maquina.SetState(REPOSO, false, true);
}

// ============================================================
// HORARIO Y RFID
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

  if ((estado == ESPERANDO_PIN || estado == VALIDANDO_PIN) &&
      !presente[indiceUsuarioActual]) {
    Serial.println("Cambio de turno. Presenta una tarjeta.");
    cambiarEstado(REPOSO);
  } else if (estado == REPOSO && !viendoAmbiente) {
    mostrarRol();
  }
}

bool coincideTarjeta(byte indice) {
  if (indice == INDICE_SANTIAGO && SANTIAGO_USA_7_BYTES) {
    return lector.uid.size == sizeof(UID_SANTIAGO_7) &&
           memcmp(lector.uid.uidByte, UID_SANTIAGO_7,
                  sizeof(UID_SANTIAGO_7)) == 0;
  }

  return lector.uid.size == sizeof(usuariosIniciales[indice].uid) &&
         memcmp(lector.uid.uidByte, usuariosIniciales[indice].uid,
                sizeof(usuariosIniciales[indice].uid)) == 0;
}

void validarTarjeta() {
  actualizarHorario();

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    if (!coincideTarjeta(i)) continue;

    indiceUsuarioActual = i;
    EEPROM.get(direccionUsuario(i), usuarioActual);

    if (!presente[i] && !estaEnTurno()) {
      motivo = FUERA_DE_TURNO;
      cambiarEstado(ACCESO_DENEGADO);
      return;
    }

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
    return;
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
// PIN Y TECLADO
// ============================================================

void validarPIN() {
  actualizarHorario();

  if (maquina.GetState() != VALIDANDO_PIN) return;

  pinIngresado[digitosPIN] = '\0';

  if (strcmp(pinIngresado, usuarioActual.pin) != 0) {
    intentosFallidos[indiceUsuarioActual]++;

    if (intentosFallidos[indiceUsuarioActual] >= MAX_INTENTOS) {
      cambiarEstado(BLOQUEADO);
    } else {
      motivo = PIN_INCORRECTO;
      cambiarEstado(ACCESO_DENEGADO);
    }

    return;
  }

  intentosFallidos[indiceUsuarioActual] = 0;

  if (debeCambiarPIN()) {
    Serial.println("Cambio pendiente. Actualiza tu PIN y presenta la tarjeta de nuevo.");
    cambiarEstado(CAMBIANDO_PIN);
    return;
  }

  cambiarEstado(ESPERANDO_CIERRE);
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
    if (digitosPIN != 4) {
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

void leerTeclado() {
  char tecla = teclado.getKey();
  if (tecla == NO_KEY) return;

  byte estado = maquina.GetState();

  if (estado == CAMBIANDO_PIN) {
    leerCambioPIN(tecla);
    return;
  }

  if (estado == REPOSO) {
    if (tecla == 'A') {
      viendoAmbiente = true;
      mostrarPantallaAmbiente();
    } else if (tecla == '*' && viendoAmbiente) {
      viendoAmbiente = false;
      mostrarRol();
    }

    return;
  }

  if (estado != ESPERANDO_PIN) return;

  if (tecla == '*') {
    digitosPIN = 0;
    mostrarPantallaPIN();
    Serial.println("PIN borrado. Escribelo de nuevo.");
    return;
  }

  if (tecla == '#' || tecla == 'D') {
    if (presente[indiceUsuarioActual] && tecla == '#') {
      mostrarMensaje("Ya esta dentro", "D: salir con PIN");
      return;
    }

    if (!presente[indiceUsuarioActual] && tecla == 'D') {
      mostrarMensaje("Esta fuera", "#: confirmar");
      return;
    }

    if (digitosPIN != 4) {
      mostrarMensaje("PIN incompleto", "Faltan digitos");
      Serial.println("Completa los 4 digitos.");
      return;
    }

    cambiarEstado(VALIDANDO_PIN);
    validarPIN();
    return;
  }

  if (tecla >= '0' && tecla <= '9' && digitosPIN < 4) {
    pinIngresado[digitosPIN] = tecla;
    digitosPIN++;
    mostrarPantallaPIN();
  }
}

// ============================================================
// PUERTA: CONFIRMACION DEL PASO CON EL HALL
// ============================================================

void revisarPuerta() {
  bool esperandoCierre = maquina.GetState() == ESPERANDO_CIERRE;

  if (esperandoCierre && millis() - inicioEsperaPuerta >= PLAZO_PUERTA) {
    Serial.println("Tiempo agotado. Movimiento cancelado.");
    mostrarPresentes();
    cambiarEstado(REPOSO);
    return;
  }

  int lectura = digitalRead(PIN_PUERTA);

  // Dos consultas consecutivas iguales confirman la posición.
  if (lectura != muestraAnterior) {
    muestraAnterior = lectura;
    return;
  }

  bool cerrada = lectura == PUERTA_CERRADA;

  if (lectura != lecturaEstablePuerta) {
    lecturaEstablePuerta = lectura;

    if (cerrada) {
      Serial.println("Puerta cerrada.");
    } else {
      Serial.println("Puerta abierta.");
    }
  }

  if (!esperandoCierre) return;

  if (!cerrada) {
    if (!aperturaConfirmada) {
      aperturaConfirmada = true;
      mostrarMensaje(usuarioActual.nombre, "Cierre la puerta");
    }
    return;
  }

  // El Hall vio la puerta abierta y ahora confirma que se cerró.
  // Esta transición activa el servo y registra un solo movimiento.
  if (aperturaConfirmada) {
    aperturaConfirmada = false;
    Serial.println("Paso confirmado al cerrar la puerta.");
    cambiarEstado(ACCESO_CONCEDIDO);
  }
}

// ============================================================
// RETORNO DEL SERVO, AVISOS Y BLOQUEO
// ============================================================

void revisarAvisos() {
  unsigned long ahora = millis();

  // El servo vuelve solo. La lectura de los demás sensores continúa.
  if (servoActivo && ahora - inicioServo >= DURACION_SERVO) {
    servoPuerta.write(ANGULO_REPOSO);
    servoActivo = false;
    Serial.println("Servo en reposo.");
  }

  byte estado = maquina.GetState();
  unsigned long tiempoPasado = ahora - inicioAviso;

  if (estado == BLOQUEADO && tiempoPasado >= DURACION_BLOQUEO) {
    intentosFallidos[indiceUsuarioActual] = 0;
    Serial.println("Bloqueo terminado. Presenta una tarjeta.");
    cambiarEstado(REPOSO);

  } else if (estado == ACCESO_CONCEDIDO &&
             tiempoPasado >= DURACION_LED && !servoActivo) {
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
// CONFORT TERMICO Y VENTILADOR
// ============================================================

float calcularPMV(float temperatura, float humedad) {
  const float metabolismo = 58.15;
  const float aislamiento = 0.155 * 0.5;
  const float areaRopa = 1.0 + 1.29 * aislamiento;
  const float velocidadAire = 0.10;

  float presionVapor = humedad * 10.0 *
      exp(16.6536 - 4030.183 / (temperatura + 235.0));

  float temperaturaPiel = 35.7 - 0.028 * metabolismo;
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
        (pow(temperaturaRopa + 273.0, 4) -
         pow(temperatura + 273.0, 4));

    perdidaPorRopa = areaRopa * (radiacion + conveccion * diferencia);

    if (temperaturaRopa + aislamiento * perdidaPorRopa > temperaturaPiel) {
      superior = temperaturaRopa;
    } else {
      inferior = temperaturaRopa;
    }
  }

  float perdidaPiel =
      0.00305 * (5733.0 - 6.99 * metabolismo - presionVapor);
  float respiracionHumeda =
      0.000017 * metabolismo * (5867.0 - presionVapor);
  float respiracionSeca =
      0.0014 * metabolismo * (34.0 - temperatura);

  float balance = metabolismo - perdidaPiel - respiracionHumeda
                - respiracionSeca - perdidaPorRopa;

  return (0.303 * exp(-0.036 * metabolismo) + 0.028) * balance;
}

void controlarVentilador(float pmv) {
  byte cantidadPresentes = 0;
  float sumaUmbrales = 0;

  for (byte i = 0; i < CANTIDAD_USUARIOS; i++) {
    if (!presente[i]) continue;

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

  Serial.print("PMV: ");
  Serial.print(pmv, 2);

  if (cantidadPresentes == 0) {
    digitalWrite(PIN_VENTILADOR, RELE_APAGADO);
    Serial.println(" | Sin personas | Ventilador: APAGADO");
    return;
  }

  float umbralGrupo = sumaUmbrales / cantidadPresentes;

  Serial.print(" | Umbral del grupo: ");
  Serial.print(umbralGrupo, 2);

  if (pmv > umbralGrupo) {
    digitalWrite(PIN_VENTILADOR, RELE_ENCENDIDO);
    Serial.println(" | Ventilador: ENCENDIDO");
  } else {
    digitalWrite(PIN_VENTILADOR, RELE_APAGADO);
    Serial.println(" | Ventilador: APAGADO");
  }
}

// ============================================================
// TEMPERATURA, HUMEDAD Y LUZ
// ============================================================

void leerAmbiente() {
  float temperatura = sensorAmbiente.readTemperature();
  float humedad = sensorAmbiente.readHumidity();

  if (isnan(temperatura) || isnan(humedad)) {
    ambienteDisponible = false;
    digitalWrite(PIN_VENTILADOR, RELE_APAGADO);

    Serial.println("No se pudo leer el DHT11.");
    Serial.println("Ventilador apagado: falta una lectura valida.");
    return;
  }

  ultimaTemperatura = temperatura;
  ultimaHumedad = humedad;
  ultimoPMV = calcularPMV(temperatura, humedad);
  ambienteDisponible = true;

  Serial.print("Temperatura: ");
  Serial.print(temperatura, 1);
  Serial.print(" C | Humedad: ");
  Serial.print(humedad, 1);
  Serial.println(" %");

  controlarVentilador(ultimoPMV);
}

void leerLuz() {
  ultimaLuz = analogRead(PIN_LUZ);

  Serial.print("Luz (lectura analogica): ");
  Serial.println(ultimaLuz);

  if (maquina.GetState() == REPOSO && viendoAmbiente) {
    mostrarPantallaAmbiente();
  }
}

// ============================================================
// TAREAS PERIODICAS
// ============================================================

AsyncTask tareaHorario(50, true, actualizarHorario);
AsyncTask tareaRFID(50, true, leerTarjeta);
AsyncTask tareaTeclado(20, true, leerTeclado);
AsyncTask tareaIndicadores(20, true, revisarAvisos);
AsyncTask tareaPuerta(50, true, revisarPuerta);
AsyncTask tareaAmbiente(2000, true, leerAmbiente);
AsyncTask tareaLuz(2000, true, leerLuz);

bool sistemaListo = false;

// ============================================================
// SETUP Y LOOP
// ============================================================

void setup() {
  Serial.begin(9600);

  digitalWrite(PIN_VENTILADOR, RELE_APAGADO);
  pinMode(PIN_VENTILADOR, OUTPUT);

  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_ROJO, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_PUERTA, INPUT_PULLUP);

  servoPuerta.write(ANGULO_REPOSO);
  servoPuerta.attach(PIN_SERVO);

  lcd.begin(16, 2);
  SPI.begin();
  lector.PCD_Init();
  sensorAmbiente.begin();

  if (!prepararEEPROM()) {
    mostrarMensaje("Revisar EEPROM", "Ver monitor");
    Serial.println("El formato de usuarios guardado es distinto.");
    Serial.println("Revisa la version anterior antes de modificar la EEPROM.");
    return;
  }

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

  sistemaListo = true;
}

void loop() {
  if (!sistemaListo) return;

  tareaHorario.Update();
  tareaRFID.Update();
  tareaTeclado.Update();
  tareaIndicadores.Update();
  tareaPuerta.Update();
  tareaAmbiente.Update();
  tareaLuz.Update();
}
