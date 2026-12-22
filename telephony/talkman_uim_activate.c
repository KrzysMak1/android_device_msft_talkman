/* Own UIM/NAS clients, bounded real card/provisioning and primary radio activation.
 * No PIN attempts, subscriber-file reads, identity writes, NV or firmware access.
 * Wire layouts: upstream libqmi qmi-service-uim.json (reference/provenance.json).
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include "qmi_cci.h"
static uint16_t le16(const uint8_t *p){return p[0]|(p[1]<<8);}
static unsigned aidlen,slot,appindex,gw,appstate,persostate,pinstate;static uint8_t aid[32];
/* NAS 0x5c: selected subscription and enabled subscriptions are separate.
 * MPSS.BO.2.5 boots with primary selected but active mask zero. */
static int active_mask(const uint8_t *b,unsigned n,uint64_t *mask){
    int result_seen=0,mask_seen=0;*mask=0;
    for(unsigned o=0;o+3<=n;){
        unsigned tag=b[o],len=le16(b+o+1);o+=3;if(len>n-o)return 50;
        if(tag==2){if(len!=4||le16(b+o))return 51;result_seen=1;}
        if(tag==0x15){
            if(len!=8)return 52;
            for(unsigned j=0;j<8;++j)*mask|=(uint64_t)b[o+j]<<(8*j);
            mask_seen=1;
        }
        o+=len;
    }
    if(!result_seen||!mask_seen)return 53;
    printf("NAS_ACTIVE_SUBSCRIPTIONS mask=%llu\n",(unsigned long long)*mask);
    return 0;
}
static int parse(const uint8_t *b,unsigned n){
    aidlen=0;
    for(unsigned o=0;o+3<=n;){
        unsigned tag=b[o],len=le16(b+o+1);o+=3;if(len>n-o)return 20;
        const uint8_t *p=b+o;printf("TLV tag=%02x length=%u\n",tag,len);
        if(tag==2){if(len!=4)return 21;printf("QMI_RESULT result=%u error=%u\n",le16(p),le16(p+2));if(le16(p))return 22;}
        if(tag==0x10){
            if(len<9)return 23;
            gw=le16(p);printf("PROVISION primary_gw=%04x primary_1x=%04x secondary_gw=%04x cards=%u\n",gw,le16(p+2),le16(p+4),p[8]);
            unsigned pos=9;
            for(unsigned c=0;c<p[8];++c){
                if(len-pos<6)return 24;const uint8_t *card=p+pos;unsigned apps=card[5];
                printf("CARD slot=%u state=%u upin=%u error=%u applications=%u\n",c+1,card[0],card[1],card[4],apps);pos+=6;
                for(unsigned a=0;a<apps;++a){
                    if(len-pos<7)return 25;const uint8_t *ap=p+pos;unsigned al=ap[6];
                    if(len-pos<14+al)return 26;
                    printf("APP index=%u type=%u state=%u perso=%u aid_bytes=%u pin1=%u retries=%u\n",a,ap[0],ap[1],ap[2],al,ap[8+al],ap[9+al]);
                    if(c==0&&card[0]==1&&ap[0]==2&&al>0&&al<=sizeof(aid)){
                        memcpy(aid,ap+7,al);aidlen=al;slot=c+1;appindex=a;
                        appstate=ap[1];persostate=ap[2];pinstate=ap[7+al]?card[1]:ap[8+al];
                    }
                    pos+=14+al;
                }
            }
        }
        o+=len;
    }
    return 0;
}
/* Boot worker: run each attempt in its own process (the QMI libraries are not
 * reloadable and a hung request is ended by alarm()). Returns in the child with
 * -1; the parent returns the result: 0 on the first successful attempt. */
