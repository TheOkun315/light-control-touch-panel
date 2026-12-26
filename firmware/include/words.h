// The panel's own words in English or Spanish (version 37). HouseLights sends "LANG:es" or "LANG:en" with its
// heartbeat; the panel keeps the last one, so it starts in the right language even without the Mac. Button names come
// from the show and are never translated. The Spanish follows HouseLights' own Spanish pack (src/lib/i18n/es.json).
// No Arduino code in here: preview/ uses it on a Mac.
#pragma once
#include <string.h>

#include <string>

namespace words {

inline bool &spanish() {
  static bool on = false;
  return on;
}

// The Spanish for a fixed English text; the English itself when there is none or the panel is in English.
inline const char *tr(const char *en) {
  struct Pair {
    const char *en, *es;
  };
  static const Pair ES[] = {
      // Buttons and the bar at the top
      {"Tap again", "Toca otra vez"},
      {"Tap to undo", "Toca para deshacer"},
      {"Ready", "Listo"},
      {"Not listening", "No escucha"},
      {"Offline", "Sin conexión"},
      {"Next:", "Siguiente:"},
      {"End of list", "Fin de la lista"},
      {"Here", "Aquí"},  // "Find this panel" (version 43)
      {"Message from the booth", "Mensaje de la cabina"},  // version 47
      {"Tap when you have read it", "Toca cuando lo hayas leído"},
      // The swipe-up menu and Settings
      {"Panel", "Panel"},
      {"Settings", "Ajustes"},
      {"Lock", "Bloquear"},
      {"Web PIN", "PIN web"},
      {"Mac's IP", "IP Mac"},  // version 49
      {"The Mac's IP", "La IP de la Mac"},
      {"Close", "Cerrar"},
      {"never", "nunca"},
      {"Done", "Listo"},
      {"Screen", "Pantalla"},
      {"Turn around", "Girar"},
      {"PIN lock", "Con PIN"},
      {"Lock: ", "Auto: "},
      {"Landscape", "Horizontal"},
      {"Portrait", "Vertical"},
      {"Normal", "Normal"},
      {"Upside down", "Al revés"},
      {"Off", "No"},
      {"New PIN", "Nuevo PIN"},
      {"Set PIN", "Poner PIN"},
      {"Sooner", "Antes"},
      {"Later", "Después"},
      {"Cancel", "Volver"},
      {"Delete", "Borrar"},
      // The PIN pad
      {"Enter the PIN", "Escribe el PIN"},
      {"Choose a 4-digit PIN", "Elige un PIN de 4 dígitos"},
      {"HouseLights web remote PIN", "PIN del control web"},
      {"Enter it again", "Escríbelo otra vez"},
      {"Too many wrong PINs. Wait a minute", "Bloqueado 1 minuto"},
      {"Wrong PIN", "PIN incorrecto"},
      {"Too easy to guess. Try another", "Muy fácil. Prueba otro"},
      {"They did not match. Try again", "No coinciden. Otra vez"},
      // The lock screen
      {"Touch to unlock", "Toca para desbloquear"},
      {"Touch to wake", "Toca para activar"},
      // Problems with a press
      {"No Wi-Fi", "Sin Wi-Fi"},
      {"HouseLights did not answer", "HouseLights no respondió"},
      {"No connection to the Mac", "Sin conexión con la Mac"},
      {"No connection to the hub", "Sin conexión con el hub"},
      {"The light did not answer", "La luz no respondió"},
      {"Some lights did not answer", "Algunas luces no respondieron"},
      {"The hub could not switch it", "El hub no pudo cambiarla"},
      {"Wi-Fi send failed", "No se pudo enviar por Wi-Fi"},
      {"Not sent", "No se envió"},
      {"The Mac did not answer", "La Mac no respondió"},
      {"HouseLights is busy; try again", "HouseLights está ocupado; intenta de nuevo"},
      // Reasons HouseLights and the Lightkey helper give for a press that did not happen
      {"Panel press expired or panels are off", "El toque llegó tarde o los paneles están apagados"},
      {"Not in this show", "No está en este show"},
      {"Ambiguous button", "Botón repetido"},
      {"The lighting engine command queue is full or stopped", "HouseLights no pudo aceptar el comando"},
      {"Not in config.json", "No está en config.json"},
      {"Nothing assigned yet", "Aún sin asignar"},
      {"Lightkey is not open", "Lightkey no está abierto"},
      {"Could not send", "No se pudo enviar"},
      {"Wrong HouseLights PIN: tap here", "PIN incorrecto: toca aquí"},
      {"Too many wrong PINs, waiting", "Muchos intentos, esperando"},
      // Connection, in the menu
      {"Connected by USB", "Conectado por USB"},
      {"USB: the Mac is not listening", "USB: la Mac no escucha"},
      {"Connected over Wi-Fi", "Conectado por Wi-Fi"},
      {"Not connected", "Sin conexión"},
      {"No answer from the Mac at ", "La Mac no responde en "},
      {"The Mac is off: using the hub", "Mac apagada: por el hub"},
      {"Wi-Fi off", "Wi-Fi apagado"},
      // Updates
      {"Updating the panel...", "Actualizando el panel..."},
      {"Updated. Restarting...", "Actualizado. Reiniciando..."},
  };
  if (!spanish()) return en;
  for (const Pair &p : ES)
    if (!strcmp(p.en, en)) return p.es;
  return en;
}

inline std::string tr(const std::string &en) { return tr(en.c_str()); }

// Names of days and months for the lock screen's date.
inline const char *day(int d, bool shortForm) {
  static const char *en[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char *enShort[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char *es[] = {"Domingo", "Lunes", "Martes", "Miércoles", "Jueves", "Viernes", "Sábado"};
  static const char *esShort[] = {"Dom", "Lun", "Mar", "Mié", "Jue", "Vie", "Sáb"};
  return (spanish() ? (shortForm ? esShort : es) : (shortForm ? enShort : en))[d % 7];
}

inline const char *month(int m, bool shortForm) {
  static const char *en[] = {"January", "February", "March",     "April",   "May",      "June",
                             "July",    "August",   "September", "October", "November", "December"};
  static const char *enShort[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char *es[] = {"enero", "febrero", "marzo",      "abril",   "mayo",      "junio",
                             "julio", "agosto",  "septiembre", "octubre", "noviembre", "diciembre"};
  static const char *esShort[] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"};
  return (spanish() ? (shortForm ? esShort : es) : (shortForm ? enShort : en))[m % 12];
}

}  // namespace words
