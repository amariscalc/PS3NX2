// SPDX-License-Identifier: Unlicense
// Adapted from amariscalc/NUPlay 5799a74, source/v29/{inspector_hybrid.c,intro.h}.
// Font and icon data: see docs/aurora/.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "font_ui.h"
#include "aurora.h"
#define AURORA_AUTHOR "@amariscalc"
#define MARK_SIZE .2266f
static int using_gpu;
static double clock_now;
static double now(void){return clock_now;}
#define W 1920
#define H 1080
#define UI_SCALE 1.5f
#define LOG_W 1280
#define LOG_H 720
#define C(r,g,b) ((uint32_t)(r)|((uint32_t)(g)<<8)|((uint32_t)(b)<<16)|0xff000000u)
/* Aurora palette */
#define WHITE       C(246,248,251)
#define MUTED       C(179,191,208)
#define QUIET       C(134,150,174)
#define CYAN        C(104,226,255)
#define ACCENT      C(104,226,255)
#define GREEN       C(106,232,186)
#define RED         C(255,146,160)
static uint32_t *screen,*bg;
static unsigned char *glyphs[FONTS],*icons[2],*wordmark_px;
static uint32_t mix(uint32_t a,uint32_t b,unsigned t){unsigned q=255-t;
 return (((a&255)*q+(b&255)*t)/255)|((((a>>8)&255)*q+((b>>8)&255)*t)/255)<<8|((((a>>16)&255)*q+((b>>16)&255)*t)/255)<<16|(((a>>24)*q+(b>>24)*t)/255)<<24;}
static int sp(float x){return (int)floorf(x*UI_SCALE+0.5f);}
static unsigned coverage(float v){return (unsigned)(255.f*fminf(1.f,fmaxf(0.f,v))+0.5f);}
static void pixel_hd(int x,int y,uint32_t color,unsigned alpha){if(alpha&&(unsigned)x<W&&(unsigned)y<H){uint32_t *p=screen+y*W+x;color|=0xff000000u;*p=alpha>=255?color:mix(*p,color,alpha);}}
static void rect(int x,int y,int w,int h,uint32_t color,unsigned alpha){for(int j=sp(y);j<sp(y+h);j++)for(int i=sp(x);i<sp(x+w);i++)pixel_hd(i,j,color,alpha);}
/* how far a pixel is outside (> 0) a box with round corners; every measure in screen pixels */
static float box_far(float px,float py,float x,float y,float w,float h,float r){
 float dx=fabsf(px-x-w/2)-w/2+r,dy=fabsf(py-y-h/2)-h/2+r;
 if(dx>0&&dy>0)return sqrtf(dx*dx+dy*dy)-r;
 return fmaxf(dx,dy)-r;}
enum {BOX_FILL,BOX_LINE,BOX_GLOW};
/* `size`: how thick the line is (inwards), or how far the glow reaches (outwards) */
static void box(int kind,float x,float y,float w,float h,float r,float size,uint32_t color,unsigned alpha){
 x*=UI_SCALE;y*=UI_SCALE;w*=UI_SCALE;h*=UI_SCALE;r*=UI_SCALE;size*=UI_SCALE;
 float out=kind==BOX_GLOW?size:1;
 for(int j=(int)floorf(y-out);j<y+h+out;j++)for(int i=(int)floorf(x-out);i<x+w+out;i++){
  float d=box_far(i+.5f,j+.5f,x,y,w,h,r);unsigned a;
  if(kind==BOX_GLOW){if(d<=0||d>=size)continue;float g=1-d/size;a=(unsigned)(alpha*g*g*g);}
  else{a=coverage(.5f-d);if(kind==BOX_LINE)a-=coverage(.5f-d-size);a=a*alpha/255;}
  pixel_hd(i,j,color,a);}}
