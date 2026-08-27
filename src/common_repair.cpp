// common_repair.cpp — las partes de "common" que SI conocen al reparador.
//
// Estaban dentro de common.cpp, y por eso common.cpp no era comun: arrastraba Atom y
// Codec, o sea el motor entero. Se noto al separar el juez (verify.cpp) en su propio
// binario — enlazaba common.o y el enlazador pedia Atom::writeInt64 y Codec::twos_is_sowt
// para un programa que no repara nada.
//
// La regla que queda escrita aqui: si un fichero se llama "common", que lo sea. Lo que
// dependa del reparador vive en este otro, y common.cpp puede enlazarse suelto.

#include "common.h"

#include "atom.h"
#include "codec.h"

using namespace std;
void HasHeaderAtom::editHeaderAtom(Atom* header_atom, int64_t duration, bool is_tkhd) {
	auto& data = header_atom->content_;
	uint version = data[0];  // version=1 => 64 bit (2x date + 1x duration)

	int bonus = is_tkhd ? 4 : 0;

	if (version == 0 && duration > (1LL << 32)) {
		logg(V, "converting to 64bit version of '", header_atom->name_, "'\n");
		data[0] = 1;
		data.insert(data.begin()+16+bonus, 4, 0x00);
		data.insert(data.begin()+8, 4, 0x00);
		data.insert(data.begin()+4, 4, 0x00);
	}

	if (data[0] == 1)
		header_atom->writeInt64(duration, 24+bonus);
	else
		header_atom->writeInt(duration, 16+bonus);
}

void HasHeaderAtom::editHeaderAtom() {
	editHeaderAtom(header_atom_, duration_);
}

void HasHeaderAtom::readHeaderAtom() {
	auto& data = header_atom_->content_;
	uint version = data[0];  // version=1 => 64 bit (2x date + 1x duration)

	if (version == 1) {
		timescale_ = header_atom_->readInt(20);
		duration_ = header_atom_->readInt64(24);
	} else {
		timescale_ = header_atom_->readInt(12);
		duration_ = header_atom_->readInt(16);
	}
}

int HasHeaderAtom::getDurationInMs() {
	return 1000 * duration_ / timescale_;
}

GlobalStateGuard::GlobalStateGuard()
    : strict_nal(g_strict_nal_frame_check),
      ignore_kf_mismatch(g_ignore_keyframe_mismatch),
      skip_filler(g_skip_nal_filler_data),
      ignore_forbidden(g_ignore_forbidden_nal_bit),
      allow_large(g_allow_large_sample),
      chunk_stats(g_use_chunk_stats),
      dont_write(g_dont_write),
      search_mdat(g_search_mdat),
      check_result(g_check_result),
      rsv_ben(g_rsv_ben_mode),
      tolerant(g_tolerant),
      twos_sowt(Codec::twos_is_sowt) {}

GlobalStateGuard::~GlobalStateGuard() {
	g_strict_nal_frame_check = strict_nal;
	g_ignore_keyframe_mismatch = ignore_kf_mismatch;
	g_skip_nal_filler_data = skip_filler;
	g_ignore_forbidden_nal_bit = ignore_forbidden;
	g_allow_large_sample = allow_large;
	g_use_chunk_stats = chunk_stats;
	g_dont_write = dont_write;
	g_search_mdat = search_mdat;
	g_check_result = check_result;
	g_rsv_ben_mode = rsv_ben;
	g_tolerant = tolerant;
	Codec::twos_is_sowt = twos_sowt;
}
