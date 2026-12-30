// SPDX-License-Identifier: MIT
// MODULES: the system modules a title asks for before it uses their functions.
#include "guest.h"
extern s32 cellSysmoduleInitialize(void),cellSysmoduleFinalize(void),cellSysmoduleLoadModule(u16),cellSysmoduleUnloadModule(u16),cellSysmoduleIsLoaded(u16);
extern s32 UCS2toUTF8(u16,u8 *),UTF32toUTF8(u32,u8 *);
int main(void) {
    static const u16 host[]={0x0e,0x10,0x11,0x14,0x15,0x17,0x32,0x33,0x3e,0x09,0x0a,0x0d,0x0f,0x18}; static u8 text[8];
    CHECK(!cellSysmoduleInitialize() && UCS2toUTF8(0x61,text)==1);
    for (u32 i=0;i<sizeof host/sizeof *host;i++) { if (cellSysmoduleIsLoaded(host[i])) { s32 rc=cellSysmoduleLoadModule(host[i]); if (rc) _sys_printf("module %02x: %08x\n",host[i],rc); CHECK(!rc); } CHECK(!cellSysmoduleIsLoaded(host[i]) && (u32)cellSysmoduleLoadModule(host[i])==0x80012001u); }
    CHECK((u32)cellSysmoduleLoadModule(0xf1)==0x80012002u && (u32)cellSysmoduleUnloadModule(0x05)==0x80012003u);
    CHECK((u32)cellSysmoduleLoadModule(0x05)==0x800120ffu && (u32)cellSysmoduleIsLoaded(0x05)==0x80012003u); // the video decoder does not exist here and says so
    CHECK(!cellSysmoduleLoadModule(0x1e));
    s32 n=UCS2toUTF8(0x61,text); const char *from=n==1 && text[0]==0x61?"host":"firmware";
    CHECK(UTF32toUTF8(0x20ac,text)==3 && !cellSysmoduleFinalize()); // a module that lacks a function leaves the host's in place
    _sys_printf("MODULES 15 provided, 1 refused, text from the %s",from);
    return 42;
}
