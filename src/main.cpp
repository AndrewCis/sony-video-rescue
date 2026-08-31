/*
	Untrunc - main.cpp

	Untrunc is GPL software; you can freely distribute,
	redistribute, modify & use under the terms of the GNU General
	Public License; either version 2 or its successor.

	Untrunc is distributed under the GPL "AS IS", without
	any warranty; without the implied warranty of merchantability
	or fitness for either an expressed or implied particular purpose.

	Please see the included GNU General Public License (GPL) for
	your rights and further details; see the file COPYING. If you
	cannot, write to the Free Software Foundation, 59 Temple Place
	Suite 330, Boston, MA 02111-1307, USA.  Or www.fsf.org

	Copyright 2010 Federico Ponchio

							*/

#include <cmath>
#include <iostream>
#include <string>
#include <set>

#include "libavutil/ffversion.h"

#include "idioma.h"
#include "mp4.h"
#include "atom.h"
#include "common.h"
#include "file.h"
#include "rsv.h"
#include "rsv_ts.h"
#include "mp4carve.h"
#include "extract.h"
#include "fsnames.h"
#include "nalfind.h"
#include "census.h"
#include "plan.h"
#include "profile.h"
#include "verify.h"

using namespace std;

void usage() {
	cerr << "Usage: untrunc [options] <ok.mp4> [corrupt.mp4]\n"
	     << "\ngeneral options:\n"
	     << "-V  - version\n"
	     << "-n  - no interactive\n" // in Mp4::analyze()
	     << "\n"
	     << "repair options:\n"
	     << "-s  - step through unknown sequences\n"
	     << "-st <step_size> - used with '-s'\n"
	     << "-sv - stretches video to match audio duration (beta)\n"
	     << "-rsv-ben - RSV file recovery (Sony recording-in-progress files)\n"
	     << "-rsv-nofill - with '-rsv-ben': do NOT preserve timeline on damaged GOPs (old behavior)\n"
	     << "-dw - don't write _fixed.mp4\n"
	     << "-dr - dump repaired tracks, implies '-dw'\n"
	     << "-k  - keep unknown sequences\n"
	     << "-sm  - search mdat, even if no mp4-structure found\n"
	     << "-dcc  - dont check if chunks are inside mdat\n"
	     << "-dyn  - use dynamic stats\n"
	     << "-range <A:B>  - raw data range\n"
	     << "-dst <dir|file>  - set destination\n"
	     << "-skip  - skip existing\n"
	     << "-noctts  - dont restore ctts\n"
	     << "-mp <bytes>  - set max partsize\n"
	     << "\n"
	     << "analyze options:\n"
	     << "-a  - analyze\n"
	     << "-i[t|a|s] - info [tracks|atoms|stats]\n"
	     << "-d  - dump samples\n"
	     << "-f  - find all atoms and check their lenghts\n"
	     << "-lsm - find all mdat,moov atoms\n"
	     << "-rsv-scan - scan a raw image/blob for Sony rtmd islands (no reference needed)\n"
	     << "-rsv-carve - scan a raw image and reconstruct every clip found: untrunc -rsv-carve <ok.mp4> <image>\n"
	     << "-carve-only <i,j,..> - with '-rsv-carve': only reconstruct the recordings containing these census clip indices\n"
	     << "-tolerant - generic ISO-BMFF: drop damaged samples, restore unreadable gaps and freeze the timeline (v0.2, use with '-s')\n"
	     << "-tolerant-deep - as '-tolerant' but decode-validates EVERY GOP (slower; catches damage the structural checks miss)\n"
	     << "-ts-probe - probe an MPEG-TS/M2TS file: detect packet grid + PAT/PMT (v0.2 groundwork)\n"
	     << "-ts-demux - demux the video PID of an MPEG-TS to a contiguous ES + sample index (v0.2)\n"
	     << "-ts-repair <ok.mp4> <file.ts> - rebuild a playable MP4 from an MPEG-TS (video+AAC audio)\n"
	     << "-ts-scan <image> - census of MPEG-TS recordings inside a raw disk image (no reference needed)\n"
	     << "-ts-carve <ok.mp4> <image> - rebuild every MPEG-TS recording found in a raw image\n"
	     << "-mp4-scan <image> - census of generic MP4/MOV files inside a raw disk image ('ftyp' headers, no reference needed)\n"
	     << "-mp4-carve <ok.mp4> <image> - extract every generic MP4 found in a raw image; those missing a moov are rebuilt from the reference\n"
	     << "-extract <image> - turn a censused image into a named library: reads each clip's moov FROM the image\n"
	     << "                   and writes it out as <date>_<camera>_<WxH>_cNNNN[_damage].MP4 (v0.3)\n"
	     << "  -dst <dir>          first destination (required)\n"
	     << "  -dst-more <d2,d3>   spill to these when the first one fills up\n"
	     << "  -reserve <GB>       never leave a destination below this (default 10)\n"
	     << "  -damage-map <file>  clone map, to measure the REAL damage of each clip (default <image>.mapa.txt)\n"
	     << "  -map-origin <bytes> where the image starts on the disk (default: the map's lowest offset)\n"
	     << "  -carve-only <i,j>   only these census indices\n"
	     << "  -fs-map <csv>       use the ORIGINAL names/dates recovered by '-fs-names'\n"
	     << "  -names-original     name each clip as the camera did (C0415.MP4) instead of the\n"
	     << "                      descriptive name; falls back to descriptive when unknown\n"
	     << "  -no-dates           do NOT stamp the recording date on the extracted files\n"
	     << "  -dry-run            show the names it would write, touch nothing\n"
	     << "-verify <image> -dst <dir> [-dst-more <d2,d3>] - check an extracted library against the census\n"
	     << "                   BY SIZE, not by presence: a failed write leaves a half file with the right name (v0.3c)\n"
	     << "-refs <f1,f2,..> - with '-rsv-carve': extra reference clips; each clip is matched to the reference of its recording mode\n"
	     << "-m <offset> - match/analyze file offset\n"
	     << "untrunc <ok.mp4> <ok.mp4> - report wrong values\n"
	     << "\n"
	     << "other options:\n"
	     << "-ms  - make streamable\n"
	     << "-sh  - shorten\n"
	     << "-profile-save <ok.mp4> [MB] - build a shareable camera profile: a short, valid MP4 of the same\n"
	     << "        camera+mode, usable as reference for broken files. Default size = half the file (min 48MB);\n"
	     << "        measured: too small a profile degrades the repair (see mp4carve.cpp)\n"
	     << "-profile-quick <ok.mp4> [MB] - as '-profile-save' but SKIPS the verification step (faster, profile unchecked)\n"
	     << "-profile-index <dir> - census of a profile library; writes <dir>/library.json\n"
	     << "-profile-match <dir> <broken> - show which profile of the library fits the broken file, and why\n"
	     << "-profile-repair <dir> <broken> - pick the best profile automatically and repair with it\n"
	     << "-fingerprint <file> - what can be told about a file (works without a moov: sniffs the data)\n"
	     << "-avc-walk <file> - walk H.264 NALs by length prefix (NO AUD markers needed) and check the\n"
	     << "        result against the file's own sample table. Diagnostic only (v0.4)\n"
	     << "  -avc-at <offset>   start here instead of guessing\n"
	     << "  -avc-chain <n>     NALs that must chain to accept a start when searching (default 3)\n"
	     << "-avc-rebuild <ok.mp4> <broken> - rebuild an H.264 file by READING its index from the file\n"
	     << "        itself (NAL walk) instead of guessing it from the reference's statistics. For .MOV\n"
	     << "        with no moov and no AUD markers, where the classic path chokes at 0.01%. VIDEO ONLY\n"
	     << "-check <file> [orig] - run the post-repair self check on ANY file: does it open, how many\n"
	     << "        frames, does a sample decode clean. Answers 'is this clip ok?' without repairing it\n"
	     << "-check-full <file> - as '-check' but decodes the WHOLE file. Slower (minutes on multi-GB),\n"
	     << "        and the only way to see damage that sits in the MIDDLE: the short sample skips it\n"
	     << "-fs-names <image> - recover the ORIGINAL file names and dates from the filesystem\n"
	     << "        directory entries still on the disk (exFAT). They are NOT inside the video:\n"
	     << "        this is what turns c0909 (a census index) into C0415.MP4 with its real date\n"
	     << "-recovery-plan <image> [-damage-map <f>] [-map-origin <n>] - what is worth re-reading from a\n"
	     << "        dying disk, and in what order: crosses the census with the clone map and ranks by how\n"
	     << "        much VIDEO each zone unlocks, not by raw pending bytes (v0.4, piece C)\n"
	     << "-no-check - skip the post-repair self check (frames recovered vs frames present, and a decode sample)\n"
	     << "-ref-auto <dir_of_healthy> <broken> - rank the healthy files as candidate references (v0.3c)\n"
	     << "-repair-auto <dir_of_healthy> <broken> - as '-ref-auto' but repairs with the winner and self-checks\n"
	     << "-u <mdat-file> <moov-file> - unite fragments\n"
	     << "\n"
	     << "logging options:\n"
	     << "-q  - quiet, only errors\n"
	     << "-w  - show hidden warnings\n"
	     << "-v  - verbose\n"
	     << "-vv - more verbose\n"
	     << "-do - don't omit potential noise\n";
	exit(-1);
}

