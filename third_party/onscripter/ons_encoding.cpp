/* GBK (CP936) encoding support for the legacy double-byte ONScripter path.
 * Chinese ONScripter releases replace the original Shift-JIS script/archive
 * text with GBK; the core treats CODE_CP932 as an opaque two-byte encoding, so
 * providing the GBK conversion here is enough for display. */
#include "gbk_table.inc"

void initSJIS2UTF16()
{
}

unsigned short convSJIS2UTF16( unsigned short in )
{
    unsigned int lead = (in >> 8) & 0xff;
    unsigned int trail = in & 0xff;
    if (lead < 0x81 || lead > 0xfe)
        return in & 0xff;
    unsigned int ti;
    if (trail >= 0x40 && trail <= 0x7e)
        ti = trail - 0x40;
    else if (trail >= 0x80 && trail <= 0xfe)
        ti = trail - 0x41;
    else
        return 0;
    return gbk_2_utf16[(lead - 0x81) * 190 + ti];
}

unsigned short convUTF162SJIS( unsigned short in )
{
    if (in < 0x80)
        return in;
    for (unsigned int i = 0; i < sizeof(gbk_2_utf16) / sizeof(gbk_2_utf16[0]); i++) {
        if (gbk_2_utf16[i] == in) {
            unsigned int lead = 0x81 + i / 190;
            unsigned int ti = i % 190;
            unsigned int trail = ti < 63 ? 0x40 + ti : 0x41 + ti;
            return (unsigned short) ((lead << 8) | trail);
        }
    }
    return in;
}

int convUTF16ToUTF8( unsigned char dst[4], unsigned short src )
{
    if (src & 0xff80) {
        if (src & 0xf800) {
            dst[0] = 0xe0 | (src >> 12);
            dst[1] = 0x80 | ((src >> 6) & 0x3f);
            dst[2] = 0x80 | (src & 0x3f);
            dst[3] = 0;
            return 3;
        }
        dst[0] = 0xc0 | (src >> 6);
        dst[1] = 0x80 | (src & 0x3f);
        dst[2] = 0;
        return 2;
    }
    dst[0] = (unsigned char) src;
    dst[1] = 0;
    return 1;
}

unsigned short convUTF8ToUTF16( const char **src )
{
    unsigned short utf16 = 0;
    if (**src & 0x80) {
        if (**src & 0x20) {
            utf16 |= ((unsigned short) ((*(*src)++) & 0x0f)) << 12;
            utf16 |= ((unsigned short) ((*(*src)++) & 0x3f)) << 6;
            utf16 |= ((unsigned short) ((*(*src)++) & 0x3f));
        } else {
            utf16 |= ((unsigned short) ((*(*src)++) & 0x1f)) << 6;
            utf16 |= (unsigned short) ((*(*src)++) & 0x3f);
        }
    } else {
        utf16 |= (unsigned short) (*(*src)++);
    }
    return utf16;
}