/* the soft fill of what is chosen, and of plain areas */
static void soft(float x,float y,float w,float h,float r,int on){box(BOX_FILL,x,y,w,h,r,0,C(170,215,255),on?34:15);}
/* Decode one Unicode scalar, never one question mark per UTF-8 byte. */
static uint32_t utf8_next(const char **s){const unsigned char *p=(const unsigned char*)*s;unsigned a=*p;if(!a)return 0;*s+=1;if(a<128)return a;unsigned n;uint32_t c,min;
 if(a>=0xc2&&a<=0xdf){n=1;c=a&31;min=0x80;}else if(a>=0xe0&&a<=0xef){n=2;c=a&15;min=0x800;}else if(a>=0xf0&&a<=0xf4){n=3;c=a&7;min=0x10000;}else return 0xfffd;
 for(unsigned i=0;i<n;i++){unsigned b=p[i+1];if(!b||(b&0xc0)!=0x80)return 0xfffd;c=(c<<6)|(b&63);}*s+=n;
 return c<min||c>0x10ffff||(c>=0xd800&&c<=0xdfff)?0xfffd:c;}
/* characters the font doesn't have, drawn as the nearest it has (a game's name with a full-width colon, curly quotes, dashes) */
static uint32_t glyph_near(uint32_t c){if(c>=0xFF01&&c<=0xFF5E)return c-0xFEE0;
 if(c==0x3000||c==0xA0||(c>=0x2000&&c<=0x200A)||c==0x202F)return ' ';
 if(c==0xA789||c==0x02D0||c==0x2236||c==0xFE13||c==0xFE55)return ':';  /* (colons a game's name may have: "Fire Emblem\uA789 Fortune's Weave") */
 if(c>=0x2010&&c<=0x2012)return '-';
 if(c==0x3001)return ',';
 if(c==0x3002)return '.';
 if(c==0x2018||c==0x2019)return '\'';
 if(c==0x201C||c==0x201D)return '"';
 if(c==0x2013||c==0x2014)return '-';
 if(c==0x2122)return 0;
 return c;}
static unsigned glyph_index(const char **s){uint32_t c=utf8_next(s);const char *next=*s;uint32_t mark=utf8_next(&next);
 for(size_t i=0;i<sizeof(glyph_compose)/sizeof(*glyph_compose);i+=3)if(glyph_compose[i]==c&&glyph_compose[i+1]==mark){c=glyph_compose[i+2];*s=next;break;}
 for(int pass=0;pass<2;pass++){unsigned lo=0,hi=GLYPH_COUNT;while(lo<hi){unsigned mid=lo+(hi-lo)/2;if(glyph_codes[mid]<c)lo=mid+1;else hi=mid;}if(lo<GLYPH_COUNT&&glyph_codes[lo]==c)return lo;uint32_t d=glyph_near(c);if(d==c)break;c=d?d:' ';}
 return GLYPH_COUNT-1;}
static int textwidth(const char *s,int f){int n=0;while(*s)n+=ui_font[f].adv[glyph_index(&s)];return (n*2+2)/3;}
static unsigned text_alpha=255; /* (the opening fades its texts) */
static void glyph_draw(int f,unsigned idx,int px,int py,int limit,uint32_t color){const UiFont *u=&ui_font[f];
 const unsigned char *g=glyphs[f]+(size_t)idx*u->w*u->h;px-=u->left;
 for(int j=0;j<u->h;j++)for(int i=0;i<u->w&&px+i<limit;i++)if(g[j*u->w+i])pixel_hd(px+i,py+j,color,g[j*u->w+i]*text_alpha/255);}
/* `y` is the middle of the capitals. A text that does not fit ends in "..." */
static void text(int x,int y,int maxw,const char *s,int f,uint32_t color){const unsigned char *adv=ui_font[f].adv;int px=sp(x),py=(int)(sp(y)-ui_font[f].middle+.5f),limit=sp(x+maxw),cut=0;
 if(textwidth(s,f)>maxw){const char *dot=".";cut=limit-3*adv[glyph_index(&dot)];if(cut<=px)cut=0;}
 while(*s){if(cut){const char *next=s;if(px+adv[glyph_index(&next)]>cut){s="...";cut=0;}}unsigned idx=glyph_index(&s);int step=adv[idx];if(px+step>limit+1)break;glyph_draw(f,idx,px,py,limit+step,color);px+=step;}}
