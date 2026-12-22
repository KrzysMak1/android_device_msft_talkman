/* Actual IMX230 readout window from the owner's stock Windows mode ff00.
 * Keep the validated Android clock/CSI/exposure timings; change geometry only.
 * The exposed coordinate domain starts at physical sensor row136.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <cutils/properties.h>
#include "clark_sensor_abi.h"

static struct ducati_reg geometry_regs[7][256];
static int applied;
static int get16(const struct ducati_setting *s,uint16_t address)
{
 int hi=-1,lo=-1;
 for(unsigned i=0;i<s->size;++i) {
  if(s->regs[i].address==address) {if(hi!=-1)return -1;hi=s->regs[i].value;}
  if(s->regs[i].address==address+1) {if(lo!=-1)return -1;lo=s->regs[i].value;}
 }
 return hi<0||lo<0||hi>255||lo>255?-1:(hi<<8)|lo;
}
static int put16(struct ducati_setting *s,uint16_t address,uint16_t value)
{
 for(unsigned j=0;j<2;++j) {
  int found=0;
  for(unsigned i=0;i<s->size;++i)if(s->regs[i].address==address+j) {
   s->regs[i].value=j?value&255:value>>8;found=1;break;
  }
  if(!found) {
   if(s->size>=256)return -1;
   s->regs[s->size++]=(struct ducati_reg){address+j,j?value&255:value>>8,0};
  }
 }
 return 0;
}
__attribute__((visibility("default")))
int talkman_apply_windows_geometry(struct ducati_sensor_lib *lib)
{
 if(applied)return 0;
 const int full_raw=property_get_bool("persist.camera.talkman.fullraw",1);
 if(!lib||strcmp(lib->slave.sensor,"mot_imx230")||lib->modes.count!=7||
    lib->resolutions.count!=7||lib->pixel_array.width!=5344||
    lib->pixel_array.height!=4016)return -1;
 const unsigned widths[7]={5344,5344,5344,4664,1336,5344,4664};
 const unsigned heights[7]={4016,4016,3006,2624,752,3006,2624};
 for(unsigned i=0;i<7;++i) {
  const struct ducati_mode_info *m=&lib->modes.mode[i];
  const struct ducati_setting *s=&lib->resolutions.setting[i];
  if(m->width!=widths[i]||m->height!=heights[i]||!s->regs||
     !s->size||s->size>240||s->addr_type!=2||s->data_type!=1)return -1;
 }
 const struct ducati_setting *full=&lib->resolutions.setting[0];
 if(get16(full,0x0344)!=0||get16(full,0x0346)!=0||
    get16(full,0x0348)!=5343||get16(full,0x034a)!=4015||
    get16(full,0x034c)!=5344||get16(full,0x034e)!=4016||
    get16(full,0x040c)!=5344||get16(full,0x040e)!=4016)return -1;
 for(unsigned i=2;i<=5;i+=3) {
  const struct ducati_setting *s=&lib->resolutions.setting[i];
  if(get16(s,0x0346)!=504||get16(s,0x034a)!=3511||
     get16(s,0x034c)!=5344||get16(s,0x034e)!=3006||
     get16(s,0x040a)!=2||get16(s,0x040e)!=3006)return -1;
 }
 /* Validate everything before replacing descriptor pointers or geometry. */
 struct ducati_setting settings[7];
 for(unsigned i=0;i<7;++i) {
  settings[i]=lib->resolutions.setting[i];
  memcpy(geometry_regs[i],settings[i].regs,settings[i].size*sizeof(geometry_regs[i][0]));
  settings[i].regs=geometry_regs[i];
 }
 for(unsigned i=0;i<2;++i) {
  /* Mode1's HDR delta omitted geometry; give it an explicit valid window. */
  if(put16(&settings[i],0x0344,176)||put16(&settings[i],0x0346,136)||
     put16(&settings[i],0x0348,5167)||put16(&settings[i],0x034a,3879)||
     put16(&settings[i],0x034c,4992)||put16(&settings[i],0x034e,3744)||
     put16(&settings[i],0x040c,4992)||put16(&settings[i],0x040e,3744)||
     put16(&settings[i],0x3a23,4992)||put16(&settings[i],0x3a25,3744)||
     put16(&settings[i],0x3a2f,176)||put16(&settings[i],0x3a31,136)||
     put16(&settings[i],0x3a33,5167)||put16(&settings[i],0x3a35,3879))return -1;
 }
 /* Windows ff01 outputs the whole 3008-line readout (rows 504..3511). The
  * Clark program crops 2 lines (DIG_CROP_Y_OFFSET 0x040A=2, height 3006);
  * keeping that offset with a 3008-line crop asks for rows 2..3009 of a
  * 3008-line readout, so the sensor delivers only 3006 lines. CAMIF then
  * reports a frame-size error every frame, RS/CS/BHIST never complete
  * their frame (stats composite group 0 never fires) and the RS write
  * master keeps appending 8 KiB per frame through the other stats buffers
  * until it hits unmapped IOVA: the rear video "IOMMU page fault" stall.
  * The crop must start at the first readout row, which is also the declared
  * mode y_offset (physical 504 - 136 = 368). */
 for(unsigned i=2;i<=5;i+=3)
  if(put16(&settings[i],0x040a,0)||
     put16(&settings[i],0x034e,3008)||put16(&settings[i],0x040e,3008)||
     put16(&settings[i],0x3a25,3008))return -1;
 if(full_raw) {
  /* Stock ff00 readout preserves the complete RAW coordinate domain. The
   * processed 4:3 stream uses the SDK's real symmetric sensor crop, rather
   * than exposing a 5344-wide active array over a 4992-wide RAW image.
   */
  if(put16(&settings[0],0x0344,0)||put16(&settings[0],0x0348,5343)||
     put16(&settings[0],0x034c,5344)||put16(&settings[0],0x040c,5344)||
     put16(&settings[0],0x3a23,5344)||put16(&settings[0],0x3a2f,0)||
     put16(&settings[0],0x3a33,5343))return -1;
 }
 for(unsigned i=0;i<7;++i)lib->resolutions.setting[i]=settings[i];
 for(unsigned i=0;i<2;++i) {
  lib->modes.mode[i].width=4992;lib->modes.mode[i].height=3744;
  lib->modes.mode[i].x_offset=176;
 }
 if(full_raw) {
  lib->modes.mode[0].width=5344;lib->modes.mode[0].x_offset=0;
  lib->crops.mode[0].left=176;lib->crops.mode[0].right=176;
 }
 for(unsigned i=2;i<=5;i+=3)lib->modes.mode[i].height=3008;
 for(unsigned i=0;i<7;++i) {
  unsigned old_y=lib->modes.mode[i].y_offset;
  lib->modes.mode[i].y_offset=old_y>=136?old_y-136:0;
 }
 /* Supported maximum readout in the new, Windows-compatible coordinates.
  * Physical row origin136 is in the actual register programs above.
  */
 lib->pixel_array.height=3744;
 /* Full-width16:9 donor modes had zero offsets despite physical Y504. */
 lib->modes.mode[2].y_offset=368;
 lib->modes.mode[5].y_offset=368;
 applied=1;
 return 0;
}
