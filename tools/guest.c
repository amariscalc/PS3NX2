// Freestanding leaf function. The PPU startup stub passes the TOC payload.
unsigned long long guest(const volatile unsigned char *p) {
    return (unsigned int)p[0] * p[1] + p[2];
}
