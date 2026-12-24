#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include "../feeder_bench/config.h"
#include "../feeder_bench/tmc2209.h"
struct Rig { Feeder f; float p=8, fed=0, t=0, lo=99, hi=-99; bool jam=false;
  void run(float s, float pull, bool fil=true, bool btn=false, bool ok=true){ lo=99;hi=-99;
    for(int i=0;i<s*500;i++){ float v=f.update(.002f,fil,btn,ok,p/16,fed); if(!f.motorOn())v=0;
      fed+=v*.002f; p+=((jam?0:v)-pull)*.002f; if(p<0)p=0; if(p>16)p=16; lo=fminf(lo,p);hi=fmaxf(hi,p);} } };
struct Port { std::deque<uint8_t> rx; uint32_t reg[128]={0}; uint8_t cnt=250; bool alive=true;
  void write(const uint8_t*d,int n){ for(int i=0;i<n;i++)rx.push_back(d[i]); if(!alive)return; assert(tmc::crc(d,n-1)==d[n-1]);
    if(n==8){reg[d[2]&127]=d[3]<<24|d[4]<<16|d[5]<<8|d[6];cnt++;}
    else{uint32_t v=d[2]==2?cnt:reg[d[2]];uint8_t r[8]={5,0xff,d[2],uint8_t(v>>24),uint8_t(v>>16),uint8_t(v>>8),uint8_t(v),0};r[7]=tmc::crc(r,7);for(auto b:r)rx.push_back(b);} }
  void flush(){} int available(){return rx.size();} int read(){int b=rx.front();rx.pop_front();return b;} };
int main(){
  uint8_t q[]={5,0,0}; assert(tmc::crc(q,3)==0x48);
  static uint32_t clk=0; auto ms=[]{return clk++;};
  Port a; assert(tmc::begin(a,ms,0,.5f,.2f,.11f)); printf("IRUN/IHOLD %08x\n",a.reg[0x10]); assert((256>>(a.reg[0x6C]>>24&15))==tmc::MICROSTEPS && (a.reg[0]&4));
  Port b; b.alive=false; assert(!tmc::begin(b,ms,0,.5f,.2f,.11f));
  { Rig r; r.run(2,0); assert(r.fed==0); }                       // сам не стартує
  for(float pull: {0.f,1.f,5.f,13.f,15.f,30.f}){ Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(3,pull); r.run(60,pull);
    printf("екструдер %4.1f мм/с: каретка %.1f..%.1f мм, %s\n",pull,r.lo,r.hi,name(r.f.state)); assert(r.f.state==State::Feed && r.lo>0 && r.hi<16);}
  { Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(2,13); float m=99,M=0; for(int i=0;i<40;i++){r.run(.5,13);m=fminf(m,r.lo);M=fmaxf(M,r.hi);r.run(.5,0);m=fminf(m,r.lo);M=fmaxf(M,r.hi);} printf("ривки 0/13: %.1f..%.1f мм\n",m,M); assert(m>0&&M<16);}
  { Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(3,13); r.jam=true; float f0=r.fed; r.run(10,13); printf("затор: %s, подано %.0f мм\n",name(r.f.state),r.fed-f0); assert(r.f.state==State::Jam); r.jam=false; r.run(.1,0,true,false); r.run(.1,0,true,true); r.run(3,5); assert(r.f.state==State::Feed);}
  { Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(3,5); float f0=r.fed; r.run(20,5,false); printf("кінець нитки: %s, подано ще %.1f мм\n",name(r.f.state),r.fed-f0); assert(r.f.state==State::Done && r.fed-f0>=45 && r.fed-f0<47);}
  { Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(1,5); r.run(.02,5,false); r.run(1,5); assert(r.f.state==State::Feed); r.run(1,5,true,false,false); assert(r.f.state==State::NoSensor);}
  { Carriage c; float last=-1,x; auto h=[](float d){return 1.65f+.9f*powf(1+d*d/16,-1.5f);}; c.ratio(h(-2),h(-14),c.atRear); c.ratio(h(14),h(2),c.atFront);
    for(float y=-2;y<=14;y+=1){assert(c.position(h(y),h(y-12),x)); assert(x>=last); last=x;} assert(!c.position(1.65f,1.65f,x)); }
  { Config c; const Field&f=FIELDS[5]; assert(setField(c,f,"0,65")&&fabsf(c.runAmps-.65f)<1e-6f); assert(setField(c,f,"99")&&c.runAmps==.7f); for(auto t:{"","abc","1x","nan","inf"}) assert(!setField(c,f,t)); assert(c.runAmps==.7f);
    Config d; for(auto&g:FIELDS){float v=g.at(d);assert(v>=g.min&&v<=g.max);} assert(d.feed.tailMm==45&&d.feed.jamMm==150); }
  { Rig r; r.run(.2,0); r.run(.1,0,true,true); r.run(1,5); r.f.stop(); float a=r.fed; r.run(2,5); assert(r.fed==a && r.f.state==State::Empty); }
  puts("усе пройшло"); }
