// BANCO DE PRUEBAS DE CensusModel, SIN PANTALLA.
//
// Por que existe: quien desarrolla esto no puede ver la ventana, pero el lector de censos no
// es un widget — es QtCore puro sobre QString/QJson — asi que SI se puede ejercitar entero y
// medir lo que hace. Ni siquiera crea un QCoreApplication: si algun dia esto necesitara uno,
// seria la señal de que se le colo dependencia de la interfaz.
//
// Lo que se comprueba, en este orden:
//   1) LOS CENSOS REALES DEL REPO. Un banco inventado solo prueba lo que uno ya penso; los
//      ficheros de testbed/ y casos/ traen el formato de verdad, con sus incoherencias.
//   2) EL CASO REAL (1015 clips): la prueba de fuego, con los tres casos raros que costaron
//      el rescate — fantasmas sin alinear, clips sin moov y cabeceras resincronizadas.
//   3) RENDIMIENTO: que el censo de Sony con miles de bloques por clip no se cargue, y que
//      el fichero de 1015 clips no tarde segundos.
//   4) HOSTILES fabricados aqui: ficheros cortados, basura binaria, numeros absurdos, tipos
//      cambiados y esquemas irreconocibles. El contrato es que NADA de eso lanza.
//
// Uso:
//     TestCensusModel.exe [ruta_al_repo]
//     echo %ERRORLEVEL%      <- 0 si todo cuadra, 1 si no
// Sin argumento busca la raiz del repo subiendo desde el directorio actual.

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QTextStream>
#include <QVector>

#include <cstdio>
#include <exception>

#include "../CensusModel.h"

namespace {

int g_ok = 0;
int g_bad = 0;

QTextStream& out() {
	static QTextStream s(stdout);
	return s;
}

void title(const QString& t) {
	out() << "\n=== " << t << " ===\n";
}

void check(bool cond, const QString& what) {
	if (cond) { g_ok++;  out() << "  ok    " << what << "\n"; }
	else      { g_bad++; out() << "  FALLO " << what << "\n"; }
	out().flush();
}

void checkI(qint64 got, qint64 want, const QString& what) {
	if (got == want) { g_ok++; out() << "  ok    " << what << " = " << got << "\n"; }
	else {
		g_bad++;
		out() << "  FALLO " << what << ": esperado " << want << ", obtenido " << got << "\n";
	}
	out().flush();
}

void checkS(const QString& got, const QString& want, const QString& what) {
	if (got == want) { g_ok++; out() << "  ok    " << what << " = \"" << got << "\"\n"; }
	else {
		g_bad++;
		out() << "  FALLO " << what << ": esperado \"" << want << "\", obtenido \"" << got << "\"\n";
	}
	out().flush();
}

void checkD(double got, double want, double tol, const QString& what) {
	const double d = got - want;
	if ((d < 0 ? -d : d) <= tol) { g_ok++; out() << "  ok    " << what << " = " << got << "\n"; }
	else {
		g_bad++;
		out() << "  FALLO " << what << ": esperado " << want << ", obtenido " << got << "\n";
	}
	out().flush();
}

// Volcado de lo que se leyo. Esto no es decoracion: la mitad de las trampas de este proyecto
// se vieron mirando numeros reales, no leyendo codigo.
void dump(const Census& c, qsizetype max_rows) {
	out() << "  familia=" << c.familyName() << "  filas=" << c.rows.size()
	      << "  imagen_bytes=" << c.image_bytes << "  ok=" << (c.ok() ? "si" : "NO") << "\n";
	if (!c.error.isEmpty()) out() << "  error=\"" << c.error << "\"\n";
	if (!c.image.isEmpty()) out() << "  imagen=\"" << c.image << "\"\n";
	for (qsizetype i = 0; i < c.rows.size() && i < max_rows; i++) {
		const CensusRow& r = c.rows.at(i);
		out() << "    [" << r.index << "] off=" << r.off << " end=" << r.end << " bytes=" << r.bytes
		      << " marca='" << r.brand << "' tc='" << r.timecode << "' s=" << r.seconds
		      << " blq=" << r.blocks << " moov=" << (r.has_moov ? 1 : 0)
		      << " cort=" << (r.truncated ? 1 : 0) << " sosp=" << (r.suspicious ? 1 : 0)
		      << " cont=" << r.continuation_of << " estado='" << r.status() << "'"
		      << " nota='" << r.note << "'\n";
	}
	if (c.rows.size() > max_rows) out() << "    ... (" << (c.rows.size() - max_rows) << " filas mas)\n";
	out().flush();
}

// --- utilidades de fichero temporal ---------------------------------------------------

QString g_tmp_dir;

QString writeTemp(const QString& name, const QByteArray& bytes) {
	const QString path = g_tmp_dir + QLatin1Char('/') + name;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		out() << "  FALLO no se pudo escribir el temporal " << path << "\n";
		g_bad++;
		return QString();
	}
	f.write(bytes);
	f.close();
	return path;
}

Census fromText(const QString& name, const char* json) {
	return readCensus(writeTemp(name, QByteArray(json)));
}

// --- localizar la raiz del repo -------------------------------------------------------

bool looksLikeRoot(const QDir& d) {
	return QFileInfo::exists(d.filePath(QStringLiteral("LEEME-PRIMERO.md"))) &&
	       QFileInfo::exists(d.filePath(QStringLiteral("testbed")));
}

QString findRoot(const QString& hint) {
	if (!hint.isEmpty()) {
		QDir d(hint);
		if (looksLikeRoot(d)) return d.absolutePath();
	}
	QDir d = QDir::current();
	for (int up = 0; up < 8; up++) {
		if (looksLikeRoot(d)) return d.absolutePath();
		if (!d.cdUp()) break;
	}
	QDir fallback(QStringLiteral("C:/work/untrunc-master"));
	if (looksLikeRoot(fallback)) return fallback.absolutePath();
	return QString();
}

