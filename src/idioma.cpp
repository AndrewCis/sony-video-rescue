#include "idioma.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {

// Arranca en inglés porque la pieza que se publica es la que más importa que salga bien
// de fábrica. El motor lo cambia a español en su main.
Idioma g_idioma = Idioma::En;

// Compara sin distinguir mayúsculas, y solo el principio: "es_EC.UTF-8" tiene que casar con
// "es", que es como lo escribe casi todo el mundo (LANG, LC_ALL, la salida de 'locale').
bool empiezaPor(const char* s, const char* prefijo) {
	for (; *prefijo; s++, prefijo++) {
		if (!*s) return false;
		if (std::tolower((unsigned char)*s) != std::tolower((unsigned char)*prefijo)) return false;
	}
	return true;
}

}  // namespace

Idioma idiomaActual() { return g_idioma; }
void ponIdioma(Idioma i) { g_idioma = i; }

bool idiomaDeTexto(const char* texto, Idioma* out) {
	if (!texto || !*texto) return false;
	// Se aceptan las formas en que la gente escribe esto de verdad: el código de dos letras,
	// la etiqueta POSIX entera, y el nombre del idioma en el propio idioma. Rechazar
	// "español" porque se esperaba "es" es ser estricto en el sitio donde no cuesta nada
	// ser amable.
	if (empiezaPor(texto, "es") || empiezaPor(texto, "spa") || empiezaPor(texto, "cast")) {
		if (out) *out = Idioma::Es;
		return true;
	}
	if (empiezaPor(texto, "en") || empiezaPor(texto, "ing")) {
		if (out) *out = Idioma::En;
		return true;
	}
	return false;
}

bool ponIdiomaDeEntorno(const char* variable) {
	const char* v = std::getenv(variable);
	if (!v || !*v) return false;
	Idioma i;
	if (!idiomaDeTexto(v, &i)) return false;
	g_idioma = i;
	return true;
}

const char* tr(const char* en, const char* es) {
	return g_idioma == Idioma::Es ? es : en;
}
