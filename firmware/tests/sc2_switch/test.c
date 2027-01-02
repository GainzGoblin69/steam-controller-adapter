#include <stdio.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <stdlib.h>
#include "usb/usbh/hid/devices/vendors/valve/steam_controller_2.c"
#include "usb/usbd/modes/switch_pro_proto.h"
#include "apps/usb2usb/sc2_cfg.h"
static uint32_t T=1; uint32_t platform_time_ms(void){return T;}
static int MODE=USB_OUTPUT_MODE_SWITCH_PRO; usb_output_mode_t usbd_get_mode(void){return MODE;}
DeviceInterface* device_interfaces[CONTROLLER_TYPE_COUNT];
static uint8_t featid,feat[64],outrep[16]; static int nfeat,nout,busy, feat_inst, npoff;
bool tuh_hid_set_report(uint8_t a,uint8_t i,uint8_t id,uint8_t t,void*b,uint16_t n){ if(busy)return false; featid=id;feat_inst=i;memcpy(feat,b,n);nfeat++;if(!memcmp(id==1?feat+1:feat,"\x9f\x04off!",6)&&t==HID_REPORT_TYPE_FEATURE&&i==2)npoff++;return true;}
bool tuh_hid_send_report(uint8_t a,uint8_t i,uint8_t id,const void*b,uint16_t n){outrep[0]=id;memcpy(outrep+1,b,n);nout++;return true;}
uint8_t tuh_hid_interface_protocol(uint8_t a,uint8_t i){return 0;}
static int PIDV=0x1304;bool tuh_vid_pid_get(uint8_t a,uint16_t*v,uint16_t*p){*v=0x28DE;*p=PIDV;return true;}
static input_event_t ev; static int nev;
void router_submit_input(const input_event_t*e){ ev=*e;nev++;
  swpro_state_t s={.buttons=e->buttons,.lx=e->analog[0],.ly=e->analog[1],.rx=e->analog[2],.ry=e->analog[3],
   .zl=(e->buttons&JP_BUTTON_L2)!=0,.zr=(e->buttons&JP_BUTTON_R2)!=0,.battery=e->battery_level};
  swpro_set_state(&s); if(e->has_motion) swpro_add_motion(e->accel,e->gyro,e->accel_range,e->gyro_range);}
static int qx,qy,mw,mb,mk,mv,mp;
#include "usb/usbd/modes/mouse_mode.h"
void mouse_mode_input(const mouse_input_t*i){qx+=i->dx;qy+=i->dy;mw+=i->wheel;mb=i->buttons;mk=i->keys;mv+=i->volume;mp+=i->play;}
static int nsteam;void steam_mode_input(uint8_t a,uint8_t i,const uint8_t*r,uint16_t n){nsteam++;} void steam_mode_unmount(uint8_t a){}
static int fails; 
#define CHECK(c,...) do{ if(!(c)){fails++;printf("FAIL %d: ",__LINE__);printf(__VA_ARGS__);puts("");} }while(0)
#define NEAR(a,b,t) CHECK(fabs((a)-(b))<=(t),#a" = %f want %f",(double)(a),(double)(b))
static void w16(uint8_t*r,int o,int v){r[o]=v;r[o+1]=v>>8;}
typedef struct{uint32_t b;int lt,rt,lx,ly,rx,ry,lpx,lpy,rpx,rpy,a[3],g[3];}raw;
static void feed(int id,raw r){uint8_t p[64]={0};p[0]=id;memcpy(p+2,&r.b,4);w16(p,6,r.lt);w16(p,8,r.rt);w16(p,10,r.lx);w16(p,12,r.ly);w16(p,14,r.rx);w16(p,16,r.ry);
 int o=id==0x47?2:0;w16(p,18+o,r.lpx);w16(p,20+o,r.lpy);w16(p,24+o,r.rpx);w16(p,26+o,r.rpy);
 int m=id==0x47? 18+2+12+2 : 18+12+4; for(int i=0;i<3;i++){w16(p,m+2*i,r.a[i]);w16(p,m+6+2*i,r.g[i]);} sc2_process(1,2,p,id==0x42?54:46);}