// --- generador del censo gordo (rendimiento) -------------------------------------------
//
// Reproduce la forma del censo de Sony a lo bestia: 'block_list' de verdad, miles de
// entradas por clip. Es el unico modo de demostrar aqui que esas entradas NO acaban en la
// tabla ni cuestan segundos.
QByteArray makeBigSonyCensus(int clips, int blocks_per_clip) {
	QByteArray b;
	b.reserve(qsizetype(clips) * qsizetype(blocks_per_clip) * 80 + 8192);
	b += "{\n  \"image\": \"C:\\\\dev\\\\gordo.img\",\n";
	b += "  \"image_size\": 31040995328,\n";
	b += "  \"rtmd_blocks\": ";
	b += QByteArray::number(qint64(clips) * blocks_per_clip);
	b += ",\n  \"clips\": [";
	for (int c = 0; c < clips; c++) {
		if (c) b += ",";
		b += "\n    { \"idx\": ";
		b += QByteArray::number(c);
		b += ", \"first_offset\": ";
		b += QByteArray::number(qint64(c) * 1000000000LL);
		b += ", \"end_offset\": ";
		b += QByteArray::number(qint64(c) * 1000000000LL + 500000000LL);
		b += ", \"blocks\": ";
		b += QByteArray::number(blocks_per_clip);
		b += ", \"rtmd_packets\": 24, \"tc_start\": \"11:32:56:08\", \"tc_end\": \"11:33:34:07\"";
		b += ", \"duration_sec_approx\": 39, \"internal_holes\": 0, \"continuation_of\": -1";
		b += ", \"block_list\": [";
		for (int k = 0; k < blocks_per_clip; k++) {
			if (k) b += ",";
			b += "\n        { \"offset\": ";
			b += QByteArray::number(qint64(c) * 1000000000LL + qint64(k) * 19456LL);
			b += ", \"packets\": 24, \"pkt_size\": 19456, \"tc\": \"11:32:56:08\" }";
		}
		b += "\n      ] }";
	}
	b += "\n  ]\n}\n";
	return b;
}

// --- censos hostiles, escritos a mano --------------------------------------------------

// Sony con un 'block_list' lleno de trampas para el recorte previo: corchetes y llaves
// DENTRO de cadenas, comillas escapadas y una barra invertida escapada. Si el recorte no
// respeta las cadenas, aqui se rompe el JSON y las dos filas desaparecen.
const char* const kSonyBlockHostile = R"JSON(
{
  "image": "C:\\dev\\raro.img",
  "image_size": 4096,
  "rtmd_blocks": 2,
  "clips": [
    { "idx": 0, "first_offset": 512, "end_offset": 1536, "blocks": 2, "rtmd_packets": 48,
      "tc_start": "01:00:00:00", "tc_end": "01:00:01:00", "duration_sec_approx": 2,
      "internal_holes": 1, "continuation_of": -1, "block_list": [
        { "offset": 512, "packets": 24, "tc": "a]b[c\"d\\e" },
        { "offset": 1024, "packets": 24, "tc": "]]}}[[{{" }
      ] },
    { "idx": 1, "first_offset": 2048, "end_offset": 3072, "blocks": 0,
      "tc_start": "", "tc_end": "", "duration_sec_approx": 1,
      "internal_holes": 0, "continuation_of": 0, "block_list": [] }
  ]
}
)JSON";

// 'block_list' que no es un array. El recorte tiene que dejarlo pasar tal cual.
const char* const kSonyBlockNotArray =
    "{\"image\":\"x\",\"image_size\":10,\"rtmd_blocks\":1,"
    "\"clips\":[{\"idx\":0,\"first_offset\":0,\"end_offset\":10,\"blocks\":1,\"block_list\":5}]}";

// La palabra "block_list" como VALOR de texto: no debe disparar ningun recorte.
const char* const kMp4BlockWord =
    "{\"image\":\"x\",\"image_bytes\":100,\"ftyp_hits\":1,\"beacons\":1,\"clips\":["
    "{\"index\":0,\"off\":1024,\"end\":2048,\"bytes\":1024,\"brand\":\"mp42\","
    "\"has_moov\":true,\"truncated\":false,\"rooted_at_mdat\":false,"
    "\"note\":\"el block_list estaba vacio: nada que hacer\"}]}";

// Numeros y tipos imposibles: negativos, 1e300, un tamaño escrito como texto, una marca que
// es un numero, un booleano que es una cadena, un 'end' anterior al 'off'.
const char* const kMp4Absurdo = R"JSON(
{
  "image": 7,
  "image_bytes": -50,
  "clips": [
    {"index": -3, "off": -5, "end": 1e300, "bytes": "hola", "brand": 42,
     "has_moov": "si", "truncated": 1, "rooted_at_mdat": true, "note": null},
    {"index": 99999999999999, "off": 1e300, "end": 1e300, "bytes": -7, "brand": "mp42", "note": "x"},
    {"index": 3, "off": 4096, "end": 2048, "bytes": 0, "brand": "qt  ", "note": ""}
  ]
}
)JSON";

