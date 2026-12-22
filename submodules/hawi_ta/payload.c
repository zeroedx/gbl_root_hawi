#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;

static const u8 global_guid[16] = {0x61,0xdf,0xe4,0x8b,0xca,0x93,0xd2,0x11,0xaa,0x0d,0x00,0xe0,0x98,0x03,0x2b,0x8c};
static const uint16_t efi_path[] = {'\\','E','F','I','\\','B','o','o','t','\\','B','o','o','t','M','e','n','u','.','e','f','i',0};

static u32 rd32(const u8 *p) {
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static void wr32(u8 *p, u32 v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static int named(const u8 *p, u32 bytes, const char *name) {
    u32 i = 0;
    while (name[i]) ++i;
    if (bytes != (i + 1) * 2) return 0;
    do {
        if (p[2 * i] != (u8)name[i] || p[2 * i + 1] != 0) return 0;
    } while (i--);
    return 1;
}

u32 hawi_override(const u8 *request, u32 request_bytes, u8 *response, u32 response_bytes) {
    u32 name_at, name_bytes, guid_at, needed, attributes, kind = 0;
    if (!request || !response || request_bytes < 28 || response_bytes < 24) return 0xffffffff;
    name_at = rd32(request + 8); name_bytes = rd32(request + 12); guid_at = rd32(request + 16);
    if (name_at > request_bytes || name_bytes > request_bytes - name_at || rd32(request + 20) != 16 || guid_at > request_bytes || 16 > request_bytes - guid_at) return 0xffffffff;
    for (u32 i = 0; i < 16; ++i) if (request[guid_at + i] != global_guid[i]) return 0xffffffff;
    if (named(request + name_at, name_bytes, "SecureBoot")) kind = 1;
    else if (named(request + name_at, name_bytes, "BootNext")) kind = 2;
    else if (named(request + name_at, name_bytes, "Boot7777")) kind = 3;
    if (!kind) return 0xffffffff;
    needed = kind == 1 ? 1 : kind == 2 ? 2 : 16 + sizeof(efi_path);
    attributes = kind == 1 ? 6 : 7;
    wr32(response, 0x8000); wr32(response + 4, 24 + needed);
    wr32(response + 12, attributes); wr32(response + 16, 24); wr32(response + 20, needed);
    if (rd32(request + 24) < needed || response_bytes - 24 < needed) {
        wr32(response + 8, 0x80000005);
        return 0x80000005;
    }
    wr32(response + 8, 0);
    response += 24;
    if (kind == 1) response[0] = 0;
    else if (kind == 2) { response[0] = 0x77; response[1] = 0x77; }
    else {
        wr32(response, 1);
        response[4] = 8 + sizeof(efi_path); response[5] = 0;
        response[6] = 0; response[7] = 0;
        response[8] = 4; response[9] = 4;
        response[10] = 4 + sizeof(efi_path); response[11] = 0;
        for (u32 i = 0; i < sizeof(efi_path); ++i) response[12 + i] = ((const u8 *)efi_path)[i];
        response[12 + sizeof(efi_path)] = 0x7f;
        response[13 + sizeof(efi_path)] = 0xff;
        response[14 + sizeof(efi_path)] = 4;
        response[15 + sizeof(efi_path)] = 0;
    }
    return 0;
}
