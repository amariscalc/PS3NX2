// Use the same sky, glowing P and type as the Aurora opening.
#define PS3NX2_VERSION "preview"
#include "../source/aurora.c"
int main(void) {
    if(!aurora_init()) return 1;
    sky_draw(5.2,2.7f);
    sky_paint(screen,0);
    mark(516,145,2.04f,1);
    memcpy(bg,screen,FRAME_BYTES);
    text_mid(0,498,1280,"PS3NX2",F_TITLE,WHITE);
    wordmark(574,555);
    for(int y=660;y<902;y++) for(int x=540;x<1380;x++) {
        int sx=960+(x-960)*5/9,sy=740+(y-740)*5/7;
        if((screen[sy*W+sx]&255)>45) bg[y*W+x]=screen[sy*W+sx];
    }
    memcpy(screen,bg,FRAME_BYTES);
    for(int y=36;y<1044;y++)
        fwrite(screen+y*W+456,4,1008,stdout);
    aurora_free();
    return 0;
}
