// SPDX-License-Identifier: Unlicense
// Adapted from amariscalc/NUPlay 5799a74, source/v29/{inspector_hybrid.c,intro.h}.
// Font and icon data: see docs/aurora/.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include <time.h>
#include "font_ui.h"
#include "aurora.h"
#include "loader.h"
#include "report.h"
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

// ---- Sections. Coordinates are those of a 1280 x 720 screen.
enum { LEFT=310, RIGHT=1218, GRID_X=214+13, GRID_Y=168, GRID_TOP=150, ROW=42, ROWS=7, SET_ROW=38, SET_ROWS=10, SET_TOP=146 };
const char *const aurora_tests[TESTS]={"PPU y codificación","SPU: memoria local y canales","Cargador ELF","Plataforma","Copia GPU de 64 KiB","Presentación GPU","Caché de shaders"};
static const char *const sections[TABS]={"Biblioteca","Demos","Ajustes","Informe","Pruebas","Créditos"};
static int demo(const Title *t) { return !t->disc[0] && !t->diagnostic[0]; }
unsigned aurora_titles(const Aurora *ui,unsigned tab,unsigned out[CATALOG_MAX]) {
    unsigned all[CATALOG_MAX],n=0,count=tab<=TAB_DEMOS?library_order(ui->titles,ui->record,ui->count,ui->sort,ui->favorites,ui->search,all):0;
    for (unsigned i=0;i<count;i++) if (demo(ui->titles+all[i])==(tab==TAB_DEMOS)) out[n++]=all[i];
    return n;
}
int aurora_selected(const Aurora *ui) {
    unsigned at[CATALOG_MAX],n=aurora_titles(ui,ui->tab,at);
    return ui->tab<=TAB_DEMOS && ui->item[ui->tab]<n?(int)at[ui->item[ui->tab]]:-1;
}
unsigned aurora_items(const Aurora *ui) {
    unsigned at[CATALOG_MAX];
    switch (ui->tab) {
    case TAB_GAMES: case TAB_DEMOS: return aurora_titles(ui,ui->tab,at);
    case TAB_SETTINGS: return SET_COUNT+12;
    case TAB_REPORT: return REPORT_PAGES;
    case TAB_TESTS: return TESTS;
    default: return 0;
    }
}
static const char *stage_name(const Record *r,uint32_t *color) {
    static const uint32_t colors[]={QUIET,RED,C(255,206,120),C(255,206,120),CYAN,GREEN,GREEN};
    *color=r->mark?GREEN:colors[r->stage<7?r->stage:0];
    return record_state(r);
}
static void cover(const Title *t,int x,int y,int w,int h) { // logical size
    for (int j=0;j<sp(h);j++) for (int k=0;k<sp(w);k++) {
        const uint8_t *px=t->cover[j*COVER_H/sp(h)][k*COVER_W/sp(w)];
        pixel_hd(sp(x)+k,sp(y)+j,C(px[0],px[1],px[2]),px[3]);
    }
}
static const char *kind(const Title *t) { return t->diagnostic[0]?(t->runnable?"ISO":"ISO INFO"):!t->runnable?"FICHA":*t->disc?"DISCO":"ELF"; }
static void library(const Aurora *ui) {
    unsigned at[CATALOG_MAX],n=aurora_titles(ui,ui->tab,at),sel=ui->item[ui->tab];
    if (!n) {
        if (ui->favorites || ui->search[0]) { text(LEFT,235,905,"Ningún título coincide con la búsqueda o los favoritos.",F_HEAD,WHITE); return; }
        text(LEFT,235,905,ui->tab==TAB_GAMES?"Copia tus juegos en sdmc:/switch/PS3NX2/games/":"No hay programas ELF en sdmc:/switch/PS3NX2/",F_HEAD,WHITE);
        text(LEFT,275,905,"ISO descifrada, carpeta con PS3_GAME o ejecutable ELF sin cifrar.",F_BODY,MUTED);
        return;
    }
    if (sel>=n) sel=n-1;
    if (ui->list) {
        unsigned first=sel<ROWS/2?0:sel-ROWS/2; if (first+ROWS>n) first=n>ROWS?n-ROWS:0;
        for (unsigned i=first;i<first+ROWS && i<n;i++) {
            const Title *t=ui->titles+at[i]; int y=GRID_TOP+(int)(i-first)*ROW; uint32_t color; const char *state=stage_name(ui->record+at[i],&color);
            if (i==sel) { soft(LEFT,y,RIGHT-LEFT,ROW-4,12,1); box(BOX_LINE,LEFT,y,RIGHT-LEFT,ROW-4,12,2,ACCENT,220); }
            if (t->image) cover(t,LEFT+10,y+3,57,32); else icon(I_PLAY,0,LEFT+26,y+11,MUTED,255);
            text(LEFT+82,y+19,450,t->title,F_BOLD,i==sel?WHITE:MUTED);
            if (ui->record[at[i]].favorite) box(BOX_FILL,LEFT+3,y+14,8,8,4,0,C(255,206,120),255);
            text(LEFT+545,y+19,110,t->id,F_TEXT,QUIET); text(LEFT+655,y+19,60,kind(t),F_TEXT,QUIET); text_right(RIGHT-14,y+19,190,state,F_TEXT,color);
        }
    } else {
        unsigned first=sel/8*8;
        for (unsigned i=first;i<first+8 && i<n;i++) {
            const Title *t=ui->titles+at[i]; int k=(int)(i-first),x=LEFT+k%4*GRID_X,y=GRID_TOP+k/4*GRID_Y,on=i==sel; uint32_t color; stage_name(ui->record+at[i],&color);
            if (on) box(BOX_GLOW,x,y,214,154,18,16,ACCENT,110);
            box(BOX_FILL,x,y,214,154,18,0,C(10,21,41),218); box(BOX_FILL,x,y,214,154,18,0,ACCENT,on?30:8); box(BOX_LINE,x,y,214,154,18,on?3:1,on?ACCENT:WHITE,on?255:40);
            if (t->image) cover(t,x+12,y+12,190,106-12); else icon(ui->tab==TAB_DEMOS?I_PLAY:I_HOME,1,x+75,y+22,on?ACCENT:MUTED,220);
            text(x+14,y+131,178,t->title,F_BOLD,on?WHITE:MUTED);
            box(BOX_FILL,x+194,y+126,9,9,4.5f,0,color,255);
            if (ui->record[at[i]].favorite) box(BOX_FILL,x+181,y+126,9,9,4.5f,0,C(255,206,120),255);
        }
    }
    char shown[160];
    snprintf(shown,sizeof shown,"%s%s%s%s%s%s   %u / %u","Orden: ",library_sorts[ui->sort%SORTS],ui->favorites?"   Favoritos":"",ui->search[0]?"   Busca: ":"",ui->search,"",sel+1,n);
    text_right(RIGHT,122,620,shown,F_TEXT,QUIET);
    const Title *t=ui->titles+at[sel]; char line[640]; uint32_t color; const char *state=stage_name(ui->record+at[sel],&color);
    soft(LEFT,500,RIGHT-LEFT,132,18,0);
    text(LEFT+24,526,600,t->title,F_HEAD,WHITE);
    text_right(RIGHT-24,526,260,state,F_BOLD,color);
    const Record *k=ui->record+at[sel];
    snprintf(line,sizeof line,"%s    versión %s    %s    %s",t->id[0]?t->id:"sin identificador",t->version[0]?t->version:"-",title_region(t)[0]?title_region(t):"-",kind(t));
    text(LEFT+24,558,860,line,F_BODY,MUTED);
    if (t->volume_bytes) snprintf(line,sizeof line,"%.2f GB    %.420s",(double)t->volume_bytes/1e9,t->diagnostic); else snprintf(line,sizeof line,"%.600s",t->diagnostic[0]?t->diagnostic:t->path);
    text(LEFT+24,584,560,line,F_TEXT,QUIET);
    if (k->runs) {
        time_t when=(time_t)k->last_run; struct tm *d=localtime(&when); char day[24]="-";
        if (d && k->last_run) strftime(day,sizeof day,"%d/%m/%Y",d);
        snprintf(line,sizeof line,"%u %s   %u:%02u h   %s",k->runs,k->runs==1?"vez":"veces",(unsigned)(k->seconds/3600),(unsigned)(k->seconds/60%60),day);
        text_right(RIGHT-24,558,330,line,F_TEXT,MUTED);
    }
    if (ui->save_folders) { snprintf(line,sizeof line,"%u partidas, %llu KiB",ui->save_folders,(ui->save_bytes+1023)/1024); text_right(RIGHT-24,584,330,line,F_TEXT,MUTED); }
    text(LEFT+24,611,860,ui->result[0],F_TEXT,CYAN);
}
static void options(const Aurora *ui) {
    const Settings *s=ui->editing?&ui->own:&ui->global;
    unsigned sel=ui->item[TAB_SETTINGS],n=SET_COUNT+12,first=sel<SET_ROWS/2?0:sel-SET_ROWS/2;
    if (first+SET_ROWS>n) first=n-SET_ROWS;
    for (unsigned i=first;i<first+SET_ROWS;i++) {
        int y=SET_TOP+(int)(i-first)*SET_ROW,on=i==sel;
        const char *label,*value; char name[48];
        if (i<SET_COUNT) { label=setting_info[i].label; value=settings_name(s,i); }
        else { snprintf(name,sizeof name,"Botón %s",setting_buttons[i-SET_COUNT]); label=name; value=s->value[SET_LAYOUT]==2?setting_buttons[s->map[i-SET_COUNT]]:"Según la disposición"; }
        if (on) { soft(LEFT,y,RIGHT-LEFT,SET_ROW-4,11,1); box(BOX_LINE,LEFT,y,RIGHT-LEFT,SET_ROW-4,11,2,ACCENT,220); }
        int changed=ui->editing && (i<SET_COUNT?ui->own.value[i]!=ui->global.value[i]:ui->own.map[i-SET_COUNT]!=ui->global.map[i-SET_COUNT]);
        text(LEFT+20,y+17,430,label,F_BOLD,on?WHITE:MUTED);
        text_right(RIGHT-42,y+17,380,value,F_BOLD,changed?GREEN:on?ACCENT:MUTED);
        if (on) { text_right(RIGHT-18,y+17,20,">",F_BOLD,ACCENT); }
    }
    soft(LEFT,546,RIGHT-LEFT,86,18,0);
    text(LEFT+24,572,860,sel<SET_COUNT?setting_info[sel].help[0]?setting_info[sel].help:setting_info[sel].label:"Botón de la consola que hace de este botón. Solo con la disposición personalizada",F_BODY,WHITE);
    text(LEFT+24,604,860,ui->editing?"Verde: distinto de los ajustes globales. Solo para este título.":"Para todos los títulos. Cada uno puede tener los suyos con Y en la biblioteca.",F_TEXT,MUTED);
}
static void fact(int x,int y,int w,const char *label,const char *value,uint32_t color) { text(x,y,w/2,label,F_TEXT,MUTED); text_right(x+w,y,w*2/3,value,F_BOLD,color); }
#define FACT(col,row,label,...) do { char v_[160]; snprintf(v_,sizeof v_,__VA_ARGS__); fact(LEFT+16+(col)*454,196+(row)*31,424,label,v_,WHITE); } while (0)
// One graph: the newest samples as columns, with its scale and the last and mean values.
static void graph(int x,int y,int w,int h,const PerfLog *p,size_t field,const char *label,const char *unit,float target,uint32_t color) {
    unsigned n=perf_size(p),columns=(unsigned)w-24,first=n>columns?n-columns:0;
    float top=target*1.2f; double sum=0;
    #define VALUE(i) (*(const float*)(const void*)((const char*)perf_at(p,(i))+field))
    for (unsigned i=first;i<n;i++) { float v=VALUE(i); if (v>top) top=v; sum+=v; }
    if (top<=0) top=1;
    soft(x,y,w,h,14,0);
    char v[64];
    text(x+12,y+17,w/2,label,F_TEXT,MUTED);
    if (n) { snprintf(v,sizeof v,"%.1f %s   media %.1f",(double)VALUE(n-1),unit,sum/(n-first)); text_right(x+w-12,y+17,w*2/3,v,F_BOLD,WHITE); }
    int base=y+h-8,room=h-38;
    for (unsigned i=first;i<n;i++) { int k=(int)(VALUE(i)/top*(float)room+.5f); if (k>0) { rect(x+12+(int)(i-first),base-k,1,k,color,110); rect(x+12+(int)(i-first),base-k,1,2,color,255); } }
    if (target>0) rect(x+12,base-(int)(target/top*(float)room),w-24,1,WHITE,70);
    #undef VALUE
}
static void performance(const Aurora *ui) {
    const PerfLog *p=&ui->perf; const GuestReport *r=ui->last;
    #define FIELD(name) offsetof(PerfSample,name)
    graph(LEFT,184,446,132,p,FIELD(fps),"Fotogramas por segundo","FPS",60,CYAN); graph(LEFT+458,184,446,132,p,FIELD(worst),"Peor fotograma","ms",16.7f,C(255,206,120));
    graph(LEFT,324,446,132,p,FIELD(ppu),"PPU","MIPS",0,ACCENT); graph(LEFT+458,324,446,132,p,FIELD(spu),"SPU","MIPS",0,GREEN);
    graph(LEFT,464,446,132,p,FIELD(rsx),"Hilo RSX ocupado","%",100,C(169,139,255)); graph(LEFT+458,464,446,132,p,FIELD(memory),"Memoria del invitado","MiB",0,C(255,140,170));
    if (r) {
        char v[240]; const GpuStats *g=r->gpu_stats;
        snprintf(v,sizeof v,"%s   %u regiones PPU   %u trabajos SPU en paralelo   %u trabajos SPURS   resolución %u %%   directos %llu, copiados %llu",r->graphics?r->graphics:"sin gráficos",r->jit_regions,r->spu_workers,r->jobs_finished,r->scale_now?r->scale_now:100,
            g?(unsigned long long)g->direct_frames:0ull,g?(unsigned long long)g->copied_frames:(unsigned long long)r->frames);
        text(LEFT+6,618,900,v,F_TEXT,MUTED);
    }
    #undef FIELD
}
static void report_view(const Aurora *ui) {
    static const char *pages[REPORT_PAGES]={"Resumen","Rendimiento","PPU","SPU","Hilos","Llamadas","Imports"};
    unsigned page=ui->item[TAB_REPORT]%REPORT_PAGES;
    for (unsigned i=0;i<REPORT_PAGES;i++) { int x=LEFT+(int)i*129; if (i==page) soft(x,140,123,32,12,1); text_mid(x,156,123,pages[i],F_BOLD,i==page?WHITE:MUTED); }
    const GuestReport *r=ui->last;
    if (!r) { text(LEFT+16,230,860,"Todavía no se ha ejecutado ningún título en esta sesión.",F_BODY,MUTED); return; }
    double sec=(double)r->elapsed_us/1e6;
    if (page==REPORT_PERFORMANCE) { performance(ui); return; }
    switch (page) {
    case 0:
        FACT(0,0,"Título","%.60s",ui->last_title?ui->last_title:""); FACT(0,1,"Motivo","%.60s",report_outcome(r,ui->last_error)); FACT(0,2,"Salida","%s %u",r->exited?"exit":"sin terminar",(unsigned)r->exit_code);
        FACT(0,3,"Instrucciones PPU","%llu",(unsigned long long)r->steps); FACT(0,4,"Traducidas a ARM64","%.1f %%",r->steps?100.*(double)r->native_steps/(double)r->steps:0.); FACT(0,5,"Instrucciones SPU","%llu",(unsigned long long)r->spu.steps);
        FACT(0,6,"Traducidas a ARM64","%.1f %%",r->spu.steps?100.*(double)r->spu.native_steps/(double)r->spu.steps:0.); FACT(0,7,"Tiempo","%.1f s",sec); FACT(0,8,"PPU / SPU","%.1f / %.1f MIPS",sec>.05?(double)r->steps/1e6/sec:0.,sec>.05?(double)r->spu.steps/1e6/sec:0.);
        FACT(1,0,"Gráficos","%s",r->graphics?r->graphics:"no usados"); FACT(1,1,"Fotogramas","%u  %u x %u",r->frames,r->width,r->height); FACT(1,2,"Llamadas de dibujo","%llu",(unsigned long long)r->rsx.draws);
        FACT(1,3,"Triángulos","%u",r->triangles); FACT(1,4,"Programas RSX","%u vértice, %u fragmento",r->rsx.vertex_compiles,r->rsx.fragment_compiles); FACT(1,5,"Audio","%u bloques, %u perdidos",r->audio_blocks,r->audio_underruns);
        FACT(1,6,"Memoria","%u MiB, máximo %llu MiB",r->arena_size>>20,(unsigned long long)(r->peak_bytes>>20)); FACT(1,7,"Archivos","%u abiertos, %u KiB",r->opens,r->bytes>>10); FACT(1,8,"RSX","%.60s",r->rsx_error[0]?r->rsx_error:"sin errores");
        break;
    case 2: {
        for (unsigned i=0;i<32;i++) { char n[16],v[32]; snprintf(n,sizeof n,"r%u",i); snprintf(v,sizeof v,"%016llX",(unsigned long long)r->gpr[i]); int x=LEFT+16+(int)(i%4)*226,y=196+(int)(i/4)*31; text(x,y,40,n,F_TEXT,MUTED); text(x+38,y,176,v,F_TEXT,WHITE); }
        FACT(0,8,"PC / LR","%08X / %08X",(unsigned)r->pc,(unsigned)r->lr); FACT(1,8,"CTR / CR","%08X / %08X",(unsigned)r->ctr,(unsigned)r->cr); FACT(0,9,"Instrucción","%08X",(unsigned)r->opcode); FACT(1,9,"Motor","%s",r->jit_backend?r->jit_backend:"");
        FACT(0,10,"Bloques traducidos","%u de %llu",r->jit_blocks,(unsigned long long)r->blocks); FACT(1,10,"Operaciones nativas / interpretadas","%u / %u",r->jit_inlined,r->jit_called);
        break;
    }
    case 3:
        FACT(0,0,"Grupos / hilos","%u / %u",r->spu_groups,r->spu_threads); FACT(1,0,"DMA / atómicas","%u / %u",r->spu.dma_commands,r->spu.atomics); FACT(0,1,"GET / PUT","%u / %u KiB",(unsigned)r->spu.get_bytes>>10,(unsigned)r->spu.put_bytes>>10); FACT(1,1,"SPURS","%u tareas, %u cambios",r->spurs_finished,r->spurs_dispatches);
        FACT(0,2,"PC / instrucción","%05X / %08X",(unsigned)r->spu.pc,(unsigned)r->spu.opcode); FACT(1,2,"Error","%.50s",r->spu_error?r->spu_error:"ninguno");
        for (unsigned i=0;i<16;i++) { char n[16],v[48]; const uint32_t *q=r->spu_registers[i]; snprintf(n,sizeof n,"s%u",i); snprintf(v,sizeof v,"%08X %08X %08X %08X",(unsigned)q[0],(unsigned)q[1],(unsigned)q[2],(unsigned)q[3]); int x=LEFT+16+(int)(i%2)*454,y=304+(int)(i/2)*31; text(x,y,40,n,F_TEXT,MUTED); text(x+40,y,390,v,F_TEXT,WHITE); }
        break;
    case 4: {
        static const char *states[]={"libre","creado","listo","esperando","terminado"};
        for (unsigned i=0;i<r->threads_alive && i<13;i++) { char v[160]; snprintf(v,sizeof v,"%08X      %s      PC %08X      LR %08X      espera %08X      prioridad %d",(unsigned)r->thread_state[i].id,states[(unsigned)r->thread_state[i].state<5?r->thread_state[i].state:0],(unsigned)r->thread_state[i].pc,(unsigned)r->thread_state[i].lr,(unsigned)r->thread_state[i].blocked,r->thread_state[i].priority); text(LEFT+16,196+(int)i*31,870,v,F_TEXT,i?MUTED:WHITE); }
        break;
    }
    case 5: {
        unsigned n=r->calls<13?(unsigned)r->calls:13;
        for (unsigned i=0;i<n;i++) { const GuestCall *t=r->trace+(r->calls-n+i)%TRACE; char v[200],own[24]; const char *name=t->id>=0x7000?hle_call_name(t->id):NULL; snprintf(own,sizeof own,"lv2 %u",(unsigned)t->id);
            text(LEFT+16,196+(int)i*31,330,name?name:own,F_BOLD,WHITE); snprintf(v,sizeof v,"%08X  %08X  %08X    ->  %08X",(unsigned)t->arg[0],(unsigned)t->arg[1],(unsigned)t->arg[2],(unsigned)t->result); text(LEFT+360,196+(int)i*31,520,v,F_TEXT,MUTED); }
        break;
    }
    default:
        FACT(0,0,"Imports / resueltos","%u / %u",r->imports,r->hle_imports); FACT(1,0,"Sin implementación","%u",r->missing_count);
        for (unsigned i=0;i<r->missing_count && i<MISSING && i<24;i++) { const char *n=hle_name(r->missing[i].module,r->missing[i].nid); char v[120]; snprintf(v,sizeof v,"%s",n?n:""); if (!n) snprintf(v,sizeof v,"%s %08X",r->missing[i].module,(unsigned)r->missing[i].nid); text(LEFT+16+(int)(i%2)*454,232+(int)(i/2)*29,424,v,F_TEXT,MUTED); }
    }
}
static void tests_view(const Aurora *ui) {
    static const char *about[TESTS]={"Aritmética, saltos y vectores sobre la consola","Instrucciones generadas con el codificador de RPCS3","Un ELF mínimo hasta su salida","Punteros, memoria, reloj, hilos y JIT","Se ejecuta aislada al volver a abrir PS3NX2","Triángulo o barras al volver a abrir PS3NX2","Cuenta los compilados. Otra pulsación borra los pendientes"};
    for (unsigned i=0;i<TESTS;i++) {
        int y=GRID_TOP+(int)i*52,on=i==ui->item[TAB_TESTS];
        if (on) { soft(LEFT,y,RIGHT-LEFT,46,13,1); box(BOX_LINE,LEFT,y,RIGHT-LEFT,46,13,2,ACCENT,220); }
        icon(i<4?I_EMU:I_SET,0,LEFT+18,y+11,on?ACCENT:MUTED,255);
        text(LEFT+58,y+23,330,aurora_tests[i],F_BOLD,on?WHITE:MUTED); text(LEFT+400,y+23,500,i<4?about[i]:i==4 && ui->gpu[0]?ui->gpu:about[i],F_TEXT,QUIET);
    }
    soft(LEFT,516,RIGHT-LEFT,120,18,0);
    for (int j=0;j<3;j++) text(LEFT+24,544+j*32,860,ui->result[j],j?F_TEXT:F_BOLD,j?MUTED:WHITE);
}
static void credits(void) {
    static const char *const lines[][2]={{"PS3NX2","@amariscalc"},{"Semántica de SPU, SPURS, LV2 y NID","RPCS3 y sus autores, GPL-2.0"},{"Interfaz Aurora","NUPlay, @amariscalc"},{"Consola, JIT y gráficos","libounce, libkaihen, Drako3D y UAM2"},
        {"Herramientas","devkitPro, QEMU, Mesa"},{"Imágenes y escalado","stb_image, Sean Barrett. FSR 1, AMD"},{"Tipografías e iconos","Consulta docs/aurora y la carpeta licenses"}};
    for (unsigned i=0;i<sizeof lines/sizeof *lines;i++) { text(LEFT+16,170+(int)i*40,420,lines[i][0],F_BODY,MUTED); text(LEFT+440,170+(int)i*40,450,lines[i][1],F_BOLD,WHITE); }
    text(LEFT+16,480,880,"No incluye juegos, firmware ni claves. No está afiliado con Sony ni con Nintendo.",F_BODY,MUTED);
    text(LEFT+16,516,880,"Software libre, sin garantía. Código y licencias: github.com/amariscalc/PS3NX2",F_BODY,MUTED);
}
static void menu(const Aurora *ui,int logo) {
    static const int symbols[TABS]={I_HOME,I_PLAY,I_SET,I_EMU,I_MOVE,I_EMU};
    if (logo) { mark(48,40,MARK_SIZE,1); text(90,57,180,"PS3NX2",F_HEAD,WHITE); wordmark(48,83); }
    for (unsigned i=0;i<TABS;i++) {
        int y=170+(int)i*54;
        if (ui->tab==i) soft(32,y-22,230,44,15,1);
        icon(symbols[i],0,48,y-12,ui->tab==i?ACCENT:MUTED,255);
        text(86,y,170,sections[i],F_BOLD,ui->tab==i?WHITE:MUTED);
    }
    text(48,584,220,AURORA_AUTHOR,F_BOLD,WHITE);
    text(48,614,224,PS3NX2_VERSION,F_TEXT,MUTED);
    char title[200];
    if (ui->tab==TAB_SETTINGS && ui->editing) snprintf(title,sizeof title,"Ajustes: %.120s",ui->titles[ui->editing-1].title); else snprintf(title,sizeof title,"%s",sections[ui->tab]);
    text(LEFT,72,900,title,F_TITLE,WHITE);
    static const char *const hints[TABS]={"A  Ejecutar   Y  Ajustes   X  Vista   ZL  Favorito   ZR  Orden   L3  Buscar   R3  Marcar estado","A  Ejecutar   Y  Ajustes   X  Vista   ZL  Favorito   ZR  Orden   L3  Buscar   -  Actualizar",
        "Izquierda y derecha cambian el valor     B  Volver     X  Valores iniciales","Izquierda y derecha cambian de página     X  Exportar informe","A  Probar",""};
    rect(42,650,1180,1,WHITE,38);
    text(48,684,900,hints[ui->tab],F_TEXT,MUTED);
    text_right(1220,684,300,"L  R   Sección      +   Salir",F_BOLD,WHITE);
    switch (ui->tab) { case TAB_GAMES: case TAB_DEMOS: library(ui); break; case TAB_SETTINGS: options(ui); break; case TAB_REPORT: report_view(ui); break; case TAB_TESTS: tests_view(ui); break; default: credits(); }
}
int aurora_touch(Aurora *ui,int x,int y) {
    if (x>=32 && x<262) { for (unsigned i=0;i<TABS;i++) if (abs(y-(170+(int)i*54))<27) { if (i!=ui->tab) { ui->tab=i; ui->editing=0; } return 1; } return 0; }
    if (x<LEFT || x>=RIGHT) return 0;
    unsigned at[CATALOG_MAX],n=aurora_items(ui),*sel=&ui->item[ui->tab],hit=n;
    if (ui->tab<=TAB_DEMOS && n) {
        n=aurora_titles(ui,ui->tab,at);
        if (ui->list) { unsigned first=*sel<ROWS/2?0:*sel-ROWS/2; if (first+ROWS>n) first=n>ROWS?n-ROWS:0; if (y>=GRID_TOP && y<GRID_TOP+ROWS*ROW) hit=first+(unsigned)(y-GRID_TOP)/ROW; }
        else if (y>=GRID_TOP && y<GRID_TOP+2*GRID_Y) hit=*sel/8*8+(unsigned)((y-GRID_TOP)/GRID_Y*4+(x-LEFT)/GRID_X);
    } else if (ui->tab==TAB_SETTINGS) {
        unsigned first=*sel<SET_ROWS/2?0:*sel-SET_ROWS/2; if (first+SET_ROWS>n) first=n-SET_ROWS;
        if (y>=SET_TOP && y<SET_TOP+SET_ROWS*SET_ROW) { hit=first+(unsigned)(y-SET_TOP)/SET_ROW; if (hit==*sel) return x>LEFT+(RIGHT-LEFT)*3/4?4:3; }
    } else if (ui->tab==TAB_REPORT) { if (y>=136 && y<176) hit=(unsigned)(x-LEFT)/129; }
    else if (ui->tab==TAB_TESTS && y>=GRID_TOP) hit=(unsigned)(y-GRID_TOP)/52;
    if (hit>=n) return 0;
    if (hit==*sel && ui->tab!=TAB_REPORT) return 2;
    *sel=hit;
    return 1;
}
void aurora_performance(uint32_t *pixels,const char *const *lines,unsigned count,const PerfLog *log,int size[2]) {
    size[0]=size[1]=0;
    if (!glyphs[F_TEXT]) return;
    uint32_t *keep=screen;
    screen=pixels;
    int w=0,graphs=log && perf_size(log)>1?46:0;
    for (unsigned i=0;i<count;i++) { int k=textwidth(lines[i],F_TEXT); if (k>w) w=k; }
    if (graphs && w<240) w=240;
    box(BOX_FILL,16,14,(float)w+28,(float)count*22+16+(float)graphs,10,0,C(6,11,22),190);
    for (unsigned i=0;i<count;i++) text(30,33+(int)i*22,w+4,lines[i],F_TEXT,i?MUTED:WHITE);
    if (graphs) {
        unsigned n=perf_size(log),first=n>(unsigned)w/2?n-(unsigned)w/2:0;
        int base=22+(int)count*22+graphs;
        for (unsigned i=first;i<n;i++) { float v=perf_at(log,i)->worst; int k=(int)(v>50?40:v*.8f); rect(30+(int)(i-first)*2,base-k,2,k,v>34?RED:v>17.5f?C(255,206,120):GREEN,210); }
        rect(30,base-13,w,1,WHITE,60); // 16.7 ms
    }
    screen=keep;
    size[0]=w+28; size[1]=(int)count*22+16+graphs;
}
void aurora_overlay(uint32_t *pixels,const char *const *lines,unsigned count) { int size[2]; aurora_performance(pixels,lines,count,NULL,size); }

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