static uint8_t rep[64];
static void sub(uint8_t c,const uint8_t*a,int n){uint8_t d[64]={1,0,0,1,0x40,0x40,0,1,0x40,0x40};d[10]=c;memcpy(d+11,a,n);swpro_handle_output(d,64,T);assert(swpro_next_report(T,rep));}
static int s16(const uint8_t*p){return (int16_t)(p[0]|p[1]<<8);}
int main(void){
 sc2_cfg_defaults(&sc2_cfg);CHECK(sc2_cfg_valid(&sc2_cfg),"defaults valid");uint8_t mac[6]={2,1,2,3,4,5}; swpro_init(mac);
 CHECK(swpro_next_report(T,rep)&&rep[0]==0x81&&rep[1]==1&&rep[3]==3&&rep[4]==5&&rep[9]==2,"identify");
 CHECK(!swpro_next_report(T,rep),"must be silent until 80 04");
 for(int k=2;k<4;k++){uint8_t h[64]={0x80,k};swpro_handle_output(h,64,T);CHECK(swpro_next_report(T,rep)&&rep[0]==0x81&&rep[1]==k,"ack %d",k);}
 uint8_t h[64]={0x80,4};swpro_handle_output(h,64,T);CHECK(swpro_next_report(T,rep)&&rep[0]==0x30,"stream");
 sub(2,(uint8_t[]){0},1);CHECK(rep[0]==0x21&&rep[13]==0x82&&rep[14]==2&&rep[17]==3&&!memcmp(rep+19,mac,6),"devinfo");
 // calibration the way SDL reads it
 sub(0x10,(uint8_t[]){0x20,0x60,0,0,24},5);CHECK(rep[13]==0x90&&rep[15]==0x20&&rep[16]==0x60&&rep[19]==24,"spi");
 double accS=4.0/(s16(rep+26)-s16(rep+20)), gyrS=936.0/(s16(rep+38)-s16(rep+32));
 sub(0x10,(uint8_t[]){0x3d,0x60,0,0,18},5);uint8_t*c=rep+20;
 int maxx=c[0]|(c[1]&15)<<8,cx=c[3]|(c[4]&15)<<8,cy=c[4]>>4|c[5]<<4,minx=c[6]|(c[7]&15)<<8;
 CHECK(cx==2048&&cy==2048&&maxx==0x6a4&&minx==0x6a4,"cal %d %d %d",cx,maxx,minx);
 sub(0x10,(uint8_t[]){0x26,0x80,0,0,26},5);CHECK(rep[20]==0xff,"user cal blank");
 sub(0x11,(uint8_t[]){0x26,0x80,0,0,2,0xb2,0xa1},7);sub(0x10,(uint8_t[]){0x26,0x80,0,0,2},5);CHECK(rep[20]==0xb2&&rep[21]==0xa1,"user cal store");
 sub(0x40,(uint8_t[]){1},1);sub(0x48,(uint8_t[]){1},1);
 raw z={0};
 for(int f=0;f<3;f++){int id=(int[]){0x42,0x45,0x47}[f];
  // sticks
  feed(id,z);swpro_next_report(T,rep);int x=rep[6]|(rep[7]&15)<<8,y=rep[7]>>4|rep[8]<<4;CHECK(abs(x-2048)<=14&&abs(y-2048)<=14,"centre %d %d",x,y);
  raw r=z;r.lx=32767;r.ly=32767;r.rx=-32767;r.ry=-32767;feed(id,r);swpro_next_report(T,rep);
  x=rep[6]|(rep[7]&15)<<8;y=rep[7]>>4|rep[8]<<4;int rx=rep[9]|(rep[10]&15)<<8,ry=rep[10]>>4|rep[11]<<4;
  NEAR(x,0xea4,16);NEAR(y,0xea4,30);NEAR(rx,0x15c,16);NEAR(ry,0x15c,30);
  // motion: rest face up, 1g on SC2 +Z (16384), decode as SDL's Switch driver
  r=z;r.a[2]=16384; r.g[0]=1000;r.g[1]=2000;r.g[2]=3000; feed(id,r);feed(id,r);swpro_next_report(T,rep);
  double A[3],G[3];for(int i=0;i<3;i++){A[i]=s16(rep+13+2*i)*accS;G[i]=s16(rep+19+2*i)*gyrS;}
  double sa[3]={-A[1],A[2],-A[0]},sg[3]={-G[1],G[2],-G[0]};
  NEAR(sa[0],0,.01);NEAR(sa[1],1,.01);NEAR(sa[2],0,.01);            // SDL frame: gravity on +Y
  double d=2000/32768.0; NEAR(sg[0],1000*d,.3);NEAR(sg[1],3000*d,.3);NEAR(sg[2],-2000*d,.3);
  CHECK(!memcmp(rep+13,rep+25,12)&&!memcmp(rep+13,rep+37,12),"3 samples");
 }
 // every button -> expected Switch bits (byte3, byte4&0x7f, byte5)
 struct{uint32_t b;int r,m,l;const char*n;}M[]={{1,4,0,0,"A->B"},{2,8,0,0,"B->A"},{4,1,0,0,"X->Y"},{8,2,0,0,"Y->X"},{0x10,0,0x20,0,"QAM->Capture"},
 {0x20,0,4,0,"R3"},{0x40,0,2,0,"Plus"},{0x80,8,0,0,"R4->A"},{0x100,4,0,0,"R5->B"},{0x200,0x40,0,0,"R"},{0x400,0,0,1,"down"},{0x800,0,0,4,"right"},
 {0x1000,0,0,8,"left"},{0x2000,0,0,2,"up"},{0x4000,0,1,0,"Minus"},{0x8000,0,8,0,"L3"},{0x10000,0,0x10,0,"Home"},{0x20000,2,0,0,"L4->X"},{0x40000,1,0,0,"L5->Y"},
 {0x80000,0,0,0x40,"L"},{0x400000,0,4,0,"rpad click"},{0x800000,0x80,0,0,"ZR"},{0x8000000,0,0,0x80,"ZL"},{0x100000,0,0,0,"touch only"},{0x10000000,0,0,0,"grip only"}};
 for(unsigned i=0;i<sizeof M/sizeof*M;i++){raw r=z;r.b=M[i].b;feed(0x45,r);swpro_next_report(T,rep);CHECK(rep[3]==M[i].r&&(rep[4]&0x7f)==M[i].m&&rep[5]==M[i].l,"%s got %x %x %x",M[i].n,rep[3],rep[4],rep[5]);}
 feed(0x45,z);raw r=z;r.rt=8000;feed(0x45,r);swpro_next_report(T,rep);CHECK(rep[3]==0x80,"analog ZR");
 // right pad: resting thumb inert; swipe right moves camera right; stick wins if bigger
 r=z;r.b=0x200000;r.rpx=15000;r.rpy=9000;feed(0x45,r);CHECK(ev.analog[2]==128&&ev.analog[3]==127||ev.analog[2]==128&&ev.analog[3]==128,"rest %d %d",ev.analog[2],ev.analog[3]);
 r.rpx=-7000;feed(0x45,r);CHECK(ev.analog[2]<=2,"swipe left %d",ev.analog[2]); r.rpx=15000;r.rpy=30000;feed(0x45,r);CHECK(ev.analog[3]<=2,"swipe up %d",ev.analog[3]);
 feed(0x45,z);CHECK(ev.analog[2]==128,"lift");
 // left pad click = dpad, latched
 r=z;r.b=0x6000000;r.lpx=20000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_DR,"lpad right %x",ev.buttons);r.lpx=-20000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_DR,"latched");
 feed(0x45,z);r.lpx=0;r.lpy=20000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_DU,"lpad up %x",ev.buttons);feed(0x45,z);
 // chord
 uint32_t P4=0x80|0x100|0x20000|0x40000;r=z;r.b=P4|4;feed(0x45,r);CHECK(ev.buttons==0,"chord swallowed");T+=500;feed(0x45,r);CHECK(sc2_map_take_mode_request()==-1,"too early");
 T+=200;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_XINPUT,"-> xbox");r.b=0x80;feed(0x45,r);CHECK(ev.buttons==0,"tail swallowed");feed(0x45,z);
 r.b=P4|8;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==-1,"already switch");feed(0x45,z);
 MODE=USB_OUTPUT_MODE_XINPUT;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_SWITCH_PRO,"-> switch");feed(0x45,z);MODE=USB_OUTPUT_MODE_SWITCH_PRO;
 // rumble
 uint8_t rr[64]={0x10,0,0,1,0x40,0x40,0,1,0x40,0x40},L,Rr;swpro_handle_output(rr,64,T);swpro_get_rumble(T,&L,&Rr);CHECK(!L&&!Rr,"neutral must be silent %d %d",L,Rr);
 uint8_t mx[64]={0x10,0,0x74,0xc8,0x3d,0x72,0,1,0x40,0x40};swpro_handle_output(mx,64,T);swpro_get_rumble(T,&L,&Rr);CHECK(L>=250&&!Rr,"left full %d %d",L,Rr);
 swpro_get_rumble(T+300,&L,&Rr);CHECK(!L,"expiry");
 // SDL amplitude table spot checks (value/65535)
 int tab[][2]={{0x10,2192},{0x20,7698},{0x40,15067},{0x80,30134},{0xa0,42616},{0xc8,65535}};for(int i=0;i<6;i++){mx[3]=tab[i][0];mx[5]=0x40;mx[4]=0;swpro_handle_output(mx,64,T);swpro_get_rumble(T,&L,&Rr);NEAR(L/255.0,tab[i][1]/65535.0,.02);}