static int retry_boot(unsigned attempts,unsigned seconds,unsigned delay){
    struct timespec t0,now;clock_gettime(CLOCK_BOOTTIME,&t0);
    for(unsigned a=0;a<attempts;++a){
        clock_gettime(CLOCK_BOOTTIME,&now);
        if((unsigned)(now.tv_sec-t0.tv_sec)>=seconds)break;
        pid_t pid=fork();
        if(pid==0)return -1;
        int status=0;
        if(pid>0&&waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&!WEXITSTATUS(status))return 0;
        sleep(delay);
    }
    return 1;
}
int main(int argc,char **argv){
    int service_mode=argc==2&&!strcmp(argv[1],"--service");
    if(service_mode){int r=retry_boot(45,120,2);if(r>=0)return r;}
    int boot=service_mode||(argc==2&&!strcmp(argv[1],"--boot"));
    int activate=boot||(argc==2&&!strcmp(argv[1],"--activate"));
    int read_ad=argc==2&&!strcmp(argv[1],"--read-ad");
    int radio=argc==2&&!strcmp(argv[1],"--radio-status");
    int subscription_ok=boot||(argc==2&&!strcmp(argv[1],"--subscription-ok"));
    if(argc!=1&&!activate&&!read_ad&&!radio&&!subscription_ok)return 2;
    setbuf(stdout,NULL);alarm(25);
    void *services=dlopen("/vendor/lib64/libqmiservices.so",RTLD_NOW|RTLD_GLOBAL);
    void *transport=dlopen("/vendor/lib64/libqmi_cci.so",RTLD_NOW|RTLD_GLOBAL);
    if(!services||!transport){printf("DLOPEN %s\n",dlerror());return 3;}
    void *(*get)(int,int,int)=dlsym(services,"uim_get_service_object_internal_v01");
    __typeof__(&qmi_cci_init_instance) init=dlsym(transport,"qmi_client_init_instance");
    __typeof__(&qmi_cci_send_raw_msg_sync) send=dlsym(transport,"qmi_client_send_raw_msg_sync");
    __typeof__(&qmi_cci_release) release=dlsym(transport,"qmi_client_release");
    if(!get||!init||!send||!release)return 4;
    if(radio){
        const char *objects[]={"dms_qmi_idl_service_object_v01","nas_qmi_idl_service_object_v01"};
        const unsigned ids[]={0x2d,0x24,0x34,0x20,0x4d,0x25};
        for(unsigned k=0;k<6;++k){
            qmi_idl_service_object_type object=dlsym(services,objects[k&&k!=5?1:0]);if(!object)return 30;
            qmi_client_type c=NULL;int error=init(object,QMI_CLIENT_INSTANCE_ANY,NULL,NULL,NULL,5000,&c);
            printf("RADIO_GET_INIT query=%x rc=%d\n",ids[k],error);if(error)return 31;
            uint8_t data[8192]={0};unsigned bytes=0;
            error=send(c,ids[k],NULL,0,data,sizeof(data),&bytes,5000);printf("RADIO_GET id=%x rc=%d bytes=%u\n",ids[k],error,bytes);
            for(unsigned o=0;o+3<=bytes;){unsigned tag=data[o],len=le16(data+o+1);o+=3;if(len>bytes-o)return 32;
                if(k==0&&tag==1&&len==1)printf("DMS_OPERATING_MODE %u\n",data[o]);
                else if(k==1&&tag==1&&len>=5){printf("NAS_SERVING registration=%u cs_attach=%u ps_attach=%u network=%u radio_count=%u rats=",data[o],data[o+1],data[o+2],data[o+3],data[o+4]);for(unsigned j=5;j<len;++j)printf("%u,",data[o+j]);puts("");}
                else if(k==1&&tag==0x12&&len>=5)printf("NAS_CURRENT_PLMN mcc=%u mnc=%u\n",le16(data+o),le16(data+o+2));
                else if(k==3&&tag==1&&len==2)printf("NAS_SIGNAL dbm=%d rat=%u\n",(int8_t)data[o],data[o+1]);
                else if(tag==2&&len==4)printf("RADIO_RESULT result=%u error=%u\n",le16(data+o),le16(data+o+2));
                else if(k==2){printf("NAS_PREF tag=%x len=%u data=",tag,len);for(unsigned i=0;i<len&&i<32;++i)printf("%02x",data[o+i]);puts("");}
                else if(k==4){printf("NAS_SYSTEM_INFO tag=%x len=%u data=",tag,len);for(unsigned i=0;i<len&&i<64;++i)printf("%02x",data[o+i]);puts("");}
                else if(k==5&&tag==0x11){unsigned sum=0,digits=0;for(unsigned j=0;j<len;++j){if(data[o+j]<'0'||data[o+j]>'9')continue;unsigned d=data[o+j]-'0';if((len-1-j)&1){d*=2;if(d>9)d-=9;}sum+=d;++digits;}printf("DMS_IMEI digits=%u luhn_valid=%u (identifier withheld)\n",digits,digits==15&&sum%10==0);}
                o+=len;
            }
            release(c);
        }
        return 0;
    }
    /* Exact installed accessor compares major1/minor49/library6 (disassembled). */
    qmi_idl_service_object_type service=get(1,49,6);if(!service)return 5;
    qmi_client_type client=NULL;int rc=init(service,QMI_CLIENT_INSTANCE_ANY,NULL,NULL,NULL,5000,&client);
    printf("UIM_CLIENT_INIT rc=%d\n",rc);if(rc)return 6;
    uint8_t response[8192]={0};unsigned received=0;
    rc=send(client,0x2f,NULL,0,response,sizeof(response),&received,5000);
    printf("GET_CARD_STATUS rc=%d bytes=%u\n",rc,received);
    int result=rc?7:parse(response,received);
    if(!result&&activate){
        if(gw!=0xffff){printf("ALREADY_PROVISIONED no change\n");}
        else if(!aidlen||slot!=1||appindex!=0){printf("REFUSED no unambiguous slot1 USIM app0\n");result=8;}
        else {
            uint8_t request[42]={1,2,0,0,1,0x10,0,0,1,0};
            request[6]=(uint8_t)(2+aidlen);request[9]=(uint8_t)aidlen;memcpy(request+10,aid,aidlen);
            received=0;rc=send(client,0x38,request,10+aidlen,response,sizeof(response),&received,5000);
            printf("ACTIVATE_PRIMARY_GW rc=%d bytes=%u\n",rc,received);result=rc?9:parse(response,received);
        }
    }
    if(!result&&read_ad){
        /* EF_AD contains only administrative mode and MNC-length metadata.
         * It contains no IMSI, ICCID, telephone number, PIN or contacts.
         * Standard primary-GW session; path MF 3F00 / ADF 7FFF. */
        uint8_t request[]={1,2,0,0,0, 2,7,0,0xad,0x6f,4,0,0x3f,0xff,0x7f, 3,4,0,0,0,4,0};
        received=0;rc=send(client,0x20,request,sizeof(request),response,sizeof(response),&received,5000);
        printf("READ_EF_AD rc=%d bytes=%u\n",rc,received);if(rc)result=10;
        for(unsigned o=0;!result&&o+3<=received;){
            unsigned tag=response[o],len=le16(response+o+1);o+=3;
            if(len>received-o){result=11;break;}
            const uint8_t *v=response+o;
            if(tag==2&&len==4){printf("READ_RESULT result=%u error=%u\n",le16(v),le16(v+2));if(le16(v))result=12;}
            if(tag==0x10&&len==2)printf("READ_CARD_SW %02x%02x\n",v[0],v[1]);
            if(tag==0x11&&len>=2)printf("READ_AD_DATA bytes=%u mnc_length=%u\n",le16(v),len>=6?v[5]&15:0);
            o+=len;
        }
    }
    if(!result&&subscription_ok){
        if(boot){
            received=0;rc=send(client,0x2f,NULL,0,response,sizeof(response),&received,5000);
            result=rc?39:parse(response,received);
        }
        /* libqmi upstream a96371b6fc0541e2ee13df0d9e0e16cfbe23d0d4:
         * QMI UIM Subscription OK 0x40 releases Lumia's halt-subscription gate.
         * This changes the REAL modem state; never synthesizes Android READY.
         * Require actual provisioned/unlocked USIM; never bypass PIN or locks. */
        if(result){printf("Boot status refresh failed\n");}
        else if(appstate==7&&gw==0&&slot==1&&appindex==0){printf("REAL_USIM_READY no confirmation needed\n");}
        else if(gw!=0||slot!=1||appindex!=0||!aidlen||
           (appstate!=4&&appstate!=7)||persostate!=2||(pinstate!=2&&pinstate!=3)){
            printf("REFUSED Subscription OK: no verified provisioned unlocked USIM\n");result=40;
        }else{
            uint8_t config[]={0x10,4,0,7,0,0,0};unsigned halt=0;received=0;
            rc=send(client,0x3a,config,sizeof(config),response,sizeof(response),&received,5000);
            printf("GET_UIM_CONFIGURATION rc=%d bytes=%u\n",rc,received);
            if(rc)result=41;
            for(unsigned o=0;!result&&o+3<=received;){unsigned tag=response[o],len=le16(response+o+1);o+=3;if(len>received-o){result=42;break;}
                if(tag==2&&len==4){printf("CONFIG_RESULT result=%u error=%u\n",le16(response+o),le16(response+o+2));if(le16(response+o))result=43;}
                if(tag==0x12&&len==1){halt=response[o];printf("HALT_SUBSCRIPTION %u\n",halt);}
                o+=len;
            }
            if(!result&&halt){
                uint8_t ok[]={1,2,0,0,0,2,1,0,1};received=0;
                rc=send(client,0x40,ok,sizeof(ok),response,sizeof(response),&received,5000);
                printf("SUBSCRIPTION_OK rc=%d bytes=%u\n",rc,received);result=rc?44:parse(response,received);
            }else if(!result)printf("No subscription halt; no confirmation needed\n");
        }
    }
    if(!result&&boot){
        /* Confirm the actual UIM transition before enabling its radio subscription. */
        received=0;rc=send(client,0x2f,NULL,0,response,sizeof(response),&received,5000);
        result=rc?54:parse(response,received);
        if(!result&&(gw!=0||slot!=1||appindex!=0||appstate!=7||persostate!=2||
                      (pinstate!=2&&pinstate!=3))){
            puts("REFUSED primary radio: no genuine unlocked primary USIM READY");result=55;
        }
        if(!result){
            qmi_idl_service_object_type nas=dlsym(services,"nas_qmi_idl_service_object_v01");
            qmi_client_type c=NULL;uint64_t mask=0;
            rc=nas?init(nas,QMI_CLIENT_INSTANCE_ANY,NULL,NULL,NULL,5000,&c):-1;
            printf("NAS_PRIMARY_INIT rc=%d\n",rc);if(rc)result=56;
            else{
                received=0;rc=send(c,0x5c,NULL,0,response,sizeof(response),&received,5000);
                result=rc?57:active_mask(response,received,&mask);
                if(!result&&mask==0){
                    /* Only primary; does not set standby mode, DMS power, NV or RAT.
                     * Same wire request verified by EpicLPer/ipa-netmgr on MPSS.BO.2.5. */
                    uint8_t primary[]={0x14,8,0,1,0,0,0,0,0,0,0};received=0;
                    rc=send(c,0x4b,primary,sizeof(primary),response,sizeof(response),&received,5000);
                    printf("NAS_ENABLE_PRIMARY rc=%d bytes=%u\n",rc,received);
                    result=rc?58:parse(response,received);
                    if(!result){
                        received=0;rc=send(c,0x5c,NULL,0,response,sizeof(response),&received,5000);
                        result=rc?59:active_mask(response,received,&mask);
                    }
                }
                if(!result&&mask!=1){puts("REFUSED ambiguous active subscriptions");result=60;}
                release(c);
            }
        }
    }
    printf("UIM_CLIENT_RELEASE rc=%d\n",release(client));return result;
}