static void text_right(int x,int y,int maxw,const char *s,int f,uint32_t color){int w=textwidth(s,f);if(w>maxw)w=maxw;text(x-w,y,w,s,f,color);}
static void text_mid(int x,int y,int w,const char *s,int f,uint32_t color){int n=textwidth(s,f);if(n>w)n=w;text(x+(w-n)/2,y,n,s,f,color);}
/* a small line icon (24 x 24), or a big one (64 x 64) */
static void icon(int n,int big,int x,int y,uint32_t color,unsigned alpha){int side=big?ICON_BIG:ICON;const unsigned char *g=icons[big]+(size_t)n*side*side;
 for(int j=0;j<side;j++)for(int i=0;i<side;i++)if(g[j*side+i])pixel_hd(sp(x)+i,sp(y)+j,color,g[j*side+i]*alpha/255);}
/* AURORA, in the colours of the lights */
static void wordmark(int x,int y){static const uint32_t c[3]={C(79,227,193),C(104,226,255),C(169,139,255)};
 for(int i=0;i<WORDMARK_W;i++){int t=i*510/(WORDMARK_W-1);uint32_t color=t<=255?mix(c[0],c[1],(unsigned)t):mix(c[1],c[2],(unsigned)(t-255));
  for(int j=0;j<WORDMARK_H;j++){unsigned a=wordmark_px[j*WORDMARK_W+i];if(a)pixel_hd(sp(x)+i,sp(y)+j,color,a*text_alpha/255);}}}
static float ease(double t,double from,double to){float v=(float)fmin(fmax((t-from)/(to-from),0),1);return v*v*(3-2*v);}
static float line_squared(float px,float py,float ax,float ay,float bx,float by){
 float dx=bx-ax,dy=by-ay,n=dx*dx+dy*dy,u=n>0?((px-ax)*dx+(py-ay)*dy)/n:0;u=u<0?0:u>1?1:u;dx=px-ax-u*dx;dy=py-ay-u*dy;return dx*dx+dy*dy;}
/* the P of the logo, with its glow: its box's corner, its size (1: 128 x 144) and how much of it is drawn, up to 1 */
static void mark(float x0,float y0,float size,float part){
 static const float at[7][2]={{18,134},{18,10},{88,10},{111,30},{111,65},{88,84},{18,84}};float pt[7][2];
 for(int i=0;i<7;i++){pt[i][0]=x0+at[i][0]*size;pt[i][1]=y0+at[i][1]*size;}
 float len[6],total=0;for(int i=0;i<6;i++){len[i]=hypotf(pt[i+1][0]-pt[i][0],pt[i+1][1]-pt[i][1]);total+=len[i];}
 float left=total*part,end[6][2],glow=fmaxf(46*size,13),half=fmaxf(7*size,1.5f),spark=26*size;int n=0;
 for(;n<6&&left>0;n++){float u=fminf(left/len[n],1);for(int c=0;c<2;c++)end[n][c]=pt[n][c]+(pt[n+1][c]-pt[n][c])*u;left-=len[n];}
 if(!n)return;
 float hx=end[n-1][0],hy=end[n-1][1];int head=part<1;
 for(int j=sp(y0-glow);j<sp(y0+144*size+glow);j++)for(int i=sp(x0-glow);i<sp(x0+128*size+glow);i++){
  float x=(i+.5f)/UI_SCALE,y=(j+.5f)/UI_SCALE,d=1e9f;
  for(int k=0;k<n;k++){
   float q=line_squared(x,y,pt[k][0],pt[k][1],end[k][0],end[k][1]);
   if(q<d)d=q;
  }
  d=sqrtf(d);
  float r=head?hypotf(x-hx,y-hy):99;if(d>=glow&&r>=spark)continue;
  float g=fmaxf(0,1-d/glow);if(d>half)pixel_hd(i,j,ACCENT,(unsigned)(g*g*g*105));
  unsigned core=coverage((half-d)*UI_SCALE+.5f);if(core)pixel_hd(i,j,mix(ACCENT,WHITE,(unsigned)(fmaxf(0,1-d/half)*190)),core);
  if(r<spark){float s=1-r/spark;pixel_hd(i,j,WHITE,(unsigned)(s*s*255));}
 }
}
/* ---- the northern lights ---- */
#define SKY_W 160
#define SKY_H 90
#define SKY_REST 5.6   /* the moment of the still sky, and where the moving one starts without the opening */
enum {TINT_GAMES,TINT_EMUS,TINT_MOVE,TINT_SET,TINT_MEDIA};
static double sky_base=SKY_REST,sky_from,tint_at=-9;static int tint_to;
static float tint_was[3][3]={{40,214,190},{104,226,255},{150,112,255}};
/* each section has its own colours, and they change slowly */
static void sky_tint(float out[3][3]){
 static const float tint[5][3][3]={{{40,214,190},{104,226,255},{150,112,255}},{{150,112,255},{196,120,255},{86,150,255}},{{60,232,150},{40,214,190},{104,226,255}},{{86,150,255},{104,170,255},{150,112,255}},{{255,96,150},{214,104,255},{104,170,255}}};
 float v=ease(now()-tint_at,0,.9);for(int k=0;k<3;k++)for(int c=0;c<3;c++)out[k][c]=tint_was[k][c]*(1-v)+tint[tint_to][k][c]*v;}
