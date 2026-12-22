#define WIN_BASE 0x400000u
#define WIN_IMAGE_SIZE 2613248u
#define WIN_IMAGE_FNV 0xf3430d2cu
#define DCC_SIZE 1721992u
#define DCC_FNV 0x4eda2c79u
struct section { uint32_t rva,size,flags; };
static const struct section sections[]={
{0x1000,0x1a0df9,0x68000020},
{0x1a2000,0x5d238,0x48000040},
{0x200000,0x171b4,0xc8000040},
{0x218000,0xd240,0x48000040},
{0x226000,0x4529f,0x60000020},
{0x26c000,0x9ac,0x62000020},
{0x26d000,0x10084,0x42000040},
};
/* The rear NVM is each phone's own calibration and is validated structurally
 * (talkman_nvm_check.h); no per-unit hash is pinned here any more. The stock
 * DCC/PE hashes above identify shipped Windows files, not a particular phone. */