void printVersion() {
	cout << g_version_str << '\n';
	exit(0);
}

void parseRange(const string& s) {
	auto pos = s.find(":");
	if (pos == string::npos)
		logg(ET, "use python slice notation\n");
	auto s1 = s.substr(0, pos);
	auto s2 = s.substr(pos+1);
	g_range_start = s1.size() ? stoll(s1) : 0;
	g_range_end = s2.size() ? stoll(s2) : numeric_limits<int64_t>::max();
}

int main(int argc, char *argv[]) {
	// EL MOTOR HABLA ESPANOL. Es la herramienta de trabajo de quien lo escribio, y solo una
	// parte pequena de sus mensajes pasa por la capa de idioma —los veredictos que comparte
	// con lossmap—. Sin esta linea esos veredictos saldrian en ingles en medio de una salida
	// en espanol, que es peor que cualquiera de los dos idiomas por separado.
	// Se puede cambiar con UNTRUNC_LANG, por si algun dia hace falta.
	ponIdioma(Idioma::Es);
	ponIdiomaDeEntorno("UNTRUNC_LANG");

	const int kExpectArg = -22;
	bool show_info = false;
	bool show_tracks = false;
	bool show_atoms = false;
	bool show_stats = false;
	bool analyze = false;
	bool find_atoms = false;
	bool dump_samples = false;
	bool analyze_offset = false;
	bool make_streamable = false;
	bool unite = false;
	bool listm = false;
	bool rsv_scan = false;
	bool rsv_carve = false;
	bool ts_probe = false;
	bool ts_demux = false;
	bool ts_repair = false;
	bool ts_scan = false;
	bool ts_carve = false;
	bool mp4_scan = false;
	bool mp4_carve = false;
	bool do_extract = false;
	bool do_verify = false;
	bool ref_auto = false, repair_auto = false;
	bool shorten = false;
	bool force_shorten = false;
	bool profile_save = false;
	bool profile_quick = false;
	bool profile_index = false;
	bool profile_match = false;
	bool profile_repair = false;
	bool fingerprint = false;
	bool avc_walk = false;
	bool avc_rebuild = false;
	bool check_only = false;
	bool check_full = false;
	bool recovery_plan = false;
	bool fs_names = false;
	off_t avc_at = -1;
	int avc_chain = 3;
	off_t arg_offset = -1;
	int arg_step = -1;
	int arg_range = -1;
	int arg_dst = -1;
	int arg_mp = -1;
	int arg_carve_only = -1;
	string carve_only;  // comma-separated clip indices for -rsv-carve; empty = all
	int arg_refs = -1;
	string extra_refs;  // comma-separated extra reference files for -rsv-carve (mode matching)
	// '-extract' (v0.3 pieza D)
	int arg_dst_more = -1, arg_reserve = -1, arg_damage_map = -1, arg_map_origin = -1;
	int arg_fs_geom = -1, arg_fs_map = -1;
	bool naming_original = false, no_dates = false;
	string fs_geom, fs_map;
	int arg_avc_at = -1, arg_avc_chain = -1;
	string dst_more, damage_map;
	off_t reserve_gb = 10, map_origin = -1;
	bool dry_run = false;

	argv_as_utf8(argc, argv);

	int i = 1;
	for (; i < argc; i++) {
		string arg = argv[i];
		if (arg_offset == kExpectArg) {arg_offset = stoll(arg); continue;}
		if (arg_step == kExpectArg) {arg_step = stoi(arg); continue;}
		if (arg_range == kExpectArg) {parseRange(arg); arg_range = -1; continue;}
		if (arg_dst == kExpectArg) {g_dst_path = arg; arg_dst = -1; continue;}
		if (arg_mp == kExpectArg) {parseMaxPartsize(arg); arg_mp = -1; continue;}
		if (arg_carve_only == kExpectArg) {carve_only = arg; arg_carve_only = -1; continue;}
		if (arg_refs == kExpectArg) {extra_refs = arg; arg_refs = -1; continue;}
		if (arg_dst_more == kExpectArg) {dst_more = arg; arg_dst_more = -1; continue;}
		if (arg_reserve == kExpectArg) {reserve_gb = stoll(arg); arg_reserve = -1; continue;}
		if (arg_damage_map == kExpectArg) {damage_map = arg; arg_damage_map = -1; continue;}
		if (arg_map_origin == kExpectArg) {map_origin = stoll(arg); arg_map_origin = -1; continue;}
		if (arg_fs_geom == kExpectArg) {fs_geom = arg; arg_fs_geom = -1; continue;}
		if (arg_fs_map == kExpectArg) {fs_map = arg; arg_fs_map = -1; continue;}
		if (arg_avc_at == kExpectArg) {avc_at = stoll(arg); arg_avc_at = -1; continue;}
		if (arg_avc_chain == kExpectArg) {avc_chain = stoi(arg); arg_avc_chain = -1; continue;}
		if (arg == "--version") printVersion();
		if (arg[0] == '-') {
			auto a = arg.substr(1);
			if      (a == "i") show_info = true;
			else if (a == "it") show_tracks = true;
			else if (a == "ia") show_atoms = true;
			else if (a == "is") show_stats = true;
			else if (a == "sm") g_search_mdat = true;
			else if (a == "sv") g_stretch_video = true;
			else if (a == "st") arg_step = kExpectArg;
			else if (a == "sh") shorten = true;
			else if (a == "fsh") force_shorten = shorten = true;
			else if (a == "profile-save") profile_save = true;
			else if (a == "profile-quick") { profile_save = true; profile_quick = true; }
			else if (a == "profile-index") profile_index = true;
			else if (a == "profile-match") profile_match = true;
			else if (a == "profile-repair") profile_repair = true;
			else if (a == "fingerprint") fingerprint = true;
			else if (a == "lsm") listm = true;
			else if (a == "s") g_ignore_unknown = true;
			else if (a == "k") g_dont_exclude = true;
			else if (a == "a") analyze = true;
			else if (a == "V") printVersion();
			else if (a == "vv") g_log_mode = LogMode::VV;
			else if (a == "v") g_log_mode = LogMode::V;
			else if (a == "w") g_log_mode = LogMode::W2;
			else if (a == "q") g_log_mode = LogMode::E;
			else if (a == "noctts") g_no_ctts = true;
			else if (a == "n") g_interactive = false;
			else if (a == "f") find_atoms = true;
			else if (a == "do") g_dont_omit = true;
			else if (a == "dw") g_dont_write = true;
			else if (a == "dr") g_dump_repaired = true;
			else if (a == "d") {dump_samples = true; g_log_mode = LogMode::E;}
			else if (a == "m") {analyze_offset = true; arg_offset = kExpectArg; g_log_mode = LogMode::E;}
			else if (a == "ms") make_streamable = true;
			else if (a == "u") unite = true;
			else if (a == "dcc") g_ignore_out_of_bound_chunks = true;
			else if (a == "dyn") g_use_chunk_stats = true;
			else if (a == "rsv-ben") g_rsv_ben_mode = true;
			else if (a == "rsv-nofill") g_rsv_no_fill = true;
			else if (a == "rsv-scan") rsv_scan = true;
			else if (a == "rsv-carve") rsv_carve = true;
			else if (a == "carve-only") arg_carve_only = kExpectArg;
			else if (a == "refs") arg_refs = kExpectArg;
			else if (a == "ts-probe") ts_probe = true;
			else if (a == "ts-demux") ts_demux = true;
			else if (a == "ts-repair") ts_repair = true;
			else if (a == "tolerant") g_tolerant = true;
			else if (a == "tolerant-deep") { g_tolerant = true; g_tolerant_deep = true; }
			else if (a == "ts-scan") ts_scan = true;
			else if (a == "ts-carve") ts_carve = true;
			else if (a == "mp4-scan") mp4_scan = true;
			else if (a == "mp4-carve") mp4_carve = true;
			else if (a == "extract") do_extract = true;
			else if (a == "verify") do_verify = true;
			else if (a == "ref-auto") ref_auto = true;
			else if (a == "repair-auto") repair_auto = true;
			else if (a == "dst-more") arg_dst_more = kExpectArg;
			else if (a == "reserve") arg_reserve = kExpectArg;
			else if (a == "damage-map") arg_damage_map = kExpectArg;
			else if (a == "map-origin") arg_map_origin = kExpectArg;
			else if (a == "avc-walk") avc_walk = true;
			else if (a == "avc-rebuild") avc_rebuild = true;
			else if (a == "check") check_only = true;
			else if (a == "check-full") { check_only = true; check_full = true; }
			else if (a == "recovery-plan") recovery_plan = true;
			else if (a == "fs-names") fs_names = true;
			else if (a == "fs-geom") arg_fs_geom = kExpectArg;
			else if (a == "fs-map") arg_fs_map = kExpectArg;
			else if (a == "names-original") naming_original = true;
			else if (a == "no-dates") no_dates = true;
			else if (a == "avc-at") arg_avc_at = kExpectArg;
			else if (a == "avc-chain") arg_avc_chain = kExpectArg;
			else if (a == "dry-run") dry_run = true;
			else if (a == "no-check") g_check_result = false;
			else if (a == "selftest") { return rsvSelfTest() ? 0 : 1; }
			else if (a == "range") arg_range = kExpectArg;
			else if (a == "dst") arg_dst = kExpectArg;
			else if (a == "skip") g_skip_existing = true;
			else if (a == "mp") arg_mp = kExpectArg;
			else if (a == "dec") g_off_as_hex = false;
			else if (a == "fa") g_fast_assert = true;
			else if (arg.size() > 2) {cerr << "Error: seperate multiple options with space! See '-h'\n";  return -1;}
			else usage();
		}
		else if (argc > i+2) {
			// EL CASO DE VERDAD, y no es "demasiados argumentos": alguien puso una opcion
			// DETRAS de los ficheros. El bucle solo lee opciones hasta el primer nombre de
			// fichero, asi que a partir de ahi todo cuenta como posicional y sobran.
			//
			// Imprimir el uso entero y no decir el motivo costo dos corridas completas el
			// 2026-08-19: siete clips regenerados que solo escupieron las 60 lineas de
			// ayuda, y un barrido de 599 GB que ni empezo (trampa 116). El programa sale
			// con 0, asi que ni siquiera se nota que fallo.
			for (int k = i; k < argc; k++) {
				if (argv[k][0] != '-' || argv[k][1] == '\0') continue;
				cerr << "Error: la opcion '" << argv[k] << "' va DETRAS de los ficheros, y ahi"
				        " no se lee.\n"
				     << "       Las opciones van SIEMPRE antes:  untrunc [opciones] <ok.mp4>"
				        " [roto.mp4]\n"
				     << "       Por ejemplo:  untrunc -n -dst <carpeta> -avc-rebuild <sano>"
				        " <roto>\n";
				return -1;
			}
			usage();  // sobran argumentos y ninguno parece una opcion mal colocada
		}
		else break;
	}
	if (argc == i) usage();  // no filename given

	string ok = argv[i++], corrupt;
	if (i < argc) corrupt = argv[i++];

	g_show_tracks = show_tracks || show_info;

	if (!g_ignore_unknown && arg_step > 0)
		logg(ET, "setting step_size without using '-s'\n");

	// Check -rsv-ben incompatibilities
	if (g_rsv_ben_mode) {
		if (g_ignore_unknown)
			logg(ET, "'-rsv-ben' is not compatible with '-s'\n");
		if (g_dont_exclude)
			logg(ET, "'-rsv-ben' is not compatible with '-k'\n");
		if (g_use_chunk_stats)
			logg(ET, "'-rsv-ben' is not compatible with '-dyn'\n");
	}

	bool skip_info = find_atoms;
	if (!skip_info) {
		logg(I, g_version_str, '\n');
	}

	auto chkC = [&]() {
		if (!corrupt.size())
			logg(ET, "no second file specified\n");
	};

	try {
		if (find_atoms) {Atom::findAtomNames(ok); return 0;}
		if (rsv_scan) {rsvScanImage(ok); return 0;}
		if (ts_probe) {rsvTsProbe(ok); return 0;}
		if (ts_demux) {rsvTsDemux(ok); return 0;}
		if (ts_scan) {tsScanImage(ok); return 0;}
		if (mp4_scan) {mp4ScanImage(ok); return 0;}
		// Los destinos se leen igual para '-extract' y para '-verify'.
		auto destinos = [&]() {
			vector<string> d;
			if (g_dst_path.size()) d.push_back(g_dst_path);
			for (size_t p = 0; p < dst_more.size(); ) {
				size_t q = dst_more.find(',', p);
				if (q == string::npos) q = dst_more.size();
				string one = dst_more.substr(p, q - p);
				if (one.size()) d.push_back(one);
				p = q + 1;
			}
			return d;
		};
		if (do_verify) return verifyLibrary(ok, destinos());
		if (ref_auto || repair_auto) {
			chkC();   // <directorio_de_sanos> <fichero_roto>
			auto cands = rankReferences(ok, corrupt);
			if (cands.empty()) {
				logg(E, "no se encontro ninguna referencia compatible en ", ok, "\n");
				return 1;
			}
			cout << '\n';
			logg(I, "referencias ordenadas:\n");
			for (size_t i = 0; i < cands.size(); i++)
				logg(I, "  ", (i ? "  " : "->"), " ", (int)cands[i].score, " pts  ",
					myBasename(cands[i].path), "   ", cands[i].why, "\n");
			if (ref_auto) return 0;

			// Se repara con la primera. Si la autoverificacion protesta, la segunda ya
			// esta impresa arriba: el usuario no tiene que volver a buscar.
			cout << '\n';
			logg(I, "reparando con: ", myBasename(cands[0].path), "\n");
			if (cands.size() > 1)
				logg(I, "si el resultado no convence, la siguiente candidata es: ",
					myBasename(cands[1].path), "\n");
			ok = cands[0].path;

			MediaFingerprint t = probeFingerprint(corrupt);
			if (t.container == "mpeg-ts") {
				logg(I, "camino: MPEG-TS\n");
				ts_repair = true;             // sigue por el despacho de abajo
			} else if (t.container == "sony-rsv" || t.brand == "XAVC") {
				// Un fichero sin indice es un BLOB, no un fichero. Por '-rsv-ben' daba 111
				// fotogramas de 1770 y por carving 1740 (BITACORA trampa 57), asi que se
				// entra por el MISMO despacho de '-rsv-carve' en vez de duplicarlo aqui:
				// duplicarlo significaria perderse el agrupado de continuaciones y el
				// emparejado por modo, que es justo lo que hace bien ese camino.
				logg(I, "camino: Sony XAVC por carving (el fichero perdio el indice)\n");
				rsv_carve = true;
			} else {
				logg(I, "camino: ISO-BMFF generico\n");
				g_search_mdat = true;
				Mp4 mp4a;
				g_mp4 = &mp4a;
				mp4a.parseOk(ok);
				mp4a.repair(corrupt);
				return 0;
			}
			// para MPEG-TS y Sony se cae en su despacho de mas abajo con 'ok' ya cambiado
		}
		if (do_extract) {
			// v0.3 pieza D: el censo ya existe (o se hace con '-mp4-scan'); esto lo
			// convierte en ficheros con nombre real.
			ExtractOpts o;
			o.dests = destinos();
			o.reserve_bytes = reserve_gb * (1LL << 30);
			o.damage_map = damage_map;
			o.map_origin = map_origin;
			o.dry_run = dry_run;
			o.fs_map = fs_map;
			o.naming_original = naming_original;
			o.stamp_dates = !no_dates;
			for (size_t p = 0; p < carve_only.size(); ) {
				size_t q = carve_only.find(',', p);
				if (q == string::npos) q = carve_only.size();
				try { o.only.insert(stoi(carve_only.substr(p, q - p))); } catch (...) {}
				p = q + 1;
			}
			return extractLibrary(ok, o);
		}
		if (fingerprint) {
			printFingerprint(probeFingerprint(ok), ss("huella de ", ok));
			return 0;
		}
		// v0.4 paso 9: recorrer NALs de H.264 por longitud, sin depender de los AUD, y
		// contrastar contra el indice del propio fichero cuando lo tenga. Es diagnostico:
		// no toca nada del camino que produce el fichero que se lleva el usuario.
		if (avc_walk) return avcWalkReport(ok, avc_at, avc_chain);
		// v0.4 paso 12 (pieza C): que releer de un disco moribundo, y en que orden.
		if (recovery_plan) {
			PlanOptions po;
			po.damage_map = damage_map;
			po.map_origin = map_origin;
			return recoveryPlan(ok, po);
		}
		// v0.5: los nombres ORIGINALES, que no estan en el video sino en las entradas de
		// directorio del sistema de ficheros. Diagnostico y solo lectura: escribe un CSV al
		// lado de la imagen y no toca nada mas. Lo consume '-extract' con '-fs-map'.
		if (fs_names) {
			return fsNamesReport(ok, map_origin, fs_geom);
		}
		// La misma autocomprobacion que corre despues de reparar, pero sobre un fichero
		// CUALQUIERA. Hacia falta para poder responder "¿este clip esta bien?" sin
		// repararlo primero: es la pregunta que abre cualquier tanda, y hasta ahora la
		// unica forma de contestarla era reparar y mirar el informe.
		if (check_only) {
			printRepairCheck(verifyRepairOutput(ok, corrupt.empty() ? string() : corrupt, check_full));
			// Con '-check-full' el fichero se lee entero de todas formas, asi que buscar las
			// regiones a cero sale casi gratis — y es lo que convierte "hay artefactos por el
			// final" en "el megabyte 61 no se pudo leer". En la comprobacion rapida NO se
			// hace: ahi el compromiso es justamente no leerse gigas (trampa 69).
			if (check_full) printZeroScan(scanZeroHoles(ok));
			return 0;
		}
		if (profile_index) {indexProfileLibrary(ok); return 0;}
		if (profile_match || profile_repair) {
			chkC();   // <dir_de_perfiles> <fichero_roto>
			auto lib = loadProfileLibrary(ok);
			if (lib.empty()) {
				logg(W, "no hay perfiles en ", ok, "; crealos con '-profile-save <sano.mp4>'\n");
				return 0;
			}
			auto target = probeFingerprint(corrupt);
			printFingerprint(target, ss("huella de ", corrupt));
			cout << '\n';
			string why;
			int best = matchProfile(lib, target, true, &why);
			if (best < 0) {
				logg(W, "ningun perfil de la biblioteca sirve para este fichero\n");
				logg(I, "hace falta un perfil de la misma camara y modo: "
					"'untrunc -profile-save <clip_sano_de_esa_camara.mp4>'\n");
				return 1;
			}
			logg(I, "elegido: ", why, "\n");
			logg(I, "perfil: ", lib[best].media_path, "\n");
			if (profile_match) return 0;
			cout << '\n';
			Mp4 mp4p;
			g_mp4 = &mp4p;
			mp4p.parseOk(lib[best].media_path);
			// Elegir el perfil no basta: hay que entrar por el camino correcto. Reparar
			// un XAVC de Sony por la via clasica da un resultado muy pobre (el PCM twos
			// y el entrelazado rtmd la confunden), igual que un MPEG-TS no se repara
			// como si fuera un MP4. La huella ya dice cual es.
			if (target.container == "mpeg-ts") {
				logg(I, "camino: MPEG-TS\n");
				mp4p.repairTs(corrupt);
			} else if (target.container == "sony-rsv" || target.brand == "XAVC") {
				logg(I, "camino: Sony XAVC (rsv-ben)\n");
				g_rsv_ben_mode = true;
				mp4p.repairRsvBen(corrupt);
			} else {
				logg(I, "camino: ISO-BMFF generico\n");
				mp4p.repair(corrupt);
			}
			return 0;
		}
		if (mp4_carve) {
			chkC();
			auto clips = mp4ScanImage(corrupt);
			if (clips.empty()) return 0;

			// A2: '-dst' A UN FICHERO CON VARIOS CLIPS PIERDE TODOS MENOS UNO.
			//
			// Los ficheros extraidos salen bien —abajo se nombran 'carved_N.MP4'— pero los
			// RECONSTRUIDOS no: repair() los nombra con getPathRepaired(), que pasa por
			// rewriteDestination(), y esa funcion, cuando '-dst' apunta a un fichero,
			// devuelve esa misma ruta SIEMPRE. O sea que los N reconstruidos se escriben
			// uno encima de otro y solo sobrevive el ultimo.
			//
			// No se arregla cambiando el nombre de salida: getPathRepaired lo usan los tres
			// caminos de reparacion Y TAMBIEN '-skip', asi que tocarlo romperia la
			// reanudacion de trabajos a medias — y en un rescate de 87 horas eso importa
			// mas que este caso. Se arregla DICIENDOLO: una perdida silenciosa de N-1
			// ficheros se convierte en un error que explica que hacer.
			if (clips.size() > 1 && g_dst_path.size() && !isdir(g_dst_path)) {
				logg(E, "'-dst ", g_dst_path, "' apunta a un FICHERO, y aqui hay ",
				     clips.size(), " clips.\n");
				logg(E, "  Los reconstruidos se escribirian todos en esa misma ruta y solo\n");
				logg(E, "  quedaria el ultimo: se perderian ", clips.size() - 1, ".\n");
				logg(E, "  Usa una CARPETA que exista, o quita '-dst' para escribir junto a\n");
				logg(E, "  la imagen.\n");
				return 1;
			}
			// El destino es un directorio (-dst); si no se dio, se escribe junto a la imagen.
			string base;
			if (g_dst_path.size() && isdir(g_dst_path)) base = g_dst_path;
			else {
				size_t slash = corrupt.find_last_of("/\\");
				base = slash == string::npos ? string(".") : corrupt.substr(0, slash);
			}
			for (size_t i = 0; i < clips.size(); i++) {
				const auto& c = clips[i];
				string out = base + "/carved_" + to_string(i) + ".MP4";
				cout << '\n';
				logg(I, "=== extrayendo clip ", i, " [", c.off, " .. ", c.end, ") -> ", out, " ===\n");
				if (!mp4ExtractRange(corrupt, c.off, c.end, out)) {
					logg(W, "no se pudo extraer el clip ", i, "\n");
					continue;
				}
				if (c.has_moov && !c.truncated && !g_tolerant) {
					// Indice intacto: el fichero deberia abrirse tal cual, y reconstruirlo
					// con la referencia solo podria empeorarlo (perderia sus metadatos).
					// OJO: "tiene moov" NO quiere decir "esta sano" — el dano puede estar
					// en los datos (en el banco, un clip con el moov intacto salia con 407
					// frames y errores de AAC). Por eso con '-tolerant', que es el usuario
					// pidiendo explicitamente las capas de tolerancia, se pasan TODOS los
					// clips por la reconstruccion.
					logg(I, "clip ", i, ": moov intacto, se deja tal cual SIN VERIFICAR "
						"(usa '-tolerant' para pasarlo tambien por la reconstruccion)\n");
					continue;
				}
				logg(I, "clip ", i, ": ", c.note, "; reconstruyendo con la referencia\n");
				try {
					Mp4 mp4c;
					g_mp4 = &mp4c;
					mp4c.parseOk(ok);
					// OJO: con '-skip', repair() hace exit(0) si su salida ya existe — y
					// eso mataria el BUCLE entero, dejando los clips restantes sin
					// reconstruir en silencio (auditoria 08-08). Se comprueba aqui y se
					// salta SOLO este clip.
					if (g_skip_existing && mp4c.alreadyRepaired(ok, out)) {
						logg(I, "clip ", i, ": la salida ya existe (-skip), se salta\n");
						continue;
					}
					mp4c.repair(out);
				} catch (const char* e) {
					logg(W, "clip ", i, ": la reconstruccion fallo (", e, ")\n");
				} catch (const std::exception& e) {
					logg(W, "clip ", i, ": la reconstruccion fallo (", e.what(), ")\n");
				}
			}
			return 0;
		}
		if (ts_carve) {
			chkC();
			auto recs = tsScanImage(corrupt);
			if (recs.empty()) { logg(W, "no se encontraron grabaciones TS en la imagen\n"); return 0; }
			off_t img_size = 0;
			{ FileRead img(corrupt); img_size = img.length(); }

			// agrupar cadenas de continuacion, igual que el carving Sony
			std::vector<int> root(recs.size());
			for (size_t i = 0; i < recs.size(); ++i)
				root[i] = recs[i].continuation_of >= 0 ? root[recs[i].continuation_of] : (int)i;
			std::vector<std::vector<size_t>> chains;
			std::vector<int> chain_idx(recs.size(), -1);
			for (size_t i = 0; i < recs.size(); ++i) {
				int r = root[i];
				if (chain_idx[r] < 0) { chain_idx[r] = (int)chains.size(); chains.push_back({}); }
				chains[chain_idx[r]].push_back(i);
			}

			std::set<int> want;
			if (!carve_only.empty()) {
				size_t p = 0;
				while (p < carve_only.size()) {
					size_t q = carve_only.find(',', p);
					if (q == string::npos) q = carve_only.size();
					try { want.insert(stoi(carve_only.substr(p, q - p))); } catch (...) {}
					p = q + 1;
				}
			}

			for (size_t ch = 0; ch < chains.size(); ++ch) {
				auto& members = chains[ch];
				if (!want.empty()) {
					bool hit = false;
					for (auto m : members) if (want.count((int)m)) { hit = true; break; }
					if (!hit) continue;
				}
				// El rango de carving es la EXTENSION PROPIA de la grabacion (sus islas),
				// no "hasta que empiece la siguiente": en una imagen las grabaciones se
				// intercalan, y estirar el rango hasta el final haria que una absorbiera
				// fragmentos de otra. Lo que caiga dentro y no sea suyo lo rechaza el
				// demuxer por continuidad de PTS.
				off_t start = recs[members.front()].first_off;
				off_t end = 0;
				for (auto m : members) {
					start = min(start, recs[m].first_off);
					end = max(end, recs[m].end_off);
				}
				if (end <= start) end = img_size;
				cout << '\n';
				logg(I, "=== reconstruyendo grabacion TS ", ch, " [", start, " .. ", end, ") ===\n");
				Mp4 mp4c;
				g_mp4 = &mp4c;
				mp4c.parseOk(ok);
				mp4c.repairTs(corrupt, start, end, ss("_ts", (int)ch));
			}
			return 0;
		}
		if (rsv_carve) {
			chkC();
			g_rsv_ben_mode = true;
			auto clips = rsvScanImage(corrupt);
			if (clips.empty()) {
				logg(W, "no Sony clips found in the image\n");
				return 0;
			}
			off_t img_size = 0;
			{
				FileRead img(corrupt);
				img_size = img.length();
			}

			// Group continuation chains: a clip whose timecode resumes an earlier one
			// is the same recording, split by other data on disk. Each chain is carved
			// as ONE range — the walker rejects interleaved foreign clips by timecode
			// and freezes the missing middle, producing a single seamless MP4.
			std::vector<int> root(clips.size());
			for (size_t i = 0; i < clips.size(); ++i)
				root[i] = clips[i].continuation_of >= 0 ? root[clips[i].continuation_of] : (int)i;
			std::vector<std::vector<size_t>> chains;
			std::vector<int> chain_idx(clips.size(), -1);
			for (size_t i = 0; i < clips.size(); ++i) {
				int r = root[i];
				if (chain_idx[r] < 0) {
					chain_idx[r] = (int)chains.size();
					chains.push_back(std::vector<size_t>());
				}
				chains[chain_idx[r]].push_back(i);
			}

			// Reference set: the positional ok + any '-refs a,b,c'. Each reference is
			// measured for its GOP byte size (recording-mode signature); every clip is
			// then carved with the reference of the closest mode. This is what lets audio
			// come out right on multi-mode cards (a mismatched reference places the audio
			// wrong — see BITACORA.md section 6).
			struct Ref { string path; off_t gop_bytes; };
			std::vector<Ref> refs;
			refs.push_back({ok, measureFileGopBytes(ok)});
			if (!extra_refs.empty()) {
				size_t p = 0;
				while (p < extra_refs.size()) {
					size_t q = extra_refs.find(',', p);
					if (q == string::npos) q = extra_refs.size();
					string f = extra_refs.substr(p, q - p);
					if (!f.empty()) refs.push_back({f, measureFileGopBytes(f)});
					p = q + 1;
				}
			}
			for (auto& r : refs)
				logg(I, "reference '", r.path, "' mode signature: GOP ~", r.gop_bytes / 1024, " KB\n");
			auto pickRef = [&](off_t clip_gop) -> const string& {
				size_t best = 0; off_t bestd = -1;
				for (size_t k = 0; k < refs.size(); ++k) {
					if (refs[k].gop_bytes <= 0) continue;
					off_t d = refs[k].gop_bytes > clip_gop ? refs[k].gop_bytes - clip_gop : clip_gop - refs[k].gop_bytes;
					if (bestd < 0 || d < bestd) { bestd = d; best = k; }
				}
				return refs[best].path;
			};

			// Optional clip filter (-carve-only 0,3): reconstruct only the recordings
			// whose scan-census clip index appears in the list. Empty = all.
			std::set<int> want;
			if (!carve_only.empty()) {
				size_t p = 0;
				while (p < carve_only.size()) {
					size_t q = carve_only.find(',', p);
					if (q == string::npos) q = carve_only.size();
					try { want.insert(stoi(carve_only.substr(p, q - p))); } catch (...) {}
					p = q + 1;
				}
				logg(I, "carve-only: reconstructing recordings containing clip(s) ", carve_only, "\n");
			}

			for (size_t ch = 0; ch < chains.size(); ++ch) {
				auto& members = chains[ch];
				if (!want.empty()) {
					bool hit = false;
					for (auto m : members) if (want.count((int)m)) { hit = true; break; }
					if (!hit) continue;
				}
				off_t start = clips[members.front()].first_off;
				off_t last_end = clips[members.back()].end_off;
				off_t end = img_size;
				for (size_t j = 0; j < clips.size(); ++j) {
					bool in_chain = false;
					for (auto m : members) if (m == j) { in_chain = true; break; }
					if (!in_chain && clips[j].first_off >= last_end && clips[j].first_off < end)
						end = clips[j].first_off;
				}
				// pick the reference whose recording mode matches this recording
				off_t chain_gop = clips[members.front()].gop_bytes;
				const string& chosen_ref = pickRef(chain_gop);
				cout << '\n';
				string ref_note = refs.size() > 1 ? ss(", ref '", chosen_ref, "' (GOP ~", chain_gop / 1024, " KB)") : string("");
				if (members.size() > 1)
					logg(I, "=== reconstructing recording ", ch, " (", members.size(), " fragments, gaps will be frozen)", ref_note, " [", start, " .. ", end, ") ===\n");
				else
					logg(I, "=== reconstructing recording ", ch, ref_note, " [", start, " .. ", end, ") ===\n");
				Mp4 mp4c;
				g_mp4 = &mp4c;
				mp4c.parseOk(chosen_ref);
				mp4c.repairRsvBen(corrupt, start, end, ss("_clip", (int)ch));
			}
			return 0;
		}
		if (unite) {chkC(); Mp4::unite(ok, corrupt); return 0;}
		if (shorten) {
			int mb = 500;
			if (corrupt.size()) {
				try { mb = stoi(corrupt); }
				catch (...) { logg(ET, "el tamano de -sh debe ser numerico, no '", corrupt, "'\n"); }
			}
			Mp4::shorten(ok, mb, force_shorten); return 0;
		}
		if (profile_save) {
			// Un perfil de camara es un MP4 CORTO Y VALIDO del mismo modelo y modo, no un
			// fichero de parametros: parseHealthy() abre la referencia por ruta con
			// libavformat y genDynPatterns() aprende de sus bytes reales. Ver la nota
			// larga en mp4carve.cpp con las medidas de que tamano hace falta.
			off_t fsz = 0;
			{ FileRead f(ok); fsz = f.length(); }
			int mb = 0;
			if (corrupt.size()) {
				try { mb = stoi(corrupt); }
				catch (...) { logg(ET, "el segundo argumento de -profile-save debe ser un tamano en MB, no '", corrupt, "'\n"); }
			}
			if (mb <= 0) mb = (int)max<off_t>(48, (fsz / 2) >> 20);
			if (((off_t)mb << 20) >= fsz) {
				logg(W, "el fichero ya mide ", fsz >> 20, " MB: usalo tal cual como perfil\n");
				return 0;
			}
			logg(I, "creando perfil de ", mb, " MB a partir de ", ok, "\n");

			// paso 1: recortar (deja el moov describiendo mas muestras de las que quedan)
			Mp4::shorten(ok, mb, true);
			const string ext = getMovExtension(ok);
			const string shortp = ss(ok + "_fshort-", mb, ext);

			// paso 2: repararlo CONTRA SI MISMO -> un MP4 corto y consistente.
			// Por el camino QUE CORRESPONDA: construir un perfil Sony por la via clasica
			// sale mal justo en lo que el perfil tiene que ensenar. Medido: un perfil de
			// C2490 hecho asi daba 6.005 s de audio donde el original da 12.012 s — o
			// sea, un perfil que desincroniza en vez de arreglar.
			auto srcfp = probeFingerprint(ok);
			const bool src_is_sony = (srcfp.container == "sony-rsv" || srcfp.brand == "XAVC");
			string fixedp;
			{
				Mp4 m;
				g_mp4 = &m;
				m.parseOk(ok);
				if (src_is_sony) {
					logg(I, "origen Sony XAVC: se construye el perfil por el camino rsv-ben\n");
					g_rsv_ben_mode = true;
					m.repairRsvBen(shortp);
				} else m.repair(shortp);
				// OJO: DESPUES de reparar. El sufijo del nombre de salida depende de
				// opciones que la propia reparacion activa sobre la marcha (con Sony se
				// enciende el modo dinamico y el fichero sale como '..._fixed-dyn.MP4'),
				// asi que calcularlo antes apunta a un fichero que no existe.
				fixedp = m.getPathRepaired(ok, shortp);
			}

			// paso 3: renombrarlo a algo reconocible y describirlo
			const string base = ok.substr(0, ok.find_last_of('.') == string::npos ? ok.size() : ok.find_last_of('.'));
			string profp = base + ".profile" + ext;
			remove(profp.c_str());
			if (rename(fixedp.c_str(), profp.c_str()) != 0) {
				logg(W, "no se pudo renombrar ", fixedp, " -> ", profp, "; se deja donde esta\n");
				profp = fixedp;
			}
			// el recorte intermedio ya no hace falta; si sigue abierto en la cache de
			// ficheros de untrunc el borrado falla, y entonces se dice en vez de dejarlo
			// ahi en silencio
			if (remove(shortp.c_str()) != 0)
				logg(W, "borra a mano el intermedio: ", shortp, "\n");

			off_t psz = 0;
			{ FileRead f(profp); psz = f.length(); }
			{
				Mp4 m;
				g_mp4 = &m;
				m.parseOk(profp);
				m.writeProfileJson(base + ".profile.json", ok, psz);
			}
			logg(I, "perfil listo: ", profp, " (", psz >> 20, " MB)\n");

			// paso 4: VERIFICAR el perfil, no darlo por bueno.
			//
			// Un perfil puede salir defectuoso sin que se note: con C2490 uno del 41% del
			// original reparaba 265 frames de 276 y con errores de NAL, mientras que el
			// mismo fichero con la referencia entera sale limpio. Y no hay una regla
			// simple de tamano que lo prediga — un perfil de C7418 con solo 4 keyframes
			// funciona perfecto. La unica forma honesta de saberlo es PROBARLO.
			//
			// Banco: se trunca el propio original (el dano mas comun) y se repara dos
			// veces, con el original y con el perfil. Si no coinciden, el perfil miente.
			if (!profile_quick) {
				const string probe = base + ".profile-check" + ext;
				// El banco DEBE ejercitar datos que el perfil no contiene, o la prueba es
				// circular: con un banco del 25% (dentro de los 53 MB del perfil) el
				// perfil defectuoso de C2490 pasaba con nota, y sin embargo con un
				// fichero del 60% recuperaba 265 frames de 276 y con errores de NAL.
				const off_t probe_bytes = min<off_t>(fsz - 1,
					max<off_t>(fsz * 3 / 5, ((off_t)mb << 20) + fsz / 8));
				logg(I, "verificando el perfil contra un recorte del original (", probe_bytes >> 20, " MB)...\n");
				if (!mp4ExtractRange(ok, 0, probe_bytes, probe)) {
					logg(W, "no se pudo crear el banco de verificacion; el perfil queda SIN COMPROBAR\n");
					return 0;
				}

				struct Geo { int64_t frames = 0; double vsec = 0, asec = 0; int dec = 0, dec_err = 0; bool ok = false; };
				auto repairWith = [&](const string& ref) -> Geo {
					Geo g;
					string outp;
					try {
						Mp4 m;
						g_mp4 = &m;
						mute();
						m.parseOk(ref);
						if (src_is_sony) { g_rsv_ben_mode = true; m.repairRsvBen(probe); }
						else m.repair(probe);
						outp = m.getPathRepaired(ref, probe);
					} catch (...) { unmute(); return g; }
					unmute();
					try {
						Mp4 m2;
						g_mp4 = &m2;
						mute();
						m2.parseOk(outp, true);
						for (Track& t : m2.tracks_) {
							if (t.handler_type_ == "vide") {
								g.frames = t.getNumSamples();
								if (t.timescale_ > 0) g.vsec = (double)t.duration_ / t.timescale_;
							} else if (t.handler_type_ == "soun" && g.asec == 0 && t.timescale_ > 0) {
								g.asec = (double)t.duration_ / t.timescale_;
							}
						}
						g.ok = g.frames > 0;
					} catch (...) {}
					unmute();
					g_mp4 = nullptr;
					// contar lo que DECODIFICA, no lo que declara el moov
					mute();
					g.dec = decodeCountFrames(outp, &g.dec_err);
					unmute();
					if (!outp.empty()) remove(outp.c_str());
					return g;
				};

				Geo truth = repairWith(ok);
				Geo prof  = repairWith(profp);
				remove(probe.c_str());

				if (!truth.ok || !prof.ok) {
					logg(W, "la verificacion no pudo completarse; el perfil queda SIN COMPROBAR\n");
				} else {
					const bool frames_ok = llabs(truth.frames - prof.frames) <= max<int64_t>(1, truth.frames / 100);
					const bool vsec_ok = fabs(truth.vsec - prof.vsec) < 0.05;
					const bool asec_ok = truth.asec <= 0 || fabs(truth.asec - prof.asec) < 0.05;
					logg(I, "  con el original: ", truth.frames, " frames declarados, ", truth.dec,
						" decodificados (", truth.dec_err, " errores), ", truth.vsec, " s video, ", truth.asec, " s audio\n");
					logg(I, "  con el perfil  : ", prof.frames, " frames declarados, ", prof.dec,
						" decodificados (", prof.dec_err, " errores), ", prof.vsec, " s video, ", prof.asec, " s audio\n");

					// Las duraciones son criba DURA: si no cuadran, el fichero sale
					// desincronizado y eso no se arregla mirandolo. El rendimiento, en
					// cambio, se GRADUA: un perfil que recupera el 96% de lo que daria la
					// referencia completa no es "defectuoso" — para quien no tiene NINGUNA
					// referencia es la diferencia entre recuperar algo y no recuperar nada.
					// Lo que no se puede hacer es callarselo.
					// Si la decodificacion no estuvo disponible (dec < 0) NO se puede
					// declarar VERIFICADO: antes ese caso caia a rate=1.0 y aprobaba un
					// perfil sin haberlo mirado (auditoria 08-08).
					const bool dec_available = (truth.dec > 0 && prof.dec >= 0);
					const double rate = dec_available ? (double)prof.dec / truth.dec : 0.0;
					if (!dec_available) {
						logg(W, "  la decodificacion de control no estuvo disponible: el perfil queda\n");
						logg(W, "  SIN COMPROBAR a nivel de decodificador (la geometria si cuadra: ",
							(frames_ok && vsec_ok && asec_ok) ? "si" : "NO", ")\n");
					} else if (!frames_ok || !vsec_ok || !asec_ok) {
						logg(W, "  GEOMETRIA DISTINTA: el perfil produce otra duracion o otro numero de\n");
						logg(W, "  muestras que la referencia completa. Saldria desincronizado; NO lo uses.\n");
						logg(W, "  Rehazlo mas grande: 'untrunc -profile-save \"", ok, "\" ",
							(int)min<off_t>((fsz >> 20) - 1, (off_t)mb * 2), "'\n");
					} else if (rate >= 0.99 && prof.dec_err <= truth.dec_err) {
						logg(I, "  VERIFICADO: el perfil reproduce el resultado de la referencia completa\n");
					} else if (rate >= 0.90) {
						logg(I, "  VERIFICADO CON MERMA: recupera el ", (int)(rate * 100),
							"% de los fotogramas que daria la referencia completa,\n");
						logg(I, "  con la sincronia intacta. Es utilizable; para acercarte al 100% hazlo\n");
						logg(I, "  mas grande: 'untrunc -profile-save \"", ok, "\" ",
							(int)min<off_t>((fsz >> 20) - 1, (off_t)mb * 2), "'\n");
					} else {
						logg(W, "  MERMA GRANDE: solo recupera el ", (int)(rate * 100),
							"% de los fotogramas de la referencia completa.\n");
						logg(W, "  Rehazlo mas grande: 'untrunc -profile-save \"", ok, "\" ",
							(int)min<off_t>((fsz >> 20) - 1, (off_t)mb * 2), "'\n");
					}
				}
			}
			logg(I, "usalo como referencia igual que un fichero sano: untrunc <perfil> <roto>\n");
			return 0;
		}
		if (listm) {Mp4::listm(ok); return 0;}

		Mp4 mp4;
		g_mp4 = &mp4;  // singleton is overkill, this is good enough
		if (arg_step > 0) {
			logg(I, "using step_size=", arg_step, "\n");
			Mp4::step_ = arg_step;
		}

		auto ext = getMovExtension(ok);
		if (make_streamable) { mp4.makeStreamable(ok, ok + "_streamable" + ext); return 0; }
		if (mp4.alreadyRepaired(ok, corrupt)) return 0;

		logg(I, "reading ", ok, '\n');
		mp4.parseOk(ok, (show_atoms || show_info));

		if (show_tracks) mp4.printTracks();
		else if (show_atoms) mp4.printAtoms();
		else if (show_stats) { g_use_chunk_stats = true; mp4.printStats(); }
		else if (show_info) mp4.printMediaInfo();
		else if (dump_samples) mp4.dumpSamples();
		else if (analyze) mp4.analyze();
		else if (analyze_offset) mp4.analyzeOffset(corrupt.empty() ? ok : corrupt, arg_offset);
		else if (ts_repair) { chkC(); mp4.repairTs(corrupt); }
		// v0.4 paso 10: se pide a proposito, no se despacha solo. El recorrido acierta en
		// los 14 ficheros sanos probados, pero eso son 14 ficheros y no una ley; meterlo en
		// el despacho automatico convertiria un acierto sin demostrar en el comportamiento
		// normal.
		else if (avc_rebuild) { chkC(); mp4.repairAvcWalk(corrupt, avc_chain); }
		else if (corrupt.size()) mp4.repair(corrupt);
	}
	catch (const char* e) {return cerr << e << '\n', 1;}
	catch (string e) {return cerr << e << '\n', 1;}

	chkHiddenWarnings();
	return 0;
}