// Las cuatro combinaciones de la regla de SOSPECHOSO.
const char* const kMp4Sospechosos = R"JSON(
{
  "image": "x", "image_bytes": 100000, "ftyp_hits": 2, "beacons": 4,
  "clips": [
    {"index": 0, "off": 1000, "end": 2000000, "bytes": 1999000, "brand": "",
     "has_moov": false, "truncated": false, "rooted_at_mdat": true,
     "note": "sin cabecera: solo datos, necesita referencia"},
    {"index": 1, "off": 1024, "end": 2000000, "bytes": 1998976, "brand": "",
     "has_moov": false, "truncated": false, "rooted_at_mdat": true,
     "note": "sin cabecera: solo datos, necesita referencia"},
    {"index": 2, "off": 1000, "end": 2000000, "bytes": 1999000, "brand": "qt  ",
     "has_moov": true, "truncated": false, "rooted_at_mdat": false,
     "note": "completo: deberia abrirse tal cual"},
    {"index": 3, "off": 1024, "end": 2000000, "bytes": 1998976, "brand": "qt  ",
     "has_moov": true, "truncated": false, "rooted_at_mdat": false,
     "note": "SOSPECHOSO: 'ftyp' sin alinear a sector; un fichero real empieza en un limite de cluster"}
  ]
}
)JSON";

// TS con mas paquetes de los que caben en un int (el motor los escribe desde un int64).
const char* const kTsDesbordado =
    "{\"image\":\"x\",\"image_size\":9999,\"ts_islands\":1,\"recordings\":["
    "{\"idx\":0,\"first_offset\":0,\"end_offset\":188,\"packets\":5000000000,"
    "\"pts_start_90k\":0,\"pts_end_90k\":90000,\"duration_sec_approx\":1,\"continuation_of\":-1}]}";

// Basura mezclada dentro del array de clips.
const char* const kMp4ConBasura =
    "{\"image\":\"x\",\"image_bytes\":1,\"beacons\":0,\"clips\":[null,5,\"texto\",[],"
    "{\"index\":7,\"off\":512,\"end\":1024,\"bytes\":512,\"brand\":\"mp41\",\"note\":\"completo: ok\"},true]}";

const char* const kSonyVacio  = "{\"image\":\"x\",\"image_size\":5,\"rtmd_blocks\":0,\"clips\":[]}";
const char* const kMp4Vacio   = "{\"image\":\"x\",\"image_bytes\":5,\"ftyp_hits\":0,\"beacons\":0,\"clips\":[]}";
const char* const kSinEsquema = "{\"clips\":[]}";
const char* const kNoObjeto   = "[1,2,3]";
const char* const kOtraCosa   = "{\"hola\":1,\"adios\":[2,3]}";

}  // namespace

