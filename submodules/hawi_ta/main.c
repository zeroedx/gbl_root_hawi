#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sha384.h"
#include "payload.h"
#ifndef O_BINARY
#define O_BINARY 0
#endif

typedef struct { uint32_t type, flags; uint64_t off, va, pa, size, memory, align; } PH;
static uint8_t *input;
static size_t length;
static PH headers[128];
static unsigned count;

static void fail(const char *message) { fprintf(stderr, "error: %s\n", message); exit(1); }
static uint16_t r16(const uint8_t *p) { return (uint16_t)p[0] | (uint16_t)p[1] << 8; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t r64(const uint8_t *p) { return (uint64_t)r32(p) | (uint64_t)r32(p + 4) << 32; }
static void w32(uint8_t *p, uint32_t x) { p[0]=x; p[1]=x>>8; p[2]=x>>16; p[3]=x>>24; }
static void w64(uint8_t *p, uint64_t x) { w32(p,(uint32_t)x);w32(p+4,(uint32_t)(x>>32)); }
static int range(uint64_t at, uint64_t bytes) { return at <= length && bytes <= length - at; }

#define MANIFEST_BYTES 184
static const uint8_t manifest_magic[8]={'H','A','W','I','T','A','0','2'};
static void unhex(const char *s,uint8_t out[48]) {
    for(unsigned i=0;i<48;i++){unsigned v=0;if(sscanf(s+i*2,"%2x",&v)!=1)fail("invalid profile digest");out[i]=(uint8_t)v;}
}
static void normalized_hash(PH *code,uint64_t hookoff,uint64_t regionoff,uint64_t bytes,uint8_t digest[48]) {
    uint8_t *copy=malloc((size_t)code->size);if(!copy)fail("out of memory");
    memcpy(copy,input+code->off,(size_t)code->size);
    memset(copy+hookoff-code->off,0,4);memset(copy+regionoff-code->off,0,(size_t)bytes);
    hawi_sha384(copy,(size_t)code->size,digest);free(copy);
}

static uint64_t mapped(uint64_t va, uint64_t bytes) {
    for (unsigned i=0;i<count;i++) {
        PH *p=&headers[i];
        if (p->type==1 && va>=p->va && va-p->va<=p->size && bytes<=p->size-(va-p->va)) return p->off+va-p->va;
    }
    fail("virtual address is not file-backed"); return 0;
}

static int contains(const uint8_t *p, size_t size, const uint8_t *needle, size_t bytes) {
    if (bytes>size) return 0;
    for (size_t i=0;i<=size-bytes;i++) if (!memcmp(p+i,needle,bytes)) return 1;
    return 0;
}

static int menu_path(const char *path) {
    FILE *file=fopen(path,"rb");if(!file){fprintf(stderr,"error: cannot read menu reference\n");return 1;}
    const char *names[2]={"\\efi\\boot\\bootmenu.efi","\\efi\\boot\\bds.efi"};
    uint8_t buffer[65536+64];size_t held=0,got;int found[2]={0,0};
    while((got=fread(buffer+held,1,65536,file))!=0){
        size_t bytes=held+got;
        for(unsigned n=0;n<2;n++){
            size_t len=strlen(names[n]);
            for(size_t i=0;i+len*2<=bytes;i++){
                size_t j=0;
                for(;j<len;j++){
                    uint8_t c=buffer[i+j*2];if(c>='A'&&c<='Z')c+=32;
                    if(c!=(uint8_t)names[n][j]||buffer[i+j*2+1])break;
                }
                if(j==len)found[n]=1;
            }
        }
        held=bytes<64?bytes:64;memmove(buffer,buffer+bytes-held,held);
    }
    int bad=ferror(file);fclose(file);if(bad)return 1;
    puts(found[0]?"legacy":found[1]?"bds":"none");return 0;
}

static int has_string(const char *path,const char *needle) {
    size_t need=strlen(needle);if(!need||need>256)return 1;
    FILE *file=fopen(path,"rb");if(!file)return 1;
    uint8_t buffer[65536+256];size_t held=0,got;int found=0;
    while(!found&&(got=fread(buffer+held,1,65536,file))!=0){
        size_t bytes=held+got;
        for(size_t i=0;i+need<=bytes&&!found;i++)if(!memcmp(buffer+i,needle,need))found=1;
        held=bytes<need-1?bytes:need-1;memmove(buffer,buffer+bytes-held,held);
    }
    if(ferror(file))found=0;
    fclose(file);
    return found?0:1;
}

static uint32_t branch(uint64_t site,uint64_t target) {
    int64_t delta=(int64_t)target-(int64_t)site;
    if (delta%4 || delta < -(1LL<<27) || delta >= (1LL<<27)) fail("branch exceeds AArch64 range");
    return 0x14000000u | ((uint32_t)(delta/4)&0x03ffffffu);
}

static void hash_match(PH *signed_hash,uint64_t at,uint64_t bytes) {
    uint8_t digest[48];
    hawi_sha384(input+at,(size_t)bytes,digest);
    if (!contains(input+signed_hash->off,(size_t)signed_hash->size,digest,sizeof(digest))) fail("original signed SHA-384 digest mismatch");
}

static void self_test(void) {
    static const uint8_t expected[48]={0xcb,0x00,0x75,0x3f,0x45,0xa3,0x5e,0x8b,0xb5,0xa0,0x3d,0x69,0x9a,0xc6,0x50,0x07,0x27,0x2c,0x32,0xab,0x0e,0xde,0xd1,0x63,0x1a,0x8b,0x60,0x5a,0x43,0xff,0x5b,0xed,0x80,0x86,0x07,0x2b,0xa1,0xe7,0xcc,0x23,0x58,0xba,0xec,0xa1,0x34,0xc8,0x25,0xa7};
    uint8_t digest[48]; hawi_sha384((const uint8_t *)"abc",3,digest);
    if(memcmp(digest,expected,48))fail("SHA-384 self-test failed");
    puts("SHA-384 self-test passed");
}

int main(int argc,char **argv) {
    if(argc==3&&!strcmp(argv[1],"--menu-path"))return menu_path(argv[2]);
    if(argc==4&&!strcmp(argv[1],"--has-string"))return has_string(argv[2],argv[3]);
    if(argc==2 && !strcmp(argv[1],"--self-test")){self_test();return 0;}
    if(argc!=3){
        fprintf(stderr,"Usage: %s <uefisecapp.img> <new-output.img>\n       %s --menu-path <image>\n       %s --has-string <file> <text>\n       %s --self-test\n",argv[0],argv[0],argv[0],argv[0]);
        return 1;
    }
    self_test();
    FILE *file=fopen(argv[1],"rb"); if(!file)fail("cannot read input");
    if(fseek(file,0,SEEK_END))fail("input is not seekable");
    long size=ftell(file); if(size<64 || size>64*1024*1024)fail("unsupported input size");
    length=(size_t)size; input=malloc(length); if(!input)fail("out of memory");
    rewind(file); if(fread(input,1,length,file)!=length || fclose(file))fail("input read failed");
    if(memcmp(input,"\177ELF\2\1",6) || r16(input+18)!=183)fail("expected AArch64 ELF64 little endian");
    uint64_t phoff=r64(input+32); count=r16(input+56);
    if(r16(input+54)!=56 || !count || count>128 || !range(phoff,(uint64_t)count*56))fail("invalid program headers");
    PH *code=NULL,*meta=NULL,*signed_hash=NULL,*dynamic=NULL;
    for(unsigned i=0;i<count;i++){
        const uint8_t *raw=input+phoff+i*56; PH *p=&headers[i];
        p->type=r32(raw);p->flags=r32(raw+4);p->off=r64(raw+8);p->va=r64(raw+16);p->size=r64(raw+32);
        if(!range(p->off,p->size))fail("segment exceeds input");
        if(p->type==1 && (p->flags&1)){if(code)fail("multiple executable segments");code=p;}
        if(p->type==1 && p->flags==0x4000004){if(meta)fail("multiple metadata segments");meta=p;}
        if(p->type==0 && p->flags==0x2000000){if(signed_hash)fail("multiple hash segments");signed_hash=p;}
        if(p->type==2){if(dynamic)fail("multiple dynamic segments");dynamic=p;}
    }
    if(!code||!meta||!signed_hash||!dynamic)fail("required TA segments are absent");
    const char *identity="n=qcom.tz.uefisecapp;";
    if(!contains(input+meta->off,(size_t)meta->size,(const uint8_t *)identity,strlen(identity)))fail("not UefiSecApp");
    hash_match(signed_hash,0,phoff+(uint64_t)count*56);
    uint8_t original_hash[48],normal_hash[48];
    hawi_sha384(input+code->off,(size_t)code->size,original_hash);
    int stock=contains(input+signed_hash->off,(size_t)signed_hash->size,original_hash,48);
    uint64_t strva=0,symva=0,strsize=0,syment=0,hashva=0;
    for(uint64_t p=dynamic->off;p+16<=dynamic->off+dynamic->size;p+=16){
        uint64_t tag=r64(input+p),value=r64(input+p+8);if(!tag)break;
        if(tag==4)hashva=value;
        if(tag==5)strva=value;
        if(tag==6)symva=value;
        if(tag==10)strsize=value;
        if(tag==11)syment=value;
    }
    if(!strva||!symva||!strsize||syment!=24)fail("dynamic symbol table is absent");
    uint64_t symbols=hashva?r32(input+mapped(hashva+4,4)):strva>symva && (strva-symva)%24==0?(strva-symva)/24:0;
    if(!symbols||symbols>65536)fail("invalid symbol count");
    uint64_t symoff=mapped(symva,symbols*24),stroff=mapped(strva,strsize);
    uint64_t hook=0,region=0,region_size=0;
    for(uint64_t i=0;i<symbols;i++){
        const uint8_t *s=input+symoff+i*24;uint32_t name=r32(s);if(name>=strsize||!r16(s+6))continue;
        const char *text=(const char *)input+stroff+name;
        if(!memchr(text,0,(size_t)(strsize-name)))fail("unterminated symbol name");
        if(!strcmp(text,"ScmCmdProcessGetVariable"))hook=r64(s+8);
        if(!strcmp(text,"TzSetVariableNoSync")){region=r64(s+8);region_size=r64(s+16);}
    }
    if(!hook||!region||region_size<16+sizeof(hawi_payload)+MANIFEST_BYTES)fail("TA payload region is unavailable");
    if(hook<code->va||hook-code->va>=code->size||region<code->va||region-code->va>code->size||region_size>code->size-(region-code->va))fail("hook or payload is outside code");
    uint64_t hookoff=mapped(hook,8);if(r32(input+hookoff)==0xd503245f){hook+=4;hookoff+=4;}
    if(hook>=region&&hook<region+region_size)fail("hook overlaps payload");
    uint64_t regionoff=mapped(region,region_size),manifestoff=regionoff+region_size-MANIFEST_BYTES;
    normalized_hash(code,hookoff,regionoff,region_size,normal_hash);
    uint32_t pac=r32(input+hookoff);
    if(!stock){
        const uint8_t *m=input+manifestoff;
        if(!memcmp(m,manifest_magic,8)){
            if(r32(m+8)!=2||r64(m+16)!=hook||r64(m+24)!=region||r64(m+32)!=region_size||memcmp(m+88,normal_hash,48))fail("patched TA manifest mismatch");
            memcpy(original_hash,m+40,48);pac=r32(m+12);
            uint8_t digest[48],*copy=malloc((size_t)code->size);if(!copy)fail("out of memory");
            memcpy(copy,input+code->off,(size_t)code->size);memset(copy+manifestoff-code->off+136,0,48);
            hawi_sha384(copy,(size_t)code->size,digest);free(copy);
            if(memcmp(digest,m+136,48))fail("patched TA checksum mismatch");
        }else{
            uint8_t expected[48];
            unhex("dfd0a6b27b77c203a13366fd555afa55ae3f1be703ad33074b17d2916e954f1723c9e7f7ac96a8e701fe4ebe81191722",expected);
            if(memcmp(normal_hash,expected,48))fail("unrecognized patched TA profile");
            unhex("723dcc6df937b3aa2414938291e7138564547e38088cce711f7de94b8e8ee4b781362414cc5eb04e990bd84df1478876",original_hash);
            uint32_t ins=r32(input+hookoff);int64_t delta=(int64_t)((int32_t)(ins<<6)>>6)*4;
            uint64_t target=(uint64_t)((int64_t)hook+delta);
            if((ins&0xfc000000u)!=0x14000000u||target<region||target>=region+region_size)fail("unrecognized TA hook");
            pac=0xd503237f;
        }
        if(!contains(input+signed_hash->off,(size_t)signed_hash->size,original_hash,48))fail("patched TA original digest mismatch");
    }
    if(pac!=0xd503237f && pac!=0xd503233f)fail("incompatible GetVariable entry");
    uint8_t *output=malloc(length);if(!output)fail("out of memory");memcpy(output,input,length);
    uint64_t payloadva=region+16;
    memset(output+regionoff,0,(size_t)region_size);
    w32(output+regionoff,0xd503245f);w32(output+regionoff+4,0x52800060);w32(output+regionoff+8,0x72b00000);w32(output+regionoff+12,0xd65f03c0);
    memcpy(output+regionoff+16,hawi_payload,sizeof(hawi_payload));
    w32(output+regionoff+16+HAWI_PAC_OFFSET,pac);
    w32(output+regionoff+16+HAWI_FALLBACK_OFFSET,branch(payloadva+HAWI_FALLBACK_OFFSET,hook+4));
    w32(output+hookoff,branch(hook,payloadva));
    uint8_t *manifest=output+manifestoff;
    memcpy(manifest,manifest_magic,8);w32(manifest+8,2);w32(manifest+12,pac);
    w64(manifest+16,hook);w64(manifest+24,region);w64(manifest+32,region_size);
    memcpy(manifest+40,original_hash,48);memcpy(manifest+88,normal_hash,48);
    hawi_sha384(output+code->off,(size_t)code->size,manifest+136);
    if(memcmp(output,input,(size_t)code->off)||memcmp(output+code->off+code->size,input+code->off+code->size,length-(size_t)(code->off+code->size)))fail("patch escaped executable segment");
    int fd=open(argv[2],O_WRONLY|O_CREAT|O_EXCL|O_BINARY,0600);if(fd<0)fail("output must be a new writable file");
    FILE *out=fdopen(fd,"wb");if(!out)fail("output stream failed");
    if(fwrite(output,1,length,out)!=length||fclose(out))fail("output write failed");
    printf("UefiSecApp input=%s ELF64/AArch64 hook=0x%llx payload=0x%llx bytes=%zu\n",stock?"stock":"patched",(unsigned long long)hookoff,(unsigned long long)(regionoff+16),sizeof(hawi_payload));
    free(input);free(output);return 0;
}