#define FLUSH {uint8_t h_[3];while(sc2_map_haptic(h_))sc2_map_haptic_sent(h_[0]);}
 FLUSH device_output_config_t cfg={.rumble_left=255,.rumble_right=0};nout=0;sc2_task(1,2,&cfg);CHECK(nout==1&&outrep[0]==0x80&&outrep[4]==0xff&&outrep[5]==0xff&&outrep[7]==0&&outrep[8]==0,"rumble L only");
 cfg.rumble_left=0;sc2_task(1,2,&cfg);CHECK(nout==2&&!outrep[4],"explicit stop");T+=100;sc2_task(1,2,&cfg);CHECK(nout==2,"quiet");
 // heartbeat: retry when busy, alternate forms, only the active slot
 T+=0;feed(0x45,z);nfeat=0;T+=990;busy=1;sc2_task(1,2,&cfg);CHECK(nfeat==0,"busy");busy=0;feed(0x45,z);sc2_task(1,2,&cfg);sc2_task(1,3,&cfg);CHECK(nfeat==1&&feat_inst==2,"active slot only %d",nfeat);
 int a=featid;feed(0x45,z);T+=999;feed(0x45,z);T+=2;sc2_task(1,2,&cfg);CHECK(featid!=a,"alternates");CHECK(featid?feat[0]==1&&feat[1]==0x87:feat[0]==0x87,"form");
 // controller off releases held input
 r=z;r.b=1;r.lx=32767;feed(0x45,r);uint8_t off[2]={0x79,1};sc2_process(1,2,off,2);CHECK(!ev.buttons&&ev.analog[0]==128,"off->neutral");
 feed(0x45,r);T+=1100;sc2_task(1,2,&cfg);CHECK(!ev.buttons,"timeout->neutral");
 int n=nev;uint8_t kb[8]={0x01,0,4};sc2_process(1,0,kb,8);CHECK(nev==n,"desktop keyboard ignored");
 // gyro stops if stream stops
 r=z;r.g[2]=5000;feed(0x45,r);swpro_next_report(T,rep);CHECK(s16(rep+23)!=0,"gyro on");swpro_next_report(T+200,rep);CHECK(s16(rep+23)==0,"gyro off");
 // ---- user settings ----
 sc2_profile_t*S=&sc2_cfg.p[PROFILE_SWITCH],*X=&sc2_cfg.p[PROFILE_XBOX];feed(0x45,z);
 S->map[SRC_A]=OUT_RIGHT;S->map[SRC_B]=OUT_BOTTOM;r=z;r.b=1;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_B2,"A/B swap %x",ev.buttons);
 MODE=USB_OUTPUT_MODE_XINPUT;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_B1,"xbox layout separate");
 r=z;r.rt=16000;feed(0x45,r);CHECK(ev.analog[ANALOG_R2]==125&&!ev.buttons,"xbox trigger travel %d %x",ev.analog[ANALOG_R2],ev.buttons);
 X->map[SRC_RT]=OUT_L2;feed(0x45,r);CHECK(ev.analog[ANALOG_L2]==125&&!ev.analog[ANALOG_R2],"trigger swap keeps travel");
 X->map[SRC_RT]=OUT_TOP;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_B4&&!ev.analog[ANALOG_R2],"trigger as button");
 X->map[SRC_L4]=OUT_R2;r=z;r.b=0x20000;feed(0x45,r);CHECK(ev.analog[ANALOG_R2]==255,"back button as trigger");
 r=z;r.b=0x20000000;X->map[SRC_LGRIP]=OUT_L3;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_L3,"grip touch");
 MODE=USB_OUTPUT_MODE_SWITCH_PRO;S->trigger_point=50;r=z;r.rt=15000;feed(0x45,r);CHECK(!ev.buttons,"below point");r.rt=17000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_R2,"past point");
 S->lstick_dead=20;r=z;r.lx=5000;feed(0x45,r);CHECK(ev.analog[0]==128,"dead %d",ev.analog[0]);r.lx=8000;feed(0x45,r);CHECK(ev.analog[0]>128&&ev.analog[0]<140,"smooth edge %d",ev.analog[0]);
 r.lx=32767;feed(0x45,r);CHECK(ev.analog[0]>=254,"full travel kept %d",ev.analog[0]);r.lx=-23170;r.ly=23170;feed(0x45,r);CHECK(abs((128-ev.analog[0])-90)<4&&abs((128-ev.analog[1])-90)<4,"diagonal %d %d",ev.analog[0],ev.analog[1]);
 for(int d=0;d<=50;d+=5)for(int a=-32767;a<=32767;a+=4369)for(int c=-32767;c<=32767;c+=4369){S->lstick_dead=d;r=z;r.lx=a;r.ly=c;feed(0x45,r);CHECK((ev.analog[0]>=128)==(a>=0)||ev.analog[0]==128,"sign");}
 S->lstick_dead=0;S->invert=INV_RSTICK_Y|INV_YAW;r=z;r.ry=32767;r.g[2]=1000;feed(0x45,r);CHECK(ev.analog[3]>=254,"invert Y");CHECK(ev.gyro[1]==-1000,"invert yaw %d",ev.gyro[1]);
 S->invert=0;S->gyro_yaw=250;r.g[2]=20000;feed(0x45,r);CHECK(ev.gyro[1]==32767,"gyro clamps");S->gyro_yaw=50;feed(0x45,r);CHECK(ev.gyro[1]==10000,"gyro half");
 S->rpad_mode=PAD_DPAD;r=z;r.b=0x600000;r.rpx=-20000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_DL,"rpad dpad %x",ev.buttons);feed(0x45,z);r.rpx=0;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_R3,"centre press = its button %x",ev.buttons);
 S->lpad_mode=PAD_LEFT_STICK;S->lpad_sens=50;r=z;r.b=0x2000000;feed(0x45,r);r.lpx=20000;feed(0x45,r);CHECK(abs(ev.analog[0]-128-63)<3,"half sens %d",ev.analog[0]);feed(0x45,z);
 CHECK(sc2_map_rumble(200,MODE)==200,"rumble 100");S->rumble=200;CHECK(sc2_map_rumble(200,MODE)==255,"rumble clamp");S->rumble=0;CHECK(!sc2_map_rumble(200,MODE),"rumble off");
 r=z;r.b=P4|0x2000;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_SETUP,"-> setup");feed(0x45,z);
 MODE=USB_OUTPUT_MODE_SETUP;r=z;r.b=8;feed(0x45,r);CHECK(sc2_live.pressed==(1u<<SRC_Y)&&(sc2_live.flags&1),"live view");r.b=P4|8;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_SWITCH_PRO,"leave setup");
 sc2_cfg_t bad=sc2_cfg;bad.p[1].map[3]=99;CHECK(!sc2_cfg_valid(&bad),"bad map rejected");bad=sc2_cfg;bad.version=9;CHECK(!sc2_cfg_valid(&bad),"bad version rejected");
 // ---- PS5 layout ----
 MODE=USB_OUTPUT_MODE_DUALSENSE;sc2_cfg_defaults(&sc2_cfg);S=&sc2_cfg.p[PROFILE_PS5];sc2_live=(sc2_live_t){0};feed(0x45,z);
 r=z;r.lt=16384;feed(0x45,r);CHECK(ev.analog[ANALOG_L2]>120&&ev.analog[ANALOG_L2]<135&&!(ev.buttons&JP_BUTTON_L2),"PS5 trigger travel %d",ev.analog[ANALOG_L2]);
 CHECK(!ev.touch[0].active&&!ev.touch[1].active,"no touch");
 r=z;r.b=0x200000;r.rpx=0;r.rpy=0;feed(0x45,r);CHECK(ev.touch[0].active&&!ev.touch[1].active,"right thumb first = finger 1");NEAR(ev.touch[0].x,49152,40);NEAR(ev.touch[0].y,32768,40);
 CHECK(ev.analog[2]==128,"pad doesn't move the stick");
 r.b|=0x2000000;r.lpx=-32768;r.lpy=32767;feed(0x45,r);CHECK(ev.touch[0].active&&ev.touch[1].active,"both");NEAR(ev.touch[0].x,49152,40);NEAR(ev.touch[1].x,0,4);NEAR(ev.touch[1].y,0,4);
 r.b=0x2000000;feed(0x45,r);CHECK(!ev.touch[0].active&&ev.touch[1].active,"finger 2 keeps its slot");
 feed(0x45,z);r=z;r.b=0x2000000;r.lpx=32767;feed(0x45,r);CHECK(ev.touch[0].active,"left alone = finger 1");NEAR(ev.touch[0].x,32767,4);
 S->lpad_mode=PAD_TOUCH;feed(0x45,r);NEAR(ev.touch[0].x,65535,4);
 feed(0x45,z);r=z;r.b=0x600000;feed(0x45,r);CHECK(ev.buttons==JP_BUTTON_A2,"pad press = touchpad press %x",ev.buttons);
 S->rpad_mode=PAD_RIGHT_STICK;feed(0x45,z);feed(0x45,r);CHECK(!ev.touch[0].active,"stick pad sends no touch");
 S->map[SRC_L4]=OUT_BOTTOM;sc2_cfg.p[PROFILE_SWITCH].map[SRC_L4]=OUT_TOP;S->gyro_yaw=50;feed(0x45,z);
 for(int i=0;i<32;i++){r=z;r.b=1u<<i;r.g[2]=2000;feed(0x45,r);if(sc2_live.pressed==1u<<SRC_L4)break;}CHECK(ev.buttons==JP_BUTTON_B1,"back button remap %x",ev.buttons);CHECK(ev.gyro[1]==1000,"gyro speed %d",ev.gyro[1]);
 feed(0x45,z);MODE=USB_OUTPUT_MODE_XINPUT;r=z;r.b=P4|2;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_DUALSENSE,"-> PS5");feed(0x45,z);
 r=z;r.b=P4|0x10000;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==-1,"Steam button left alone");feed(0x45,z);r.b=P4|1;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_STEAM,"-> Steam");feed(0x45,z);
 {int n=nev;MODE=USB_OUTPUT_MODE_STEAM;r=z;r.b=1;feed(0x45,r);CHECK(nev==n&&nsteam,"Steam mode bypasses the mapper");r.b=P4|4;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_XINPUT,"leaves Steam mode");feed(0x45,z);MODE=USB_OUTPUT_MODE_XINPUT;}
 // ---- mouse ----
 MODE=USB_OUTPUT_MODE_XINPUT;feed(0x45,z);r=z;r.b=P4|0x400;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_MOUSE,"-> mouse");feed(0x45,z);
 MODE=USB_OUTPUT_MODE_MOUSE;{int n=nev;const int RT_=0x200000,LT_=0x2000000;
#define ZERO qx=qy=mw=0
 // entering with the buttons still held must do nothing
 r=z;r.b=P4|0x400|RT_;r.rt=32767;ZERO;feed(0x45,r);r.rpx=9000;feed(0x45,r);CHECK(!qx&&!mb,"combo does nothing");feed(0x45,z);
 r=z;r.b=RT_;r.rpx=-20000;r.rpy=20000;ZERO;feed(0x45,r);CHECK(!qx&&!qy,"landing doesn't move");
 for(int i=0;i<100;i++){r.rpx+=400;r.rpy-=200;feed(0x45,r);}CHECK(abs(qx-666)<=2&&abs(qy-333)<=2,"right and down %d %d",qx,qy);CHECK(!mw&&!mb,"only movement");
 ZERO;for(int i=0;i<500;i++){raw q=r;q.rpx+=i%3*20;q.rpy-=i%2*30;feed(0x45,q);}CHECK(!qx&&!qy,"resting thumb is still %d %d",qx,qy);
 ZERO;for(int i=0;i<1000;i++){r.rpx-=7;feed(0x45,r);}CHECK(abs(qx+116)<=2,"slow slide counts %d",qx);
 ZERO;feed(0x45,z);r.rpx=30000;r.rpy=-30000;feed(0x45,r);CHECK(!qx&&!qy,"lift and land elsewhere");
 ZERO;r.rpx=0;feed(0x45,r);CHECK(!qx,"jump ignored");
 sc2_cfg.mouse_speed=200;for(int i=0;i<60;i++){r.rpx+=100;feed(0x45,r);}CHECK(abs(qx-200)<=2,"double speed %d",qx);sc2_cfg.mouse_speed=0;
 // clicks, and dragging
 r.rt=32767;ZERO;feed(0x45,r);CHECK(mb==1,"right trigger = left click %d",mb);r.rpx+=600;feed(0x45,r);CHECK(mb==1&&qx==10,"drag %d",qx);
 r.rt=9500;feed(0x45,r);CHECK(mb==1,"held while easing off");r.rt=3000;feed(0x45,r);CHECK(!mb,"released");
 r.lt=32767;feed(0x45,r);CHECK(mb==2,"left trigger = right click %d",mb);r.rt=32767;feed(0x45,r);CHECK(mb==3,"both");
 uint8_t off[2]={0x79,1};sc2_process(1,2,off,2);CHECK(!mb,"controller off lets go");feed(0x45,z);
 // scroll
 r=z;r.b=LT_;r.lpy=-20000;ZERO;feed(0x45,r);for(int i=0;i<100;i++){r.lpy+=400;feed(0x45,r);}CHECK(mw==8&&!qx&&!qy&&!mb,"thumb up = wheel up %d",mw);
 sc2_cfg.scroll_flip=1;ZERO;for(int i=0;i<50;i++){r.lpy-=400;feed(0x45,r);}CHECK(mw>=3,"flipped %d",mw);sc2_cfg.scroll_flip=0;
 r=z;r.b=0xD|0xC000;ZERO;feed(0x45,r);CHECK(!mb&&!qx&&!mw&&!mk,"other buttons do nothing");
#define GO(ms) for(int i=0;i<(ms)/4;i++){T+=4;feed(0x45,r);}
 r=z;r.b=2;feed(0x45,r);CHECK(mb==MOUSE_BACK,"B = back %d",mb);r.b=0;feed(0x45,r);CHECK(!mb,"B released");
 r.b=0x1000;feed(0x45,r);CHECK(mk==KEY_LEFT,"D-pad left %d",mk);r.b=0x800;feed(0x45,r);CHECK(mk==KEY_RIGHT,"D-pad right %d",mk);r.b=0;feed(0x45,r);CHECK(!mk,"key released");
 // scrubbing: count key presses
#define TAPS(ms) ({int c=0,o=0;for(int i=0;i<(ms)/4;i++){T+=4;feed(0x45,r);c+=mk&&!o;o=mk;}c;})
 T+=50;r.b=0x800;int t=TAPS(200);CHECK(t==1,"short press = one step %d",t);r.b=0;TAPS(40);r.b=0x800;t=TAPS(1000);CHECK(t>=4&&t<=5,"first second %d",t);TAPS(3000);t=TAPS(1000);CHECK(t>=11&&t<=13,"up to speed %d",t);r.b=0;t=TAPS(200);CHECK(!t&&!mk,"stops at once");
 mp=0;r.b=0x2000;GO(500)CHECK(mp==1&&!mk,"D-pad up = play/pause once %d",mp);r.b=0;GO(20)r.b=0x400;GO(500)CHECK(mp==2,"down too %d",mp);r.b=0;GO(20)
 mp=0;r.b=P4;GO(20)r.b=P4|0x2000;GO(200)r.b=0;GO(20)CHECK(!mp,"combo doesn't play");sc2_map_take_mode_request();
 // haptics: ticks while sliding, one per wheel step
#define TK(ms) for(int i=0;i<(ms)/4;i++){T+=4;feed(0x45,r);nout=0;outrep[0]=0;sc2_task(1,2,0);if(nout&&outrep[0]==0x82){if(outrep[1])tr++;else tl++;g=(int8_t)outrep[3];cmd=outrep[2];}}
 {int tl=0,tr=0,g=0,cmd=0,nev0=nev;FLUSH r=z;r.b=0x200000;r.rpx=-30000;feed(0x45,r);TK(200)CHECK(!tr&&!tl,"landing and resting are silent");for(int i=0;i<150;i++){r.rpx+=400;TK(4)}CHECK(tr>=18&&tr<=20&&!tl&&cmd==1&&g==-2,"pointer ticks %d %d gain %d",tr,cmd,g);
 r=z;r.b=0x2000000;r.lpy=-20000;tr=0;ZERO;feed(0x45,r);for(int i=0;i<100;i++){r.lpy+=400;TK(4)}CHECK(tl==mw&&tl==8&&!tr,"scroll ticks %d for %d steps",tl,mw);
 sc2_cfg.pad_haptics=HAPTICS_OFF;tl=0;for(int i=0;i<100;i++){r.lpy-=400;TK(4)}CHECK(!tl,"off is off");sc2_cfg.pad_haptics=0;feed(0x45,z);
 MODE=USB_OUTPUT_MODE_SWITCH_PRO;tl=tr=0;r=z;r.b=1<<22;TK(400)CHECK(tr==1&&!tl&&cmd==2&&g==2,"pad press clicks once in games %d %d %d",tr,cmd,g);r.b|=1<<26;sc2_cfg.pad_haptics=HAPTICS_STRONG;TK(40)CHECK(tl==1&&g==8,"left, strong %d",g);sc2_cfg.pad_haptics=0;
 r=z;r.b=0x200000;for(int i=0;i<100;i++){r.rpx+=300;TK(4)}CHECK(tr==1,"no ticks while aiming in games");
 MODE=USB_OUTPUT_MODE_STEAM;feed(0x45,z);tr=0;r=z;r.b=1<<22;TK(40)CHECK(!tr,"Steam plays its own");MODE=USB_OUTPUT_MODE_MOUSE;feed(0x45,z);nev=nev0;}
 r=z;
 mv=0;r.ly=32767;feed(0x45,r);CHECK(mv==1,"stick up = one step louder at once %d",mv);GO(1000)CHECK(mv>=10&&mv<=14,"held: about 12 a second %d",mv);r.ly=0;GO(100)
 mv=0;r.ly=-18000;GO(1000)CHECK(mv<=-3&&mv>=-6,"half way down: slower and quieter %d",mv);r.ly=0;GO(100)
 mv=0;r.ly=12000;r.lx=32767;GO(500)CHECK(!mv,"sideways is not volume");r.lx=3000;r.ly=-4000;GO(500)CHECK(!mv,"drift is not volume");r=z;GO(20)
 ZERO;r.rx=32767;GO(1000)CHECK(qx>640&&qx<720&&!qy,"right stick: slow pointer %d",qx);ZERO;r.rx=12000;GO(1000)CHECK(qx>20&&qx<90,"gentle near the middle %d",qx);
 ZERO;r.rx=3000;r.ry=-3000;GO(2000)CHECK(!qx&&!qy,"right stick drift ignored");
 ZERO;r.rx=0;r.ry=32767;GO(500)CHECK(qy<-300&&!qx,"stick up = pointer up %d",qy);
 sc2_cfg.mouse_rstick=RSTICK_SCROLL;ZERO;GO(1000)CHECK(mw>=22&&mw<=26&&!qy,"stick scroll up %d",mw);ZERO;r.ry=-32767;GO(1000)CHECK(mw<=-22&&mw>=-26,"stick scroll down %d",mw);
 sc2_cfg.mouse_rstick=RSTICK_ARROWS;ZERO;GO(8)CHECK(mk==KEY_DOWN&&!qy&&!mw,"arrows %d",mk);r.ry=0;r.rx=-30000;GO(8)CHECK(mk==KEY_LEFT,"arrow left %d",mk);r.rx=-17000;GO(8)CHECK(mk==KEY_LEFT,"steady at the edge");r.rx=0;GO(8)CHECK(!mk,"arrow released");
 sc2_cfg.mouse_rstick=RSTICK_OFF;ZERO;r.rx=32767;GO(200)CHECK(!qx&&!mk&&!mw,"off");sc2_cfg.mouse_rstick=0;
 r.b=0x1002;feed(0x45,r);CHECK(mk&&mb,"held");{uint8_t o[2]={0x79,1};sc2_process(1,2,o,2);}CHECK(!mk&&!mb,"controller off lets go of keys");feed(0x45,z);r=z;CHECK(sc2_map_take_mode_request()==-1,"no request");
 r.b=P4|2;feed(0x45,r);T+=700;feed(0x45,r);CHECK(sc2_map_take_mode_request()==USB_OUTPUT_MODE_DUALSENSE,"leaves mouse mode");feed(0x45,z);
 CHECK(nev==n+2,"nothing goes to the gamepad path but the release (%d)",nev-n);}
 {sc2_cfg_t q;sc2_cfg_defaults(&q);q.mouse_speed=251;CHECK(!sc2_cfg_valid(&q),"speed limit");}
 // ---- turn off when unused ----
 for(int m=0;m<2;m++){MODE=m?USB_OUTPUT_MODE_STEAM:USB_OUTPUT_MODE_SWITCH_PRO;int offs=0,at=0;
#define MIN(n,code) for(int k=0;k<(n)*600;k++){T+=100;code;feed(0x45,r);npoff=0;sc2_task(1,2,0);if(npoff){if(!offs)at=k;offs+=npoff;}}
 r=z;r.lx=6000;r.a[2]=16384;sc2_cfg.idle_off=0;feed(0x45,r);MIN(30,)CHECK(!offs,"never by default");
 sc2_cfg.idle_off=5;r.b=1;feed(0x45,r);r.b=0;feed(0x45,r);MIN(4,r.a[0]=k%3*60;r.lx=6000+k%5*100)CHECK(!offs,"not early");MIN(2,)CHECK(offs==6&&at>=595&&at<=602,"off after 5 min despite noise and drift (%d at %d)",offs,at);
 offs=0;r.rx=9000;feed(0x45,r);MIN(4,)CHECK(!offs,"stick counts as use");r.a[1]=2000;MIN(4,)CHECK(!offs,"picking it up counts");r.b=1;MIN(4,)CHECK(!offs,"button counts");r.b=0;MIN(4,)CHECK(!offs,"release counts");
 r.b=1u<<28;MIN(2,)CHECK(offs,"grip sensor alone doesn't");
 offs=0;T+=5000;MIN(4,)CHECK(!offs,"fresh start after being off");PIDV=0x1302;MIN(5,)CHECK(!offs,"not while on a cable");PIDV=0x1304;}
 sc2_cfg.idle_off=0;MODE=USB_OUTPUT_MODE_XINPUT;feed(0x45,z);{sc2_cfg_t q;sc2_cfg_defaults(&q);q.idle_off=60;CHECK(sc2_cfg_valid(&q),"60 ok");q.idle_off=121;CHECK(!sc2_cfg_valid(&q),"121 refused");}
 // ---- settings from 1.0 ----
 {uint8_t v1[104];sc2_cfg_t d,o;sc2_cfg_defaults(&d);memcpy(v1,&d,104);v1[0]=1;v1[1]=START_SWITCH;v1[8]=OUT_TOP;CHECK(sc2_cfg_upgrade(&o,v1,104),"v1 loads");
 CHECK(o.version==2&&o.start_mode==START_SWITCH&&o.p[0].map[0]==OUT_TOP&&o.p[PROFILE_PS5].lpad_mode==PAD_TOUCH_HALF,"v1 kept, PS5 added");
 CHECK(sc2_cfg_upgrade(&o,(uint8_t*)&d,sizeof d),"v2 loads");CHECK(!sc2_cfg_upgrade(&o,v1,100)&&!sc2_cfg_upgrade(&o,(uint8_t*)&d,104),"bad sizes refused");v1[9]=99;CHECK(!sc2_cfg_upgrade(&o,v1,104)&&sc2_cfg_valid(&o),"bad v1 -> defaults");}
 printf(fails?"%d FAILED\n":"all passed\n",fails);return fails!=0;}
