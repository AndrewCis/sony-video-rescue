#include "rsv.h"
#include "mp4.h"
#include "profile.h"
#include "verify.h"
#include "common.h"
#include "avc1/nal.h"
#include "avc1/nal-slice.h"
#include "avc1/sps-info.h"
#include "avc1/avc-config.h"
#include "hvc1/nal.h"
#include "hvc1/nal-slice.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

using namespace std;

namespace {

enum class KeyframeGuess {
	No,
	Yes,
	Unknown
};

KeyframeGuess guessHevcKeyframe(const uchar* data, size_t len) {
	if (!data || len < 6) return KeyframeGuess::Unknown;

	size_t off = 0;
	while (off + 6 <= len) {
		H265NalInfo nal(data + off, len - off);
		if (!nal.is_ok || nal.length_ == 0) return KeyframeGuess::Unknown;
		if (h265IsKeyframe(nal.nal_type_)) return KeyframeGuess::Yes;
		if (h265IsSlice(nal.nal_type_)) return KeyframeGuess::No;
		off += nal.length_;
	}
	return KeyframeGuess::Unknown;
}

KeyframeGuess guessAvcKeyframe(const uchar* data, size_t len) {
	if (!data || len < 5) return KeyframeGuess::Unknown;

	size_t off = 0;
	while (off + 5 <= len) {
		NalInfo nal(data + off, len - off);
		if (!nal.is_ok || nal.length_ == 0) return KeyframeGuess::Unknown;
		if (nal.nal_type_ == NAL_IDR_SLICE) return KeyframeGuess::Yes;
		if (nal.nal_type_ == NAL_SLICE) return KeyframeGuess::No;
		off += nal.length_;
	}
	return KeyframeGuess::Unknown;
}

struct RtmdCandidate {
	off_t pos = -1;
	int consecutive = 0;
};

// ---- Minimal HEVC parameter-set parsing for POC validation -------------------
// Foreign HEVC slices spliced in by an overwrite are bitstream-valid and decode
// without errors, but their picture order count doesn't match the GOP pattern.
// To read slice_pic_order_cnt_lsb we need a few SPS/PPS fields from the
// reference file's hvcC extradata.

vector<uchar> stripEpb(const uchar* d, int n) {
	vector<uchar> out;
	out.reserve(n);
	int zeros = 0;
	for (int i = 0; i < n; i++) {
		if (zeros >= 2 && d[i] == 3) { zeros = 0; continue; }
		zeros = (d[i] == 0) ? zeros + 1 : 0;
		out.push_back(d[i]);
	}
	return out;
}

// Bounds-checked bit reader over a stripped RBSP buffer. Unlike the shared
// readBits/readGolomb (which never check the buffer end), this one flags
// overflow instead of dereferencing past the data — the HEVC parameter-set and
// slice-header parsers below run on caller-shrinkable buffers that a corrupt or
// truncated reference file can make arbitrarily short.
struct BitReader {
	const uchar* data_;
	size_t nbits_;
	size_t pos_ = 0;
	bool overflow = false;

	BitReader(const uchar* d, size_t nbytes) : data_(d), nbits_(nbytes * 8) {}

