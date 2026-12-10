/* Exact original CResults->color WB layout, not the old response approximation.
 * Unspecified fields retain defaults from the original CResults constructor.
 * Absent source+70 feeds WB+44 metadata, which48fef8 does not read.
 * Preserve its constructor default instead of inventing that state byte. */
static int original_color_wb(const uint8_t raw[112],uint32_t wb[23]){
 static uint32_t defaults[23];static int ready;
 if(!ready){uintptr_t r=(uintptr_t)calloc(1,0x1a80);if(!r)return 1;FN(f1,0x48ea2c)(r);memcpy(defaults,(void *)(r+0x1974),sizeof(defaults));free((void *)r);ready=1;}
 memcpy(wb,defaults,sizeof(defaults));
 const unsigned to[]={0,4,8,12,16,20,24,28,32,36,44,48,52};
 const unsigned from[]={24,56,60,64,44,48,52,0,4,8,76,80,72};
 for(unsigned i=0;i<sizeof(to)/sizeof(to[0]);++i)memcpy((uint8_t *)wb+to[i],raw+from[i],4);
 memcpy((uint8_t *)wb+72,raw+92,20);return 0;
}
static int calculate_original_color(const struct color_original_request *q,struct color_reply *r,
                                    int32_t full[9]){
 if((q->magic!=COLOR_ORIGINAL_VIEW_MAGIC&&q->magic!=COLOR_ORIGINAL_STILL_MAGIC)||q->analog_q8<256||q->analog_q8>65535||q->digital_q8<256||q->digital_q8>65535)return 1;
 uint32_t wb[23];if(original_color_wb(q->original_awb,wb))return 2;
 if(wb[0]<1000||wb[0]>20000)return 3;
 for(unsigned i=0;i<9;++i)if(wb[1+i]<1||wb[1+i]>65535)return 4;
 const uint8_t *indices=(const uint8_t *)wb+72;
 const int kelvin_sentinel=indices[0]==255&&indices[1]==255;
 if(!kelvin_sentinel&&(indices[0]>=28||indices[1]>=28))return 5;
 const float *weights=(const float *)((const uint8_t *)wb+76);float sum=0;
 for(unsigned i=0;i<4;++i){if(!isfinite(weights[i])||weights[i]<0||weights[i]>1)return 6;sum+=weights[i];}
 /* Original mode6 carries signed -1/-1 and zero weights. The original
  *4b767c color consumer resolves that sentinel itself from real WB input.
  * Preserve it exactly; do not synthesize projected AUTO weights. */
 if(kelvin_sentinel?sum!=0:(sum<.999f||sum>1.001f))return 7;
 uint32_t ae[8]={0,q->digital_q8,q->analog_q8,0,0,0,0,0},mode[8]={0,q->magic==COLOR_ORIGINAL_STILL_MAGIC?2u:0u,0,0,0,0,0,0};
 FN(f5,0x48fef8)(color_core,(uintptr_t)ae,0,(uintptr_t)wb,(uintptr_t)mode);
 uintptr_t result=FN(f1,0x490204)(color_core);if(!result)return 8;
 static unsigned front_colour_reports;
 if(front_mode&&front_colour_diag_enabled()&&front_colour_reports<400){
  int32_t full[9],plain[9];
  memcpy(full,(const void *)(result+4),sizeof(full));
  memcpy(plain,(const void *)(result+44),sizeof(plain));
  ++front_colour_reports;
  __android_log_print(4,"TalkmanWindowsColor",
      "WIN_FRONT_COLOUR_WINDOWS awbHash=%08x AG=%u DG=%u still=%u CCT=%u "
      "limitedQ8=%u/%u/%u awbQ8=%u/%u/%u indices=%u/%u "
      "full=" FRONT_COLOUR_MATRIX_FMT " plain=" FRONT_COLOUR_MATRIX_FMT,
      fnv(q->original_awb,sizeof(q->original_awb)),q->analog_q8,q->digital_q8,
      q->magic==COLOR_ORIGINAL_STILL_MAGIC,wb[0],wb[1],wb[2],wb[3],wb[4],wb[5],wb[6],
      indices[0],indices[1],FRONT_COLOUR_MATRIX_ARGS(full),FRONT_COLOUR_MATRIX_ARGS(plain));
 }
 memcpy(r->matrix,(void *)(result+44),sizeof(r->matrix));r->desaturation=*(uint32_t *)(color_core+0x2b8);
 for(unsigned row=0;row<3;++row){int64_t sum=0;for(unsigned c=0;c<3;++c){int32_t v=r->matrix[row*3+c];if(v<-131072||v>131072)return 9;sum+=v;}if(sum<16000||sum>16800)return 10;}
 if(full)memcpy(full,(const void *)(result+4),sizeof(r->matrix));
 return 0;
}