int main(int argc, char** argv) {
	try {
		out() << "banco de CensusModel (sin pantalla)\n";

		const QString root = findRoot(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString());
		if (root.isEmpty()) {
			out() << "NO SE ENCUENTRA LA RAIZ DEL REPO. Pasala como argumento:\n"
			      << "    TestCensusModel.exe C:/work/untrunc-master\n"
			      << "Sin los censos reales esto no verifica nada, asi que se declara FALLO.\n";
			out().flush();
			return 1;
		}
		out() << "raiz del repo: " << root << "\n";

		g_tmp_dir = QDir::tempPath() + QStringLiteral("/untrunc_censusmodel_test");
		QDir().mkpath(g_tmp_dir);
		out() << "temporales en: " << g_tmp_dir << "\n";

		// ================================================================================
		title(QStringLiteral("1. Sony real - testbed/carving/image1.bin.clipmap.json"));
		{
			const Census c = readCensus(root + QStringLiteral("/testbed/carving/image1.bin.clipmap.json"));
			dump(c, 10);
			check(c.ok(), QStringLiteral("el censo se lee sin error"));
			check(c.family == CensusFamily::Sony, QStringLiteral("familia = Sony"));
			checkS(c.familyName(), QStringLiteral("Sony XAVC"), QStringLiteral("nombre de familia"));
			checkI(c.image_bytes, 498597888LL, QStringLiteral("image_size (la clave de Sony, no image_bytes)"));
			checkI(c.rows.size(), 3, QStringLiteral("numero de clips"));
			if (c.rows.size() == 3) {
				const CensusRow& r0 = c.rows.at(0);
				checkI(r0.index, 0, QStringLiteral("clip0.index"));
				checkI(r0.off, 33554432LL, QStringLiteral("clip0.off"));
				checkI(r0.end, 239066551LL, QStringLiteral("clip0.end"));
				checkI(r0.bytes, 205512119LL, QStringLiteral("clip0.bytes (Sony no lo declara: end-off)"));
				checkI(r0.blocks, 17, QStringLiteral("clip0.blocks (rtmd)"));
				checkD(r0.seconds, 18.0, 0.001, QStringLiteral("clip0.seconds"));
				checkS(r0.timecode, QStringLiteral("11:32:56:08 -> 11:33:13:07"), QStringLiteral("clip0.timecode"));
				checkI(r0.continuation_of, -1, QStringLiteral("clip0.continuation_of"));
				check(r0.brand.isEmpty(), QStringLiteral("clip0.brand vacia (Sony no tiene ftyp en el censo)"));
				check(!r0.has_moov && !r0.truncated, QStringLiteral("clip0 sin banderas de MP4"));
				checkS(r0.status(), QStringLiteral("sin incidencias"), QStringLiteral("clip0.status"));

				const CensusRow& r2 = c.rows.at(2);
				checkI(r2.continuation_of, 0, QStringLiteral("clip2.continuation_of (es continuacion del 0)"));
				checkS(r2.status(), QStringLiteral("continuacion del clip 0"), QStringLiteral("clip2.status"));
				// LA TRAMPA: 391.012.146 NO es multiplo de 512. En un censo MP4 eso seria un
				// fantasma; aqui es un clip real, porque Sony enraiza en un bloque rtmd, que
				// no tiene nada que ver con la geometria del disco.
				checkI(r2.off % 512, 306, QStringLiteral("clip2.off NO esta alineado a sector"));
				check(!r2.suspicious, QStringLiteral("clip2 NO se marca sospechoso (la regla es solo de MP4)"));
			}
			int susp = 0;
			for (qsizetype i = 0; i < c.rows.size(); i++) if (c.rows.at(i).suspicious) susp++;
			checkI(susp, 0, QStringLiteral("sospechosos en un censo Sony"));
		}

		// ================================================================================
		title(QStringLiteral("2. MPEG-TS real - testbed/ts/image-ts.bin.tsmap.json"));
		{
			const Census c = readCensus(root + QStringLiteral("/testbed/ts/image-ts.bin.tsmap.json"));
			dump(c, 10);
			check(c.ok(), QStringLiteral("el censo se lee sin error"));
			check(c.family == CensusFamily::MpegTs, QStringLiteral("familia = MPEG-TS"));
			checkS(c.familyName(), QStringLiteral("MPEG-TS/AVCHD"), QStringLiteral("nombre de familia"));
			checkI(c.image_bytes, 165675008LL, QStringLiteral("image_size"));
			// TRAMPA DEL FORMATO: la cabecera dice "ts_islands": 3 y el array trae DOS
			// grabaciones. Las islas son trozos de TS contiguos, no grabaciones; quien use
			// el numero de la cabecera para dimensionar la tabla se queda con una fila
			// fantasma. Se cuentan las filas del array y punto.
			checkI(c.rows.size(), 2, QStringLiteral("grabaciones (el array manda, no 'ts_islands')"));
			if (c.rows.size() == 2) {
				const CensusRow& r0 = c.rows.at(0);
				checkI(r0.off, 6291456LL, QStringLiteral("rec0.off"));
				checkI(r0.end, 162529364LL, QStringLiteral("rec0.end"));
				checkI(r0.bytes, 156237908LL, QStringLiteral("rec0.bytes (TS no lo declara: end-off)"));
				checkI(r0.blocks, 447597, QStringLiteral("rec0.blocks = paquetes TS"));
				checkD(r0.seconds, 13.013, 0.001, QStringLiteral("rec0.seconds (decimal, no entero)"));
				check(r0.timecode.isEmpty(), QStringLiteral("rec0 sin timecode (TS no lo trae)"));
				check(!r0.suspicious, QStringLiteral("rec0 no sospechoso"));
				checkI(c.rows.at(1).blocks, 336047, QStringLiteral("rec1.blocks"));
				checkD(c.rows.at(1).seconds, 4.83817, 0.0001, QStringLiteral("rec1.seconds"));
			}
		}

		// ================================================================================
		title(QStringLiteral("3. MP4 generico real - testbed/generic/hostiles/A-wrap-stsz4M.img.mp4map.json"));
		{
			const Census c = readCensus(root + QStringLiteral("/testbed/generic/hostiles/A-wrap-stsz4M.img.mp4map.json"));
			dump(c, 10);
			check(c.ok(), QStringLiteral("el censo se lee sin error"));
			check(c.family == CensusFamily::Mp4, QStringLiteral("familia = MP4"));
			checkS(c.familyName(), QStringLiteral("MP4/MOV generico"), QStringLiteral("nombre de familia"));
			checkI(c.image_bytes, 2097256LL, QStringLiteral("image_bytes (aqui la clave se llama distinto)"));
			checkI(c.rows.size(), 1, QStringLiteral("numero de clips"));
			if (c.rows.size() == 1) {
				const CensusRow& r = c.rows.at(0);
				checkS(r.brand, QStringLiteral("mp42"), QStringLiteral("clip0.brand"));
				checkI(r.bytes, 2097256LL, QStringLiteral("clip0.bytes (declarado por el censo)"));
				check(r.has_moov, QStringLiteral("clip0.has_moov"));
				check(!r.truncated, QStringLiteral("clip0 no truncado"));
				check(!r.suspicious, QStringLiteral("clip0 no sospechoso (empieza en el byte 0)"));
				checkI(r.continuation_of, -1, QStringLiteral("clip0.continuation_of (MP4 no lo trae)"));
				checkS(r.status(), QStringLiteral("completo"), QStringLiteral("clip0.status = titular de la nota"));
			}
		}

		// ================================================================================
		title(QStringLiteral("4. EL CASO REAL - casos/rescate-2026-08/datos.img.mp4map.json"));
		{
			QElapsedTimer t;
			t.start();
			const Census c = readCensus(root + QStringLiteral("/casos/rescate-2026-08/datos.img.mp4map.json"));
			const qint64 ms = t.elapsed();
			out() << "  leido en " << ms << " ms\n";
			dump(c, 3);

			check(c.ok(), QStringLiteral("el censo se lee sin error"));
			check(c.family == CensusFamily::Mp4, QStringLiteral("familia = MP4"));
			checkI(c.rows.size(), 1015, QStringLiteral("LA CIFRA: clips del rescate real"));
			checkI(c.image_bytes, 643171352576LL, QStringLiteral("image_bytes (643 GB: no cabe en int)"));
			checkS(c.image, QStringLiteral("E:\\rescate\\datos.img"),
			       QStringLiteral("ruta de la imagen con las barras sin escapar"));
			// Menos de dos segundos con margen de sobra: lo que caza esto es un recorrido
			// cuadratico (releer el documento por fila), que aqui serian minutos.
			check(ms < 2000, QStringLiteral("tarda menos de 2 s"));

			if (c.rows.size() == 1015) {
				int susp = 0, sin_moov = 0, cortados = 0, indices_mal = 0, orden_mal = 0, bytes_mal = 0;
				qint64 total = 0;
				QVector<int> susp_idx;
				for (qsizetype i = 0; i < c.rows.size(); i++) {
					const CensusRow& r = c.rows.at(i);
					if (r.index != int(i)) indices_mal++;
					if (i > 0 && r.off <= c.rows.at(i - 1).off) orden_mal++;
					if (r.bytes != r.end - r.off) bytes_mal++;
					if (r.suspicious) { susp++; susp_idx.append(r.index); }
					if (!r.has_moov) sin_moov++;
					if (r.truncated) cortados++;
					total += r.bytes;
				}
				checkI(indices_mal, 0, QStringLiteral("filas con el indice cambiado"));
				checkI(orden_mal, 0, QStringLiteral("filas fuera de orden por offset"));
				checkI(bytes_mal, 0, QStringLiteral("filas donde bytes != end-off"));
				checkI(total, 578096464123LL, QStringLiteral("suma de bytes (los ~538 GB del rescate)"));
				checkI(sin_moov, 11, QStringLiteral("clips SIN moov"));
				checkI(cortados, 0, QStringLiteral("clips truncados (este censo no trae ninguno)"));

				// LOS FANTASMAS. Este censo se escribio ANTES de que el motor supiera marcar
				// SOSPECHOSO, asi que sus notas son inocentes: si la interfaz se fiara del
				// texto saldrian cero. Salen seis porque la regla se recalcula aqui.
				out() << "  sospechosos detectados:";
				for (int k = 0; k < susp_idx.size(); k++) out() << " c" << susp_idx.at(k);
				out() << "\n";
				checkI(susp, 6, QStringLiteral("SOSPECHOSOS recalculados (5 'mdat' + el ftyp del c888)"));
				check(susp_idx.contains(51) && susp_idx.contains(58) && susp_idx.contains(968) &&
				          susp_idx.contains(969) && susp_idx.contains(970),
				      QStringLiteral("los cinco 'mdat' sin alinear"));
				check(susp_idx.contains(888), QStringLiteral("el c888: 'ftyp' legible pero sin alinear"));

				const CensusRow& c51 = c.rows.at(51);
				checkS(c51.note, QStringLiteral("sin cabecera: solo datos, necesita referencia"),
				       QStringLiteral("c51 conserva su nota original"));
				check(c51.brand.isEmpty(), QStringLiteral("c51 sin marca (no tiene ftyp)"));
				checkS(c51.status(), QStringLiteral("SOSPECHOSO: sin alinear"),
				       QStringLiteral("c51.status manda sobre la nota amable"));

				const CensusRow& c888 = c.rows.at(888);
				checkS(c888.brand, QStringLiteral("qt  "), QStringLiteral("c888.brand (con los dos espacios)"));
				check(!c888.has_moov, QStringLiteral("c888 sin moov"));
				checkI(c888.off % 512, 78, QStringLiteral("c888.off sin alinear"));

				checkS(c.rows.at(0).status(), QStringLiteral("completo"), QStringLiteral("c0.status"));
				checkS(c.rows.at(23).status(), QStringLiteral("cabecera danada"),
				       QStringLiteral("c23.status (nota separada por coma)"));
				checkS(c.rows.at(1013).status(), QStringLiteral("sin moov"),
				       QStringLiteral("c1013.status (sin moov pero alineado: NO sospechoso)"));
				check(!c.rows.at(1013).suspicious, QStringLiteral("c1013 no es sospechoso"));
			}
		}

		// ================================================================================
		title(QStringLiteral("5. Rendimiento: 'block_list' NO se carga"));
		{
			// El censo real mas gordo del repo: 275 KB de los que casi todo son 3040 bloques
			// que esta tabla no necesita.
			const QString path = root + QStringLiteral("/testbed/carving/flashE.img.clipmap.json");
			QElapsedTimer t;
			t.start();
			const Census c = readCensus(path);
			const qint64 ms = t.elapsed();
			out() << "  flashE.img.clipmap.json (" << QFileInfo(path).size() << " bytes) leido en " << ms << " ms\n";
			check(c.ok(), QStringLiteral("flashE se lee sin error"));
			checkI(c.rows.size(), 13, QStringLiteral("clips de flashE"));
			checkI(c.image_bytes, 31040995328LL, QStringLiteral("image_size de flashE"));
			check(ms < 500, QStringLiteral("flashE tarda menos de 0,5 s"));
			if (c.rows.size() == 13) {
				checkI(c.rows.at(0).blocks, 38, QStringLiteral("clip0.blocks (el RECUENTO, no la lista)"));
				checkI(c.rows.at(2).blocks, 511, QStringLiteral("clip2.blocks"));
				// Unico clip del repo con huecos internos: es lo unico malo que sabe decir un
				// censo de Sony, asi que la nota se redacta a partir de ese numero.
				checkS(c.rows.at(1).note, QStringLiteral("2 hueco(s) interno(s)"),
				       QStringLiteral("clip1.note derivada de internal_holes"));
				checkS(c.rows.at(1).status(), QStringLiteral("2 hueco(s) interno(s)"), QStringLiteral("clip1.status"));
				qsizetype nota_mas_larga = 0;
				for (qsizetype i = 0; i < c.rows.size(); i++)
					if (c.rows.at(i).note.size() > nota_mas_larga) nota_mas_larga = c.rows.at(i).note.size();
				check(nota_mas_larga < 100, QStringLiteral("ninguna fila arrastra la lista de bloques en la nota"));
			}

			// Y ahora a lo bestia: 200 clips x 1500 bloques = 300.000 entradas, ~22 MB.
			const QByteArray big = makeBigSonyCensus(200, 1500);
			const QString big_path = writeTemp(QStringLiteral("gordo.img.clipmap.json"), big);
			out() << "  censo sintetico: " << big.size() << " bytes, 300.000 bloques\n";
			QElapsedTimer t2;
			t2.start();
			const Census bc = readCensus(big_path);
			const qint64 ms2 = t2.elapsed();
			out() << "  leido en " << ms2 << " ms\n";
			check(bc.ok(), QStringLiteral("el censo gordo se lee sin error"));
			checkI(bc.rows.size(), 200, QStringLiteral("clips del censo gordo"));
			if (bc.rows.size() == 200) checkI(bc.rows.at(199).blocks, 1500, QStringLiteral("clip199.blocks"));
			check(ms2 < 5000, QStringLiteral("22 MB con 300.000 bloques en menos de 5 s"));
		}

		// ================================================================================
		title(QStringLiteral("6. Hostiles: ficheros rotos"));
		{
			const Census c = readCensus(g_tmp_dir + QStringLiteral("/no-existe-esto.clipmap.json"));
			check(!c.error.isEmpty(), QStringLiteral("fichero inexistente -> error"));
			check(!c.ok() && c.rows.isEmpty(), QStringLiteral("fichero inexistente -> sin filas"));
			check(c.family == CensusFamily::Unknown, QStringLiteral("fichero inexistente -> familia desconocida"));
			checkS(c.familyName(), QStringLiteral("desconocida"), QStringLiteral("nombre de familia desconocida"));
		}
		{
			const Census c = readCensus(writeTemp(QStringLiteral("vacio.mp4map.json"), QByteArray()));
			check(!c.ok() && !c.error.isEmpty(), QStringLiteral("fichero de 0 bytes -> error"));
			out() << "    (\"" << c.error << "\")\n";
		}
		{
			QByteArray basura;
			for (int i = 0; i < 4096; i++) basura.append(char(i * 37 & 0xFF));
			const Census c = readCensus(writeTemp(QStringLiteral("basura.mp4map.json"), basura));
			check(!c.ok() && c.rows.isEmpty(), QStringLiteral("4 KB de basura binaria -> error, sin filas"));
		}
		{
			// Cortado justo por la mitad de un 'block_list': el caso de la corrida que murio.
			QFile f(root + QStringLiteral("/testbed/carving/flashE.img.clipmap.json"));
			QByteArray whole;
			if (f.open(QIODevice::ReadOnly)) { whole = f.readAll(); f.close(); }
			const Census c = readCensus(writeTemp(QStringLiteral("cortado.clipmap.json"), whole.left(whole.size() * 6 / 10)));
			check(!c.ok() && c.rows.isEmpty(), QStringLiteral("censo cortado al 60% -> error, sin filas a medias"));
			out() << "    (\"" << c.error << "\")\n";
		}
		{
			const Census c = fromText(QStringLiteral("array.mp4map.json"), kNoObjeto);
			check(!c.ok(), QStringLiteral("JSON que es un array, no un objeto -> error"));
		}
		{
			const Census c = fromText(QStringLiteral("otracosa.mp4map.json"), kOtraCosa);
			check(!c.ok() && c.family == CensusFamily::Unknown,
			      QStringLiteral("objeto JSON sin 'clips' ni 'recordings' -> esquema desconocido"));
		}
		{
			const Census c = fromText(QStringLiteral("sinesquema.mp4map.json"), kSinEsquema);
			check(!c.ok() && c.family == CensusFamily::Unknown,
			      QStringLiteral("'clips' vacio y sin cabeceras -> no se puede saber la familia"));
		}
		{
			const Census c = readCensus(g_tmp_dir);   // un directorio, no un fichero
			check(!c.ok() && !c.error.isEmpty(), QStringLiteral("una carpeta en vez de un fichero -> error"));
		}
		{
			const Census c = readCensus(QString());
			check(!c.ok(), QStringLiteral("ruta vacia -> error"));
		}

		// ================================================================================
		title(QStringLiteral("7. Hostiles: contenido retorcido"));
		{
			const Census c = fromText(QStringLiteral("hostil.clipmap.json"), kSonyBlockHostile);
			dump(c, 5);
			check(c.ok() && c.family == CensusFamily::Sony, QStringLiteral("Sony con block_list trampeado"));
			checkI(c.rows.size(), 2, QStringLiteral("clips (corchetes y comillas dentro de las cadenas)"));
			if (c.rows.size() == 2) {
				checkI(c.rows.at(0).bytes, 1024, QStringLiteral("clip0.bytes"));
				checkI(c.rows.at(0).blocks, 2, QStringLiteral("clip0.blocks"));
				checkS(c.rows.at(0).note, QStringLiteral("1 hueco(s) interno(s)"), QStringLiteral("clip0.note"));
				checkS(c.rows.at(0).timecode, QStringLiteral("01:00:00:00 -> 01:00:01:00"), QStringLiteral("clip0.timecode"));
				check(c.rows.at(1).timecode.isEmpty(), QStringLiteral("clip1 con timecodes vacios -> sin rango"));
				checkS(c.rows.at(1).status(), QStringLiteral("continuacion del clip 0"), QStringLiteral("clip1.status"));
			}
		}
		{
			const Census c = fromText(QStringLiteral("noarray.clipmap.json"), kSonyBlockNotArray);
			check(c.ok() && c.rows.size() == 1, QStringLiteral("'block_list' que es un numero -> se lee igual"));
		}
		{
			const Census c = fromText(QStringLiteral("palabra.mp4map.json"), kMp4BlockWord);
			check(c.ok() && c.rows.size() == 1, QStringLiteral("\"block_list\" como texto de la nota -> no rompe nada"));
			if (c.rows.size() == 1)
				checkS(c.rows.at(0).note, QStringLiteral("el block_list estaba vacio: nada que hacer"),
				       QStringLiteral("la nota llega entera"));
		}
		{
			const Census c = fromText(QStringLiteral("absurdo.mp4map.json"), kMp4Absurdo);
			dump(c, 5);
			check(c.ok(), QStringLiteral("numeros absurdos -> se lee sin error"));
			checkI(c.image_bytes, 0, QStringLiteral("image_bytes negativo -> 0"));
			check(c.image.isEmpty(), QStringLiteral("'image' que es un numero -> texto vacio"));
			checkI(c.rows.size(), 3, QStringLiteral("filas"));
			if (c.rows.size() == 3) {
				const CensusRow& a = c.rows.at(0);
				// Un indice que NO se pudo leer vale -1, o sea "no se sabe" (arreglo A3a).
				// Antes recortaba a 0, que es un indice PERFECTAMENTE VALIDO: el clip 0. O sea
				// que "no lo pude leer" y "es el primero" salian indistinguibles. Es la trampa
				// 93 y su modulo hermano ya lo hacia bien en el mismo commit.
				checkI(a.index, -1, QStringLiteral("index -3 -> -1 (no se sabe, NO 0)"));
				checkI(a.off, 0, QStringLiteral("off -5 -> 0"));
				checkI(a.end, 0, QStringLiteral("end 1e300 -> 0 (fuera del rango exacto)"));
				checkI(a.bytes, 0, QStringLiteral("bytes \"hola\" -> 0, no un numero inventado"));
				check(a.brand.isEmpty(), QStringLiteral("brand que es un numero -> vacia"));
				check(!a.has_moov, QStringLiteral("has_moov \"si\" (texto) -> false"));
				check(a.truncated, QStringLiteral("truncated 1 -> true"));
				check(a.note.isEmpty(), QStringLiteral("note null -> vacia"));
				// Esta fila trae el 'off' ILEGIBLE ademas de truncated=1. Desde el arreglo
				// de la auditoria, un offset que no se pudo leer NO absuelve: se marca
				// sospechoso (la gravedad manda sobre 'cortado') y el estado dice el motivo
				// de verdad, en vez de afirmar una alineacion que nadie pudo mirar.
				checkS(a.status(), QStringLiteral("SOSPECHOSO: no se pudo leer su offset"),
				       QStringLiteral("offset ilegible: el estado dice el motivo, no 'sin alinear'"));

				// Idem por arriba: INT_MAX era un numero concreto inventado para un dato
				// ilegible. Ahora dice -1 igual que por abajo — un solo valor para "no se sabe".
				checkI(c.rows.at(1).index, -1, QStringLiteral("index enorme -> -1 (no se sabe, NO INT_MAX)"));
				checkI(c.rows.at(1).bytes, 0, QStringLiteral("bytes -7 -> 0"));

				checkI(c.rows.at(2).bytes, 0, QStringLiteral("end < off -> bytes 0, nunca negativo"));
				checkS(c.rows.at(2).status(), QStringLiteral("vacio"), QStringLiteral("status con 0 bytes"));

				// OJO: 'index' ya NO entra en esta cuenta. Desde el arreglo A3a, -1 en index
				// significa "no se sabe" y es un valor LEGITIMO, no un imposible. Contarlo
				// aqui convertiria el arreglo en un fallo del banco. Los demas campos si
				// siguen sin poder ser negativos.
				int negativos = 0;
				for (qsizetype i = 0; i < c.rows.size(); i++) {
					const CensusRow& r = c.rows.at(i);
					if (r.off < 0 || r.end < 0 || r.bytes < 0 || r.blocks < 0 || r.seconds < 0 ||
					    r.continuation_of < -2) negativos++;
				}
				checkI(negativos, 0, QStringLiteral("campos con valores imposibles (index -1 = 'no se sabe', no cuenta)"));
			}
		}
		{
			const Census c = fromText(QStringLiteral("sospechosos.mp4map.json"), kMp4Sospechosos);
			dump(c, 5);
			checkI(c.rows.size(), 4, QStringLiteral("filas de la matriz de sospecha"));
			if (c.rows.size() == 4) {
				check(c.rows.at(0).suspicious,  QStringLiteral("'mdat' sin alinear -> SOSPECHOSO"));
				check(!c.rows.at(1).suspicious, QStringLiteral("'mdat' alineado -> normal (sin cabecera, pero real)"));
				check(c.rows.at(2).suspicious,  QStringLiteral("'ftyp' sin alinear -> SOSPECHOSO (el caso c888)"));
				check(c.rows.at(3).suspicious,  QStringLiteral("nota que ya dice SOSPECHOSO -> se respeta"));
				checkS(c.rows.at(1).status(), QStringLiteral("sin cabecera"), QStringLiteral("status del alineado"));
				checkS(c.rows.at(0).status(), QStringLiteral("SOSPECHOSO: sin alinear"), QStringLiteral("status del fantasma"));
			}
		}
		{
			const Census c = fromText(QStringLiteral("desbordado.tsmap.json"), kTsDesbordado);
			check(c.ok() && c.family == CensusFamily::MpegTs, QStringLiteral("TS con paquetes desbordados"));
			if (c.rows.size() == 1)
				// 'blocks' pasó a 64 bits tras la auditoria. Recortar a INT_MAX evitaba el
				// desbordamiento pero AFIRMABA una cifra que nadie midio, y no es hipotetico:
				// una imagen de 643 GB son ~3,4e9 paquetes de 188 B, muy por encima de INT_MAX,
				// y el motor los escribe sin acotar. Ahora se conserva el numero de verdad.
				checkI(c.rows.at(0).blocks, 5000000000LL,
				       QStringLiteral("5.000.000.000 paquetes: se conserva, no se recorta a INT_MAX"));
		}
		{
			const Census c = fromText(QStringLiteral("basurilla.mp4map.json"), kMp4ConBasura);
			check(c.ok() && c.family == CensusFamily::Mp4, QStringLiteral("clips con basura mezclada"));
			checkI(c.rows.size(), 1, QStringLiteral("solo cuenta el elemento que es un objeto"));
			if (c.rows.size() == 1) checkI(c.rows.at(0).index, 7, QStringLiteral("y ese trae su indice"));
		}
		{
			const Census c = fromText(QStringLiteral("vacio-sony.clipmap.json"), kSonyVacio);
			check(c.ok() && c.family == CensusFamily::Sony && c.rows.isEmpty(),
			      QStringLiteral("Sony con 0 clips -> valido (la familia sale de 'rtmd_blocks')"));
		}
		{
			const Census c = fromText(QStringLiteral("vacio-mp4.mp4map.json"), kMp4Vacio);
			check(c.ok() && c.family == CensusFamily::Mp4 && c.rows.isEmpty(),
			      QStringLiteral("MP4 con 0 clips -> valido (la familia sale de 'ftyp_hits')"));
		}

		// ================================================================================
		title(QStringLiteral("8. status() directo"));
		{
			CensusRow r;
			r.bytes = 100;
			r.truncated = true;
			r.note = QStringLiteral("moov presente pero el fichero se corta");
			checkS(r.status(), QStringLiteral("cortado"), QStringLiteral("truncado manda sobre la nota"));
			r.suspicious = true;
			checkS(r.status(), QStringLiteral("SOSPECHOSO: sin alinear"), QStringLiteral("sospechoso manda sobre todo"));
			CensusRow r2;
			r2.bytes = 100;
			checkS(r2.status(), QStringLiteral("sin incidencias"), QStringLiteral("fila limpia sin nota"));
		}

		// ================================================================================
		title(QStringLiteral("9. readAllCensuses"));
		{
			const QVector<Census> v = readAllCensuses(root + QStringLiteral("/testbed/carving/image1.bin"));
			checkI(v.size(), 1, QStringLiteral("image1.bin solo tiene el sidecar de Sony"));
			if (v.size() == 1) {
				check(v.at(0).family == CensusFamily::Sony, QStringLiteral("y es el de Sony"));
				checkI(v.at(0).rows.size(), 3, QStringLiteral("con sus 3 clips"));
			}
		}
		{
			// Pasarle el .json en vez de la imagen: es lo que pasa cuando el usuario arrastra
			// el sidecar a la ventana. Sin quitar el sufijo se buscaria '.clipmap.json.clipmap.json'.
			const QVector<Census> v = readAllCensuses(root + QStringLiteral("/testbed/carving/image1.bin.clipmap.json"));
			checkI(v.size(), 1, QStringLiteral("se le quita el sufijo a la ruta del sidecar"));
		}
		{
			const QVector<Census> v = readAllCensuses(root + QStringLiteral("/casos/rescate-2026-08/datos.img"));
			checkI(v.size(), 1, QStringLiteral("el caso real tiene solo el sidecar MP4"));
			if (v.size() == 1) checkI(v.at(0).rows.size(), 1015, QStringLiteral("y trae los 1015 clips"));
		}
		{
			// Dos familias sobre la misma imagen: tienen que salir en el orden de la cabecera.
			writeTemp(QStringLiteral("mixta.img.clipmap.json"), QByteArray(kSonyVacio));
			writeTemp(QStringLiteral("mixta.img.mp4map.json"), QByteArray(kMp4BlockWord));
			const QVector<Census> v = readAllCensuses(g_tmp_dir + QStringLiteral("/mixta.img"));
			checkI(v.size(), 2, QStringLiteral("dos sidecars -> dos censos"));
			if (v.size() == 2) {
				check(v.at(0).family == CensusFamily::Sony, QStringLiteral("primero Sony"));
				check(v.at(1).family == CensusFamily::Mp4, QStringLiteral("despues MP4"));
			}
		}
		{
			// Un sidecar roto NO se esconde: se devuelve con el error puesto. Callarlo diria
			// "no hay censo de esta familia" cuando lo que hay es un censo que hay que rehacer.
			writeTemp(QStringLiteral("rota.img.tsmap.json"), QByteArray("{\"recordings\": [ esto no es json"));
			const QVector<Census> v = readAllCensuses(g_tmp_dir + QStringLiteral("/rota.img"));
			checkI(v.size(), 1, QStringLiteral("el sidecar roto se devuelve igual"));
			if (v.size() == 1) check(!v.at(0).error.isEmpty(), QStringLiteral("y con el error dentro"));
		}
		{
			const QVector<Census> v = readAllCensuses(g_tmp_dir + QStringLiteral("/no-hay-nada.img"));
			checkI(v.size(), 0, QStringLiteral("imagen sin sidecars -> lista vacia"));
			checkI(readAllCensuses(QString()).size(), 0, QStringLiteral("ruta vacia -> lista vacia"));
		}

		// ================================================================================
		QDir(g_tmp_dir).removeRecursively();
		out() << "\n================================================\n";
		out() << "comprobaciones ok: " << g_ok << "   FALLOS: " << g_bad << "\n";
		out() << (g_bad == 0 ? "TODO CUADRA\n" : "HAY FALLOS\n");
		out().flush();
		return g_bad == 0 ? 0 : 1;
	} catch (const std::exception& e) {
		out() << "\nEXCEPCION (y esto ya es un fallo por si solo, aqui no se lanza): "
		      << e.what() << "\n";
		out().flush();
		return 1;
	} catch (...) {
		out() << "\nEXCEPCION DESCONOCIDA (aqui no se lanza)\n";
		out().flush();
		return 1;
	}
}
