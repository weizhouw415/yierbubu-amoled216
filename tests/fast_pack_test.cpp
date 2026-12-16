#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "esp_partition.h"
#include "pet_sprites.h"
#include "fast_frames.h"
static std::vector<unsigned char> data;
static esp_partition_t part;
const esp_partition_t *esp_partition_find_first(int, esp_partition_subtype_t, const char *) { part.size = data.size(); return &part; }
esp_err_t esp_partition_mmap(const esp_partition_t *, size_t off, size_t size, int, const void **out, esp_partition_mmap_handle_t *h) {
 if (off + size > data.size()) return -1; *out = data.data() + off; *h = 1; return ESP_OK;
}
const KeyPlacement *keyForCode(const char *, KeyboardLayout) { return nullptr; }
int main(int argc, char **argv) {
 assert(argc==2); FILE *f=fopen(argv[1],"rb"); assert(f); fseek(f,0,SEEK_END); auto sz=ftell(f);rewind(f);data.resize(sz);assert(fread(data.data(),1,sz,f)==(size_t)sz);fclose(f);
 assert(sprites_mount()); assert(sprite_fast_sequence_count(0,SEQ_SWITCH)==58);
 assert(sprite_fast_sequence_index(0,SEQ_SWITCH,0)==0); assert(sprite_fast_sequence_index(0,SEQ_SWITCH,4720)==57);
 assert(sprite_fast_sequence_count(0,SEQ_PHONE)==37);
 std::vector<uint16_t> a(480*480),b(480*480);
 assert(sprite_fast_blit(a.data(),0,0)); assert(sprite_fast_blit(b.data(),0,FAST_SEQUENCE_BASE+SEQ_SWITCH*FAST_SEQUENCE_SLOTS+20));
 assert(memcmp(a.data(),b.data(),FAST_FRAME_BYTES)!=0);
 assert(sprite_fast_blit(a.data(),0,FAST_SEQUENCE_BASE+SEQ_PHONE*FAST_SEQUENCE_SLOTS+10));
 assert(sprite_fast_blit(b.data(),1,FAST_SEQUENCE_BASE+SEQ_PHONE*FAST_SEQUENCE_SLOTS+10));
 assert(memcmp(a.data(),b.data(),FAST_FRAME_BYTES)!=0);
 float x,y,rx,ry;assert(sprite_fast_head(0,0,&x,&y,&rx,&ry));assert(x>0&&x<480&&y>0&&y<480);
 puts("native 480px frames, delta bases, sequence timing and hit area validated");
}