/* worked out small; it is drawn smoothly over the whole screen */
static float sky_px[SKY_H][SKY_W+1][3];
static void sky_draw(double t,float light){
 float tint[3][3];sky_tint(tint);
 for(int y=0;y<SKY_H;y++)for(int x=0;x<=SKY_W;x++){float v=(float)y/SKY_H;sky_px[y][x][0]=6+8*v;sky_px[y][x][1]=11+11*v;sky_px[y][x][2]=22+16*v;}
 for(int k=0;k<3;k++)for(int x=0;x<=SKY_W;x++){
  float u=(float)x/SKY_W,p=(float)t*(.55f+.17f*k)+k*2.1f;
  float low=SKY_H*(.50f-.09f*k+.085f*sinf(u*5.2f+p)+.045f*sinf(u*11.f-p*1.4f));  /* the curtain's lower edge */
  float ray=.62f+.38f*sinf(u*(34+9*k)+p*2.2f+3*sinf(u*7+p));
  float power=light*ray*(.55f+.45f*sinf(u*3.1f-p*.7f+k))*.62f;if(power<=0)continue;
  float tall=SKY_H*(.26f+.07f*sinf(u*4+p));
  /* from its edge up it fades slowly, and down at once: each step is a product, with no exponential of its own */
  int edge=(int)fminf(fmaxf(ceilf(low),0),SKY_H);float up=expf(-1.9f/tall),down=expf(-1/2.6f);
  float a=power*expf(-(low-(edge-1))/tall*1.9f);for(int y=edge-1;y>=0;y--,a*=up)for(int c=0;c<3;c++)sky_px[y][x][c]+=tint[k][c]*a;
  a=power*expf((low-edge)/2.6f);for(int y=edge;y<SKY_H&&a>.002f;y++,a*=down)for(int c=0;c<3;c++)sky_px[y][x][c]+=tint[k][c]*a;
 }
}
/* the same sky over `out`, for a console without the GPU; `veil` (0 to 1) darkens it so that the letters read well */
static void sky_paint(uint32_t *out,float veil){
 for(int j=0;j+1<H;j+=2){  /* two rows at once: nothing in the sky is that sharp */
  float fy=(float)j*(SKY_H-1)/H;int iy=(int)fy;float v=fy-iy;int row[SKY_W+1][3];static const float dark[3]={6,11,22};
  for(int x=0;x<=SKY_W;x++){float d=veil*(.12f+.38f*fmaxf(0,1-x/(.3f*SKY_W)));
   for(int c=0;c<3;c++)row[x][c]=(int)((fminf(sky_px[iy][x][c]*(1-v)+sky_px[iy+1][x][c]*v,247)*(1-d)+dark[c]*d)*256);}
  uint32_t *start=out+(size_t)j*W,*to=start;enum {CELL=W/SKY_W};
  for(int x=0;x<SKY_W;x++){
   int r=row[x][0],g=row[x][1],b=row[x][2],dr=(row[x+1][0]-r)/CELL,dg=(row[x+1][1]-g)/CELL,db=(row[x+1][2]-b)/CELL;
   for(int i=0;i<CELL;i++,r+=dr,g+=dg,b+=db){int grain=((i*5+j*3)&7)*32;  /* (hides the steps of a dark gradient) */
    *to++=C((r+grain)>>8,(g+grain)>>8,(b+grain)>>8);}
  }
  memcpy(start+W,start,(size_t)W*4);
 }
}
static unsigned char *unpack(const unsigned char *runs,size_t len,size_t size){
 unsigned char *p=malloc(size);size_t n=0;if(!p)return NULL;
 for(size_t i=0;i+1<len;i+=2){if(runs[i]>size-n){free(p);return NULL;}memset(p+n,runs[i+1],runs[i]);n+=runs[i];}
 if(n!=size){free(p);return NULL;}
 return p;}
