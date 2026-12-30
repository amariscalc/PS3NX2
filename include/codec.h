// SPDX-License-Identifier: MIT
// Audio and video decoders behind one small interface. The compressed formats need FFmpeg (LGPL-2.1 or later, a
// build with decoders only, see docs/MULTIMEDIA.md); without it only LPCM is available.
#ifndef PS3NX2_CODEC_H
#define PS3NX2_CODEC_H
#include <stddef.h>
#include <stdint.h>
typedef enum { CODEC_NONE, CODEC_H264, CODEC_MPEG2, CODEC_MP3, CODEC_ATRAC3, CODEC_ATRAC3P, CODEC_AAC, CODEC_AC3 } CodecKind;
typedef struct { int channels,rate,block,joint,profile,rate_index; int raw; } CodecSetup; // audio: what the title states about the stream
// What titles ask about a picture and its stream.
typedef struct {
    uint8_t type,idr,sar,structure,vui,frame_mbs_only,signal,video_format,full_range,colour,primaries,transfer,matrix,timing,rate_code,fixed_rate,low_delay,cabac;
    uint16_t sar_width,sar_height; int16_t order[2];
    uint8_t aspect,progressive_sequence,top_first,repeat_first,progressive;
} CodecPicture;
typedef struct CodecFrame {
    struct CodecFrame *next;
    uint64_t tag;
    unsigned width,height;              // picture
    unsigned samples,channels,rate;     // sound
    float *sound;                       // interleaved
    CodecPicture picture;
    void *native;
} CodecFrame;
typedef struct Codec Codec;
int codec_available(CodecKind);
const char *codec_library(void);        // name and version of what decodes, for reports
Codec *codec_open(CodecKind,const CodecSetup *);
void codec_close(Codec *);
// Decodes one access unit and returns the frames that came out, in display order. bytes==0 drains. *failed counts damaged units.
CodecFrame *codec_decode(Codec *,const uint8_t *data,size_t bytes,uint64_t tag,int *failed);
void codec_free(CodecFrame *);
enum { PICTURE_ARGB, PICTURE_RGBA, PICTURE_UYVY, PICTURE_YUV420 };
size_t codec_picture_size(const CodecFrame *,int format);
void codec_picture(const CodecFrame *,int format,int bt709,uint8_t alpha,uint8_t *out);
// Headers of an H.264 access unit. Keeps parameter sets between calls.
typedef struct { CodecPicture stream; int have,log2_frame,order_type,log2_order,frame_only,separate; struct { uint8_t have,cabac,bottom; } picture_set[256]; int previous_msb,previous_lsb; } H264Headers;
int h264_headers(H264Headers *,const uint8_t *data,size_t bytes,CodecPicture *out);
#endif
