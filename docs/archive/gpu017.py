"""Generate disposable GPU diagnostics in a fresh PS3NX2 checkout."""
import re
from pathlib import Path

main = Path('source/main.c')
device = Path('third_party/drako3d/source/ampere/dk_device.cpp')
m, d = main.read_text(), device.read_text()
if 'PS3NX2-gpu.log' in d or 'ps3_trace' in d+m:
    raise SystemExit('Use a clean checkout with the pinned Drako3D submodule')

def sub(s, a, b):
    if s.count(a) != 1:
        raise SystemExit('Unexpected source: '+a)
    return s.replace(a,b)

m = sub(m, '#include "drako_transfer.h"', r'''#include "drako_transfer.h"
#include <drako3d.h>
#include <errno.h>
#include <string.h>

static int logging = 1;
static int ready;
static int probing;

void ps3_trace(const char *step, unsigned rc) {
    if (!probing) return;
    printf("%s  0x%08X\n", step, rc);
    consoleUpdate(NULL);
    if (!logging) return;
    FILE *f = fopen("sdmc:/PS3NX2-gpu.log", "a");
    int err = 0;
    if (!f) err = errno ? errno : EIO;
    else {
        if (fprintf(f, "%s 0x%08X\n", step, rc) < 0)
            err = errno ? errno : EIO;
        if (fclose(f) && !err) err = errno ? errno : EIO;
    }
    if (err) {
        logging = 0;
        printf("SD write failed: errno=%d (%s)\n", err, strerror(err));
        consoleUpdate(NULL);
    }
}

static void report_gpu(void *data, const char *ctx, DkResult rc, const char *msg) {
    (void)data;
    printf("%s: %s\n", ctx ? ctx : "GPU", msg ? msg : "");
    ps3_trace("Drako3D result", (unsigned)rc);
}

static void probe_gpu(void) {
    DkDeviceMaker maker;
    dkDeviceMakerDefaults(&maker);
    maker.cbDebug = report_gpu;
    probing = 1;
    ps3_trace("BEGIN dkDeviceCreate", 0);
    DkDevice dev = dkDeviceCreate(&maker);
    if (dev) {
        ps3_trace("BEGIN dkDeviceDestroy", 0);
        dkDeviceDestroy(dev);
        ready = 1;
        printf("Device PASS. R: separate transfer test\n");
    } else {
        printf("Device FAIL. Transfer disabled. +: exit\n");
    }
    probing = 0;
}''')
m = sub(m,'0.1.5 - upstream PPU lookup','017 - GPU diagnostics')
m = sub(m, r'    printf("Graphics: Drako3D transfer path; Y: GPU copy test\n");',r'''    probing = 1;
    ps3_trace("PS3NX2 017 startup", 0);
    probing = 0;
    if (logging) printf("SD write OK: sdmc:/PS3NX2-gpu.log\n");
    printf("Y: device only (once)\n");''')
m = sub(m,'        if (down & HidNpadButton_Y)', '''        static int attempted;
        if ((down & HidNpadButton_Y) && !attempted) {
            attempted = 1;
            probe_gpu();
        } else if (ready && (down & HidNpadButton_R))''')

d = '// PS3NX2 diagnostic build: synchronous startup tracing\nextern "C" void ps3_trace(const char*, unsigned);\n'+d
d = sub(d,'Result traceStep(const char* step, Result rc)\n\t{','Result traceStep(const char* step, Result rc)\n\t{\n\t\tps3_trace(step, rc);')
# Comma expression keeps each call inside its original conditional.
d,n = re.subn(r'traceStep\("([^"]+)", (.+)\);',r'(ps3_trace("BEGIN \1", 0), traceStep("\1", \2));',d)
if n < 15: raise SystemExit('Missing setup calls')
d = sub(d,'if (R_FAILED(nvLibInit()))','''ps3_trace("BEGIN nvLibInit", 0);
    Result initRc = nvLibInit();
    ps3_trace("END nvLibInit", initRc);
    if (R_FAILED(initRc))''')
for name in ['codeSeg','semaphoreMem']:
    i = d.index('res = m_'+name+'.initialize(')
    j = d.index(';',i)+1
    d = d[:i]+f'ps3_trace("BEGIN {name}", 0);\n    '+d[i:j]+f'\n    ps3_trace("END {name}", (unsigned)res);'+d[j:]
device.write_text(d)
main.write_text(m)
print('017 prepared:',n,'instrumented setup calls')
