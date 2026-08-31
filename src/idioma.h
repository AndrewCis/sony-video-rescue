#pragma once

// El idioma de lo que se le enseña a una persona.
//
// POR QUE ESTO NO ES UN SISTEMA DE i18n. No hay tabla de claves, ni ficheros .po, ni
// catálogos que compilar. Hay una función que recibe las dos versiones del texto y devuelve
// la que toca:
//
//     printf("%s\n", tr("could not open the file", "no se pudo abrir el fichero"));
//
// Las razones, y conviene dejarlas escritas porque la tentación de "hacerlo bien" con
// gettext es fuerte:
//
//   1. Son DOS idiomas y unas cincuenta cadenas. Una tabla de claves separa el texto del
//      sitio donde se usa, y entonces hay que ir a buscarlo para saber qué dice — que es
//      justo lo que hace que las traducciones se queden viejas.
//   2. Con esta forma es IMPOSIBLE que falte una traducción: no compila sin las dos.
//   3. No hay ficheros externos que puedan faltar, ni rutas que resolver, ni un modo
//      degradado en el que la herramienta enseñe identificadores en vez de frases.
//
// Cuándo cambiar de idea: en cuanto haya un tercer idioma, o alguien de fuera quiera aportar
// una traducción sin tocar el código. Ese día esto se migra a una tabla y no antes.
//
// LOS DOS BINARIOS TIENEN PUBLICOS DISTINTOS, y por eso el valor por defecto no está aquí:
//   - 'untrunc' (el motor) es la herramienta de trabajo de quien lo escribió: arranca en
//     ESPAÑOL, y solo una parte pequeña de sus mensajes pasa por esta capa.
//   - 'lossmap' se publica: arranca en INGLES, que es el idioma del sitio al que va.
// Cada 'main' lo declara al empezar. Sin declararlo, gana el inglés.

enum class Idioma { En, Es };

// El idioma que está puesto ahora mismo. Por defecto, inglés.
Idioma idiomaActual();
void ponIdioma(Idioma i);

// Lee el idioma de una cadena como "es", "en", "es_EC.UTF-8" o "English". Devuelve false si
// no la reconoce — y quien llama decide qué hacer, porque no es lo mismo un valor vacío
// (nadie pidió nada) que uno que no se entiende (alguien pidió algo y hay que avisarle).
bool idiomaDeTexto(const char* texto, Idioma* out);

// Toma el idioma de una variable de entorno, si está puesta y se entiende.
// Devuelve true si la variable existía Y se pudo interpretar.
bool ponIdiomaDeEntorno(const char* variable);

// LA función. Devuelve 'en' o 'es' según lo que esté puesto.
//
// Los dos argumentos son literales que viven en el binario, así que el puntero que devuelve
// es válido siempre y no hay que liberarlo.
const char* tr(const char* en, const char* es);
