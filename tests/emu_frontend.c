// Minimal libretro frontend without a screen: fe core.so content save_dir script...
// MODEL="Old 3DS" in the environment imitates that one. It only has its real 64 MB with a .cxi made with app/app.rsf.
//   w:N frames | until:file:N | k:BUTTON | t:x:y | shot:file.ppm
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "libretro.h"
static const char *dir; static unsigned key=99; static int fmt; static unsigned W,H; static unsigned char *img; static int tx=-1,ty;
static void lg(enum retro_log_level l,const char*f,...){ if(l<(getenv("FE_LOG")?0:3))return; va_list a;va_start(a,f);vfprintf(stderr,f,a);va_end(a);}
static bool env(unsigned c,void*d){
 switch(c&0xffff){
 case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback*)d)->log=lg; return true;
 case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char**)d=dir; return true;
 case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: fmt=*(int*)d; return true;
 case RETRO_ENVIRONMENT_GET_VARIABLE:{ struct retro_variable*v=d; v->value=NULL;
  if(strstr(v->key,"graphics_api"))v->value="Software";
  if(getenv("MODEL")&&strstr(v->key,"is_new_3ds"))v->value=getenv("MODEL");
  if(strstr(v->key,"language"))v->value="Spanish";
  return v->value!=NULL;}
 case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool*)d=false; return true;
 case RETRO_ENVIRONMENT_SET_HW_RENDER: return false;
 case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool*)d=true; return true;
 case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: case RETRO_ENVIRONMENT_SET_MESSAGE: case RETRO_ENVIRONMENT_SET_GEOMETRY: return true;
 } return false;}
static void video(const void*p,unsigned w,unsigned h,size_t pitch){ if(!p||p==(void*)-1)return; W=w;H=h; img=realloc(img,w*h*3);
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){unsigned v;unsigned char*o=img+3*(y*w+x);
  if(fmt==1){v=((unsigned*)((char*)p+y*pitch))[x];o[0]=v>>16;o[1]=v>>8;o[2]=v;}
  else{v=((unsigned short*)((char*)p+y*pitch))[x];o[0]=(v>>11)<<3;o[1]=(v>>5&63)<<2;o[2]=(v&31)<<3;}}}
static void aud(int16_t a,int16_t b){(void)a;(void)b;} static size_t audb(const int16_t*d,size_t n){(void)d;return n;}
static void poll_(void){}
static int16_t inp(unsigned p,unsigned dev,unsigned i,unsigned id){(void)i; if(p)return 0;
 if((dev&0xff)==RETRO_DEVICE_JOYPAD){ if(id==RETRO_DEVICE_ID_JOYPAD_MASK)return key<16?1<<key:0; return id==key;} return 0;}
int main(int c,char**v){ void*h=dlopen(v[1],RTLD_NOW); if(!h){puts(dlerror());return 1;} dir=v[3];
#define F(n) __typeof__(n)*p_##n=dlsym(h,#n)
 F(retro_set_environment);F(retro_set_video_refresh);F(retro_set_audio_sample);F(retro_set_audio_sample_batch);F(retro_set_input_poll);F(retro_set_input_state);F(retro_init);F(retro_load_game);F(retro_run);
 p_retro_set_environment(env);p_retro_set_video_refresh(video);p_retro_set_audio_sample(aud);p_retro_set_audio_sample_batch(audb);p_retro_set_input_poll(poll_);p_retro_set_input_state(inp);p_retro_init();
 struct retro_game_info g={.path=v[2]}; if(!p_retro_load_game(&g)){puts("load failed");return 1;}
 static const char*names[]={"B","Y","SELECT","START","UP","DOWN","LEFT","RIGHT","A","X","L","R"};
 for(int i=4;i<c;i++){ char*s=v[i];
  if(!strncmp(s,"w:",2))for(int n=atoi(s+2);n--;)p_retro_run();
  else if(!strncmp(s,"until:",6)){char f[512];int n=600;sscanf(s+6,"%511[^:]:%d",f,&n);while(n--){p_retro_run(); FILE*o=fopen(f,"r"); if(o){char b[4096];size_t k=fread(b,1,4095,o);b[k]=0;fclose(o);if(strstr(b,"END "))break;}} if(n<0){puts("TIMEOUT");_exit(2);}}
  else if(!strncmp(s,"k:",2)){for(unsigned k=0;k<12;k++)if(!strcmp(names[k],s+2))key=k; for(int n=5;n--;)p_retro_run(); key=99; for(int n=8;n--;)p_retro_run();}
  else if(!strncmp(s,"shot:",5)){FILE*o=fopen(s+5,"wb");fprintf(o,"P6 %u %u 255\n",W,H);fwrite(img,3,W*H,o);fclose(o);} }
 fflush(stdout); _exit(0);}