static int graphics_init(void){
 screen=malloc((size_t)W*H*4);bg=malloc((size_t)W*H*4);if(!screen||!bg)return 0;
 for(int f=0;f<FONTS;f++)if(!(glyphs[f]=unpack(ui_font[f].rle,ui_font[f].len,(size_t)GLYPH_COUNT*ui_font[f].w*ui_font[f].h)))return 0;
 icons[0]=unpack(ui_icons_rle,sizeof(ui_icons_rle),ICONS*ICON*ICON);icons[1]=unpack(ui_icons_big_rle,sizeof(ui_icons_big_rle),ICONS*ICON_BIG*ICON_BIG);
 wordmark_px=unpack(ui_wordmark_rle,sizeof(ui_wordmark_rle),WORDMARK_W*WORDMARK_H);
 sky_from=now();
 return icons[0]&&icons[1]&&wordmark_px;}
/* The opening of PS3NX2: northern lights, the P of the logo drawn by a point of light, and the name; then the P goes to its corner
 * and the first screen appears over the same sky. Everything follows the clock, so a slow frame never makes it longer. Any button
 * or a touch skips it. */
#define INTRO_TIME 2.4
#define INTRO_FLY 0.8
#define INTRO_ALL 1.05  /* the flight, and the first screen appearing */
static float sky_light=.88f,sky_veil=1,ring_light=1;
static void intro_sky(double t,float light,float veil,uint32_t *out){
 sky_base=t+3;sky_from=now();sky_light=light;sky_veil=veil;
 if(using_gpu)memset(out,0,(size_t)W*H*4);else{sky_draw(sky_base,light);sky_paint(out,veil);}}
/* a text, letter by letter; `t` starts at its first one */
static void intro_text(int y,const char *s,int font,int gap,uint32_t color,double t,double each,float light){
 int width=-gap;char one[8];
 for(const char *q=s;*q;){const char *a=q;glyph_index(&q);snprintf(one,sizeof(one),"%.*s",(int)(q-a),a);width+=textwidth(one,font)+gap;}
 int x=(LOG_W-width)/2;
 for(int k=0;*s;k++){
  const char *a=s;glyph_index(&s);snprintf(one,sizeof(one),"%.*s",(int)(s-a),a);
  float v=ease(t,k*each,k*each+.35);text_alpha=(unsigned)(255*v*light);
  if(text_alpha)text(x,y+(int)((1-v)*14),200,one,font,color);
  x+=textwidth(one,font)+gap;}
 text_alpha=255;
}
static void intro_logo(double t,float light){
 intro_text(424,"PS3NX2",F_TITLE,3,WHITE,t-1.0,.06,light);
 text_alpha=(unsigned)(255*ease(t,1.25,1.7)*light);if(text_alpha)wordmark((LOG_W-WORDMARK_W*2/3)/2,466);
 text_alpha=(unsigned)(255*ease(t,1.5,1.9)*light);if(text_alpha)text_mid(0,640,LOG_W,AURORA_AUTHOR,F_TEXT,MUTED);
 text_alpha=255;
}
static void intro_draw(double t){intro_sky(t,ease(t,0,.9),0,screen);mark(576,218,1,ease(t,.25,1.2));intro_logo(t,1);}
/* `u` seconds after the opening's time `t`: `to` is the first screen, without its logo, and `sky` what was behind (no GPU) */
// Independent byte lanes allow SIMD without changing integer rounding.
static void fade(unsigned char *restrict dst,const unsigned char *src,
                 const unsigned char *target,unsigned a) {
 // At most 65025 per channel. Keep the blend in 16-bit SIMD lanes.
 const uint8_t weight=(uint8_t)a, other=(uint8_t)(255-a);
 for(size_t i=0;i<(size_t)W*H*4;i++) {
  uint16_t sum=(uint16_t)(src[i]*other+target[i]*weight);
  dst[i]=(uint8_t)(sum/255u);
 }
}
static void intro_fly(double t,double u,const uint32_t *to,const uint32_t *sky){
 float f=ease(u,0,INTRO_FLY),in=ease(u,.45,INTRO_ALL),end=ease(u,.7,INTRO_ALL);unsigned a=(unsigned)(in*255);
 if(using_gpu){intro_sky(t+u*.7,1-.12f*f,f,screen);}
 ring_light=in;
 if(!a && sky)memcpy(screen,sky,(size_t)W*H*4);
 else if(a==255)memcpy(screen,to,(size_t)W*H*4);
 else fade((unsigned char*)screen,(const unsigned char*)sky,(const unsigned char*)to,a);
 intro_logo(9,1-ease(u,0,.25));
 mark(576+(48-576)*f,218+(40-218)*f,1+(MARK_SIZE-1)*f,1);
 text_alpha=(unsigned)(255*end);if(text_alpha){text(90,57,180,"PS3NX2",F_HEAD,WHITE);wordmark(48,83);}text_alpha=255;
}