	uint bits(int n) {
		uint res = 0;
		for (int i = 0; i < n; i++) {
			if (pos_ >= nbits_) { overflow = true; return res; }
			res = (res << 1) | ((data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1);
			pos_++;
		}
		return res;
	}

	// unsigned Exp-Golomb; returns -1 (and sets overflow) on exhaustion
	int golomb() {
		int zeros = 0;
		while (true) {
			if (pos_ >= nbits_) { overflow = true; return -1; }
			int b = (data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1;
			pos_++;
			if (b) break;
			if (++zeros > 31) { overflow = true; return -1; }
		}
		uint val = 0;
		for (int i = 0; i < zeros; i++) {
			if (pos_ >= nbits_) { overflow = true; return -1; }
			val = (val << 1) | ((data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1);
			pos_++;
		}
		return (int)(((1u << zeros) - 1) + val);
	}
};

struct H265MiniParams {
	bool ok = false;
	int log2_max_poc_lsb = 0;
	bool separate_colour_plane = false;
	bool output_flag_present = false;
	int num_extra_slice_header_bits = 0;
	bool dependent_slices = false;
	int addr_bits = 0;  // width of slice_segment_address, for non-first slices
	// resolucion en muestras de luma: la usa la huella digital para reconocer un
	// fichero roto SIN moov (el SPS vive en los datos, el indice no)
	int width = 0, height = 0;
};

bool parseH265SpsMini(const uchar* data, int size, H265MiniParams& out) {
	if (!data || size < 2) return false;
	auto buf = stripEpb(data, min(size, 160));
	BitReader br(buf.data(), buf.size());
	br.bits(4);  // sps_video_parameter_set_id
	int max_sub_layers = br.bits(3);
	br.bits(1);  // sps_temporal_id_nesting_flag
	// profile_tier_level: general part is 12 fixed bytes
	for (int i = 0; i < 12; i++) br.bits(8);
	if (br.overflow) return false;
	if (max_sub_layers > 0 && max_sub_layers <= 7) {
		int prof_present[8] = {0}, lvl_present[8] = {0};
		for (int i = 0; i < max_sub_layers; i++) {
			prof_present[i] = br.bits(1);
			lvl_present[i] = br.bits(1);
		}
		for (int i = max_sub_layers; i < 8; i++) br.bits(2);
		for (int i = 0; i < max_sub_layers; i++) {
			if (prof_present[i]) for (int j = 0; j < 11; j++) br.bits(8);
			if (lvl_present[i]) br.bits(8);
		}
		if (br.overflow) return false;
	}
	if (br.golomb() < 0) return false;  // sps_seq_parameter_set_id
	int chroma = br.golomb();
	if (br.overflow || chroma < 0 || chroma > 3) return false;
	if (chroma == 3) out.separate_colour_plane = br.bits(1);
	int width = br.golomb();   // pic_width_in_luma_samples
	int height = br.golomb();  // pic_height_in_luma_samples
	if (br.overflow || width <= 0 || height <= 0) return false;
	out.width = width;
	out.height = height;
	if (br.bits(1)) {                 // conformance_window_flag
		for (int i = 0; i < 4; i++) br.golomb();
	}
	if (br.golomb() < 0) return false;  // bit_depth_luma_minus8
	if (br.golomb() < 0) return false;  // bit_depth_chroma_minus8
	int log2_minus4 = br.golomb();
	if (br.overflow || log2_minus4 < 0 || log2_minus4 > 12) return false;
	out.log2_max_poc_lsb = log2_minus4 + 4;

	// Continue to the CTB size so we can skip slice_segment_address in non-first
	// slice headers (needed to reach their POC field). log2_max_poc_lsb is already
	// captured; if the buffer runs out here, addr_bits stays 0 and non-first-slice
	// POC checks bail safely, so we still return true.
	int ordering_present = br.bits(1);  // sps_sub_layer_ordering_info_present_flag
	int iters = ordering_present ? (max_sub_layers + 1) : 1;
	for (int i = 0; i < iters; i++) {
		br.golomb();  // sps_max_dec_pic_buffering_minus1
		br.golomb();  // sps_max_num_reorder_pics
		br.golomb();  // sps_max_latency_increase_plus1
	}
	int log2_min_cb = br.golomb();   // log2_min_luma_coding_block_size_minus3
	int log2_diff = br.golomb();     // log2_diff_max_min_luma_coding_block_size
	if (!br.overflow && log2_min_cb >= 0 && log2_min_cb <= 3 && log2_diff >= 0 && log2_diff <= 4) {
		int ctb = 1 << (log2_min_cb + 3 + log2_diff);
		int64_t ctbs = (int64_t)((width + ctb - 1) / ctb) * ((height + ctb - 1) / ctb);
		int bits = 0;
		while ((1LL << bits) < ctbs) bits++;
		if (bits > 0 && bits <= 24) out.addr_bits = bits;
	}
	return true;
}

bool parseH265PpsMini(const uchar* data, int size, H265MiniParams& out) {
	if (!data || size < 1) return false;
	auto buf = stripEpb(data, min(size, 32));
	BitReader br(buf.data(), buf.size());
	if (br.golomb() < 0) return false;  // pps_pic_parameter_set_id
	if (br.golomb() < 0) return false;  // pps_seq_parameter_set_id
	out.dependent_slices = br.bits(1);  // dependent_slice_segments_enabled_flag
	out.output_flag_present = br.bits(1);
	out.num_extra_slice_header_bits = br.bits(3);
	if (br.overflow) return false;
	return true;
}

bool parseHvccParams(const uchar* extra, int size, H265MiniParams& out) {
	if (!extra || size < 24 || extra[0] != 1) return false;
	int num_arrays = extra[22];
	int off = 23;
	const uchar* sps = nullptr; int sps_len = 0;
	const uchar* pps = nullptr; int pps_len = 0;
	for (int a = 0; a < num_arrays && off + 3 <= size; a++) {
		int type = extra[off] & 0x3F;
		int count = (extra[off + 1] << 8) | extra[off + 2];
		off += 3;
		for (int n = 0; n < count && off + 2 <= size; n++) {
			int len = (extra[off] << 8) | extra[off + 1];
			off += 2;
			if (off + len > size) return false;
			if (type == 33 && !sps) { sps = extra + off; sps_len = len; }
			if (type == 34 && !pps) { pps = extra + off; pps_len = len; }
			off += len;
		}
	}
	if (!sps || sps_len < 18 || !pps || pps_len < 4) return false;
	// +2 skips the 2-byte NAL header
	if (!parseH265SpsMini(sps + 2, sps_len - 2, out)) return false;
	if (!parseH265PpsMini(pps + 2, pps_len - 2, out)) return false;
	out.ok = true;
	return true;
}

// Reads slice_pic_order_cnt_lsb from any independent slice segment (first or
// not). Returns -1 when it cannot be determined.
int hevcSlicePocLsb(const uchar* rbsp, size_t len, int nal_type, const H265MiniParams& p) {
	if (!rbsp || len < 2 || p.log2_max_poc_lsb < 4 || p.log2_max_poc_lsb > 16) return -1;
	auto buf = stripEpb(rbsp, (int)min(len, to_size_t(48)));
	BitReader br(buf.data(), buf.size());
	int first = br.bits(1);                         // first_slice_segment_in_pic_flag
	if (nal_type >= 16 && nal_type <= 23) br.bits(1);  // no_output_of_prior_pics_flag
	if (br.golomb() < 0) return -1;                 // slice_pic_parameter_set_id
	if (!first) {
		if (p.dependent_slices && br.bits(1)) return -1;  // dependent slice: header is inherited
		if (p.addr_bits <= 0 || p.addr_bits > 24) return -1;
		br.bits(p.addr_bits);                       // slice_segment_address
	}
	for (int i = 0; i < p.num_extra_slice_header_bits; i++) br.bits(1);
	if (br.golomb() < 0) return -1;                 // slice_type
	if (p.output_flag_present) br.bits(1);
	if (p.separate_colour_plane) br.bits(2);
	int poc = (int)br.bits(p.log2_max_poc_lsb);
	if (br.overflow) return -1;
	return poc;
}


struct VideoSampleAnalysis {
	uint valid_bytes = 0;
	int nal_count = 0;
	int slice_count = 0;
	int first_slice_count = 0;
	int first_vcl_type = -1;
	int poc_lsb = -1;  // picture order count of the first slice, -1 if unknown
	bool poc_inconsistent = false;  // a slice inside the AU carries a different POC/frame_num
	bool has_aud = false;
	bool has_invalid_tail = false;
	bool mixed_vcl_types = false;
	bool keyframe = false;
	bool parse_ok = false;
};

VideoSampleAnalysis analyzeHevcSample(const uchar* data, size_t len, const H265MiniParams* params = nullptr) {
	VideoSampleAnalysis a;
	if (!data || len < 6) return a;

	size_t off = 0;
	while (off + 6 <= len) {
		H265NalInfo nal(data + off, len - off);
		if (!nal.is_ok || nal.length_ == 0) {
			a.has_invalid_tail = (a.valid_bytes > 0 && off < len);
			break;
		}
		a.nal_count++;
		a.valid_bytes = off + nal.length_;
		if (nal.nal_type_ == H265_NAL_AUD) a.has_aud = true;
		if (h265IsSlice(nal.nal_type_)) {
			H265SliceInfo slice(nal);
			if (!slice.is_ok) {
				a.has_invalid_tail = true;
				break;
			}
			a.slice_count++;
			int slice_poc = -1;
			if (params && params->ok && nal.data_) {
				if (nal.nal_type_ == 19 || nal.nal_type_ == 20) {
					slice_poc = 0;  // IDR resets POC and carries no poc field
				} else {
					const uchar* nal_end = data + off + nal.length_;
					if (nal.data_ < nal_end) {
						slice_poc = hevcSlicePocLsb(nal.data_, to_size_t(nal_end - nal.data_), nal.nal_type_, *params);
					}
				}
			}
			if (slice.first_slice_segment_in_pic_flag) {
				a.first_slice_count++;
				if (a.poc_lsb == -1) a.poc_lsb = slice_poc;
			} else if (slice_poc >= 0 && a.poc_lsb >= 0 && slice_poc != a.poc_lsb) {
				// A slice belonging to a different picture spliced into this AU: this is
				// what a partially-overwritten frame looks like (garbage band on screen).
				a.poc_inconsistent = true;
			}
			if (a.first_vcl_type < 0) a.first_vcl_type = nal.nal_type_;
			else if (a.first_vcl_type != nal.nal_type_) a.mixed_vcl_types = true;
			if (h265IsKeyframe(nal.nal_type_)) a.keyframe = true;
		}
		off += nal.length_;
	}

	if (a.valid_bytes < len) a.has_invalid_tail = a.has_invalid_tail || (a.valid_bytes > 0);
	a.parse_ok = a.slice_count > 0 && a.first_slice_count == 1;
	return a;
}

// H.264 counterpart of analyzeHevcSample. Needs the reference SPS to decode slice
// headers; without it the slice-level checks degrade gracefully to a NAL walk.
VideoSampleAnalysis analyzeAvcSample(const uchar* data, size_t len, const SpsInfo* sps) {
	VideoSampleAnalysis a;
	if (!data || len < 5) return a;

	SliceInfo prev_slice;
	bool have_prev = false;
	int first_frame_num = -1;
	size_t off = 0;
	while (off + 5 <= len) {
		NalInfo nal(data + off, len - off);
		if (!nal.is_ok || nal.length_ == 0) {
			a.has_invalid_tail = (a.valid_bytes > 0 && off < len);
			break;
		}
		a.nal_count++;
		a.valid_bytes = off + nal.length_;
		if (nal.nal_type_ == NAL_AUD) a.has_aud = true;
		if (nal.nal_type_ == NAL_SLICE || nal.nal_type_ == NAL_IDR_SLICE) {
			a.slice_count++;
			if (a.first_vcl_type < 0) a.first_vcl_type = nal.nal_type_;
			else if (a.first_vcl_type != nal.nal_type_) a.mixed_vcl_types = true;
			if (nal.nal_type_ == NAL_IDR_SLICE) a.keyframe = true;
			if (sps && sps->is_ok) {
				SliceInfo slice(nal, *sps);
				if (!slice.is_ok) {
					a.has_invalid_tail = true;
					break;
				}
				if (!have_prev || slice.isInNewFrame(prev_slice)) {
					a.first_slice_count++;
					if (a.poc_lsb == -1 && sps->poc_type == 0) {
						a.poc_lsb = (nal.nal_type_ == NAL_IDR_SLICE) ? 0 : slice.poc_lsb;
					}
					first_frame_num = slice.frame_num;
				} else {
					if (first_frame_num >= 0 && slice.frame_num != first_frame_num) a.poc_inconsistent = true;
					if (sps->poc_type == 0 && a.poc_lsb >= 0 && nal.nal_type_ != NAL_IDR_SLICE
							&& slice.poc_lsb != a.poc_lsb) a.poc_inconsistent = true;
				}
				prev_slice = slice;
				have_prev = true;
			}
		}
		off += nal.length_;
	}

	if (a.valid_bytes < len) a.has_invalid_tail = a.has_invalid_tail || (a.valid_bytes > 0);
	bool slice_headers_checked = sps && sps->is_ok;
	a.parse_ok = a.slice_count > 0 && (!slice_headers_checked || a.first_slice_count == 1);
	return a;
}

int dominantHistogramValue(const map<int, int>& hist) {
	int best_value = -1;
	int best_hits = -1;
	for (const auto& kv : hist) {
		if (kv.second > best_hits) {
			best_value = kv.first;
			best_hits = kv.second;
		}
	}
	return best_value;
}

struct RsvRunStats {
	int resyncs = 0;
	int suspicious_gops = 0;
	int gops_without_next_rtmd = 0;
	int gops_with_partial_audio = 0;
	int gops_with_assumed_audio_tail = 0;
	int gops_truncated_for_stability = 0;
	int samples_trimmed = 0;
	int suspicious_samples = 0;
	int gops_dropped_by_decoder = 0;
	int leading_gops_dropped = 0;
	int decoder_validation_disabled = 0;
	int gops_video_dead_audio_saved = 0;
	int freeze_events = 0;
	int frames_frozen = 0;
	int phantom_blocks_rejected = 0;
	int gaps_detected = 0;
	int gap_frames_total = 0;
	int silence_gap_chunks = 0;
	int audio_chunks_noise_replaced = 0;
	int midgop_keyframe_truncations = 0;
	int min_frames = numeric_limits<int>::max();
	int max_frames = 0;

	void observeFrames(int frames) {
		min_frames = min(min_frames, frames);
		max_frames = max(max_frames, frames);
	}
};

struct HevcDecoderValidationResult {
	bool available = false;
	bool ok = true;
	int first_bad_sample = -1;
	int decoded_frames = 0;
	int corrupt_frames = 0;
	string reason;
};

AVCodecContext* createHevcValidationContext(const Codec& codec) {
	if (!codec.av_codec_params_) return nullptr;
	const AVCodec* av_codec = avcodec_find_decoder(codec.av_codec_params_->codec_id);
	if (!av_codec) return nullptr;
	AVCodecContext* ctx = avcodec_alloc_context3(av_codec);
	if (!ctx) return nullptr;
	if (avcodec_parameters_to_context(ctx, codec.av_codec_params_) < 0) {
		avcodec_free_context(&ctx);
		return nullptr;
	}
	// Strict mode: report bitstream damage instead of concealing it, so GOPs that
	// would decode to visual garbage get dropped/frozen instead of glitching.
	ctx->err_recognition = AV_EF_CRCCHECK | AV_EF_BITSTREAM | AV_EF_BUFFER | AV_EF_EXPLODE;
	if (avcodec_open2(ctx, av_codec, nullptr) < 0) {
		avcodec_free_context(&ctx);
		return nullptr;
	}
	return ctx;
}

// Foreign compressed data played as PCM is loud white noise. Real 48 kHz PCM is
// strongly correlated sample-to-sample; random bytes are not. s16be assumed.
bool audioLooksLikePcmS16be(const uchar* data, size_t len) {
	if (!data || len < 4096) return true;  // too little data to judge
	size_t n = min(len, to_size_t(262144));
	int64_t sum_abs = 0, sum_delta = 0;
	size_t count = 0;
	int prev = 0;
	bool first = true;
	for (size_t i = 0; i + 1 < n; i += 2) {
		int s = (short)((data[i] << 8) | data[i + 1]);
		sum_abs += s < 0 ? -s : s;
		if (!first) {
			int d = s - prev;
			sum_delta += d < 0 ? -d : d;
		}
		prev = s;
		first = false;
		count++;
	}
	if (count < 128) return true;
	double mean_abs = (double)sum_abs / count;
	if (mean_abs < 300.0) return true;  // (near-)silence is legitimate; leave it alone
	// The RATIO of mean|delta| to mean|amplitude| is the reliable discriminator,
	// not the amplitude: real 48kHz PCM is strongly correlated sample-to-sample so
	// the ratio sits well below 1 (typically 0.1-0.8), while compressed video bytes
	// or a video/audio boundary read as ~1.3-1.7. A moderate-amplitude ratio>~1.15
	// means we grabbed video-tail/garbage, not audio (the earlier amplitude gate of
	// 12000 let clip-3-style noise at |s|~2800 slip through as "quiet audio").
	double mean_delta = (double)sum_delta / (double)(count - 1);
	return mean_delta < 1.15 * mean_abs;
}

// `allowed_shortfall`: cuantos fotogramas de MENOS puede sacar el decodificador sin que
// se considere dano. Por defecto 1 (latencia normal del reordenado). Hace falta subirlo
// cuando el bloque que se valida NO empieza en keyframe: sus primeros fotogramas
// referencian imagenes que estan en el bloque anterior, asi que validado EN AISLAMIENTO
// el decodificador no puede sacarlos — pero en el fichero final si estaran, porque
// delante va el bloque anterior. El pesimismo es del metodo de validacion, no del dato.
HevcDecoderValidationResult validateHevcGopWithDecoder(AVCodecContext* ctx, AVFrame* frame,
		const uchar* gop_data, off_t video_start, const vector<off_t>& frame_offsets,
		const vector<uint>& frame_sizes, int allowed_shortfall = 1) {
	HevcDecoderValidationResult r;
	r.available = ctx && frame && gop_data && !frame_offsets.empty() && frame_offsets.size() == frame_sizes.size();
	if (!r.available) return r;

	avcodec_flush_buffers(ctx);

	AVPacket pkt;
	av_init_packet(&pkt);
	pkt.data = nullptr;
	pkt.size = 0;

	auto receive_all = [&](int current_sample) -> bool {
		while (true) {
			int ret = avcodec_receive_frame(ctx, frame);
			if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return true;
			if (ret < 0) {
				r.ok = false;
				r.first_bad_sample = current_sample;
				r.reason = "receive_frame failed";
				return false;
			}
			r.decoded_frames++;
			if (frame->decode_error_flags || (frame->flags & AV_FRAME_FLAG_CORRUPT)) {
				r.corrupt_frames++;
				r.ok = false;
				r.first_bad_sample = current_sample;
				r.reason = frame->decode_error_flags ? "decode_error_flags" : "corrupt frame flag";
				av_frame_unref(frame);
				return false;
			}
			av_frame_unref(frame);
		}
	};

	for (size_t i = 0; i < frame_offsets.size(); ++i) {
		off_t rel = frame_offsets[i] - video_start;
		if (rel < 0 || frame_sizes[i] == 0) {
			r.ok = false;
			r.first_bad_sample = (int)i;
			r.reason = "invalid sample bounds";
			return r;
		}
		pkt.data = const_cast<uint8_t*>(gop_data + rel);
		pkt.size = frame_sizes[i];
		int ret = avcodec_send_packet(ctx, &pkt);
		if (ret < 0) {
			r.ok = false;
			r.first_bad_sample = (int)i;
			r.reason = "send_packet failed";
			return r;
		}
		if (!receive_all((int)i)) return r;
	}

	int ret = avcodec_send_packet(ctx, nullptr);
	if (ret < 0 && ret != AVERROR_EOF) {
		r.ok = false;
		r.first_bad_sample = (int)frame_offsets.size() - 1;
		r.reason = "flush send_packet failed";
		return r;
	}
	if (!receive_all((int)frame_offsets.size() - 1)) return r;

	if (r.decoded_frames <= 0) {
		r.ok = false;
		r.first_bad_sample = 0;
		r.reason = "decoder produced no frames";
		return r;
	}
	if (r.decoded_frames + allowed_shortfall < (int)frame_offsets.size()) {
		r.ok = false;
		r.first_bad_sample = r.decoded_frames;
		r.reason = string("decoder output count ") + to_string(r.decoded_frames) + " < input " + to_string(frame_offsets.size());
		return r;
	}

	return r;
}

bool validateRtmdSequence(const uchar* data, size_t len, size_t start, int packet_size, int required_consecutive, int max_to_check = 8) {
	if (packet_size <= 0 || start + 12 > len) return false;

	int hits = 0;
	for (int i = 0; i < max_to_check; ++i) {
		size_t pos = start + to_size_t(i) * packet_size;
		if (pos + 12 > len) break;
		if (!isRtmdHeader(data + pos)) break;
		hits++;
	}

	return hits >= required_consecutive;
}

int countConsecutiveRtmdPackets(const uchar* data, size_t len, size_t start, int packet_size, int max_packets = 100) {
	if (packet_size <= 0 || start + 12 > len) return 0;

	int count = 0;
	for (; count < max_packets; ++count) {
		size_t pos = start + to_size_t(count) * packet_size;
		if (pos + 12 > len) break;
		if (!isRtmdHeader(data + pos)) break;
	}
	return count;
}

RtmdCandidate findNextRtmdInMemory(const uchar* data, size_t len, size_t start, int packet_size,
		int preferred_consecutive = 2, int fallback_consecutive = 1) {
	RtmdCandidate best;
	if (!data || start + 12 > len) return best;

	const uchar* begin = data + start;
	const uchar* end = data + len - 12;
	const uchar* p = begin;

	while (p <= end) {
		p = (const uchar*)memchr(p, 0x00, end - p + 1);
		if (!p) break;

		size_t pos = p - data;
		if (isRtmdHeader(p)) {
			int consecutive = countConsecutiveRtmdPackets(data, len, pos, packet_size, 8);
			if (consecutive >= preferred_consecutive ||
				(best.pos < 0 && consecutive >= fallback_consecutive)) {
				best.pos = pos;
				best.consecutive = consecutive;
				if (consecutive >= preferred_consecutive) break;
			}
		}
		++p;
	}

	return best;
}

RtmdCandidate findRtmdNearFileOffset(FileRead& file, off_t start, off_t file_size, int packet_size,
		off_t search_window, int preferred_consecutive = 2) {
	RtmdCandidate best;
	if (start < 0 || start >= file_size || search_window <= 0) return best;

	vector<uchar> buf(to_size_t(min<off_t>(search_window, 8 * 1024 * 1024)));
	file.seek(start);
	size_t to_read = min<off_t>(buf.size(), file_size - start);
	if (!to_read) return best;
	file.readChar((char*)buf.data(), to_read);

	best = findNextRtmdInMemory(buf.data(), to_read, 0, packet_size, preferred_consecutive, 1);
	if (best.pos >= 0) best.pos += start;
	return best;
}



bool isHevcPrefixNal(int nal_type) {
	return nal_type == H265_NAL_AUD ||
		nal_type == 32 || // VPS
		nal_type == 33 || // SPS
		nal_type == 34 || // PPS
		nal_type == 39 || // prefix SEI
		nal_type == H265_NAL_FILLER_DATA;
}

vector<off_t> findHevcAccessUnitOffsets(const uchar* data, size_t len, off_t base_offset) {
	vector<off_t> frame_offsets;
	if (!data || len < 6) return frame_offsets;

	size_t rel = 0;
	bool seen_vcl = false;
	size_t pending_prefix_start = numeric_limits<size_t>::max();

	while (rel + 6 <= len) {
		H265NalInfo nal(data + rel, len - rel);
		if (!nal.is_ok || nal.length_ == 0) break;

		if (frame_offsets.empty()) {
			frame_offsets.push_back(base_offset + rel);
		}

		const bool is_slice = h265IsSlice(nal.nal_type_);
		bool start_new_au = false;
		size_t next_start = rel;

		if (nal.nal_type_ == H265_NAL_AUD && seen_vcl) {
			start_new_au = true;
			next_start = rel;
		} else if (is_slice) {
			H265SliceInfo slice(nal);
			if (seen_vcl && slice.is_ok && slice.isInNewFrame()) {
				start_new_au = true;
				if (pending_prefix_start != numeric_limits<size_t>::max() && pending_prefix_start < rel) {
					next_start = pending_prefix_start;
				}
			}
		} else if (seen_vcl && pending_prefix_start == numeric_limits<size_t>::max() && isHevcPrefixNal(nal.nal_type_)) {
			pending_prefix_start = rel;
		}

		if (start_new_au) {
			off_t absolute_next_start = base_offset + next_start;
			if (frame_offsets.empty() || frame_offsets.back() != absolute_next_start) {
				frame_offsets.push_back(absolute_next_start);
			}
			seen_vcl = false;
			pending_prefix_start = numeric_limits<size_t>::max();
		}

		if (is_slice) {
			seen_vcl = true;
			pending_prefix_start = numeric_limits<size_t>::max();
		}

		rel += nal.length_;
	}

	return frame_offsets;
}

vector<off_t> findAudOffsets(const uchar* data, size_t len, off_t base_offset, const uchar* aud_pattern) {
	vector<off_t> frame_offsets;
	if (!data || len < 5) return frame_offsets;

	const uchar* buf_ptr = data;
	const uchar* buf_end = buf_ptr + len - 5;
	const uchar* p = buf_ptr;
	const int aud_pattern_len = 5;

	while (p < buf_end) {
		p = (const uchar*)memchr(p, 0x00, buf_end - p);
		if (!p) break;

		if (p + aud_pattern_len <= buf_end && memcmp(p, aud_pattern, aud_pattern_len) == 0) {
			frame_offsets.push_back(base_offset + (p - buf_ptr));
			p += aud_pattern_len;
		} else {
			++p;
		}
	}

	return frame_offsets;
}

int detectRtmdPacketSize(const uchar* data, size_t len, int fallback) {
	vector<off_t> positions;
	size_t limit = min(len, to_size_t(512 * 1024));
	for (size_t i = 0; i + 12 <= limit && positions.size() < 32; ++i) {
		if (isRtmdHeader(data + i)) positions.push_back(i);
	}

	if (positions.size() < 2) return fallback;

	map<int, int> delta_count;
	for (size_t i = 1; i < positions.size(); ++i) {
		int delta = positions[i] - positions[i - 1];
		if (delta > 1000 && delta < 100000) delta_count[delta]++;
	}

	int best_delta = fallback;
	int best_hits = 0;
	for (auto& [delta, hits] : delta_count) {
		if (hits > best_hits) {
			best_hits = hits;
			best_delta = delta;
		}
	}

	return best_hits ? best_delta : fallback;
}

void sanitizeFrameOffsets(vector<off_t>& frame_offsets, vector<uint>& frame_sizes, off_t boundary) {
	while (!frame_offsets.empty() && frame_offsets.back() >= boundary) {
		frame_offsets.pop_back();
	}

	frame_sizes.clear();
	for (size_t i = 0; i < frame_offsets.size(); ++i) {
		off_t end = (i + 1 < frame_offsets.size()) ? frame_offsets[i + 1] : boundary;
		if (end <= frame_offsets[i]) break;
		frame_sizes.push_back(end - frame_offsets[i]);
	}

	if (frame_sizes.size() != frame_offsets.size()) {
		frame_offsets.resize(frame_sizes.size());
	}
}

string fmtOff(off_t v) {
	return hexIf(v);
}

}

bool isRtmdHeader(const uchar* buff) {
	// Real rtmd packets have:
	//   - Bytes 0-3: 001c0100 (constant prefix)
	//   - Bytes 4-7: variable (camera metadata like timestamp)
	//   - Bytes 8-11: f0010010 (constant Sony tag)
	// False positives (random video data) match bytes 0-3 but NOT bytes 8-11

	// Check constant prefix (bytes 0-3): 00 1c 01 00
	if (buff[0] != 0x00 || buff[1] != 0x1c || buff[2] != 0x01 || buff[3] != 0x00)
		return false;

	// Check Sony tag (bytes 8-11): f0 01 00 10
	if (buff[8] != 0xf0 || buff[9] != 0x01 || buff[10] != 0x00 || buff[11] != 0x10)
		return false;

	return true;
}

bool isPointingAtRtmdHeader(FileRead& file) {
	if (file.atEnd()) return false;
	return isRtmdHeader(file.getPtr(12));
}

// RSV file repair (Ben's method) - processes GOP-based structure
// For more details see:
// https://github.com/anthwlock/untrunc/pull/254
// https://github.com/anthwlock/untrunc/blob/rsv-ben/RSV_FILE_FORMAT.md
// ---- v0.2 Fase 2: capas de tolerancia para ISO-BMFF generico ----------------
// El camino clasico de untrunc reconstruye bien la pista de video de un MP4 generico
// (iPhone/GoPro/Canon/DJI), pero con dano a mitad de fichero deja muestras rotas: los
// frames que rodean el agujero decodifican basura ("Could not find ref with POC",
// "PPS changed between slices") y la duracion encoge, desincronizando el audio.
// Esta pasada aplica DESPUES del walk las mismas capas que ya usa el camino Sony:
// validar cada muestra, descartar desde la danada hasta el siguiente keyframe sano, y
// alargar la muestra previa para conservar la linea de tiempo (freeze).

// Estadisticas compartidas por las dos pasadas de tolerancia; el informe JSON se
// escribe al final con writeToleranceReport() para que tambien salga cuando solo
// hubo huecos (sin ninguna muestra sospechosa).
namespace {
struct ToleranceStats {
	bool ran = false;
	string codec;
	size_t samples_in = 0, samples_out = 0;
	int suspicious = 0, dropped = 0;
	double frozen_s = 0;
	int holes = 0;
	int64_t hole_bytes = 0;
	double holes_s = 0;
	vector<string> hole_notes;
	// rangos [inicio, fin) de los bytes ilegibles, en coordenadas de la fuente: los usa
	// la validacion por decodificador para saber que GOPs merece la pena decodificar
	vector<pair<int64_t, int64_t>> hole_ranges;
	int decoder_checked_gops = 0, decoder_bad_gops = 0;
};
ToleranceStats g_tol_stats;
}

// Imprescindible con '-mp4-carve': ahi se reparan VARIOS ficheros en el mismo proceso y
// sin esto el segundo hereda las cifras del primero. Se detecto en el banco: los
// informes de los clips 2 y 3 declaraban el agujero de 4.162.548 bytes del clip 1, que
// no tenian, y la validacion por decodificador miraba GOPs junto a huecos fantasma.
void Mp4::resetToleranceStats() {
	g_tol_stats = ToleranceStats();
}

// Restauracion de huecos en la linea de tiempo.
//
// Cuando una zona del mdat es ilegible el camino clasico simplemente no encuentra
// muestras ahi: las siguientes se pegan a las anteriores y el tiempo destruido
// DESAPARECE del clip. Cada pista pierde una cantidad ligeramente distinta (en el
// banco generico: video -0.626 s, audio -0.640 s), asi que la desincronizacion se
// acumula hueco a hueco.
//
// Aqui el hueco se detecta por COBERTURA DE BYTES -- que rango del mdat de origen no
// reclamo ninguna pista -- y su duracion se estima con el ritmo local de consumo del
// fichero (bytes por tick medidos justo antes del hueco, con el entrelazado incluido).
// La MISMA estimacion se congela en todas las pistas: aunque sea aproximada, el error
// es comun a todas y no rompe el sync, solo mueve la duracion total.
//
// Se ejecuta ANTES de applyVideoTolerance para no contar dos veces: aqui se mide lo
// que el walk nunca encontro, alli lo que encontro pero esta roto.
int Mp4::restoreTimelineHoles() {
	// Bytes minimos para considerar un hueco. Una pista entera no recuperada (tmcd,
	// rtmd...) dejaria muchos huecos pequenos repartidos por el entrelazado; el dano
	// real es una region contigua grande. El umbral alto evita ese falso positivo.
	const int64_t kMinHoleBytes = 256 * 1024;
	const double  kMinHoleSeconds = 0.10;

	// pista de referencia = la que marca el reloj (video si la hay, si no la mayor)
	int ref_idx = -1;
	for (uint i = 0; i < tracks_.size(); i++)
		if (tracks_[i].handler_type_ == "vide") { ref_idx = (int)i; break; }
	if (ref_idx < 0) {
		int64_t best = 0;
		for (uint i = 0; i < tracks_.size(); i++)
			if (tracks_[i].getNumSamples() > best) { best = tracks_[i].getNumSamples(); ref_idx = (int)i; }
	}
	if (ref_idx < 0 || tracks_[ref_idx].timescale_ <= 0) {
		logg(V, "huecos: no hay pista de referencia con timescale valido\n");
		return 0;
	}
	logg(V, "huecos: pista de referencia '", tracks_[ref_idx].codec_.name_, "' (",
		tracks_[ref_idx].getNumSamples(), " muestras, timescale ", tracks_[ref_idx].timescale_, ")\n");

	// --- 1. cobertura del mdat en coordenadas de la FUENTE --------------------
	// Durante la reparacion off_ YA ES la posicion en la FUENTE (por eso
	// applyVideoTolerance puede leer con current_mdat_->getFragment(off_, size)).
	// already_excluded_ se aplica al final y RESTANDO: saveChunkOffsets hace
	// `c.off_ -= c.already_excluded_` para pasar al mdat de salida (track.cpp:882).
	// Sumarlo aqui contaria el salto dos veces: en el banco generico daba 8.325.096
	// bytes de hueco en vez de los 4.162.548 reales.
	struct Span { int64_t beg, end; };
	vector<Span> cover;
	struct RefSample { int64_t off; int64_t size; int dur; };
	vector<RefSample> ref_samples;

	for (uint ti = 0; ti < tracks_.size(); ti++) {
		Track& t = tracks_[ti];
		const int64_t ns = t.getNumSamples();
		if (ns <= 0 || t.chunks_.empty()) continue;
		if (t.sizes_.empty() && t.constant_size_ <= 0) {
			// pista por chunks sin tamano de muestra utilizable: sus bytes no se pueden
			// situar y apareceria un hueco falso donde en realidad hay datos.
			logg(V, "huecos: '", t.codec_.name_, "' no expone tamanos de muestra; se omite la pasada\n");
			return 0;
		}
		int fallback_dur = t.constant_duration_ > 0 ? t.constant_duration_
		                 : (!t.times_.empty() && t.times_[0] > 0 ? t.times_[0] : 0);
		int64_t si = 0;
		for (const auto& c : t.chunks_) {
			int64_t o = (int64_t)c.off_;
			// La cobertura va POR CHUNK, no por muestra: las muestras de un chunk son
			// contiguas por construccion (o += sz), asi que un solo tramo las representa.
			// Por muestra, una pista PCM de media hora son ~86 millones de entradas —
			// la pasada moria por memoria antes de medir nada (auditoria 2026-08-08).
			// ref_samples si es por muestra, pero solo del video, que esta acotado.
			const int64_t chunk_beg = o;
			for (int k = 0; k < c.n_samples_ && si < ns; k++, si++) {
				int64_t sz = t.constant_size_ ? t.constant_size_
				           : ((size_t)si < t.sizes_.size() ? t.sizes_[si] : 0);
				if (sz <= 0) continue;
				if ((int)ti == ref_idx) {
					int d = t.constant_duration_ > 0 ? t.constant_duration_
					      : ((size_t)si < t.times_.size() && t.times_[si] > 0 ? t.times_[si] : fallback_dur);
					ref_samples.push_back({o, sz, d});
				}
				o += sz;
			}
			if (o > chunk_beg)
				cover.push_back({chunk_beg, o});
		}
	}
	if (cover.size() < 8 || ref_samples.size() < 8) {
		logg(V, "huecos: cobertura insuficiente (", cover.size(), " tramos, ",
			ref_samples.size(), " muestras de referencia)\n");
		return 0;
	}

	sort(cover.begin(), cover.end(), [](const Span& a, const Span& b) { return a.beg < b.beg; });
	sort(ref_samples.begin(), ref_samples.end(),
	     [](const RefSample& a, const RefSample& b) { return a.off < b.off; });

	// --- 2. huecos interiores -------------------------------------------------
	struct Hole { int64_t beg, bytes; int64_t ticks; };
	vector<Hole> holes;
	int64_t cur_end = cover[0].end, biggest_gap = 0;
	for (size_t i = 1; i < cover.size(); i++) {
		if (cover[i].beg > cur_end) {
			int64_t gap = cover[i].beg - cur_end;
			biggest_gap = max(biggest_gap, gap);
			if (gap >= kMinHoleBytes) holes.push_back({cur_end, gap, 0});
		}
		cur_end = max(cur_end, cover[i].end);
	}
	logg(V, "huecos: cobertura ", cover[0].beg, "..", cur_end, " en ", cover.size(),
		" tramos; hueco mayor ", biggest_gap, " bytes\n");
	if (holes.empty()) return 0;

	// --- 3. ritmo local de consumo del fichero (bytes por tick de la referencia) -
	// Se mide sobre la pista de referencia PERO usando offsets del fichero, asi que
	// incluye los bytes entrelazados de las demas pistas: es el ritmo real al que el
	// mdat avanza en el tiempo, que es justo lo que convierte bytes perdidos en
	// segundos perdidos.
	int64_t total_ticks = 0;
	for (const auto& rs : ref_samples) total_ticks += rs.dur;
	const int64_t total_span = ref_samples.back().off + ref_samples.back().size - ref_samples.front().off;
	const double global_rate = total_ticks > 0 ? (double)total_span / (double)total_ticks : 0;
	if (global_rate <= 0) return 0;

	auto localRate = [&](int64_t hole_beg) -> double {
		// ventana hacia atras: hasta 8 MB o 240 muestras de referencia
		int j = -1;
		for (size_t i = 0; i < ref_samples.size(); i++) {
			if (ref_samples[i].off + ref_samples[i].size <= hole_beg) j = (int)i;
			else break;
		}
		if (j < 1) return global_rate;
		int i0 = j;
		int64_t span = 0, ticks = 0;
		while (i0 > 0 && span < 8 * 1024 * 1024 && (j - i0) < 240) {
			i0--;
			span = ref_samples[j].off - ref_samples[i0].off;
			ticks += ref_samples[i0].dur;
		}
		if (ticks <= 0 || span <= 0) return global_rate;
		double r = (double)span / (double)ticks;
		// un ritmo local disparatado (transicion de escena, chunk raro) se descarta
		if (r < global_rate * 0.25 || r > global_rate * 4.0) return global_rate;
		return r;
	};

	const int ref_ts = tracks_[ref_idx].timescale_;
	int64_t total_hole_ticks = 0, total_hole_bytes = 0;
	vector<Hole> kept;
	for (auto& h : holes) {
		double rate = localRate(h.beg);
		h.ticks = (int64_t)llround((double)h.bytes / rate);
		if (h.ticks <= 0) continue;
		if ((double)h.ticks / ref_ts < kMinHoleSeconds) continue;
		kept.push_back(h);
		total_hole_ticks += h.ticks;
		total_hole_bytes += h.bytes;
	}
	if (kept.empty()) return 0;

	// salvaguarda: si el "hueco" estimado supera con mucho lo recuperado, la medida no
	// es de fiar (mdat parcial, pistas ajenas...) y es mejor no tocar la linea de tiempo
	if (total_hole_ticks > total_ticks) {
		logg(W, "huecos: la estimacion (", (double)total_hole_ticks / ref_ts,
			" s) supera la duracion recuperada; no se congela nada\n");
		return 0;
	}

	// --- 4. congelar el mismo tiempo en todas las pistas ----------------------
	int applied = 0;
	for (uint ti = 0; ti < tracks_.size(); ti++) {
		Track& t = tracks_[ti];
		const int64_t ns = t.getNumSamples();
		if (ns <= 0 || t.timescale_ <= 0 || t.chunks_.empty()) continue;

		// Una muestra de PCM dura 1/48000 s: estirar UNA sola hasta medio segundo deja
		// un valor congelado (chasquido de continua), no silencio. Las pistas por
		// fotograma (video, AAC, AC-3) si toleran el freeze.
		int64_t t_ticks_total = 0;
		{
			int64_t sum = 0;
			if (t.constant_duration_ > 0) sum = t.constant_duration_ * ns;
			else for (int d : t.times_) sum += d;
			t_ticks_total = sum;
		}
		const double avg_sample_s = ns > 0 && t.timescale_ > 0
			? (double)t_ticks_total / t.timescale_ / (double)ns : 0;
		if (avg_sample_s < 0.005) {
			g_tol_stats.hole_notes.push_back(t.codec_.name_ + ": muestras de "
				+ to_string(avg_sample_s * 1000) + " ms (PCM); no se congela");
			logg(W, "huecos: '", t.codec_.name_, "' es PCM (muestras de ", avg_sample_s * 1000,
				" ms); congelarla daria un chasquido, se deja sin rellenar\n");
			continue;
		}

		// posicion en la fuente de cada muestra, en orden de muestra
		vector<int64_t> off_of(ns, -1);
		{
			int64_t si = 0;
			for (const auto& c : t.chunks_) {
				int64_t o = (int64_t)c.off_;   // coordenadas de la fuente, ver arriba
				for (int k = 0; k < c.n_samples_ && si < ns; k++, si++) {
					off_of[si] = o;
					o += t.constant_size_ ? t.constant_size_
					   : ((size_t)si < t.sizes_.size() ? t.sizes_[si] : 0);
				}
			}
		}

		// materializar duraciones por muestra (ver BITACORA 1: constant_duration_ y
		// times_ son excluyentes; si se deja el primero, el segundo se ignora)
		int fallback_dur = t.constant_duration_ > 0 ? t.constant_duration_
		                 : (!t.times_.empty() && t.times_[0] > 0 ? t.times_[0] : 0);
		if (fallback_dur <= 0 && t.times_.empty()) continue;
		if (t.constant_duration_ > 0 || (int64_t)t.times_.size() != ns) {
			vector<int> nt((size_t)ns, fallback_dur);
			for (size_t i = 0; i < t.times_.size() && (int64_t)i < ns; i++)
				if (t.times_[i] > 0) nt[i] = t.times_[i];
			t.times_ = nt;
			t.constant_duration_ = -1;
		}

		for (const auto& h : kept) {
			int64_t ticks = (int64_t)llround((double)h.ticks * (double)t.timescale_ / (double)ref_ts);
			if (ticks <= 0) continue;
			// ultima muestra que empieza antes del hueco
			int64_t idx = -1;
			for (int64_t i = 0; i < ns; i++)
				if (off_of[i] >= 0 && off_of[i] < h.beg) idx = i;
			if (idx < 0) continue;   // hueco anterior al primer dato: la pista empieza despues
			int64_t d = (int64_t)t.times_[(size_t)idx] + ticks;
			t.times_[(size_t)idx] = (int)min<int64_t>(d, numeric_limits<int>::max());
			applied++;
		}
	}
	if (!applied) return 0;

	const double holes_s = (double)total_hole_ticks / ref_ts;
	g_tol_stats.ran = true;
	g_tol_stats.holes = (int)kept.size();
	g_tol_stats.hole_bytes = total_hole_bytes;
	g_tol_stats.holes_s = holes_s;
	for (const auto& h : kept) g_tol_stats.hole_ranges.push_back({h.beg, h.beg + h.bytes});
	logg(I, "huecos: ", kept.size(), " zona(s) ilegible(s) del mdat (", total_hole_bytes,
		" bytes) -> ", holes_s, " s estimados y congelados en todas las pistas\n");
	return (int)kept.size();
}

void Mp4::writeToleranceReport(const string& path) {
	if (path.empty() || !g_tol_stats.ran) return;
	ostringstream rep;   // en memoria; se escribe por my_open (rutas con tildes)
	rep << "{\n  \"tool\": \"untrunc tolerance pass (ISO-BMFF generico)\",\n";
	rep << "  \"codec\": \"" << jsonEscapeBytes(g_tol_stats.codec) << "\",\n";
	rep << "  \"samples_in\": " << g_tol_stats.samples_in << ",\n";
	rep << "  \"samples_suspicious\": " << g_tol_stats.suspicious << ",\n";
	rep << "  \"samples_dropped\": " << g_tol_stats.dropped << ",\n";
	rep << "  \"samples_out\": " << g_tol_stats.samples_out << ",\n";
	rep << "  \"frozen_seconds\": " << g_tol_stats.frozen_s << ",\n";
	rep << "  \"holes\": " << g_tol_stats.holes << ",\n";
	rep << "  \"hole_bytes\": " << g_tol_stats.hole_bytes << ",\n";
	rep << "  \"hole_seconds_estimated\": " << g_tol_stats.holes_s << ",\n";
	rep << "  \"decoder_gops_checked\": " << g_tol_stats.decoder_checked_gops << ",\n";
	rep << "  \"decoder_gops_rejected\": " << g_tol_stats.decoder_bad_gops << ",\n";
	rep << "  \"notes\": [";
	for (size_t i = 0; i < g_tol_stats.hole_notes.size(); i++)
		rep << (i ? ", " : "") << '"' << jsonEscapeBytes(g_tol_stats.hole_notes[i]) << '"';
	rep << "]\n}\n";
	if (!writeWholeFile(path, rep.str())) { logg(W, "no se pudo escribir el informe: ", path, "\n"); return; }
	logg(I, "informe de tolerancia: ", path, "\n");
}

int Mp4::applyVideoTolerance(const string& out_report_path) {
	int video_idx = -1;
	bool is_hevc = true;
	for (uint i = 0; i < tracks_.size(); i++) {
		const string& cn = tracks_[i].codec_.name_;
		if (cn == "hvc1" || cn == "hev1") { video_idx = (int)i; is_hevc = true; break; }
		if (cn == "avc1") { video_idx = (int)i; is_hevc = false; break; }
	}
	if (video_idx < 0) { logg(V, "tolerancia: no hay pista de video reconocida\n"); return 0; }

	Track& vt = tracks_[video_idx];
	const size_t n = vt.sizes_.size();
	if (!n || vt.chunks_.empty()) { logg(V, "tolerancia: pista de video vacia\n"); return 0; }

	// parametros del codec para la validacion POC (desde el stsd de la referencia)
	H265MiniParams h265;
	const SpsInfo* avc_sps = nullptr;
	if (is_hevc) {
		AVCodecParameters* cp = vt.codec_.av_codec_params_;
		if (cp && cp->extradata && cp->extradata_size > 23)
			parseHvccParams(cp->extradata, cp->extradata_size, h265);
	} else if (vt.codec_.avc_config_) {
		avc_sps = vt.codec_.avc_config_->sps_info_;
	}

	// aplanar: offset absoluto, tamano, duracion y keyframe de cada muestra
	// `excluded` guarda el already_excluded_ del chunk de origen: con '-s' el camino
	// clasico excluye secuencias del mdat y saveVideo remapea los offsets con ese
	// valor. Si se pierde, los offsets del fichero final apuntan a bytes equivocados
	// ("Invalid NAL unit size").
	struct FlatSample { off_t off; int size; int dur; bool key; bool damaged; int64_t excluded; };
	vector<FlatSample> flat;
	flat.reserve(n);
	{
		vector<bool> is_key(n, false);
		for (int k : vt.keyframes_) if (k >= 0 && (size_t)k < n) is_key[k] = true;
		// el camino clasico puede dejar times_ MAS CORTO que sizes_ ("only found decode
		// times partially"): hay que tomar una duracion de respaldo, no indexar a ciegas
		int fallback_dur = vt.constant_duration_ > 0 ? vt.constant_duration_
		                 : (!vt.times_.empty() && vt.times_[0] > 0 ? vt.times_[0]
		                 : (vt.timescale_ > 0 ? vt.timescale_ / 25 : 1001));
		size_t si = 0;
		for (const auto& c : vt.chunks_) {
			off_t o = c.off_;
			for (int k = 0; k < c.n_samples_ && si < n; k++, si++) {
				FlatSample fs;
				fs.off = o;
				fs.size = vt.sizes_[si];
				fs.dur = (vt.constant_duration_ > 0) ? vt.constant_duration_
				       : (si < vt.times_.size() && vt.times_[si] > 0 ? vt.times_[si] : fallback_dur);
				fs.key = is_key[si];
				fs.damaged = false;
				fs.excluded = c.already_excluded_;
				flat.push_back(fs);
				o += fs.size;
			}
		}
		if (flat.size() != n) {
			logg(W, "tolerancia: la tabla de chunks no cuadra con el numero de muestras (",
				flat.size(), " vs ", n, "); se omite la pasada\n");
			return 0;
		}
	}

	// Validar cada muestra con las mismas comprobaciones del camino Sony.
	// OJO: durante la reparacion los offsets de chunk son RELATIVOS al contenido del
	// mdat (saveVideo les suma despues la base absoluta de salida). En el camino Sony
	// coinciden con los absolutos porque alli el mdat se monta con contentStart()==0.
	int suspicious = 0;
	for (size_t i = 0; i < flat.size(); i++) {
		auto& fs = flat[i];
		if (fs.size <= 0 || fs.size > 64 * 1024 * 1024) { fs.damaged = true; suspicious++; continue; }
		const uchar* buf = nullptr;
		try {
			buf = current_mdat_->getFragment(fs.off, fs.size);
		} catch (...) { buf = nullptr; }
		if (!buf) { fs.damaged = true; suspicious++; continue; }

		VideoSampleAnalysis a = is_hevc
			? analyzeHevcSample(buf, to_size_t(fs.size), h265.ok ? &h265 : nullptr)
			: analyzeAvcSample(buf, to_size_t(fs.size), avc_sps);

		bool bad = false;
		if (!a.parse_ok) bad = true;
		else if (a.mixed_vcl_types) bad = true;
		else if (a.poc_inconsistent) bad = true;
		else if (a.has_invalid_tail && (uint)fs.size > a.valid_bytes + 16) bad = true;
		if (bad) { fs.damaged = true; suspicious++; }
	}
	// --- validacion por decodificador ---------------------------------------
	// Las comprobaciones de arriba son estructurales (cabeceras, POC, cola): una
	// muestra con la carga util corrompida pero las cabeceras intactas las pasa y
	// luego decodifica a basura. Aqui se decodifica de verdad, GOP a GOP, con el
	// decodificador en modo estricto (AV_EF_EXPLODE).
	//
	// Decodificar el fichero entero es caro (un 4K de una hora son minutos), asi que
	// por defecto solo se validan los GOPs que TOCAN el dano: los que contienen una
	// muestra ya sospechosa, los que cruzan una zona ilegible del mdat, y el vecino
	// inmediato de ambos (la corrupcion suele desbordar al GOP siguiente). Con
	// '-tolerant-deep' se decodifica todo.
	{
		vector<size_t> gop_start;
		for (size_t i = 0; i < flat.size(); i++) if (flat[i].key) gop_start.push_back(i);
		if (gop_start.empty()) gop_start.push_back(0);
		if (gop_start.front() != 0) gop_start.insert(gop_start.begin(), 0);

		auto gopEnd = [&](size_t g) { return g + 1 < gop_start.size() ? gop_start[g + 1] : flat.size(); };

		vector<bool> check(gop_start.size(), g_tolerant_deep);
		if (!g_tolerant_deep) {
			for (size_t g = 0; g < gop_start.size(); g++) {
				bool hit = false;
				for (size_t i = gop_start[g]; i < gopEnd(g) && !hit; i++) {
					if (flat[i].damaged) hit = true;
					for (const auto& hr : g_tol_stats.hole_ranges)
						if (flat[i].off < hr.second && flat[i].off + flat[i].size > hr.first) { hit = true; break; }
				}
				// un GOP que empieza justo despues de un hueco tampoco tiene por que
				// solaparlo en bytes, pero le faltan referencias
				if (!hit) {
					for (const auto& hr : g_tol_stats.hole_ranges)
						if (flat[gop_start[g]].off >= hr.first && flat[gop_start[g]].off < hr.second + 1) { hit = true; break; }
				}
				if (hit) {
					check[g] = true;
					if (g > 0) check[g - 1] = true;
					if (g + 1 < gop_start.size()) check[g + 1] = true;
				}
			}
		}

		size_t to_check = 0;
		for (bool b : check) if (b) to_check++;
		if (to_check) {
			AVCodecContext* dctx = createHevcValidationContext(vt.codec_);   // vale para hvc1 y avc1: usa codec_id
			AVFrame* dframe = dctx ? av_frame_alloc() : nullptr;
			if (!dctx || !dframe) {
				logg(W, "tolerancia: no se pudo abrir el decodificador; se queda en la validacion estructural\n");
				if (dframe) av_frame_free(&dframe);
				if (dctx) avcodec_free_context(&dctx);
			} else try {
				int bad_gops = 0;
				vector<uchar> gop_buf;
				for (size_t g = 0; g < gop_start.size(); g++) {
					if (!check[g]) continue;
					const size_t beg = gop_start[g], end = gopEnd(g);
					if (beg >= end) continue;
					// sin keyframe de arranque el decodificador no tiene referencias y
					// fallaria siempre: seria un falso positivo, no dano
					if (!flat[beg].key) continue;
					// copiar el GOP a un buffer contiguo: getFragment devuelve punteros a
					// un buffer que se reutiliza en la siguiente lectura
					gop_buf.clear();
					vector<off_t> offs;
					vector<uint> szs;
					bool readable = true;
					for (size_t i = beg; i < end; i++) {
						if (flat[i].size <= 0) { readable = false; break; }
						const uchar* b = nullptr;
						try { b = current_mdat_->getFragment(flat[i].off, flat[i].size); } catch (...) { b = nullptr; }
						if (!b) { readable = false; break; }
						offs.push_back((off_t)gop_buf.size());
						szs.push_back((uint)flat[i].size);
						gop_buf.insert(gop_buf.end(), b, b + flat[i].size);
					}
					if (!readable || offs.empty()) continue;   // ya lo marco la pasada estructural
					g_tol_stats.decoder_checked_gops++;
					auto dec = validateHevcGopWithDecoder(dctx, dframe, gop_buf.data(), 0, offs, szs);
					if (dec.available && !dec.ok) {
						bad_gops++;
						const size_t from = beg + (dec.first_bad_sample >= 0 ? (size_t)dec.first_bad_sample : 0);
						for (size_t i = from; i < end; i++)
							if (!flat[i].damaged) { flat[i].damaged = true; suspicious++; }
						logg(V, "tolerancia: GOP ", g, " (muestras ", beg, "..", end - 1,
							") rechazado por el decodificador: ", dec.reason, "\n");
					}
				}
				g_tol_stats.decoder_bad_gops = bad_gops;
				av_frame_free(&dframe);
				avcodec_free_context(&dctx);
				logg(I, "tolerancia: decodificador -> ", g_tol_stats.decoder_checked_gops,
					" GOP(s) validados, ", bad_gops, " rechazado(s)\n");
			} catch (...) {
				// una excepcion a mitad (bad_alloc del gop_buf con un GOP gigante, p.ej.)
				// no debe fugar el contexto del decodificador ni tumbar la reparacion:
				// se queda con lo validado hasta aqui
				av_frame_free(&dframe);
				avcodec_free_context(&dctx);
				logg(W, "tolerancia: la validacion por decodificador se interrumpio; "
					"se continua con lo estructural\n");
			}
		}
	}

	// el informe se escribe siempre que la pasada corra, tambien cuando no hubo nada que
	// arreglar: en una herramienta forense "no se toco nada" es un resultado, no un vacio
	g_tol_stats.ran = true;
	g_tol_stats.codec = is_hevc ? "hevc" : "h264";
	g_tol_stats.samples_in = g_tol_stats.samples_out = flat.size();

	if (!suspicious) {
		logg(I, "tolerancia: ninguna muestra de video sospechosa\n");
		return 0;
	}

	// descartar desde la danada hasta el siguiente keyframe sano
	vector<bool> keep(flat.size(), true);
	int dropped = 0;
	{
		bool dropping = false;
		for (size_t i = 0; i < flat.size(); i++) {
			if (dropping && flat[i].key && !flat[i].damaged) dropping = false;
			if (flat[i].damaged) dropping = true;
			if (dropping || flat[i].damaged) { keep[i] = false; dropped++; }
		}
	}
	if (!dropped) return 0;

	// reconstruir las tablas conservando la linea de tiempo: la duracion de las
	// muestras descartadas se suma a la ultima conservada (freeze)
	vector<int> new_sizes, new_times, new_keys;
	vector<Track::Chunk> new_chunks;
	int64_t carry = 0, frozen = 0;
	for (size_t i = 0; i < flat.size(); i++) {
		if (!keep[i]) { carry += flat[i].dur; continue; }
		if (carry > 0 && !new_times.empty()) {
			int64_t d = (int64_t)new_times.back() + carry;
			new_times.back() = (int)min<int64_t>(d, numeric_limits<int>::max());
			frozen += carry;
			carry = 0;
		} else if (carry > 0) {
			carry = 0;   // hueco antes del primer frame valido: el video empieza mas tarde
		}
		if (flat[i].key) new_keys.push_back((int)new_sizes.size());
		new_sizes.push_back(flat[i].size);
		new_times.push_back(flat[i].dur);
		Track::Chunk c;
		c.off_ = flat[i].off;
		c.size_ = flat[i].size;
		c.n_samples_ = 1;
		c.already_excluded_ = flat[i].excluded;   // imprescindible con '-s'
		new_chunks.push_back(c);
	}
	if (carry > 0 && !new_times.empty()) {
		int64_t d = (int64_t)new_times.back() + carry;
		new_times.back() = (int)min<int64_t>(d, numeric_limits<int>::max());
		frozen += carry;
	}
	if (new_sizes.empty()) { logg(W, "tolerancia: no quedaria ninguna muestra; se omite\n"); return 0; }

	// Garantia explicita de la linea de tiempo: la suma de duraciones NO debe cambiar.
	// Se comprueba en vez de darla por hecha, porque las duraciones de partida pueden
	// no ser uniformes y cualquier residuo saldria como desincronizacion A/V al final.
	{
		int64_t total_before = 0, total_after = 0;
		for (const auto& fs : flat) total_before += fs.dur;
		for (int t : new_times) total_after += t;
		int64_t diff = total_before - total_after;
		if (diff > 0 && !new_times.empty()) {
			int64_t d = (int64_t)new_times.back() + diff;
			new_times.back() = (int)min<int64_t>(d, numeric_limits<int>::max());
			frozen += diff;
			logg(V, "tolerancia: ajuste final de ", diff, " ticks para cuadrar la duracion\n");
		}
	}

	// las composiciones (ctts) deben filtrarse igual o el orden de los B-frames se rompe
	if (vt.orig_comp_offs_.size() >= flat.size()) {
		vector<int> fc;
		fc.reserve(new_sizes.size());
		for (size_t i = 0; i < flat.size(); i++) if (keep[i]) fc.push_back(vt.orig_comp_offs_[i]);
		vt.forced_comp_offs_ = fc;
	} else if (!vt.forced_comp_offs_.empty() && vt.forced_comp_offs_.size() >= flat.size()) {
		vector<int> fc;
		fc.reserve(new_sizes.size());
		for (size_t i = 0; i < flat.size(); i++) if (keep[i]) fc.push_back(vt.forced_comp_offs_[i]);
		vt.forced_comp_offs_ = fc;
	} else if (!vt.orig_comp_offs_.empty()) {
		logg(W, "tolerancia: no se pudo alinear el ctts con las muestras; el orden de los "
			"B-frames podria verse afectado\n");
	}

	vt.constant_duration_ = -1;            // duraciones por muestra (ver BITACORA 1)
	vt.sizes_ = new_sizes;
	vt.times_ = new_times;
	vt.keyframes_ = new_keys;
	vt.chunks_ = new_chunks;
	vt.num_samples_ = new_sizes.size();

	const double frozen_s = vt.timescale_ > 0 ? (double)frozen / vt.timescale_ : 0;
	logg(I, "tolerancia: ", suspicious, " muestra(s) sospechosa(s) -> ", dropped,
		" descartada(s) hasta el siguiente keyframe sano; ", frozen_s,
		" s congelados para conservar la linea de tiempo\n");

	(void)out_report_path;   // el informe se escribe al final con writeToleranceReport()
	g_tol_stats.ran = true;
	g_tol_stats.codec = is_hevc ? "hevc" : "h264";
	g_tol_stats.samples_in = flat.size();
	g_tol_stats.samples_out = new_sizes.size();
	g_tol_stats.suspicious = suspicious;
	g_tol_stats.dropped = dropped;
	g_tol_stats.frozen_s = frozen_s;
	return dropped;
}

void Mp4::repairRsvBen(const string& filename, off_t range_start, off_t range_end, const string& out_tag) {
	logg(I, "using RSV Ben recovery mode\n");
	if (range_start < 0) range_start = 0;

	auto& file_read = openFile(filename);

	// Set up current_mdat_ for the RSV file as if it were an mdat starting at offset 0
	delete current_mdat_;
	current_mdat_ = new BufferedAtom(file_read);
	current_mdat_->name_ = "mdat";
	current_mdat_->start_ = -8;  // Pretend mdat header is at -8 so content starts at 0
	current_mdat_->file_end_ = file_read.length();

	// RSV structure parameters - all auto-detected from RSV file itself
	// - rtmd_packet_size: distance between consecutive rtmd patterns (fallback: 19456)
	// - frames_per_gop: count of video frames in first GOP (fallback: 12)
	int rtmd_packet_size = 19456;
	int frames_per_gop = 12;
	// Espaciado de keyframes de la REFERENCIA: la longitud del GOP de verdad. Se guarda
	// aparte porque 'frames_per_gop' se sobreescribe luego con el tamano del bloque rtmd,
	// que puede ser MENOR (ver poc_chunk_ratio).
	int ref_keyframe_gop = 0;

	// AUD (Access Unit Delimiter) patterns with length prefix
	// H.264: NAL type 9 (0x09), typically 2-byte payload: 00 00 00 02 09 XX
	// HEVC:  NAL type 35 (0x23), in 2-byte header: 00 00 00 03 46 01 XX
	//        HEVC NAL type = (first_byte >> 1) & 0x3F = (0x46 >> 1) & 0x3F = 35
	const uchar aud_pattern_h264[] = {0x00, 0x00, 0x00, 0x02, 0x09};
	const uchar aud_pattern_hevc[] = {0x00, 0x00, 0x00, 0x03, 0x46};

	// Find video and audio track indices BEFORE clearing tracks
	// (clear() wipes out the keyframes_ we need)
	// Support both H.264 (avc1) and H.265/HEVC (hvc1)
	int video_track_idx = getTrackIdx2("avc1");
	bool is_hevc = false;
	if (video_track_idx < 0) {
		video_track_idx = getTrackIdx2("hvc1");
		is_hevc = true;
	}

	// Find all audio tracks (some cameras have multiple mono tracks)
	vector<int> audio_track_indices;
	for (uint i = 0; i < tracks_.size(); i++) {
		const string& codec = tracks_[i].codec_.name_;
		if (codec == "twos" || codec == "sowt" || codec == "ipcm") {
			audio_track_indices.push_back(i);
		}
	}
	int audio_track_idx = audio_track_indices.empty() ? -1 : audio_track_indices[0];
	int num_audio_tracks = audio_track_indices.size();

	// Find rtmd track
	int rtmd_track_idx = getTrackIdx2("rtmd");

	if (video_track_idx < 0) {
		logg(ET, "no video track (avc1/hvc1) found in reference file\n");
		return;
	}
	logg(I, "video track: ", video_track_idx, " (", (is_hevc ? "HEVC" : "H.264"), "), audio tracks: ", num_audio_tracks, ", rtmd track: ", rtmd_track_idx, "\n");

	// Mejor respaldo que el 12 fijo: la REFERENCIA esta sana y su tabla de keyframes ES
	// la estructura de GOP. Solo se usa como punto de partida — si la deteccion sobre el
	// fichero roto tiene exito, manda ella.
	//
	// Importa mas de lo que parece: cuando la deteccion falla (con C2490 no puede contar
	// el primer bloque rtmd), el 12 fijo hace que el chunk de audio salga a la mitad
	// (96096 en vez de 192192 bytes). El fichero original sobrevive porque conserva su
	// propia tabla de chunks, pero un PERFIL generado con ese valor congela la geometria
	// equivocada y desincroniza el audio a la mitad en todo lo que se repare con el.
	{
		const auto& kfs = tracks_[video_track_idx].keyframes_;
		if (kfs.size() >= 3) {
			vector<int> gaps;
			for (size_t i = 1; i < kfs.size(); i++) {
				int g = kfs[i] - kfs[i - 1];
				if (g > 0 && g <= 300) gaps.push_back(g);
			}
			if (gaps.size() >= 2) {
				sort(gaps.begin(), gaps.end());
				int med = gaps[gaps.size() / 2];
				if (med >= 2 && med <= 300) {
					frames_per_gop = med;
					ref_keyframe_gop = med;
					logg(I, "GOP de la referencia por espaciado de keyframes: ", med, " frames\n");
				}
			}
		}
	}

	// Select AUD pattern based on codec
	const uchar* aud_pattern = is_hevc ? aud_pattern_hevc : aud_pattern_h264;

	// Get audio and video parameters from reference file BEFORE clearing
	int audio_sample_size = 4;  // default: stereo 16-bit = 4 bytes per sample
	int audio_sample_rate = 48000;  // default
	int video_timescale = 25000;    // default (for 25fps)
	int video_duration_per_sample = 1000;  // default (25fps = 25000/1000)
	size_t ref_video_samples = 0;
	size_t ref_rtmd_samples = 0;
	size_t ref_audio_samples_per_track = 0;
	int video_samples_per_rtmd = 0;
	int audio_samples_per_video_sample = 0;
	vector<int> ref_video_keyframes;
	vector<int> ref_video_comp_offs;
	vector<int> ref_gop_comp_offs;
	vector<map<int, int>> learned_slice_hist_by_pos;
	map<int, int> learned_slice_hist_global;
	int learned_clean_gops = 0;
	AVCodecContext* hevc_validation_ctx = nullptr;
	AVFrame* hevc_validation_frame = nullptr;
	// Free the decoder context/frame on ANY exit from this function, including an
	// exception thrown mid-walk (e.g. FileRead::readChar on a truncated image).
	// The explicit end-of-function frees null the pointers, so this is a no-op then.
	struct AvValidationGuard {
		AVCodecContext** ctx;
		AVFrame** frame;
		~AvValidationGuard() {
			if (frame && *frame) av_frame_free(frame);
			if (ctx && *ctx) avcodec_free_context(ctx);
		}
	} av_validation_guard{&hevc_validation_ctx, &hevc_validation_frame};
	int decoder_validation_attempts = 0;
	int decoder_validation_successes = 0;
	bool safe_start_locked = false;
	const SpsInfo* avc_sps = nullptr;
	H265MiniParams h265_params;
	vector<map<int, int>> learned_poc_by_pos;

	if (video_track_idx >= 0) {
		Track& video_track = tracks_[video_track_idx];
		ref_video_samples = video_track.getNumSamples();
		video_timescale = video_track.timescale_;
		const char* timing_source = "fallback";
		if (video_track.constant_duration_ > 0) {
			video_duration_per_sample = video_track.constant_duration_;
			timing_source = "constant_duration";
		} else if (!video_track.times_.empty() && video_track.times_[0] > 0) {
			// guard against a 0 (or negative) leading stts delta: it would make
			// fps = timescale/0 = inf and silently zero out audio chunking
			video_duration_per_sample = video_track.times_[0];
			timing_source = "stts[0]";
		}
		ref_video_keyframes = video_track.keyframes_;
		ref_video_comp_offs = video_track.orig_comp_offs_;
		logg(V, "video timescale: ", video_timescale, ", duration per sample: ", video_duration_per_sample,
			", source=", timing_source, "\n");
		logg(V, "reference video: ", ref_video_keyframes.size(), " keyframes, ", ref_video_comp_offs.size(), " composition offsets\n");
		if (!is_hevc && video_track.codec_.avc_config_) {
			avc_sps = video_track.codec_.avc_config_->sps_info_;
			if (avc_sps && avc_sps->is_ok)
				logg(I, "H.264 slice-header validation enabled (SPS from reference)\n");
		}
		if (is_hevc) {
			AVCodecParameters* cp = video_track.codec_.av_codec_params_;
			if (cp && cp->extradata && cp->extradata_size > 23
					&& parseHvccParams(cp->extradata, cp->extradata_size, h265_params)) {
				logg(I, "HEVC POC validation enabled (log2_max_poc_lsb=", h265_params.log2_max_poc_lsb,
					", extra_slice_header_bits=", h265_params.num_extra_slice_header_bits, ")\n");
			} else {
				logg(W, "could not parse hvcC SPS/PPS; POC validation disabled\n");
			}
		}
		hevc_validation_ctx = createHevcValidationContext(video_track.codec_);
		if (hevc_validation_ctx) {
			hevc_validation_frame = av_frame_alloc();
			if (!hevc_validation_frame) {
				avcodec_free_context(&hevc_validation_ctx);
			} else {
				logg(I, (is_hevc ? "HEVC" : "H.264"), " decoder-guided GOP validation enabled\n");
			}
		} else {
			logg(W, "could not create validation decoder; continuing without decoder-guided GOP dropping\n");
		}
	}

	if (audio_track_idx >= 0) {
		Track& audio_track = tracks_[audio_track_idx];
		ref_audio_samples_per_track = audio_track.getNumSamples();
		if (audio_track.constant_size_ > 0) {
			audio_sample_size = audio_track.constant_size_;
		}
		audio_sample_rate = audio_track.timescale_;  // For audio, timescale is sample rate
		logg(V, "audio sample size: ", audio_sample_size, ", sample rate: ", audio_sample_rate, ", tracks: ", num_audio_tracks, "\n");
	}
	if (rtmd_track_idx >= 0) {
		ref_rtmd_samples = tracks_[rtmd_track_idx].getNumSamples();
	}
	if (ref_video_samples > 0 && ref_rtmd_samples > 0 && ref_video_samples % ref_rtmd_samples == 0) {
		video_samples_per_rtmd = ref_video_samples / ref_rtmd_samples;
		logg(I, "reference ratio: ", ref_video_samples, " video samples / ", ref_rtmd_samples,
			" rtmd samples => ", video_samples_per_rtmd, " video sample(s) per rtmd sample\n");
	}
	if (ref_video_samples > 0 && ref_audio_samples_per_track > 0 && ref_audio_samples_per_track % ref_video_samples == 0) {
		audio_samples_per_video_sample = ref_audio_samples_per_track / ref_video_samples;
		logg(I, "reference ratio: ", ref_audio_samples_per_track, " audio samples / ", ref_video_samples,
			" video samples => ", audio_samples_per_video_sample, " audio samples per video frame per track\n");
	}

	// Capture the reference's first video samples (offsets+sizes) before clear(),
	// to seed the per-position pattern histograms from known-healthy GOPs.
	vector<off_t> ref_seed_offs;
	vector<int> ref_seed_sizes;
	if (video_track_idx >= 0) {
		Track& vt = tracks_[video_track_idx];
		size_t si = 0;
		for (auto& ch : vt.chunks_) {
			if (ch.n_samples_ <= 0) break;
			off_t off = ch.off_;
			for (int k = 0; k < ch.n_samples_ && si < vt.sizes_.size(); k++, si++) {
				if (ref_seed_offs.size() >= 130) break;
				ref_seed_offs.push_back(off);
				ref_seed_sizes.push_back(vt.sizes_[si]);
				off += vt.sizes_[si];
			}
			if (ref_seed_offs.size() >= 130) break;
		}
	}

	// NOW clear tracks to prepare for RSV parsing
	duration_ = 0;
	for (uint i = 0; i < tracks_.size(); i++)
		tracks_[i].clear();

	// Get file size
	off_t file_size = file_read.length();
	logg(I, "RSV file size: ", file_size, " bytes\n");

	// Carving support: the walk can be confined to a byte range of the image. The
	// output mdat gets compacted at the end (only chunk-referenced regions are
	// written), so no exclusions need to be registered here.
	off_t data_end = (range_end > 0) ? min(range_end, file_size) : file_size;
	if (range_start > 0 || data_end < file_size)
		logg(I, "carving range: ", fmtOff(range_start), " .. ", fmtOff(data_end), "\n");

	if (data_end - range_start > (1LL<<32)) {
		broken_is_64_ = true;
		logg(I, "using 64-bit offsets for the RSV file\n");
	}

	// Auto-detect RSV structure parameters from the file itself
	{
		vector<uchar> detect_buf(128 * 1024 * 1024);
		file_read.seek(range_start);
		size_t detect_read = min((off_t)detect_buf.size(), data_end - range_start);
		file_read.readChar((char*)detect_buf.data(), detect_read);

		rtmd_packet_size = detectRtmdPacketSize(detect_buf.data(), detect_read, rtmd_packet_size);
		logg(I, "rtmd packet size auto-detected from RSV: ", rtmd_packet_size, " bytes\n");

		int first_rtmd_count = countConsecutiveRtmdPackets(detect_buf.data(), detect_read, 0, rtmd_packet_size, 100);
		if (first_rtmd_count > 0) {
			if (video_samples_per_rtmd > 0) {
				frames_per_gop = first_rtmd_count * video_samples_per_rtmd;
				logg(I, "frames per GOP derived from reference sample ratio and first rtmd block: ", frames_per_gop,
					" (", first_rtmd_count, " rtmd packets * ", video_samples_per_rtmd, ")\n");
			} else {
				off_t video_start = to_int64(first_rtmd_count) * rtmd_packet_size;
				auto next_rtmd = findNextRtmdInMemory(detect_buf.data(), detect_read,
					min(detect_read, to_size_t(video_start + 64 * 1024)), rtmd_packet_size, 2, 1);
				if (next_rtmd.pos >= 0) {
					auto detected_frame_offsets = findAudOffsets(detect_buf.data() + video_start,
						max<off_t>(0, next_rtmd.pos - video_start), video_start, aud_pattern);
					if (detected_frame_offsets.size() >= 6 && detected_frame_offsets.size() <= 120) {
						frames_per_gop = detected_frame_offsets.size();
						logg(I, "frames per GOP auto-detected from RSV: ", frames_per_gop, " (AUD search)\n");
					} else {
						logg(W, "could not confidently auto-detect frames per GOP, using default/reference-friendly value: ", frames_per_gop, "\n");
					}
				} else {
					logg(W, "could not locate next rtmd block during detection, using default/reference-friendly GOP size: ", frames_per_gop, "\n");
				}
			}
		} else {
			logg(W, "could not count the first rtmd block cleanly, using fallback GOP size: ", frames_per_gop, "\n");
		}
	}

	// Cuantos bloques rtmd caben en un GOP real. Normalmente 1, y entonces todo lo de
	// abajo se comporta como siempre. Pero hay modos de grabacion donde el bloque rtmd
	// es de 30 paquetes y el keyframe va cada 60 fotogramas: ahi el recorrido trocea
	// cada GOP en dos y solo el primer trozo empieza en keyframe. Saberlo es lo que
	// evita descartar el segundo trozo por tener un POC que NO deberia ser 0.
	int poc_chunk_ratio = 1;
	if (ref_keyframe_gop > 0 && frames_per_gop > 0 && ref_keyframe_gop > frames_per_gop
	    && ref_keyframe_gop % frames_per_gop == 0) {
		poc_chunk_ratio = ref_keyframe_gop / frames_per_gop;
		logg(I, "el GOP real (", ref_keyframe_gop, " frames) son ", poc_chunk_ratio,
			" bloques rtmd de ", frames_per_gop, ": solo 1 de cada ", poc_chunk_ratio,
			" empieza en keyframe\n");
	}

	// Calculate audio chunk size based on the reference sample ratios when available.
	double fps = (double)video_timescale / video_duration_per_sample;
	double gop_duration_sec = (double)frames_per_gop / fps;
	int audio_samples_per_chunk = 0;
	if (audio_samples_per_video_sample > 0) {
		audio_samples_per_chunk = frames_per_gop * audio_samples_per_video_sample;
		gop_duration_sec = (double)audio_samples_per_chunk / audio_sample_rate;
	} else {
		audio_samples_per_chunk = (int)(gop_duration_sec * audio_sample_rate);
	}
	int audio_chunk_size_per_track = audio_samples_per_chunk * audio_sample_size;
	int total_audio_chunk_size = audio_chunk_size_per_track * max(1, num_audio_tracks);

	logg(I, "derived parameters: fps=", fps, ", GOP duration=", gop_duration_sec, "s, audio chunk=", total_audio_chunk_size,
		" bytes (", num_audio_tracks, " tracks, ", audio_samples_per_chunk, " audio samples per GOP per track)\n");

	// sized generously: frames_per_gop may be a fallback smaller than the real GOP
	learned_slice_hist_by_pos.resize(256);
	learned_poc_by_pos.resize(256);

	// Seed the pattern histograms from the healthy reference so foreign slices in
	// the very first GOPs of the damaged file are caught too (otherwise the
	// positional checks only arm after 3 clean GOPs — a bootstrap blind spot).
	if (!ref_seed_offs.empty() && ref_video_keyframes.size() >= 2) {
		map<int, int> len_hist;
		for (size_t i = 1; i < ref_video_keyframes.size(); ++i) {
			int d = ref_video_keyframes[i] - ref_video_keyframes[i - 1];
			if (d > 0 && d <= 255) len_hist[d]++;
		}
		int dom_len = dominantHistogramValue(len_hist);
		int seeded = 0;
		if (dom_len > 0) {
			FileRead ref_read(filename_ok_);
			vector<uchar> sample_buf;
			for (size_t g = 0; g + 1 < ref_video_keyframes.size() && seeded < 4; ++g) {
				int a = ref_video_keyframes[g], b = ref_video_keyframes[g + 1];
				if (b - a != dom_len || a < 0) continue;
				if (to_size_t(b) > ref_seed_offs.size()) break;
				bool gop_ok = true;
				vector<VideoSampleAnalysis> gop_samples(to_size_t(b - a));
				for (int s = a; s < b; ++s) {
					int sz = ref_seed_sizes[s];
					if (sz <= 0 || sz > 64 * 1024 * 1024) { gop_ok = false; break; }
					sample_buf.resize(to_size_t(sz));
					ref_read.seek(ref_seed_offs[s]);
					ref_read.readChar((char*)sample_buf.data(), sz);
					auto an = is_hevc
						? analyzeHevcSample(sample_buf.data(), sz, h265_params.ok ? &h265_params : nullptr)
						: analyzeAvcSample(sample_buf.data(), sz, avc_sps);
					if (!an.parse_ok) { gop_ok = false; break; }
					gop_samples[to_size_t(s - a)] = an;
				}
				if (!gop_ok) continue;
				for (int f = 0; f < b - a && f < (int)learned_slice_hist_by_pos.size(); ++f) {
					auto& an = gop_samples[to_size_t(f)];
					if (an.slice_count > 0) {
						learned_slice_hist_by_pos[f][an.slice_count]++;
						learned_slice_hist_global[an.slice_count]++;
					}
					if (an.poc_lsb >= 0) learned_poc_by_pos[f][an.poc_lsb]++;
				}
				learned_clean_gops++;
				seeded++;
			}
		}
		if (seeded > 0) {
			logg(I, "pattern histograms seeded from ", seeded, " reference GOP(s) of ", dom_len, " frames\n");
		} else {
			logg(W, "could not seed pattern histograms from the reference; positional checks arm after 3 clean GOPs\n");
		}
	}

	if (ref_gop_comp_offs.empty() && !ref_video_comp_offs.empty() && frames_per_gop > 0) {
		vector<vector<int>> gop_patterns;
		for (size_t i = 0; i + 1 < ref_video_keyframes.size(); ++i) {
			int a = ref_video_keyframes[i];
			int b = ref_video_keyframes[i + 1];
			if (a < 0 || b > (int)ref_video_comp_offs.size()) continue;
			if (b - a != frames_per_gop) continue;
			vector<int> pat(ref_video_comp_offs.begin() + a, ref_video_comp_offs.begin() + b);
			gop_patterns.push_back(move(pat));
		}

		if (!gop_patterns.empty()) {
			ref_gop_comp_offs.resize(frames_per_gop);
			for (int idx = 0; idx < frames_per_gop; ++idx) {
				map<int, int> hist;
				for (const auto& pat : gop_patterns) hist[pat[idx]]++;
				int best_off = 0;
				int best_count = -1;
				for (auto& kv : hist) {
					if (kv.second > best_count) {
						best_off = kv.first;
						best_count = kv.second;
					}
				}
				ref_gop_comp_offs[idx] = best_off;
			}
			logg(I, "reference GOP ctts consensus extracted from ", gop_patterns.size(),
				" full GOP(s) of ", frames_per_gop, " frames\n");
		} else if (!ref_video_keyframes.empty()) {
			int fallback_start = ref_video_keyframes.front();
			if (fallback_start >= 0 && fallback_start + frames_per_gop <= (int)ref_video_comp_offs.size()) {
				ref_gop_comp_offs.assign(ref_video_comp_offs.begin() + fallback_start,
					ref_video_comp_offs.begin() + fallback_start + frames_per_gop);
				logg(W, "fallback reference GOP ctts pattern taken from samples ", fallback_start, "..",
					fallback_start + frames_per_gop - 1, "\n");
			}
		}

		if (ref_gop_comp_offs.empty())
			logg(W, "could not extract a full reference GOP ctts pattern; falling back to generic ctts repetition\n");
	}
	// Process file GOP by GOP
	off_t pos = range_start;
	int gop_count = 0;
	// Desfase de la fase de bloques, corregido con la evidencia cuando la prediccion por
	// contador se demuestra invertida (ver el reenganche mas abajo). Con
	// poc_chunk_ratio == 1 no se usa nunca.
	int gop_phase_off = 0;
	int total_video_frames = 0;
	int total_audio_chunks = 0;
	int total_rtmd_packets = 0;
	RsvRunStats run_stats;

	// Timeline preservation: when a GOP loses video frames, extend the duration of
	// the last emitted video sample so total duration and A/V sync are kept (the
	// player holds the last picture over the gap). Variable durations need per-sample
	// stts entries, so constant_duration_ is reset the first time this fires.
	auto freezeVideoGap = [&](int missing_frames) {
		if (g_rsv_no_fill || missing_frames <= 0) return;
		Track& vt = tracks_[video_track_idx];
		if (vt.times_.empty()) return;  // gap before the first valid video frame: stream just starts later
		vt.constant_duration_ = -1;
		// times_ holds int per-sample durations; accumulate in int64 and clamp so a
		// huge gap (millions of frames, only possible from a bad bytes/frame estimate)
		// can't wrap the int element into a negative/garbage duration.
		int64_t dur = (int64_t)vt.times_.back() + (int64_t)missing_frames * video_duration_per_sample;
		vt.times_.back() = (int)min<int64_t>(dur, numeric_limits<int>::max());
		run_stats.freeze_events++;
		run_stats.frames_frozen += missing_frames;
	};

	auto pushAudioChunks = [&](off_t audio_chunk_start, int chunk_size_per_track) {
		int samples_in_chunk = chunk_size_per_track / audio_sample_size;
		for (int t = 0; t < num_audio_tracks; t++) {
			Track& audio_track = tracks_[audio_track_indices[t]];
			audio_track.num_samples_ += samples_in_chunk;
			Track::Chunk audio_chunk;
			audio_chunk.off_ = audio_chunk_start + to_int64(t) * chunk_size_per_track;
			audio_chunk.size_ = chunk_size_per_track;
			audio_chunk.n_samples_ = samples_in_chunk;
			audio_track.chunks_.push_back(audio_chunk);
			pkt_idx_ += samples_in_chunk;
		}
	};

	// rtmd timecode continuity: Sony rtmd packets carry an SMPTE timecode in the
	// header (byte 13 = HH, 14 = MM, 15 = SS, u16be at 16 = frame field modulo fps).
	// We convert it to an absolute frame index. A block whose timecode contradicts
	// the expected sequence is foreign data (another clip/recording overwritten on
	// top) and gets skipped; a plausible forward jump means GOPs were destroyed in
	// between and is compensated as a frozen-timeline gap. The pattern is verified
	// on the first block, so this degrades gracefully on cameras without it.
	const int tc_fps_nom = max(1, (int)(((double)video_timescale / max(1, video_duration_per_sample)) + 0.5));
	auto tcAbsFromBytes = [&](const uchar* p) -> int64_t {
		int hh = p[13], mm = p[14], ss = p[15];
		int ff = (p[16] << 8) | p[17];
		return ((to_int64(hh) * 60 + mm) * 60 + ss) * tc_fps_nom + ff;
	};
	auto tcPlausibleBytes = [&](const uchar* p) -> bool {
		return p[14] < 60 && p[15] < 60 && ((p[16] << 8) | p[17]) < 4 * tc_fps_nom;
	};
	bool tc_checked = false, tc_valid = false;
	int64_t tc_step = 1;
	int64_t tc_last_counter = -1;  // timecode of the LAST packet of the last accepted block
	int64_t tc_last_first = -1;    // timecode of the FIRST packet of the last accepted block
	int64_t tc_first_abs = -1;     // timecode of the very first accepted block (clip start)
	off_t tc_last_pos = -1;
	double tc_bytes_per_frame = 0;

	// Damage events collected during the walk, written as a JSON report at the end
	// so the user knows exactly what was lost and where.
	struct RsvDamageEvent {
		const char* type;
		int gop;
		off_t file_off;
		int64_t frames;
		int64_t tc_start;  // absolute frame index from the rtmd timecode, -1 if unknown
		bool audio_kept;
	};
	vector<RsvDamageEvent> damage_events;

	// For gap audio we point chunks at a long run of zero bytes inside the damaged
	// file itself (PCM zeros = perfect silence), avoiding any writer surgery. Sony
	// files typically contain megabytes of zero padding, and zero-overwritten damage
	// provides runs too.
	off_t silence_donor_off = -1;
	off_t silence_donor_len = 0;
	bool silence_donor_searched = false;
	const off_t donor_scan_target = 16LL * max(1, total_audio_chunk_size);

	auto findSilenceDonor = [&](off_t needed) -> bool {
		if (silence_donor_off >= 0 && silence_donor_len >= needed) return true;
		if (silence_donor_searched) return silence_donor_off >= 0;
		silence_donor_searched = true;
		const size_t SCAN_BUF = 8 * 1024 * 1024;
		vector<uchar> sbuf(SCAN_BUF);
		off_t run_start = -1, run_len = 0, best_start = -1, best_len = 0;
		off_t spos = range_start;
		while (spos < data_end) {
			size_t n = to_size_t(min<off_t>((off_t)SCAN_BUF, data_end - spos));
			file_read.seek(spos);
			file_read.readChar((char*)sbuf.data(), n);
			for (size_t i = 0; i < n; i++) {
				if (sbuf[i] == 0) {
					if (run_start < 0) { run_start = spos + to_int64(i); run_len = 0; }
					run_len++;
				} else {
					if (run_len > best_len) { best_start = run_start; best_len = run_len; }
					run_start = -1;
					run_len = 0;
				}
			}
			if (best_len >= max(needed, donor_scan_target) || run_len >= max(needed, donor_scan_target)) break;
			spos += n;
		}
		if (run_len > best_len) { best_start = run_start; best_len = run_len; }
		if (best_len >= needed) {
			silence_donor_off = best_start;
			silence_donor_len = best_len;
			logg(I, "silence donor region for lost audio: ", fmtOff(silence_donor_off), " (", silence_donor_len, " zero bytes)\n");
			return true;
		}
		logg(W, "no all-zero region of ", needed, " bytes found for silent gap audio\n");
		return false;
	};

	auto pushSilenceChunks = [&](int per_track_target) -> bool {
		if (per_track_target <= 0) return false;
		if (!findSilenceDonor((off_t)per_track_target * max(1, num_audio_tracks))) return false;
		off_t per_track = min<off_t>(per_track_target, silence_donor_len / max(1, num_audio_tracks));
		per_track -= per_track % audio_sample_size;
		if (per_track <= 0) return false;
		pushAudioChunks(silence_donor_off, (int)per_track);
		return true;
	};

	// Returns true if the audio chunk bytes at a_start look like real PCM. Only
	// meaningful when the chunk lies inside the current read buffer and the format
	// is 16-bit; anything else gets the benefit of the doubt.
	auto audioChunkPlausible = [&](off_t a_start, int total_size, const uchar* buf, size_t buf_len, off_t buf_base) -> bool {
		if (g_rsv_no_fill || audio_sample_size > 4) return true;
		off_t rel = a_start - buf_base;
		if (rel < 0 || to_size_t(rel) + to_size_t(total_size) > buf_len) return true;
		return audioLooksLikePcmS16be(buf + rel, total_size);
	};

	// Buffer for reading
	const size_t buf_size = 128 * 1024 * 1024;  // 128MB buffer (GOPs can be 25MB+ at high bitrates)
	vector<uchar> buffer(buf_size);

	while (pos < data_end) {
		off_t gop_start = pos;

		// First, count rtmd packets to skip past them.
		// If the estimated next GOP start drifted, try a short resync scan before giving up.
		int rtmd_count = 0;
		uchar rtmd_header[20];
		vector<int64_t> block_counters;
		while (pos + to_int64(rtmd_count) * rtmd_packet_size + 20 <= data_end && rtmd_count < 100) {
			file_read.seek(pos + to_int64(rtmd_count) * rtmd_packet_size);
			file_read.readChar((char*)rtmd_header, 20);
			if (!isRtmdHeader(rtmd_header)) break;
			int64_t counter = tcAbsFromBytes(rtmd_header);
			if (tc_valid) {
				if (!tcPlausibleBytes(rtmd_header)) {
					logg(W, "GOP ", gop_count, ": rtmd packet ", rtmd_count, " has an implausible timecode, truncating block\n");
					break;
				}
				if (!block_counters.empty() && counter - block_counters.back() != tc_step) {
					logg(W, "GOP ", gop_count, ": rtmd packet ", rtmd_count, " breaks in-block timecode sequence (",
						block_counters.back(), " -> ", counter, "), truncating block\n");
					break;
				}
			}
			block_counters.push_back(counter);
			rtmd_count++;
		}

		int expected_frames_this_gop = frames_per_gop;
		if (video_samples_per_rtmd > 0 && rtmd_count > 0) {
			expected_frames_this_gop = rtmd_count * video_samples_per_rtmd;
		}
		// Con poc_chunk_ratio == 1 (el caso normal) esto es siempre true y nada cambia.
		const bool gop_starts_at_keyframe = (poc_chunk_ratio <= 1) || ((gop_count + gop_phase_off) % poc_chunk_ratio == 0);
		int audio_samples_this_gop = audio_samples_per_chunk;
		if (audio_samples_per_video_sample > 0) {
			audio_samples_this_gop = expected_frames_this_gop * audio_samples_per_video_sample;
		}
		int audio_chunk_size_per_track_this_gop = audio_samples_this_gop * audio_sample_size;
		int total_audio_chunk_size_this_gop = audio_chunk_size_per_track_this_gop * max(1, num_audio_tracks);

		if (rtmd_count == 0) {
			off_t search_window = max<off_t>(2 * 1024 * 1024, total_audio_chunk_size_this_gop * 2LL + rtmd_packet_size * 4LL);
			auto resync = findRtmdNearFileOffset(file_read, pos, data_end, rtmd_packet_size, search_window, 2);
			if (resync.pos < 0) {
				// Escalate: overwritten regions can be much larger than one GOP, so scan
				// forward in 8MB windows (up to 64MB) before declaring the stream over.
				const off_t step = 8 * 1024 * 1024;
				off_t scan_end = min(data_end, pos + 64LL * 1024 * 1024);
				for (off_t s = pos + search_window; s < scan_end && resync.pos < 0; s += step - 32) {
					resync = findRtmdNearFileOffset(file_read, s, data_end, rtmd_packet_size, step, 2);
				}
			}
			if (resync.pos >= 0 && resync.pos > pos) {
				run_stats.resyncs++;
				logg(W, "RSV resync: expected rtmd at ", fmtOff(pos), " but found a better candidate at ", fmtOff(resync.pos), " (", resync.consecutive, " packets)\n");
				pos = resync.pos;
				continue;
			}
			logg(V, "no rtmd packets found at ", pos, ", ending\n");
			break;
		}

		// Learn the rtmd timecode pattern from the first healthy block.
		if (!tc_checked && rtmd_count >= 4) {
			tc_checked = true;
			map<int64_t, int> delta_hist;
			for (size_t i = 1; i < block_counters.size(); ++i) {
				delta_hist[block_counters[i] - block_counters[i - 1]]++;
			}
			int64_t best_d = 0;
			int best_n = 0;
			for (auto& kv : delta_hist) {
				if (kv.second > best_n) { best_d = kv.first; best_n = kv.second; }
			}
			if (best_d > 0 && best_d <= 4 && best_n >= rtmd_count - 2) {
				tc_valid = true;
				tc_step = best_d;
				int64_t c0 = block_counters[0];
				logg(I, "rtmd timecode continuity enabled (", tc_fps_nom, " fps nominal, step ", tc_step,
					" frame(s) per packet, start ", c0 / (3600 * tc_fps_nom), ":", (c0 / (60 * tc_fps_nom)) % 60,
					":", (c0 / tc_fps_nom) % 60, ":", c0 % tc_fps_nom, ")\n");
			} else {
				logg(W, "rtmd timecode pattern not detected; timecode continuity validation disabled\n");
			}
		}

		// Validate this block against the expected timecode sequence.
		if (tc_valid && tc_last_counter >= 0 && !block_counters.empty()) {
			int64_t d = block_counters[0] - tc_last_counter;
			int64_t gap_frames64 = d - tc_step;
			int gap_frames = (int)max<int64_t>(min<int64_t>(gap_frames64, numeric_limits<int>::max()), numeric_limits<int>::min());
			if (gap_frames != 0) {
				bool reject;
				if (gap_frames < 0) {
					reject = true;
				} else {
					double max_gap = tc_bytes_per_frame > 0
						? (double)(pos - tc_last_pos) / tc_bytes_per_frame * 1.5 + 2.0 * max(1, frames_per_gop)
						: 8.0 * max(1, frames_per_gop);
					reject = (double)gap_frames > max_gap;
				}
				if (reject) {
					run_stats.phantom_blocks_rejected++;
					logg(W, "GOP ", gop_count, ": rtmd block at ", fmtOff(pos), " fails timecode continuity (counter ",
						block_counters[0], ", last accepted ", tc_last_counter, ", jump of ", gap_frames,
						" frame(s)), skipping as foreign/overwritten data\n");
					damage_events.push_back({"foreign_data_skipped", gop_count, pos, 0, (int64_t)-1, false});
					pos += to_int64(rtmd_count) * rtmd_packet_size;
					continue;
				}
				// Genuine gap: GOPs between the last block and this one were destroyed.
				run_stats.gaps_detected++;
				run_stats.gap_frames_total += gap_frames;
				logg(W, "GOP ", gop_count, ": timecode gap of ", gap_frames, " frame(s) before this block (destroyed GOPs), freezing timeline\n");
				bool mid_stream = !tracks_[video_track_idx].times_.empty();
				freezeVideoGap(gap_frames);
				bool silence_added = false;
				if (mid_stream && !g_rsv_no_fill && audio_track_idx >= 0 && audio_samples_per_video_sample > 0) {
					off_t need_per_track = to_int64(gap_frames) * audio_samples_per_video_sample * audio_sample_size;
					if (pushSilenceChunks((int)min<off_t>(need_per_track, 1 << 30))) {
						run_stats.silence_gap_chunks++;
						silence_added = true;
					}
				}
				damage_events.push_back({"gap_destroyed_gops", gop_count, pos, (int64_t)gap_frames, tc_last_counter + tc_step, silence_added});
			}
		}
		if (tc_valid && !block_counters.empty()) {
			// bytes-per-frame oracle: measure block-start to block-start, so the frame
			// span is the whole GOP (first counter to first counter), not just the
			// 1-frame step between adjacent packets.
			if (tc_last_pos >= 0 && tc_last_first >= 0) {
				int64_t d_acc = block_counters[0] - tc_last_first;
				if (d_acc > 0) {
					double obs = (double)(pos - tc_last_pos) / (double)d_acc;
					tc_bytes_per_frame = tc_bytes_per_frame > 0 ? 0.8 * tc_bytes_per_frame + 0.2 * obs : obs;
				}
			}
			tc_last_counter = block_counters.back();
			tc_last_first = block_counters[0];
			tc_last_pos = pos;
			if (tc_first_abs < 0) tc_first_abs = block_counters[0];
		}

		off_t rtmd_end = pos + to_int64(rtmd_count) * rtmd_packet_size;
		off_t video_start = rtmd_end;
		logg(V, "GOP ", gop_count, ": rtmd at ", pos, " (", rtmd_count, " packets), video starts at ", video_start,
			", expected video frames=", expected_frames_this_gop, ", expected audio bytes=", total_audio_chunk_size_this_gop, "\n");

		file_read.seek(video_start);
		size_t to_read = min((off_t)buf_size, data_end - video_start);
		file_read.readChar((char*)buffer.data(), to_read);

		vector<off_t> frame_offsets;
		vector<uint> frame_sizes;

		size_t min_search_offset = min(
			to_read,
			max<size_t>(64 * 1024, min<size_t>(to_read / 16, max(1, total_audio_chunk_size_this_gop / 8)))
		);
		auto next_rtmd = findNextRtmdInMemory(buffer.data(), to_read, min_search_offset, rtmd_packet_size, 2, 1);

		// Reject in-buffer candidates that fail timecode continuity (rtmd blocks of a
		// foreign clip overwritten inside this GOP would otherwise corrupt the audio
		// boundary and get walked as phantom GOPs). Keep searching past them.
		bool rejected_in_buffer = false;
		size_t last_rejected_cpos = 0;
		while (tc_valid && !block_counters.empty() && next_rtmd.pos >= 0) {
			size_t cpos = to_size_t(next_rtmd.pos);
			if (cpos + 18 > to_read) break;  // cannot check, give it the benefit of the doubt
			int64_t cctr = tcAbsFromBytes(buffer.data() + cpos);
			int64_t gapf = (cctr - block_counters.back()) - tc_step;
			bool plausible = (gapf == 0) && tcPlausibleBytes(buffer.data() + cpos);
			if (!plausible && gapf > 0 && tcPlausibleBytes(buffer.data() + cpos)) {
				off_t anchor = tc_last_pos >= 0 ? tc_last_pos : video_start;
				double dist = (double)max<off_t>(1, video_start + next_rtmd.pos - anchor);
				double max_gap = tc_bytes_per_frame > 0
					? dist / tc_bytes_per_frame * 1.5 + 2.0 * max(1, frames_per_gop)
					: 8.0 * max(1, frames_per_gop);
				plausible = (double)gapf <= max_gap;
			}
			if (plausible) break;
			run_stats.phantom_blocks_rejected++;
			rejected_in_buffer = true;
			last_rejected_cpos = cpos;
			logg(W, "GOP ", gop_count, ": in-buffer rtmd candidate at ", fmtOff(video_start + next_rtmd.pos),
				" fails timecode continuity (abs frame ", cctr, ", expected ~", block_counters.back() + tc_step,
				"), searching past it\n");
			next_rtmd = findNextRtmdInMemory(buffer.data(), to_read, cpos + to_size_t(rtmd_packet_size), rtmd_packet_size, 2, 1);
		}

		bool has_next_rtmd = next_rtmd.pos >= 0;
		if (!has_next_rtmd && rejected_in_buffer) {
			// Everything left in the buffer was foreign data. Do not mistake this for
			// the file tail: skip past the last rejected candidate and keep scanning.
			logg(W, "GOP ", gop_count, ": only foreign rtmd candidates in buffer, skipping ahead to keep scanning\n");
			pos = video_start + to_int64(last_rejected_cpos) + rtmd_packet_size;
			gop_count++;
			continue;
		}
		off_t next_rtmd_start = has_next_rtmd ? video_start + next_rtmd.pos : data_end;
		if (!has_next_rtmd) {
			run_stats.gops_without_next_rtmd++;
			logg(V, "GOP ", gop_count, ": no validated next rtmd block found in buffer, treating as tail GOP\n");
		}

		off_t audio_boundary = next_rtmd_start;
		bool assume_audio_tail = false;
		if (audio_track_idx >= 0) {
			if (has_next_rtmd) {
				audio_boundary = next_rtmd_start - total_audio_chunk_size_this_gop;
			} else {
				off_t candidate = data_end - total_audio_chunk_size_this_gop;
				if (candidate > video_start) {
					audio_boundary = candidate;
					assume_audio_tail = true;
					run_stats.gops_with_assumed_audio_tail++;
				} else {
					audio_boundary = data_end;
				}
			}
		}
		if (audio_boundary < video_start) {
			run_stats.suspicious_gops++;
			logg(W, "GOP ", gop_count, ": computed audio boundary before video start (", fmtOff(audio_boundary), " < ", fmtOff(video_start), "), clamping to file boundary\n");
			audio_boundary = has_next_rtmd ? next_rtmd_start : data_end;
		}

		off_t parse_len = max<off_t>(0, audio_boundary - video_start);
		size_t parse_len_clamped = to_size_t(min<off_t>(to_read, parse_len));
		if (is_hevc) {
			auto aud_frame_offsets = findAudOffsets(buffer.data(), parse_len_clamped, video_start, aud_pattern);
			auto parsed_frame_offsets = findHevcAccessUnitOffsets(buffer.data(), parse_len_clamped, video_start);
			const int aud_delta = expected_frames_this_gop > 0 ? abs((int)aud_frame_offsets.size() - expected_frames_this_gop) : numeric_limits<int>::max();
			const int parsed_delta = expected_frames_this_gop > 0 ? abs((int)parsed_frame_offsets.size() - expected_frames_this_gop) : numeric_limits<int>::max();
			if (expected_frames_this_gop > 0 && parsed_frame_offsets.size() == to_size_t(expected_frames_this_gop)) {
				frame_offsets = move(parsed_frame_offsets);
				if (!aud_frame_offsets.empty() && aud_frame_offsets.size() != frame_offsets.size()) {
					logg(W, "GOP ", gop_count, ": AUD search counted ", aud_frame_offsets.size(),
						" frame markers but HEVC parser matched expected ", expected_frames_this_gop,
						"; preferring parser-validated access units\n");
				} else {
					logg(V, "GOP ", gop_count, ": using HEVC access-unit parser with expected frame count ", expected_frames_this_gop, "\n");
				}
			} else if (expected_frames_this_gop > 0 && aud_frame_offsets.size() == to_size_t(expected_frames_this_gop)) {
				frame_offsets = move(aud_frame_offsets);
				if (parsed_frame_offsets.size() != frame_offsets.size()) {
					logg(W, "GOP ", gop_count, ": HEVC parser counted ", parsed_frame_offsets.size(),
						" access units but AUD search matched the expected ", expected_frames_this_gop,
						"; preferring AUD boundaries for Sony XAVC RSV\n");
				}
			} else if (aud_delta <= parsed_delta && !aud_frame_offsets.empty()) {
				frame_offsets = move(aud_frame_offsets);
				logg(W, "GOP ", gop_count, ": neither HEVC parser (", parsed_frame_offsets.size(), ") nor AUD search (", frame_offsets.size(),
					") matched expected frame count ", expected_frames_this_gop, "; preferring AUD because it is closer\n");
			} else if (!parsed_frame_offsets.empty()) {
				frame_offsets = move(parsed_frame_offsets);
				logg(W, "GOP ", gop_count, ": neither split matched expected frame count ", expected_frames_this_gop,
					"; preferring HEVC parser count ", frame_offsets.size(), "\n");
			}
		}
		if (frame_offsets.empty()) {
			frame_offsets = findAudOffsets(buffer.data(), parse_len_clamped, video_start, aud_pattern);
		}

		// Size frames against a boundary clamped to what we actually read into the
		// buffer: in a tail GOP with no next rtmd, audio_boundary can be data_end,
		// which may sit >128MB past video_start. Without this clamp the last frame's
		// size would extend past the read buffer and the decoder-validation pass and
		// mdat chunk would read out of bounds.
		off_t size_boundary = min(audio_boundary, video_start + to_int64(to_read));
		sanitizeFrameOffsets(frame_offsets, frame_sizes, size_boundary);

		vector<VideoSampleAnalysis> hevc_samples;
		if (!frame_offsets.empty()) {
			hevc_samples.resize(frame_offsets.size());
			for (size_t i = 0; i < frame_offsets.size(); ++i) {
				off_t rel_off = frame_offsets[i] - video_start;
				if (rel_off < 0 || to_size_t(rel_off) >= to_read) continue;
				uint sample_size = frame_sizes[i];
				if (to_size_t(rel_off) + sample_size > to_read) sample_size = to_read - to_size_t(rel_off);
				hevc_samples[i] = is_hevc
					? analyzeHevcSample(buffer.data() + rel_off, sample_size, h265_params.ok ? &h265_params : nullptr)
					: analyzeAvcSample(buffer.data() + rel_off, sample_size, avc_sps);
				if (hevc_samples[i].valid_bytes > 0 && hevc_samples[i].valid_bytes + 16 < sample_size) {
					run_stats.samples_trimmed++;
					frame_sizes[i] = hevc_samples[i].valid_bytes;
				}
			}

			int suspicious_from = -1;
			for (size_t i = 0; i < hevc_samples.size(); ++i) {
				auto &a = hevc_samples[i];
				bool suspicious = false;
				string why;
				if (!a.parse_ok) { suspicious = true; why = "invalid AU structure"; }
				else if (a.has_invalid_tail && frame_sizes[i] > a.valid_bytes + 16) { suspicious = true; why = "garbage after valid NAL data"; }
				else if (a.mixed_vcl_types) { suspicious = true; why = "mixed VCL NAL types inside AU"; }
				else if (a.poc_inconsistent) { suspicious = true; why = "slice POC/frame_num mismatch inside AU (foreign slice band)"; }

				int expected_slices = -1;
				if (learned_clean_gops >= 3 && i < learned_slice_hist_by_pos.size()) {
					expected_slices = dominantHistogramValue(learned_slice_hist_by_pos[i]);
					if (expected_slices < 0) expected_slices = dominantHistogramValue(learned_slice_hist_global);
				}
				if (!suspicious && expected_slices > 0 && a.slice_count + 1 < expected_slices) {
					suspicious = true;
					why = string("slice count ") + to_string(a.slice_count) + " < expected " + to_string(expected_slices);
				}

				// POC continuity: foreign slices are bitstream-valid but their picture
				// order count doesn't match the fixed GOP pattern. POCs are lsb values
				// and can wrap (leading pictures carry small NEGATIVE pocs), so the
				// range check uses the sign-centered interpretation.
				if (!suspicious && a.poc_lsb >= 0) {
					int log2lsb = is_hevc ? h265_params.log2_max_poc_lsb
						: ((avc_sps && avc_sps->is_ok) ? avc_sps->log2_max_poc_lsb : 0);
					if (log2lsb >= 4 && log2lsb <= 16) {
						int centered = a.poc_lsb;
						if (centered >= (1 << (log2lsb - 1))) centered -= (1 << log2lsb);
						int abs_centered = centered < 0 ? -centered : centered;
						if (abs_centered >= 4 * max(1, expected_frames_this_gop)) {
							suspicious = true;
							why = string("POC ") + to_string(centered) + " out of GOP range";
						} else if (learned_clean_gops >= 3 && i < learned_poc_by_pos.size()
						           && gop_starts_at_keyframe) {
							// El POC aprendido POR POSICION solo se exige en los bloques que de
							// verdad empiezan en keyframe. Cuando el GOP real dura mas que un
							// bloque rtmd (ver poc_chunk_ratio, mas arriba), los bloques de en
							// medio arrancan a mitad de GOP y es CORRECTO que su primer
							// fotograma no tenga POC 0. Sin esta condicion se descartaba el
							// bloque entero por "POC 16 != expected 0": medido sobre un clip
							// real de 1770 fotogramas, se perdian 870 — exactamente los
							// bloques impares, uno de cada dos.
							int expected_poc = dominantHistogramValue(learned_poc_by_pos[i]);
							if (expected_poc >= 0 && a.poc_lsb != expected_poc) {
								suspicious = true;
								why = string("POC ") + to_string(a.poc_lsb) + " != expected " + to_string(expected_poc);
							}
						}
					}
				}

				if (suspicious) {
					run_stats.suspicious_samples++;
					suspicious_from = (int)i;
					logg(W, "GOP ", gop_count, ": suspicious HEVC frame ", i, " (", why, "), truncating GOP for decoder stability\n");
					break;
				}
			}

			if (suspicious_from >= 0) {
				// Trim one extra frame: damage regions usually start mid-payload of the
				// sample BEFORE the first detectably-suspicious one, and that grazed
				// sample decodes as valid-looking garbage (glitch band on screen).
				int cut = max(0, suspicious_from - 1);
				frame_offsets.resize(cut);
				frame_sizes.resize(cut);
				hevc_samples.resize(cut);
				run_stats.gops_truncated_for_stability++;
			}
		}

		off_t video_end = video_start;
		if (!frame_offsets.empty() && !frame_sizes.empty()) {
			video_end = frame_offsets.back() + frame_sizes.back();
		}
		logg(V, "GOP ", gop_count, ": found ", frame_offsets.size(), " frames, video ends at ", video_end,
			", next rtmd=", (has_next_rtmd ? fmtOff(next_rtmd_start) : string("<none>")),
			", audio boundary=", fmtOff(audio_boundary), (assume_audio_tail ? " (assumed tail audio)" : ""), "\n");

		off_t audio_start = audio_boundary;
		if (frame_offsets.empty()) {
			bool mid_stream = !tracks_[video_track_idx].times_.empty();
			if (mid_stream && has_next_rtmd && !g_rsv_no_fill) {
				run_stats.suspicious_gops++;
				logg(W, "GOP ", gop_count, ": no video frames found in damaged GOP, freezing ",
					expected_frames_this_gop, " frame(s) to preserve the timeline\n");
				freezeVideoGap(expected_frames_this_gop);
				bool audio_added = false;
				if (audio_track_idx >= 0 && audio_start + total_audio_chunk_size_this_gop <= data_end) {
					if (!audioChunkPlausible(audio_start, total_audio_chunk_size_this_gop, buffer.data(), to_read, video_start)
							&& pushSilenceChunks(audio_chunk_size_per_track_this_gop)) {
						run_stats.audio_chunks_noise_replaced++;
						logg(W, "GOP ", gop_count, ": rescued audio looks like foreign data, using silence instead\n");
					} else {
						pushAudioChunks(audio_start, audio_chunk_size_per_track_this_gop);
						run_stats.gops_video_dead_audio_saved++;
					}
					total_audio_chunks++;
					audio_added = true;
				}
				damage_events.push_back({"video_lost_gop", gop_count, gop_start, (int64_t)expected_frames_this_gop,
					block_counters.empty() ? (int64_t)-1 : block_counters[0], audio_added});
				pos = next_rtmd_start;
				gop_count++;
				continue;
			}
			logg(V, "no more video frames found, ending\n");
			if (!has_next_rtmd) break;
			pos = next_rtmd_start;
			gop_count++;
			continue;
		}

		int frames_in_gop = frame_offsets.size();
		run_stats.observeFrames(frames_in_gop);
		if (expected_frames_this_gop > 0 && frames_in_gop != expected_frames_this_gop) {
			run_stats.suspicious_gops++;
			logg(W, "GOP ", gop_count, ": frame count differs from expected GOP size (", frames_in_gop, " vs ", expected_frames_this_gop, ")\n");
		}

		bool drop_gop_for_decoder = false;
		if (hevc_validation_ctx && hevc_validation_frame && frames_in_gop > 0) {
			decoder_validation_attempts++;
			// Un bloque que arranca a mitad de GOP no puede decodificar sus primeros
			// fotogramas por si solo: sus referencias estan en el bloque anterior. Se le
			// concede holgura (acotada, y solo si NINGUN fotograma salio corrupto: un
			// fotograma corrupto ya aborta la validacion antes de llegar a esta cuenta).
			int shortfall = gop_starts_at_keyframe ? 1 : max(2, frames_in_gop / 4);
			auto dec = validateHevcGopWithDecoder(hevc_validation_ctx, hevc_validation_frame, buffer.data(), video_start, frame_offsets, frame_sizes, shortfall);
			if (dec.available && !dec.ok) {
				if (decoder_validation_attempts >= 3 && decoder_validation_successes == 0) {
					logg(W, "HEVC decoder validation rejected the first ", decoder_validation_attempts,
						" GOPs (likely incompatible with this FFmpeg build), disabling decoder-guided GOP dropping\n");
					run_stats.decoder_validation_disabled++;
					av_frame_free(&hevc_validation_frame);
					avcodec_free_context(&hevc_validation_ctx);
					safe_start_locked = true;
				} else {
					drop_gop_for_decoder = true;
					run_stats.gops_dropped_by_decoder++;
					run_stats.suspicious_gops++;
					if (!safe_start_locked) run_stats.leading_gops_dropped++;
					logg(W, "GOP ", gop_count, ": decoder validation failed at sample ", dec.first_bad_sample,
						" (", dec.reason, ", decoded=", dec.decoded_frames, ", corrupt=", dec.corrupt_frames, "), dropping GOP for stability\n");
				}
			} else if (dec.available) {
				decoder_validation_successes++;
				if (!safe_start_locked) {
					safe_start_locked = true;
					logg(I, "GOP ", gop_count, ": first decoder-clean GOP found; locking repaired stream start here\n");
				}
			}
		}

		if (drop_gop_for_decoder) {
			freezeVideoGap(expected_frames_this_gop);
			bool audio_available = audio_track_idx >= 0 && audio_start + total_audio_chunk_size_this_gop <= data_end;
			bool audio_added = false;
			if (audio_available && !g_rsv_no_fill && !tracks_[video_track_idx].times_.empty()) {
				if (!audioChunkPlausible(audio_start, total_audio_chunk_size_this_gop, buffer.data(), to_read, video_start)
						&& pushSilenceChunks(audio_chunk_size_per_track_this_gop)) {
					run_stats.audio_chunks_noise_replaced++;
					logg(W, "GOP ", gop_count, ": rescued audio looks like foreign data, using silence instead\n");
				} else {
					pushAudioChunks(audio_start, audio_chunk_size_per_track_this_gop);
					run_stats.gops_video_dead_audio_saved++;
				}
				total_audio_chunks++;
				audio_added = true;
			}
			damage_events.push_back({"video_undecodable_gop", gop_count, gop_start, (int64_t)expected_frames_this_gop,
				block_counters.empty() ? (int64_t)-1 : block_counters[0], audio_added});
			if (audio_available) {
				pos = audio_start + total_audio_chunk_size_this_gop;
			} else {
				pos = has_next_rtmd ? next_rtmd_start : data_end;
			}
			gop_count++;
			continue;
		}

		if (!has_next_rtmd && expected_frames_this_gop > 0 && frames_in_gop < max(2, expected_frames_this_gop / 2)) {
			logg(W, "GOP ", gop_count, ": dropping truncated tail GOP from output to preserve decoder stability\n");
			damage_events.push_back({"trailing_gop_dropped", gop_count, gop_start, (int64_t)expected_frames_this_gop,
				block_counters.empty() ? (int64_t)-1 : block_counters[0], false});
			break;
		}
		int frames_added_this_gop = 0;
		for (int f = 0; f < frames_in_gop; f++) {
			off_t frame_off = frame_offsets[f];
			uint frame_sz = frame_sizes[f];
			if (!frame_sz) continue;

			off_t rel_off = frame_off - video_start;
			const uchar* frame_ptr = (rel_off >= 0 && to_size_t(rel_off) + frame_sz <= to_read)
				? buffer.data() + rel_off
				: nullptr;

			KeyframeGuess keyframe_guess = KeyframeGuess::Unknown;
			if (frame_ptr) {
				keyframe_guess = is_hevc ? guessHevcKeyframe(frame_ptr, frame_sz) : guessAvcKeyframe(frame_ptr, frame_sz);
			}
			// Sony fixed-GOP streams only put IRAP/IDR at the GOP start; a keyframe in
			// the middle means a foreign fragment was spliced in by an overwrite.
			if (f > 0 && keyframe_guess == KeyframeGuess::Yes && !g_rsv_no_fill) {
				run_stats.suspicious_gops++;
				run_stats.midgop_keyframe_truncations++;
				logg(W, "GOP ", gop_count, ": unexpected keyframe at sample ", f, " (foreign splice suspected), truncating GOP here\n");
				break;
			}
			// El 'stss' del fichero de salida sale de aqui, asi que una mentira aqui se la
			// lleva el usuario: buscar en VLC un punto de sincronismo que no lo es
			// decodifica basura.
			//
			// El fallo era asumir que el primer fotograma de CADA bloque es keyframe. Solo
			// es cierto si el bloque empieza en GOP, y cuando el GOP real dura mas que un
			// bloque rtmd (poc_chunk_ratio > 1) eso pasa una vez de cada dos. Medido sobre
			// tres reparaciones reales: c0023 declaraba 58 sincronismos de los que 28 eran
			// slices P; c0024, 50 falsos de 100; c0844, 13 de 26. Justo la mitad.
			//
			// Regla nueva, por orden de fiabilidad: primero la CERTEZA (el analizador dice
			// que si), y solo cuando NO se sabe se recurre a la suposicion — y entonces se
			// exige ademas que la fase diga que aqui empieza GOP. Nunca es peor que antes:
			// donde el analizador acierta manda el, y donde calla se comporta como siempre.
			//
			// NO simplificar a 'keyframe_guess == Yes' a secas: si el analizador devuelve
			// Unknown en todo el fichero, keyframes_ queda vacio, track.cpp poda el 'stss'
			// entero, y un MP4 sin stss declara TODAS las muestras como sincronismo — que
			// es peor que declarar la mitad.
			bool is_keyframe = (keyframe_guess == KeyframeGuess::Yes)
			                || (f == 0 && keyframe_guess == KeyframeGuess::Unknown && gop_starts_at_keyframe);

			// La fase se AUTOCORRIGE con la evidencia. 'gop_count' se incrementa en cinco
			// sitios distintos, asi que basta un bloque contado de mas o de menos para que
			// la prediccion quede invertida... y se quede invertida el resto del fichero.
			// Si el analizador afirma que ESTE bloque empieza en keyframe y la prediccion
			// decia lo contrario, manda la evidencia y se reengancha.
			if (poc_chunk_ratio > 1 && f == 0 && keyframe_guess == KeyframeGuess::Yes &&
			    !gop_starts_at_keyframe) {
				gop_phase_off = (poc_chunk_ratio - (gop_count % poc_chunk_ratio)) % poc_chunk_ratio;
				logg(W, "GOP ", gop_count, ": la fase de bloques estaba invertida; reenganchada "
					"con el keyframe encontrado aqui\n");
			}

			Track& video_track = tracks_[video_track_idx];
			video_track.num_samples_++;
			video_track.times_.push_back(video_duration_per_sample);
			if (!ref_gop_comp_offs.empty()) {
				video_track.forced_comp_offs_.push_back(ref_gop_comp_offs[min<int>(f, (int)ref_gop_comp_offs.size() - 1)]);
			}
			if (is_keyframe) {
				video_track.keyframes_.push_back(video_track.sizes_.size());
			}
			video_track.sizes_.push_back(frame_sz);

			Track::Chunk chunk;
			chunk.off_ = frame_off;
			chunk.size_ = frame_sz;
			chunk.n_samples_ = 1;
			video_track.chunks_.push_back(chunk);

			if (f == 0 && keyframe_guess == KeyframeGuess::No) {
				run_stats.suspicious_gops++;
				logg(W, "GOP ", gop_count, ": first frame is not a detected keyframe/IRAP; seek/edit stability may suffer\n");
			}
			total_video_frames++;
			frames_added_this_gop++;
			pkt_idx_++;
		}

		if (expected_frames_this_gop > 0 && frames_added_this_gop < expected_frames_this_gop) {
			int missing = expected_frames_this_gop - frames_added_this_gop;
			logg(V, "GOP ", gop_count, ": freezing ", missing, " missing frame(s) to preserve the timeline\n");
			freezeVideoGap(missing);
			if (!g_rsv_no_fill) {
				damage_events.push_back({"partial_gop", gop_count, gop_start, (int64_t)missing,
					block_counters.empty() ? (int64_t)-1 : block_counters[0] + frames_added_this_gop, true});
			}
		}

		if (frames_in_gop == expected_frames_this_gop && !hevc_samples.empty()) {
			for (int f = 0; f < frames_in_gop && f < (int)hevc_samples.size() && f < (int)learned_slice_hist_by_pos.size(); ++f) {
				if (hevc_samples[f].parse_ok && hevc_samples[f].slice_count > 0) {
					learned_slice_hist_by_pos[f][hevc_samples[f].slice_count]++;
					learned_slice_hist_global[hevc_samples[f].slice_count]++;
				}
				if (hevc_samples[f].poc_lsb >= 0 && f < (int)learned_poc_by_pos.size()) {
					learned_poc_by_pos[f][hevc_samples[f].poc_lsb]++;
				}
			}
			learned_clean_gops++;
		}

		logg(V, "GOP ", gop_count, ": ", frames_in_gop, " video frames, audio at ", audio_start, "\n");
		bool has_full_audio_chunk = audio_track_idx >= 0 && audio_start + total_audio_chunk_size_this_gop <= data_end;
		if (has_full_audio_chunk) {
			off_t a_push = audio_start;
			if (assume_audio_tail && !g_rsv_no_fill
					&& video_end > video_start
					&& video_end + total_audio_chunk_size_this_gop <= data_end
					&& audioChunkPlausible(video_end, total_audio_chunk_size_this_gop, buffer.data(), to_read, video_start)) {
				// Finalized MP4s have zero padding + moov after the media data, so the
				// file-end guess would grab those bytes; the real tail audio sits right
				// after the last video frame.
				a_push = video_end;
				logg(V, "GOP ", gop_count, ": tail audio taken right after last video frame at ", fmtOff(video_end), "\n");
			}
			if (!audioChunkPlausible(a_push, total_audio_chunk_size_this_gop, buffer.data(), to_read, video_start)
					&& pushSilenceChunks(audio_chunk_size_per_track_this_gop)) {
				run_stats.audio_chunks_noise_replaced++;
				logg(W, "GOP ", gop_count, ": audio bytes look like foreign/compressed data, replaced with silence\n");
			} else {
				pushAudioChunks(a_push, audio_chunk_size_per_track_this_gop);
			}
			total_audio_chunks++;
			pos = audio_start + total_audio_chunk_size_this_gop;
		} else {
			if (audio_track_idx >= 0 && audio_start < data_end) {
				run_stats.gops_with_partial_audio++;
				logg(W, "GOP ", gop_count, ": skipping audio because the remaining tail is incomplete or ambiguous (audio start=", fmtOff(audio_start), ", file end=", fmtOff(data_end), ")\n");
			}

			// No usable audio chunk - still move forward.
			pos = has_next_rtmd ? next_rtmd_start : data_end;
		}

		// Add rtmd packets to rtmd track if it exists
		if (rtmd_track_idx >= 0 && rtmd_count > 0) {
			Track& rtmd_track = tracks_[rtmd_track_idx];
			off_t rtmd_block_start = video_start - to_int64(rtmd_count) * rtmd_packet_size;

			Track::Chunk rtmd_chunk;
			rtmd_chunk.off_ = rtmd_block_start;
			rtmd_chunk.size_ = to_int64(rtmd_count) * rtmd_packet_size;
			rtmd_chunk.n_samples_ = rtmd_count;
			rtmd_track.chunks_.push_back(rtmd_chunk);
			rtmd_track.num_samples_ += rtmd_count;

			total_rtmd_packets += rtmd_count;
			pkt_idx_ += rtmd_count;
		}

		gop_count++;

		if (pos <= gop_start) {
			run_stats.suspicious_gops++;
			logg(W, "GOP ", gop_count - 1, ": parser did not advance (pos=", fmtOff(pos), "), forcing stop to avoid infinite loop\n");
			break;
		}

		// Progress indicator
		if (gop_count % 10 == 0) {
			outProgress(pos - range_start, data_end - range_start);
		}
	}

	logg(I, "RSV recovery complete:\n");
	logg(I, "  GOPs processed: ", gop_count, "\n");
	logg(I, "  Video frames: ", total_video_frames, "\n");
	logg(I, "  Audio chunks: ", total_audio_chunks, "\n");
	logg(I, "  RTMD packets: ", total_rtmd_packets, "\n");
	if (gop_count > 0) {
		logg(I, "  Observed GOP frame range: ", run_stats.min_frames, "..", run_stats.max_frames, "\n");
	}
	logg(I, "  Suspicious GOPs: ", run_stats.suspicious_gops, "\n");
	logg(I, "  RSV resyncs: ", run_stats.resyncs, "\n");
	logg(I, "  GOPs without next rtmd in buffer: ", run_stats.gops_without_next_rtmd, "\n");
	logg(I, "  GOPs with assumed tail audio: ", run_stats.gops_with_assumed_audio_tail, "\n");
	logg(I, "  GOPs with skipped/partial audio: ", run_stats.gops_with_partial_audio, "\n");
	logg(I, "  GOPs truncated for stability: ", run_stats.gops_truncated_for_stability, "\n");
	logg(I, "  Trimmed HEVC samples: ", run_stats.samples_trimmed, "\n");
	logg(I, "  Suspicious HEVC samples: ", run_stats.suspicious_samples, "\n");
	logg(I, "  GOPs dropped by decoder validation: ", run_stats.gops_dropped_by_decoder, "\n");
	logg(I, "  Leading GOPs dropped before stable start: ", run_stats.leading_gops_dropped, "\n");
	logg(I, "  Decoder validation disabled automatically: ", run_stats.decoder_validation_disabled, "\n");
	logg(I, "  GOPs with video lost but audio kept: ", run_stats.gops_video_dead_audio_saved, "\n");
	logg(I, "  Freeze events: ", run_stats.freeze_events, "\n");
	logg(I, "  Frames frozen to preserve timeline: ", run_stats.frames_frozen, "\n");
	logg(I, "  Foreign rtmd blocks rejected by timecode: ", run_stats.phantom_blocks_rejected, "\n");
	logg(I, "  Timecode gaps detected: ", run_stats.gaps_detected, " (", run_stats.gap_frames_total, " frames)\n");
	logg(I, "  Silent audio chunks inserted for gaps: ", run_stats.silence_gap_chunks, "\n");
	logg(I, "  Audio chunks replaced by silence (noise): ", run_stats.audio_chunks_noise_replaced, "\n");
	logg(I, "  GOPs truncated at unexpected keyframe: ", run_stats.midgop_keyframe_truncations, "\n");

	if (hevc_validation_frame) av_frame_free(&hevc_validation_frame);
	if (hevc_validation_ctx) avcodec_free_context(&hevc_validation_ctx);

	// Compact the output mdat: keep only the byte regions actually referenced by
	// chunks — foreign clips, fillers, rejected GOPs and container tails are
	// dropped. Chunk offsets are remapped through the existing
	// sequences_to_exclude_ / already_excluded_ machinery.
	{
		vector<pair<off_t, off_t>> keep;  // [start, end)
		for (auto& track : tracks_)
			for (auto& c : track.chunks_)
				if (c.size_ > 0) keep.emplace_back(c.off_, c.off_ + c.size_);
		sort(keep.begin(), keep.end());

		const off_t GLUE = 64 * 1024;  // small unreferenced holes stay included
		vector<pair<off_t, off_t>> merged_keep;
		for (auto& iv : keep) {
			if (!merged_keep.empty() && iv.first <= merged_keep.back().second + GLUE)
				merged_keep.back().second = max(merged_keep.back().second, iv.second);
			else
				merged_keep.push_back(iv);
		}

		if (!merged_keep.empty()) {
			current_mdat_->sequences_to_exclude_.clear();
			int64_t total_excluded = 0;
			off_t prev_end = 0;
			vector<pair<off_t, int64_t>> excluded_before;  // (keep start, excluded bytes before it)
			for (auto& iv : merged_keep) {
				if (iv.first > prev_end) {
					current_mdat_->sequences_to_exclude_.emplace_back(prev_end, to_uint64(iv.first - prev_end));
					total_excluded += iv.first - prev_end;
				}
				excluded_before.emplace_back(iv.first, total_excluded);
				prev_end = max(prev_end, iv.second);
			}
			if (prev_end < file_size) {
				current_mdat_->sequences_to_exclude_.emplace_back(prev_end, to_uint64(file_size - prev_end));
				total_excluded += file_size - prev_end;
			}
			current_mdat_->total_excluded_yet_ = total_excluded;

			for (auto& track : tracks_) {
				for (auto& c : track.chunks_) {
					size_t lo = 0, hi = excluded_before.size();
					while (lo + 1 < hi) {
						size_t mid = (lo + hi) / 2;
						if (excluded_before[mid].first <= c.off_) lo = mid;
						else hi = mid;
					}
					c.already_excluded_ = excluded_before[lo].second;
				}
			}
			logg(I, "output mdat compacted: ", merged_keep.size(), " kept region(s), ",
				total_excluded, " bytes of unreferenced data excluded\n");
		}
	}

	// Suelo del 'stss': si no se pudo confirmar NI UN fotograma clave pero si salieron
	// muestras, se declara la primera. No es un capricho — si keyframes_ queda vacio,
	// Track::saveKeyframes poda la tabla entera (track.cpp:459-462) y un MP4 SIN 'stss'
	// declara TODAS las muestras como punto de sincronismo. O sea que el resultado de
	// dejar de mentir en 13 sitios seria mentir en los 780.
	//
	// La ventana es estrecha —hace falta que sobreviva practicamente un unico bloque de
	// video que ademas arranque a mitad de GOP; medido: con 3 bloques contiguos ocurre,
	// con 7 ya salen 2 keyframes honestos— pero el desenlace es tan malo que compensa el
	// suelo. Declarar UN sincronismo dudoso esta acotado; declararlos todos, no.
	if (video_track_idx >= 0 && video_track_idx < (int)tracks_.size()) {
		Track& vt = tracks_[video_track_idx];
		if (vt.keyframes_.empty() && !vt.sizes_.empty()) {
			vt.keyframes_.push_back(0);
			logg(W, "no se confirmo ningun fotograma clave: se declara el primero como punto de "
			        "sincronismo, para no dejar el fichero SIN tabla (que equivale a declararlos "
			        "todos)\n");
		}
	}

	// Fix track timing
	for (auto& track : tracks_) track.fixTimes();

	auto filename_fixed = getPathRepaired(filename_ok_, filename);
	if (!out_tag.empty()) {
		auto dot = filename_fixed.find_last_of('.');
		if (dot == string::npos) filename_fixed += out_tag;
		else filename_fixed.insert(dot, out_tag);
	}

	// Damage report (fase 1): machine-readable account of what was lost and where.
	if (!g_dont_write) {
		string report_path = filename_fixed + ".report.json";
		ofstream rep(report_path.c_str(), ios::binary);
		if (rep) {
			auto esc = [](const string& s) {
				string r;
				for (char c : s) {
					if (c == '\\' || c == '"') { r += '\\'; r += c; }
					else if (c == '\n') r += "\\n";
					else r += c;
				}
				return r;
			};
			double frame_ms = 1000.0 * video_duration_per_sample / max(1, video_timescale);
			auto clip_ms = [&](int64_t tc) -> int64_t {
				if (tc < 0 || tc_first_abs < 0) return -1;
				return (int64_t)((tc - tc_first_abs) * frame_ms + 0.5);
			};
			int64_t video_dur_ms = video_track_idx >= 0 ? tracks_[video_track_idx].getDurationInMs() : -1;
			int64_t audio_dur_ms = audio_track_idx >= 0 ? tracks_[audio_track_idx].getDurationInMs() : -1;

			rep << "{\n";
			rep << "  \"tool\": \"untrunc rsv-ben\",\n";
			rep << "  \"damaged_file\": \"" << esc(filename) << "\",\n";
			rep << "  \"reference_file\": \"" << esc(filename_ok_) << "\",\n";
			rep << "  \"timecode_available\": " << (tc_valid ? "true" : "false") << ",\n";
			if (tc_first_abs >= 0) {
				rep << "  \"clip_start_timecode\": \""
					<< (tc_first_abs / (3600LL * tc_fps_nom)) << ":" << ((tc_first_abs / (60LL * tc_fps_nom)) % 60)
					<< ":" << ((tc_first_abs / tc_fps_nom) % 60) << ":" << (tc_first_abs % tc_fps_nom) << "\",\n";
			}
			rep << "  \"fps_nominal\": " << tc_fps_nom << ",\n";
			rep << "  \"gops_processed\": " << gop_count << ",\n";
			rep << "  \"video\": { \"frames_real\": " << total_video_frames
				<< ", \"frames_frozen\": " << run_stats.frames_frozen
				<< ", \"duration_ms\": " << video_dur_ms << " },\n";
			rep << "  \"audio\": { \"chunks\": " << total_audio_chunks
				<< ", \"silence_gap_chunks\": " << run_stats.silence_gap_chunks
				<< ", \"gops_video_dead_audio_saved\": " << run_stats.gops_video_dead_audio_saved
				<< ", \"duration_ms\": " << audio_dur_ms << " },\n";
			rep << "  \"stats\": { \"suspicious_gops\": " << run_stats.suspicious_gops
				<< ", \"resyncs\": " << run_stats.resyncs
				<< ", \"foreign_blocks_rejected\": " << run_stats.phantom_blocks_rejected
				<< ", \"timecode_gaps\": " << run_stats.gaps_detected
				<< ", \"gap_frames_total\": " << run_stats.gap_frames_total
				<< ", \"gops_dropped_by_decoder\": " << run_stats.gops_dropped_by_decoder
				<< ", \"gops_truncated\": " << run_stats.gops_truncated_for_stability
				<< ", \"audio_noise_replaced\": " << run_stats.audio_chunks_noise_replaced
				<< ", \"midgop_keyframe_truncations\": " << run_stats.midgop_keyframe_truncations << " },\n";
			rep << "  \"damage_events\": [";
			for (size_t i = 0; i < damage_events.size(); ++i) {
				auto& e = damage_events[i];
				int64_t t0 = clip_ms(e.tc_start);
				int64_t t1 = (t0 >= 0) ? (int64_t)(t0 + e.frames * frame_ms + 0.5) : -1;
				rep << (i ? "," : "") << "\n    { \"type\": \"" << e.type << "\", \"gop\": " << e.gop
					<< ", \"file_offset\": " << e.file_off << ", \"frames\": " << e.frames
					<< ", \"clip_time_start_ms\": " << t0 << ", \"clip_time_end_ms\": " << t1
					<< ", \"audio_kept\": " << (e.audio_kept ? "true" : "false") << " }";
			}
			rep << "\n  ]\n}\n";
			logg(I, "damage report written: ", report_path, "\n");
		} else {
			logg(W, "could not write damage report next to the repaired file\n");
		}
	}

	// Save the recovered video — unless there is literally nothing to save: an
	// empty MP4 (all tracks pruned) only confuses players and users.
	if (total_video_frames > 0 || total_audio_chunks > 0) {
		saveVideo(filename_fixed);
		// El programa se comprueba a si mismo. Solo se le pasa el fichero roto para
		// estimar "cuantos habia" cuando se reparo ENTERO: en modo carving el rango es un
		// trozo de una imagen y el tamano total no dice nada de este clip.
		if (g_check_result && !g_dont_write) {
			const bool whole_file = (range_start == 0 && range_end <= 0);
			printRepairCheck(verifyRepairOutput(filename_fixed, whole_file ? filename : string()));
		}
	} else {
		logg(W, "NOTHING RECOVERABLE in the input (0 video frames, 0 audio chunks); no output file written, damage report only\n");
	}
}

// ---- Carving pass 1: rtmd island scan ----------------------------------------
// Scans any raw image/blob for Sony rtmd packets (no reference needed), collapses
// consecutive packets into blocks, groups blocks into clip candidates by timecode
// continuity, prints a census and writes <image>.clipmap.json.

vector<RsvClipCandidate> rsvScanImage(const string& filename) {
	FileRead file(filename);
	off_t file_size = file.length();
	logg(I, "scanning ", filename, " (", file_size, " bytes) for Sony rtmd islands\n");

	struct ScanBlock {
		off_t start = -1;
		int packets = 0;
		int pkt_size = 0;
		int hh0 = 0, mm0 = 0, ss0 = 0, ff0 = 0;
		int hh1 = 0, mm1 = 0, ss1 = 0, ff1 = 0;
		int64_t tcsec0() const { return (int64_t)hh0 * 3600 + mm0 * 60 + ss0; }
		int64_t tcsec1() const { return (int64_t)hh1 * 3600 + mm1 * 60 + ss1; }
		off_t end() const { return start + (off_t)max(1, packets) * max(pkt_size, 12); }
	};
	vector<ScanBlock> blocks;
	int single_packet_hits = 0;

	const size_t CHUNK = 64 * 1024 * 1024;
	vector<uchar> buf(CHUNK + 32);
	off_t pos = 0;
	size_t carry = 0;
	ScanBlock cur;

	auto flushCur = [&]() {
		if (cur.start >= 0) {
			if (cur.packets >= 2 && blocks.size() < 200000) blocks.push_back(cur);
			else if (cur.packets == 1) single_packet_hits++;
		}
		cur = ScanBlock();
	};

	while (pos < file_size) {
		size_t to_read = to_size_t(min<off_t>((off_t)CHUNK, file_size - pos));
		file.seek(pos);
		file.readChar((char*)buf.data() + carry, to_read);
		size_t avail = carry + to_read;
		off_t base = pos - to_int64(carry);

		size_t i = 0;
		while (i + 18 <= avail) {
			if (!isRtmdHeader(buf.data() + i)) { i++; continue; }
			off_t abs_off = base + to_int64(i);
			int hh = buf[i + 13], mm = buf[i + 14], ss = buf[i + 15];
			int ff = (buf[i + 16] << 8) | buf[i + 17];

			bool extended = false;
			if (cur.start >= 0) {
				if (cur.pkt_size == 0) {
					off_t delta = abs_off - cur.start;
					if (delta > 1000 && delta < 1000000) {
						cur.pkt_size = (int)delta;
						extended = true;
					}
				} else if (abs_off == cur.start + (off_t)cur.packets * cur.pkt_size) {
					extended = true;
				}
			}
			if (extended) {
				cur.packets++;
				cur.hh1 = hh; cur.mm1 = mm; cur.ss1 = ss; cur.ff1 = ff;
			} else {
				flushCur();
				cur.start = abs_off;
				cur.packets = 1;
				cur.pkt_size = 0;
				cur.hh0 = cur.hh1 = hh; cur.mm0 = cur.mm1 = mm; cur.ss0 = cur.ss1 = ss;
				cur.ff0 = cur.ff1 = ff;
			}
			// jump to where the next packet of this block should be; if it is not
			// there we fall back to byte-wise scanning from that point
			size_t next_i = (cur.pkt_size > 1024) ? i + to_size_t(cur.pkt_size) : i + 18;
			i = next_i;
		}

		carry = min<size_t>(31, avail);
		memcpy(buf.data(), buf.data() + avail - carry, carry);
		pos += to_read;
		outProgress(pos, file_size);
	}
	flushCur();

	logg(I, "rtmd blocks found: ", blocks.size(), " (isolated single packets ignored: ", single_packet_hits, ")\n");

	// Group blocks into clip candidates: consecutive blocks (in file order) whose
	// timecode continues forward within 10 minutes belong to the same recording.
	struct ClipCand {
		vector<size_t> block_idx;
		int64_t tc_start_sec = 0, tc_end_sec = 0;
		int ff_start = 0, ff_end = 0;
		off_t first_off = 0, last_end = 0;
		int packets = 0;
		int holes = 0;
		off_t gopBytes(const vector<ScanBlock>& blks) const {
			// median distance between consecutive rtmd-block starts = typical GOP size.
			// fragment jumps show up as outliers; the median ignores them.
			vector<off_t> deltas;
			for (size_t k = 1; k < block_idx.size(); ++k) {
				off_t d = blks[block_idx[k]].start - blks[block_idx[k - 1]].start;
				if (d > 0) deltas.push_back(d);
			}
			if (deltas.empty()) return last_end - first_off;
			sort(deltas.begin(), deltas.end());
			return deltas[deltas.size() / 2];
		}
	};
	vector<ClipCand> clips;
	for (size_t b = 0; b < blocks.size(); ++b) {
		auto& blk = blocks[b];
		bool joined = false;
		if (!clips.empty()) {
			auto& c = clips.back();
			int64_t dt = blk.tcsec0() - c.tc_end_sec;
			if (dt >= -1 && dt <= 600) {
				if (dt > 2) c.holes++;
				c.block_idx.push_back(b);
				c.tc_end_sec = blk.tcsec1();
				c.ff_end = blk.ff1;
				c.last_end = blk.end();
				c.packets += blk.packets;
				joined = true;
			}
		}
		if (!joined) {
			ClipCand c;
			c.block_idx.push_back(b);
			c.tc_start_sec = blk.tcsec0();
			c.tc_end_sec = blk.tcsec1();
			c.ff_start = blk.ff0;
			c.ff_end = blk.ff1;
			c.first_off = blk.start;
			c.last_end = blk.end();
			c.packets = blk.packets;
			clips.push_back(c);
		}
	}

	auto two = [](int v) {
		string s = to_string(v);
		return s.size() < 2 ? "0" + s : s;
	};
	auto tcStr = [&](int64_t sec, int ff) {
		return two((int)(sec / 3600)) + ":" + two((int)((sec / 60) % 60)) + ":" + two((int)(sec % 60)) + ":" + two(ff);
	};

	// A clip is the continuation of a fragmented recording only if its timecode
	// resumes almost exactly where the earlier one ended (a file-split boundary
	// loses at most a boundary GOP, ~1s). A larger timecode gap means a SEPARATE
	// recording that merely happens to be close in time (real cards hold many
	// start/stop takes seconds apart) — merging those would be wrong. Threshold in
	// seconds; tc_*_sec are whole seconds, so allow up to 2s of slack.
	const int64_t kContinuationMaxGapSec = 2;
	vector<int> continuation_of(clips.size(), -1);
	for (size_t c = 0; c < clips.size(); ++c) {
		for (size_t e = 0; e < c; ++e) {
			int64_t dt = clips[c].tc_start_sec - clips[e].tc_end_sec;
			if (dt >= 0 && dt <= kContinuationMaxGapSec) {
				if (continuation_of[c] < 0 || dt < clips[c].tc_start_sec - clips[continuation_of[c]].tc_end_sec)
					continuation_of[c] = (int)e;
			}
		}
	}

	logg(I, "clip candidates: ", clips.size(), "\n");
	for (size_t c = 0; c < clips.size(); ++c) {
		auto& cl = clips[c];
		logg(I, "  clip ", c, ": offset ", fmtOff(cl.first_off), " .. ", fmtOff(cl.last_end),
			" (", (cl.last_end - cl.first_off) / (1024 * 1024), " MB), ",
			cl.block_idx.size(), " block(s), ", cl.packets, " rtmd packet(s), tc ",
			tcStr(cl.tc_start_sec, cl.ff_start), " .. ", tcStr(cl.tc_end_sec, cl.ff_end),
			" (~", cl.tc_end_sec - cl.tc_start_sec + 1, "s), internal holes: ", cl.holes,
			(continuation_of[c] >= 0 ? ss("  [posible continuacion del clip ", continuation_of[c], "]") : string("")), "\n");
	}

	// JSON export
	string json_path = filename + ".clipmap.json";
	ofstream rep(json_path.c_str(), ios::binary);
	if (rep) {
		auto esc = [](const string& s) {
			string r;
			for (char ch : s) {
				if (ch == '\\' || ch == '"') { r += '\\'; r += ch; }
				else r += ch;
			}
			return r;
		};
		rep << "{\n  \"image\": \"" << esc(filename) << "\",\n";
		rep << "  \"image_size\": " << file_size << ",\n";
		rep << "  \"rtmd_blocks\": " << blocks.size() << ",\n";
		rep << "  \"clips\": [";
		for (size_t c = 0; c < clips.size(); ++c) {
			auto& cl = clips[c];
			rep << (c ? "," : "") << "\n    { \"idx\": " << c
				<< ", \"first_offset\": " << cl.first_off
				<< ", \"end_offset\": " << cl.last_end
				<< ", \"blocks\": " << cl.block_idx.size()
				<< ", \"rtmd_packets\": " << cl.packets
				<< ", \"tc_start\": \"" << tcStr(cl.tc_start_sec, cl.ff_start) << "\""
				<< ", \"tc_end\": \"" << tcStr(cl.tc_end_sec, cl.ff_end) << "\""
				<< ", \"duration_sec_approx\": " << (cl.tc_end_sec - cl.tc_start_sec + 1)
				<< ", \"internal_holes\": " << cl.holes
				<< ", \"continuation_of\": " << continuation_of[c]
				<< ", \"block_list\": [";
			size_t cap = min<size_t>(cl.block_idx.size(), 5000);
			for (size_t k = 0; k < cap; ++k) {
				auto& blk = blocks[cl.block_idx[k]];
				rep << (k ? "," : "") << "\n        { \"offset\": " << blk.start
					<< ", \"packets\": " << blk.packets
					<< ", \"pkt_size\": " << blk.pkt_size
					<< ", \"tc\": \"" << tcStr(blk.tcsec0(), blk.ff0) << "\" }";
			}
			rep << "\n      ] }";
		}
		rep << "\n  ]\n}\n";
		logg(I, "clip map written: ", json_path, "\n");
	}

	vector<RsvClipCandidate> result;
	for (size_t c = 0; c < clips.size(); ++c) {
		RsvClipCandidate rc;
		rc.first_off = clips[c].first_off;
		rc.end_off = clips[c].last_end;
		rc.tc_start_sec = clips[c].tc_start_sec;
		rc.tc_end_sec = clips[c].tc_end_sec;
		rc.packets = clips[c].packets;
		rc.continuation_of = continuation_of[c];
		rc.gop_bytes = clips[c].gopBytes(blocks);
		result.push_back(rc);
	}
	return result;
}

off_t measureFileGopBytes(const string& filename) {
	FileRead file(filename);
	off_t file_size = file.length();
	// scan up to the first ~256MB for the first several rtmd blocks and return the
	// median start-to-start distance (the file's typical GOP byte size / mode signature)
	const size_t CHUNK = 64 * 1024 * 1024;
	vector<uchar> buf(CHUNK + 32);
	vector<off_t> block_starts;
	off_t pos = 0;
	size_t carry = 0;
	const int PKT = 19456;
	off_t scan_limit = min(file_size, (off_t)256 * 1024 * 1024);
	while (pos < scan_limit && block_starts.size() < 40) {
		size_t to_read = to_size_t(min<off_t>((off_t)CHUNK, scan_limit - pos));
		file.seek(pos);
		file.readChar((char*)buf.data() + carry, to_read);
		size_t avail = carry + to_read;
		off_t base = pos - to_int64(carry);
		size_t i = 0;
		while (i + 12 <= avail) {
			if (!isRtmdHeader(buf.data() + i)) { i++; continue; }
			// start of a block: skip its consecutive packets
			off_t abs_off = base + to_int64(i);
			if (block_starts.empty() || abs_off - block_starts.back() > PKT)
				block_starts.push_back(abs_off);
			int cnt = 0;
			while (i + 12 <= avail && isRtmdHeader(buf.data() + i)) { i += PKT; cnt++; }
			if (cnt == 0) i++;
		}
		carry = min<size_t>(31, avail);
		memcpy(buf.data(), buf.data() + avail - carry, carry);
		pos += to_read;
	}
	if (block_starts.size() < 2) return 0;
	vector<off_t> deltas;
	for (size_t k = 1; k < block_starts.size(); ++k) {
		off_t d = block_starts[k] - block_starts[k - 1];
		if (d > PKT) deltas.push_back(d);
	}
	if (deltas.empty()) return 0;
	sort(deltas.begin(), deltas.end());
	return deltas[deltas.size() / 2];
}

// Adversarial self-test for the HEVC bit parsers. Feeds the REAL parser functions
// every truncation length and many byte patterns (including the corrupt/truncated
// hvcC and tiny foreign-slice cases the audit flagged). Every read is bounds-
// checked by BitReader, so this must terminate and reject gracefully — a hang or
// crash here means the memory-safety guarantee is broken. Run with: untrunc -selftest
bool rsvSelfTest() {
	logg(I, "rsv self-test: hammering HEVC bit parsers with adversarial inputs\n");
	uint32_t lcg = 0x1234567u;  // deterministic pseudo-random (Math.random unavailable-style)
	auto next = [&]() { lcg = lcg * 1664525u + 1013904223u; return lcg; };

	long sps_calls = 0, pps_calls = 0, slice_calls = 0;
	long sps_ok = 0, pps_ok = 0, slice_ok = 0;

	const uchar fills[] = {0x00, 0xFF, 0xAB, 0x03, 0x80, 0x01};
	vector<uchar> buf;

	for (int len = 0; len <= 80; ++len) {
		for (uchar fv : fills) {
			buf.assign(len, fv);
			H265MiniParams sp;
			sps_calls++; if (parseH265SpsMini(buf.data(), len, sp)) sps_ok++;
			H265MiniParams pp;
			pps_calls++; if (parseH265PpsMini(buf.data(), len, pp)) pps_ok++;
		}
		// random contents + random param configs, several draws per length
		for (int r = 0; r < 40; ++r) {
			buf.resize(len);
			for (int i = 0; i < len; ++i) buf[i] = (uchar)(next() >> 17);
			H265MiniParams sp;
			sps_calls++; if (parseH265SpsMini(buf.data(), len, sp)) sps_ok++;
			H265MiniParams pp;
			pps_calls++; if (parseH265PpsMini(buf.data(), len, pp)) pps_ok++;

			H265MiniParams slp;
			slp.ok = true;
			slp.log2_max_poc_lsb = 4 + (int)(next() % 13);       // 4..16
			slp.addr_bits = (int)(next() % 26);                  // 0..25 (incl. out-of-range 25)
			slp.num_extra_slice_header_bits = (int)(next() % 4);
			slp.dependent_slices = next() & 1;
			slp.output_flag_present = next() & 1;
			slp.separate_colour_plane = next() & 1;
			int nal_type = (int)(next() % 40);
			slice_calls++;
			if (hevcSlicePocLsb(buf.data(), (size_t)len, nal_type, slp) >= 0) slice_ok++;
		}
	}

	logg(I, "  parseH265SpsMini: ", sps_calls, " calls (", sps_ok, " parsed), no crash\n");
	logg(I, "  parseH265PpsMini: ", pps_calls, " calls (", pps_ok, " parsed), no crash\n");
	logg(I, "  hevcSlicePocLsb:  ", slice_calls, " calls (", slice_ok, " returned a POC), no crash\n");
	logg(I, "rsv self-test PASSED: all bit-parser paths terminated safely on truncated/random input\n");
	return true;
}

// ---------------------------------------------------------------------------
// Huella de video desde datos CRUDOS (sin moov).
//
// Cuando el indice se perdio no hay stsd que leer: lo unico que queda del formato
// esta en el propio bitstream, en los conjuntos de parametros. Se busca un SPS y se
// saca de el la resolucion, que es la primera criba para elegir un perfil de camara.
//
// Contra falsos positivos: la cabecera de un SPS son dos bytes muy comunes, asi que no
// basta con encontrarla — hay que PARSEAR y quedarse con la resolucion mas repetida
// entre todos los aciertos. Un byte suelto que casualmente parezca un SPS no va a
// coincidir 20 veces con la misma resolucion plausible.
RawVideoHint sniffRawVideoParams(const string& filename, off_t max_scan_bytes) {
	RawVideoHint hint;
	FileRead file(filename);
	const off_t file_size = file.length();
	const off_t limit = max_scan_bytes > 0 ? min(file_size, max_scan_bytes) : file_size;

	const size_t CHUNK = 8 * 1024 * 1024;
	const size_t OVERLAP = 256;   // un SPS entero cabe de sobra
	vector<uchar> buf(CHUNK + OVERLAP);

	map<pair<int, int>, int> votes;
	int avc_hits = 0;
	off_t pos = 0;
	bool first_chunk = true;
	while (pos < limit) {
		size_t to_read = to_size_t(min<off_t>((off_t)CHUNK, limit - pos));
		file.seek(pos);
		file.readChar((char*)buf.data(), to_read);

		// El solape existe para que un SPS a caballo entre dos trozos no se pierda, pero
		// arrancando siempre en 4 los ultimos ~188 bytes de cada trozo se examinan DOS
		// veces, y un mismo SPS en la costura vota dos veces. Eso no es cosmetico: derrota
		// el umbral 'best >= 2' de abajo, que existe precisamente para exigir MAS DE UNA
		// coincidencia — un unico SPS accidental bien delimitado en la costura bastaria
		// para declarar el fichero HEVC con esa resolucion.
		//
		// A partir del segundo trozo se empieza justo detras de lo ya examinado: el primer
		// byte nuevo es el siguiente al ultimo que miro la vuelta anterior.
		const size_t start_i = first_chunk ? 4 : (OVERLAP - 63);
		first_chunk = false;

		for (size_t i = start_i; i + 64 <= to_read; i++) {
			// La cabecera de un NAL son uno o dos bytes muy comunes: encontrarlos no
			// significa nada por si solo. Solo cuenta si viene DELIMITADA como en un
			// stream real — start code Annex-B, o prefijo de longitud de 4 bytes
			// ENCADENADO (estilo MP4): donde acaba este NAL debe empezar otro con una
			// longitud tambien plausible. Sin esta comprobacion, buscar el byte 0x67 en
			// 108 MB de HEVC daba 2976 "coincidencias" y el fichero se declaraba H.264.
			const uchar* p = buf.data() + i;
			bool annexb = (p[-1] == 0x01 && p[-2] == 0x00 && p[-3] == 0x00);
			bool prefixed = false;
			if (!annexb) {
				uint32_t len = ((uint32_t)p[-4] << 24) | ((uint32_t)p[-3] << 16) |
				               ((uint32_t)p[-2] << 8) | (uint32_t)p[-1];
				if (len >= 16 && len <= 8u * 1024 * 1024 && (size_t)(i + len + 4) <= to_read) {
					const uchar* q = buf.data() + i + len;
					uint32_t len2 = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) |
					                ((uint32_t)q[2] << 8) | (uint32_t)q[3];
					prefixed = (len2 >= 16 && len2 <= 8u * 1024 * 1024);
				}
			}
			if (!annexb && !prefixed) continue;

			// HEVC: nal_unit_type 33 (SPS) => primer byte 33<<1 = 0x42, segundo 0x01
			if (p[0] == 0x42 && p[1] == 0x01) {
				H265MiniParams sps;
				if (parseH265SpsMini(p + 2, (int)min<size_t>(to_read - i - 2, 160), sps)
				    && sps.width >= 128 && sps.width <= 16384 && sps.height >= 96 && sps.height <= 16384) {
					votes[{sps.width, sps.height}]++;
				}
			}
			// H.264: nal_ref_idc=3, type=7 => 0x67, seguido del profile_idc (66/77/100/
			// 122/244 son los de camara). No hay parser de resolucion para AVC: solo se
			// reconoce el codec.
			else if (p[0] == 0x67 && (p[1] == 100 || p[1] == 77 || p[1] == 66 || p[1] == 122 || p[1] == 244)) {
				avc_hits++;
			}
		}
		if (pos + to_int64(to_read) >= limit) break;
		pos += to_int64(to_read) - to_int64(OVERLAP);
	}

	int best = 0;
	for (const auto& kv : votes) {
		if (kv.second > best) {
			best = kv.second;
			hint.width = kv.first.first;
			hint.height = kv.first.second;
		}
	}
	if (best >= 2) {                 // una sola coincidencia no basta
		hint.ok = true;
		hint.is_hevc = true;
		hint.sps_hits = best;
	} else if (avc_hits >= 4) {
		hint.ok = true;
		hint.is_hevc = false;        // resolucion desconocida: no hay parser AVC de tamano
		hint.sps_hits = avc_hits;
	}
	return hint;
}
