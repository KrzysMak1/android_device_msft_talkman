/* Included inside the GPU harness's per-image stash setup. Allow temperature
 * with the original Windows setter independently of the gain/ISO inputs. */
  int temp=20;
  if(real_raw){
   const char *input=getenv("TALKMAN_SENSOR_TEMP_FRAMES");
   int per_frame=input!=NULL;
   if(per_frame){
    for(unsigned i=0;i<n&&input;i++){
     input=strchr(input,',');
     if(input)++input;
    }
   }else input=getenv("TALKMAN_SENSOR_TEMP");
   if(input){
    char *end;
    long celsius=strtol(input,&end,10);
    if(end!=input&&(!*end||(per_frame&&*end==','))&&celsius>-128&&celsius<=127){
     temp=(int)celsius;
     if(FN(f3,0x100bfe0c)(image,(uintptr_t)"NIPA.SensorTemperature",(uintptr_t)temp))return 130;
#ifdef TALKMAN_LOG_TEMP_STASH
     __android_log_print(4,"TalkmanWindowsARC","ARC_SENSOR_TEMP_STASH frame=%u c=%d",n,temp);
#endif
    }
   }
  }