static uint32_t *landing;
// The launch loop freezes input until the transition ends or is skipped.
static int sky_ready, menu_ready;
#define FRAME_BYTES ((size_t)W*H*sizeof(uint32_t))
int aurora_init(void) {
    if (!graphics_init()) { aurora_free(); return 0; }
    sky_ready=menu_ready=0;
    landing=malloc(FRAME_BYTES);
    return 1;
}
void aurora_free(void) {
    free(screen); free(bg); free(landing);
    for(int f=0;f<FONTS;f++) { free(glyphs[f]); glyphs[f]=NULL; }
    free(icons[0]); free(icons[1]); free(wordmark_px);
    icons[0]=icons[1]=wordmark_px=NULL;
    screen=bg=landing=NULL;
}

static void card(int x,int y,int i,int active,const char *label,const char *hint,int symbol) {
    static const uint32_t colors[]={CYAN,C(177,149,255),GREEN};
    uint32_t accent=colors[i%3];
    if(active) box(BOX_GLOW,x,y,282,239,24,20,accent,112);
    box(BOX_FILL,x,y,282,239,24,0,C(10,21,41),218);
    box(BOX_FILL,x,y,282,239,24,0,accent,active?32:10);
    box(BOX_LINE,x,y,282,239,24,active?3:1,active?accent:WHITE,active?255:45);
    if(symbol>=0) icon(symbol,1,x+26,y+30,accent,255);
    text_right(x+256,y+44,140,hint,F_SMALLBOLD,accent);
    text(x+24,y+151,232,label,F_HEAD,WHITE);
    text(x+24,y+200,235,!strcmp(hint,"FICHA") ? "Solo ficha" : active?"A   Ejecutar":"Disponible",F_BODY,active?accent:MUTED);
}

