/* Expected identities of the base-colour tables.
 *
 * Slots 0/1 are the stock tables shipped in /vendor (same bytes on every
 * unit), so their hashes are fixed.  Slots 2/3 are generated for ONE phone
 * from its own parsed NVM and the stock DCC; they carry that phone's data,
 * so they are accepted when they are structurally consistent and bound to
 * this phone's NVM (header nvm_fnv == FNV of the NVM file read at runtime),
 * not when they equal one unit's exact bytes.  For those slots the
 * per-table fields below (bytes, raw_fnv, runs, payload_fnv, otp_fnv) are
 * unused (zero).  dcc_fnv/pe_fnv stay fixed: stock Windows files. */
#include <stddef.h>
#include <stdint.h>
struct expected_color_table {const char *path;uint32_t bytes,raw_fnv,dcc_fnv,pe_fnv,runs,payload_fnv,sensor,nvm_fnv,otp_fnv,schema;int per_unit;};
static const struct expected_color_table expected_tables[]={
{"/vendor/etc/camera/windows-rear-color.lcm",0x2d0e8u,0x413e76cdu,0x4eda2c79u,0xf3430d2cu,0x11d4u,0x402c2a7bu,0x0u,0x0u,0x0u,0x0u,0},
{"/vendor/etc/camera/windows-front-color.lcm",0x44d88u,0x774c9fdfu,0x5ff5ae0du,0xf3430d2cu,0x1b58u,0xe441ab3cu,0x1u,0x0u,0x0u,0x0u,0},
{"/data/vendor/camera/windows-owner-rear-color.lcm",0u,0u,0x4eda2c79u,0xf3430d2cu,0u,0u,0x0u,0u,0u,0x20002u,1},
{"/data/vendor/camera/windows-owner-front-color.lcm",0u,0u,0x5ff5ae0du,0xf3430d2cu,0u,0u,0x1u,0u,0u,0x20002u,1},
};
/* Per-unit table size bounds: 64-byte header, 482 row offsets, 40-byte runs. */
#define COLOR_TABLE_FIXED_BYTES (64u+482u*4u)
#define COLOR_TABLE_MAX_RUNS (481u*481u)

struct color_table_run {uint16_t end,reserved;int32_t matrix[9];};
static inline uint32_t color_table_fnv(const uint8_t *b,size_t n){
 uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^b[i])*16777619u;return h;
}
/* Is `size` a plausible per-unit table size (header, row offsets, N runs)? */
static inline int color_table_size_ok(const struct expected_color_table *e,uint64_t size){
 if(!e->per_unit)return size==e->bytes;
 return size>=COLOR_TABLE_FIXED_BYTES&&!((size-COLOR_TABLE_FIXED_BYTES)%40)&&
  (size-COLOR_TABLE_FIXED_BYTES)/40<=COLOR_TABLE_MAX_RUNS;
}
/* Full structural validation of a mapped table. nvm_fnv is the FNV-1a of the
 * parsed NVM this table must belong to (this phone's, read at runtime). */
static inline int color_table_valid(const uint32_t *p,size_t size,const struct expected_color_table *e,uint32_t nvm_fnv){
 if(!color_table_size_ok(e,size))return 0;
 if(p[0]!=0x324d434c||p[1]!=2||p[2]!=32||p[3]!=512||p[4]!=481||p[5]!=9||p[6]!=14||
    p[8]!=e->dcc_fnv||p[9]!=e->pe_fnv||p[12]!=e->sensor||
    p[10]!=(uint32_t)((size-COLOR_TABLE_FIXED_BYTES)/40)||p[13]!=nvm_fnv||p[15]!=e->schema||
    color_table_fnv((const uint8_t *)(p+16),size-64)!=p[11])return 0;
 if(!e->per_unit&&(p[7]!=e->raw_fnv||p[11]!=e->payload_fnv||p[10]!=e->runs||p[14]!=e->otp_fnv))return 0;
 const uint32_t *rows=p+16;const struct color_table_run *runs=(const struct color_table_run *)(rows+482);
 if(rows[0]!=0||rows[481]!=p[10])return 0;
 for(unsigned r=0;r<481;++r){
  if(rows[r]>=rows[r+1]||rows[r+1]>p[10])return 0;
  int previous=-1;
  for(unsigned n=rows[r];n<rows[r+1];++n){if(runs[n].end<=previous||runs[n].end>=481||runs[n].reserved)return 0;previous=runs[n].end;}
  if(previous!=480)return 0;
 }
 return 1;
}
