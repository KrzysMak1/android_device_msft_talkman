/* Native mapper tests use physical readout invariants from the verified
 * Windows register programs. No camera, sensor or generated picture.
 */
#include "../QCamera2/HAL3/QCamera3CropRegionMapper.h"
#include <stdio.h>
#include <stdlib.h>
using qcamera::QCamera3CropRegionMapper;
namespace qcamera { volatile uint32_t gCamHal3LogLevel = 0; }
static unsigned checks;
static void rect(QCamera3CropRegionMapper& m,bool toActive,int x,int y,int w,int h,
                 int ex,int ey,int ew,int eh) {
 if(toActive)m.toActiveArray(x,y,w,h);else m.toSensor(x,y,w,h);
 if(x!=ex||y!=ey||w!=ew||h!=eh){printf("FAIL %s actual=%d/%d/%d/%d expected=%d/%d/%d/%d\n",toActive?"active":"sensor",x,y,w,h,ex,ey,ew,eh);exit(1);}++checks;
}
int main(){
 QCamera3CropRegionMapper m;
 m.update(5344,3744,4992,3744,true);
 rect(m,true,0,0,4992,3744,176,0,4992,3744);
 rect(m,false,0,0,5344,3744,0,0,4992,3744);
 rect(m,false,1076,800,1000,500,900,800,1000,500);
 rect(m,true,900,800,1000,500,1076,800,1000,500);
 rect(m,false,100,10,200,100,0,10,124,100);
 rect(m,false,0,0,100,100,0,0,0,100);
 rect(m,false,5300,0,44,100,4992,0,0,100);
 rect(m,false,5000,0,1000,100,4824,0,168,100);
 uint32_t x=0,y=0;m.toActiveArray(x,y);if(x!=176||y) return 2;
 m.toSensor(x,y);if(x||y)return 3;++checks;
 m.update(5344,3744,5344,3008,true);
 rect(m,true,0,0,5344,3008,0,368,5344,3008);
 rect(m,false,0,0,5344,3744,0,0,5344,3008);
 rect(m,false,500,500,200,300,500,132,200,300);
 m.update(2592,1944,2592,1944);
 rect(m,false,100,200,300,400,100,200,300,400);
 rect(m,true,100,200,300,400,100,200,300,400);
 m.update(5344,3744,1336,936);
 rect(m,false,400,800,2000,1600,100,200,500,400);
 rect(m,true,100,200,500,400,400,800,2000,1600);
 rect(m,false,5400,0,100,100,1336,0,0,25);
 printf("PASS_NATIVE_COORDINATES checks=%u real_mapper=true Windows_readout_invariants=true clipping=true point_roundtrip=true front_identity=true legacy_scaling=true hardware_access=false\n",checks);
 return 0;
}