static void menu(const Aurora *ui,int logo) {
    const char *sections[]={"Biblioteca","Diagnóstico","Gráficos"};
    const char *titles[]={"Biblioteca","Pruebas del núcleo","Drako3D"};
    int symbols[]={I_HOME,I_EMU,I_SET};
    if(logo) { mark(48,40,MARK_SIZE,1); text(90,57,180,"PS3NX2",F_HEAD,WHITE); wordmark(48,83); }
    for(unsigned i=0;i<3;i++) {
        int y=186+(int)i*60;
        if(ui->tab==i) soft(32,y-23,230,46,15,1);
        icon(symbols[i],0,48,y-12,ui->tab==i?ACCENT:MUTED,255);
        text(86,y,170,sections[i],F_BOLD,ui->tab==i?WHITE:MUTED);
    }
    text(48,584,220,"@amariscalc",F_BOLD,WHITE);
    text(48,614,224,PS3NX2_VERSION,F_TEXT,MUTED);
    text(310,68,580,titles[ui->tab],F_TITLE,WHITE);
    text_right(1220,66,330,"PLAYSTATION  3    /    PPU",F_SMALLBOLD,CYAN);
    if(ui->tab==0) {
        char label[192];
        const Title *sel=&ui->titles[ui->selected];
        snprintf(label,sizeof label,"%u / %u     %s    %s    %s",ui->count?ui->selected+1:0,ui->count,sel->id,sel->version,sel->category);
        text(312,119,650,label,F_BODY,MUTED);
        text_right(1220,119,240,"-   Actualizar",F_TEXT,MUTED);
        unsigned first=ui->selected/3*3;
        for(unsigned i=first;i<first+3 && i<ui->count;i++) {
            const Title *t=ui->titles+i;
            int x=310+(i-first)*313;
            card(x,165,i,i==ui->selected,t->title,t->diagnostic[0]?(t->runnable?"ISO":"ISO INFO"):!t->runnable?"FICHA":*t->disc?"PS3":"PPC64",t->image?-1:I_PLAY);
            if(t->image) for(int j=0;j<COVER_H*3/2;j++) for(int k=0;k<COVER_W*3/2;k++) {
                const uint8_t *px=t->cover[j*2/3][k*2/3];
                pixel_hd(sp(x+24)+k,sp(192)+j,C(px[0],px[1],px[2]),px[3]);
            }
        }
        if(!ui->count) text(310,255,905,"Copia ELF o ISO en sdmc:/switch/PS3NX2/",F_HEAD,WHITE);
    } else if(ui->tab==1) {
        text(312,119,700,"Pruebas independientes",F_BODY,MUTED);
        const char *tests[]={"PPU","SPU","Cargador ELF"};
        for(unsigned i=0;i<3;i++) card(310+i*313,165,i,i==ui->test,tests[i],"TEST",I_EMU);
    } else {
        text(312,119,850,"La prueba se ejecuta al volver a abrir PS3NX2.",F_BODY,MUTED);
#ifdef PS3NX2_DRAKO3D
#ifdef PS3NX2_SHADERS
        const char *display="Triángulo";
#else
        const char *display="Barras";
#endif
        card(310,165,0,ui->test==0,display,"R",I_PLAY);
        card(623,165,1,ui->test==1,"Copia 64 KiB","Y",I_MOVE);
        text(935,250,283,"Última copia GPU",F_BOLD,WHITE);
        text(935,290,283,ui->gpu,F_BODY,CYAN);
#else
        text(310,235,900,"Drako3D desactivado",F_HEAD,MUTED);
#endif
    }
    soft(310,445,908,171,20,0);
    text(338,478,840,"ACTIVIDAD",F_SMALLBOLD,CYAN);
    for(int j=0;j<3;j++) text(338,517+j*33,846,ui->result[j],j?F_TEXT:F_BOLD,j?MUTED:WHITE);
    rect(42,650,1180,1,WHITE,38);
    text(48,684,800,"Arriba / abajo   Sección      Izq. / der.   Seleccionar      A   Ejecutar",F_TEXT,MUTED);
    text_right(1220,684,380,"B   Sistema      +   Salir",F_BOLD,WHITE);
}

const uint32_t *aurora_render(const Aurora *ui,double elapsed) {
    clock_now=elapsed;
    if(elapsed<INTRO_TIME) { intro_draw(elapsed); return screen; }
    if(landing && elapsed<INTRO_TIME+INTRO_ALL) {
        if(!sky_ready) {
            intro_sky(INTRO_TIME,1,0,bg);
            sky_ready=1;
        }
        // Split the two passes across frames during the opaque sky phase.
        if(!menu_ready && elapsed>INTRO_TIME) {
            uint32_t *frame=screen;
            screen=landing;
            sky_paint(screen,1);
            menu(ui,0);
            screen=frame;
            menu_ready=1;
        }
        intro_fly(INTRO_TIME,elapsed-INTRO_TIME,landing,bg);
    } else {
        free(landing); landing=NULL;
        sky_draw(SKY_REST,.88f);
        sky_paint(screen,1);
        menu(ui,1);
    }
    return screen;
}
