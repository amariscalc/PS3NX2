// SPDX-License-Identifier: MIT
// The only user of stb_image (public domain or MIT, Sean Barrett): PNG and JPEG for the guest decoders.
#include "image_decode.h"
#include <stdlib.h>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 8192
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include "../third_party/stb/stb_image.h"
int image_info(const uint8_t *data,size_t size,ImageInfo *out) {
    int w,h,n;
    if (size<16 || size>1u<<28 || !stbi_info_from_memory(data,(int)size,&w,&h,&n) || w<1 || h<1) return 0;
    *out=(ImageInfo){.width=(unsigned)w,.height=(unsigned)h,.channels=(unsigned)n,.depth=8};
    out->png=data[0]==0x89 && data[1]=='P';
    if (out->png && size>=29) { // IHDR says what the pixels are, not what the decoder expands them to
        static const uint8_t channels[]={1,0,3,1,2,0,4};
        out->depth=data[24]; out->type=data[25]; out->interlaced=data[28];
        if (out->type<7 && channels[out->type]) out->channels=channels[out->type];
    }
    return 1;
}
uint8_t *image_decode(const uint8_t *data,size_t size,unsigned *width,unsigned *height) {
    int w,h,n;
    if (size>1u<<28) return NULL;
    uint8_t *p=stbi_load_from_memory(data,(int)size,&w,&h,&n,4);
    if (p) { *width=(unsigned)w; *height=(unsigned)h; }
    return p;
}
void image_free(uint8_t *p) { stbi_image_free(p); }
