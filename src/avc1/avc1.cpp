#include "avc1.h"

#include <iostream>

#include "../codec.h"
#include "../mp4.h"

#include "sps-info.h"
#include "avc-config.h"
#include "nal-slice.h"
#include "nal.h"

using namespace std;

int getSizeAvc1(Codec* self, const uchar* start, uint maxlength) {
	uint32_t length = 0;
	const uchar *pos = start;

	static bool sps_info_initialized = false;
	static SpsInfo sps_info;
	if (!sps_info_initialized){
		logg(V, "sps_info (before): ",
			sps_info.frame_mbs_only_flag,
			' ', sps_info.log2_max_frame_num,
			' ', sps_info.log2_max_poc_lsb,
			' ', sps_info.poc_type, '\n');
		if (self->avc_config_->is_ok){
			sps_info = *self->avc_config_->sps_info_;
		}
		sps_info_initialized = true;
		logg(V, "sps_info (after):  ",
			sps_info.frame_mbs_only_flag,
			' ', sps_info.log2_max_frame_num,
			' ', sps_info.log2_max_poc_lsb,
			' ', sps_info.poc_type, '\n');
	}

	SliceInfo previous_slice;
	NalInfo previous_nal;
	self->was_keyframe_ = false;

	while(1) {
		logg(V, "---\n");
		if (self->chk_for_twos_ && Codec::looksLikeTwosOrSowt(pos)) return length;
		NalInfo nal_info(pos, maxlength);
		bool was_keyframe = false;
		if(!nal_info.is_ok){
			logg(V, "failed parsing nal-header\n");
			return length;
		}

		switch(nal_info.nal_type_) {
		case NAL_SPS:
			if(previous_slice.is_ok){
				logg(W2, "searching end, found new 'SPS'\n");
				return length;
			}
			if (!sps_info.is_ok)
				sps_info.decode(nal_info.data_);
			break;
		case NAL_AUD: // Access unit delimiter
			if (!previous_slice.is_ok)
				break;
			return length;
		case NAL_IDR_SLICE:
			was_keyframe = true;
			[[fallthrough]];
		case NAL_SLICE:
		{
			SliceInfo slice_info(nal_info, sps_info);
			if(!previous_slice.is_ok){
				previous_slice = slice_info;
				previous_nal = move(nal_info);
			}
			else {
				if (slice_info.isInNewFrame(previous_slice))
					return length;
				if(previous_nal.ref_idc_ != nal_info.ref_idc_ &&
				   (previous_nal.ref_idc_ == 0 || nal_info.ref_idc_ == 0)) {
					logg(W, "Different ref idc\n");
					return length;
				}
			}
			self->was_keyframe_ = self->was_keyframe_ || was_keyframe;
			break;
		}
		case NAL_FILLER_DATA:
			if (g_log_mode >= V) {
				logg(V, "found filler data: ");
				printBuffer(pos, 30);
			}
			if (g_skip_nal_filler_data) return length;
			break;
		default:
			if(previous_slice.is_ok) {
				logg(W2, "New access unit since seen picture (type: ", nal_info.nal_type_, ")\n");
				return length;
			}
			break;
		}

		// La misma valvula de escape que hvc1 (hvc1.cpp:77), que avc1 no tenia. Con
		// 'g_allow_large_sample' la muestra se mide contra el limite de los KEYFRAMES en vez
		// del de las muestras normales.
		//
		// Por que hacia falta, medido: reparando un .MOV de 4K sin indice con la referencia
		// CORRECTA, el primer fotograma sale entero (0x23ee45 = 2.354.757 bytes, exacto)
		// pero el SEGUNDO se rechaza — mide 745.848 B y el limite aprendido para muestras
		// no-clave es 559.700. La reparacion moria en el 0,1271 % con UN solo paquete. El
		// primero se habia salvado por ser keyframe, cuyo limite es 2.399.093, y lo paso por
		// un 1,8 %.
		//
		// La bandera solo se enciende con marca 'XAVC' (mp4.cpp:177), asi que para todo lo
		// demas esto es INERTE: el comportamiento no cambia hasta que alguien decide que
		// este fichero admite muestras grandes. Es un limite estadistico aprendido de OTRO
		// fichero, no una ley del formato — cuando la escena cambia de complejidad, corta
		// material bueno.
		if (self->ss_stats_->wouldExceed("avc1", length, nal_info.length_,
		                                 g_allow_large_sample ? true : self->was_keyframe_)) {
			return length;
		}

		pos += nal_info.length_;
		length += nal_info.length_;
		maxlength -= nal_info.length_;
		if (maxlength == 0) // we made it
			return length;
		pos = self->loadAfter(length);
		logg(V, "Partial avc1-length: ", length, "\n");
	}
	return length;
}

