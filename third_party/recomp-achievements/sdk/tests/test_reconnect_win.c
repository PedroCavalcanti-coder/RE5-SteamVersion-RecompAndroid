/* Windows: the same check as test_reconnect, with a named pipe launcher in a thread. Build it with
 * the library sources (MinGW or MSVC) and run it: it prints PASS or FAIL. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "rl_achievements.h"
#define PIPE "\\\\.\\pipe\\rltest"
static char names[2][4000][24]; static int counts[2];
static HANDLE mk(void){ return CreateNamedPipeA(PIPE, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT, 2, 4096, 4096, 0, NULL); }
static DWORD WINAPI server(LPVOID x){
  HANDLE p = mk(); int c;
  for (c=0;c<2;c++){
    static char buf[1<<20]; size_t len=0; DWORD got; int done=0;
    ConnectNamedPipe(p,NULL);
    HANDLE next = mk();
    while(!done && ReadFile(p, buf+len, 65536, &got, NULL) && got){
      char* nl; len+=got;
      while((nl=memchr(buf,'\n',len))){
        *nl=0; char* q=strstr(buf,"\"name\":\""); char nm[24]={0};
        if(q){ strncpy(nm,q+8,20); char* e=strchr(nm,'"'); if(e)*e=0; } else if(strstr(buf,"\"hello\"")) strcpy(nm,"hello"); else strcpy(nm,"?");
        if(counts[c]<4000) strcpy(names[c][counts[c]++],nm);
        if(!strcmp(nm,"drop_me")) done=1;
        if(!strcmp(nm,"go_slow")) Sleep(2000);
        size_t l=(size_t)(nl-buf)+1; memmove(buf,buf+l,len-l); len-=l;
      }
    }
    DisconnectNamedPipe(p); CloseHandle(p); p=next;
  }
  return 0;
}
static void frames(int n){ while(n--){ rl_ach_frame(); Sleep(2);} }
int main(void){
  LARGE_INTEGER f,a,b; double slow=0; int i; char nm[620];
  CreateThread(NULL,0,server,NULL,0,NULL); Sleep(100);
  SetEnvironmentVariableA("RL_SESSION","rltest"); _putenv("RL_SESSION=rltest");
  if(!rl_ach_init("",NULL,NULL)){ printf("not connected\n"); return 1; }
  frames(20); rl_ach_event("drop_me"); frames(50); rl_ach_event("while_away");
  for(i=0;i<2000 && !rl_ach_connected();i++) frames(1);
  frames(20); rl_ach_event("go_slow"); frames(5);
  QueryPerformanceFrequency(&f);
  memset(nm,'x',600); nm[600]=0;
  for(i=0;i<1500;i++){ char n[640]; sprintf(n,"%04d_%s",i,nm); QueryPerformanceCounter(&a); rl_ach_event(n); QueryPerformanceCounter(&b); double t=(double)(b.QuadPart-a.QuadPart)/f.QuadPart; if(t>slow)slow=t; }
  printf("slowest_ms=%.2f\n", slow*1000);
  DWORD t0=GetTickCount(); while(GetTickCount()-t0<6000) frames(1);
  rl_ach_event("last"); rl_ach_shutdown(); Sleep(300);
  int big=0; for(i=0;i<counts[1];i++) if(names[1][i][0]=='0'||names[1][i][0]=='1') big++;
  printf("first: %d [%s,%s] second: %d [%s,%s,%s] big=%d last=%s\n",counts[0],names[0][0],names[0][1],counts[1],names[1][0],names[1][1],names[1][2],big,names[1][counts[1]-1]);
  int ok = counts[0]==2 && !strcmp(names[1][0],"hello") && !strcmp(names[1][1],"while_away") && big==1500 && !strcmp(names[1][counts[1]-1],"last") && slow<0.05;
  printf(ok?"PASS\n":"FAIL\n"); return !ok;
}
