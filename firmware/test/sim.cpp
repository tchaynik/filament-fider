#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include "../feeder_bench/buttons.h"
#include "../feeder_bench/config.h"
#include "../feeder_bench/cli.h"
#include "../feeder_bench/light.h"
#include "../feeder_bench/tmc2209.h"
struct Rig { void go(){ assert(f.setAutomatic(true)); run(.1,0); } Feeder f; float p=8, fed=0, t=0, lo=99, hi=-99; bool jam=false;
  void run(float s, float pull, bool fil=true, bool btn=false, bool ok=true, bool com=true){ lo=99;hi=-99;
    for(int i=0;i<s*500;i++){ float v=f.update(.002f,fil,com,btn,ok,p/16,fed); if(!f.motorOn())v=0;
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
  for(float pull: {0.f,1.f,5.f,13.f,15.f,30.f}){ Rig r; r.run(.2,0); r.go(); r.run(3,pull); r.run(60,pull);
    printf("екструдер %4.1f мм/с: каретка %.1f..%.1f мм, %s\n",pull,r.lo,r.hi,name(r.f.state)); assert(r.f.state==State::Feed && r.lo>0 && r.hi<16);}
  { Rig r; r.run(.2,0); r.go(); r.run(2,13); float m=99,M=0; for(int i=0;i<40;i++){r.run(.5,13);m=fminf(m,r.lo);M=fmaxf(M,r.hi);r.run(.5,0);m=fminf(m,r.lo);M=fmaxf(M,r.hi);} printf("ривки 0/13: %.1f..%.1f мм\n",m,M); assert(m>0&&M<16);}
  { Rig r; r.run(.2,0); r.go(); r.run(3,13); r.jam=true; float f0=r.fed; r.run(5,13); assert(r.f.state==State::Tail); r.run(125,13); printf("затор: %s, подано %.0f мм\n",name(r.f.state),r.fed-f0); assert(r.f.state==State::Jam); r.jam=false; r.run(.1,0,true,false); r.run(.1,0,true,true); r.run(3,5); assert(r.f.state==State::Feed);}
  { Rig r; r.run(.2,0); r.go(); r.run(3,5); float f0=r.fed; r.run(20,5,false); printf("датчик звільнився: %s, подано ще %.1f мм\n",name(r.f.state),r.fed-f0); assert(r.f.state==State::Done && r.fed-f0<1); f0=r.fed; r.run(5,5,true); assert(r.fed==f0); r.run(.2,0,false); assert(r.f.state==State::Done); r.run(.02,0,false,false,true,false); r.run(.1,0,false); assert(r.f.state==State::Done); r.run(.1,0,false,false,true,false); assert(r.f.state==State::Out);}
  // заправляння одним натисканням: дійшла до датчика, не дійшла, зупинили, кнопку не відпускають
  { Rig r; r.run(.2,0,false); r.run(.1,0,false,true); while(r.fed<63) r.run(.002f,0,false); assert(r.f.state==State::Load); float f0=r.fed; r.run(3,0); printf("заправляння: %s, %.1f мм після датчика\n",name(r.f.state),r.fed-f0); assert(r.f.state==State::Empty && r.fed-f0>5 && r.fed-f0<6.5f); }
  { Rig r; r.run(.2,0,false); r.run(.1,0,false,true); r.run(20,0,false); assert(r.f.state==State::NotLoaded && r.fed>=100 && r.fed<101); float f0=r.fed; r.run(.1,0,false,true); r.run(1,0,false); assert(r.f.state==State::Load && r.fed-f0>13); r.run(.1,0,false,true); f0=r.fed; r.run(5,0,false); assert(r.f.state==State::Empty && r.fed==f0); }
  { Rig r; r.run(.2,0,false); r.run(2,0,false,true); r.run(5,0,true,true); assert(r.f.state==State::Empty && r.fed<40); float f0=r.fed; r.run(.1,0); r.run(3,0,true,true); assert(r.f.state==State::Empty && r.fed==f0);
    r.run(.2,0,true,false,true,false); r.run(.1,0,true,true,true,false); r.run(1,0,true,false,true,false); assert(r.f.state==State::Load && r.fed>f0+10); }
  // перша котушка: датчик каналу на 63 мм, спільний на 121.5, принтер на 1210. Каретка йде вперед лише від упору
  struct First { Feeder f; float fed=0, p=0; bool swapping=false, ok=true, lost=false; int foreign=0;
    void run(float s, bool btn){ for(int i=0;i<s*500;i++){ f.swapping=swapping; float v=f.update(.002f,fed>=63,foreign||(!lost&&fed>=121.5f),btn,ok,p/16,fed); if(!f.motorOn())v=0; fed+=v*.002f; p=fminf(16,fmaxf(0,fed-1210)); } } };
  { First w; w.run(.2,false); w.run(.1,true); w.run(20,false); printf("перша котушка: %s, %.1f мм\n",name(w.f.state),w.fed); assert(w.f.state==State::Empty && w.fed>=121.5f && w.fed<123.5f);
    float a=w.fed; w.run(5,true); assert(w.f.state==State::Load && w.fed>a+150); w.run(1,false); a=w.fed; assert(w.f.state==State::Ready); w.run(5,false); assert(w.fed==a); w.run(60,true); printf("дійшла до принтера: %s, каретка %.1f мм\n",name(w.f.state),w.p); assert(w.f.state==State::Ready && w.p>8 && w.p<14); a=w.fed; w.run(5,true); w.run(1,false); assert(w.fed-a<.5f && w.f.state==State::Ready); }
  { First w; w.run(.2,false); w.run(60,true); assert(w.f.state==State::Ready && w.p>8 && w.p<14); }  // кнопку не відпускали від початку
  { First w; w.swapping=true; w.run(.2,false); w.run(30,true); assert(w.f.state==State::Empty && w.fed>67 && w.fed<70); float a=w.fed; w.run(.1,false); w.run(5,true); assert(w.fed==a); }  // іде заміна
  { First w; w.run(.2,false); w.run(.1,true); while(w.fed<80) w.run(.002f,false); w.foreign=1; w.run(5,true); assert(w.f.state==State::Empty && w.fed<83); }  // у спільному з'явилась чужа нитка
  { First w; w.lost=true; w.run(.2,false); w.run(.1f,true); w.run(30,false); assert(w.f.state==State::NotLoaded && w.fed<148.5f); }  // не дійшла до спільного
  // трубка заповнена. q: скільки нитки зайвої, понад 16 мм каретка стоїть на упорі. free: трубку знято, мотор каретку не рухає
  struct Tube { Feeder f; float q=11, fed=0, lack=0, lo=0, over=0; bool free=false, com=true, fil=true, sawRetract=false;
    float p()const{return q<0?0:q>16?16:q;}
    void run(float s, float pull, bool btn=false){ for(int i=0;i<s*500;i++){ float v=f.update(.002f,fil,com,btn,true,p()/16,fed); if(!f.motorOn())v=0; fed+=v*.002f; lo=fminf(lo,fed); over=fmaxf(over,q-16); if(!free)q+=(v-pull)*.002f; if(q<0){lack-=q;q=0;} sawRetract|=f.state==State::Retract; } }
    void feed(){ run(.2f,0); assert(f.setAutomatic(true)); run(1,0); assert(f.state==State::Feed); } };
  { Tube w; w.feed(); w.q=16+50; w.run(12,0); printf("зайвих 50 мм: відтягнуто %.0f мм, %s, каретка %.1f\n",-w.lo,name(w.f.state),w.p()); assert(w.f.state==State::Feed && -w.lo>53 && -w.lo<62 && w.p()>8 && w.p()<12.5f); w.run(20,5); assert(w.f.state==State::Feed && w.lack==0); }
  { Tube w; w.feed(); w.q=16+200; w.run(60,0); printf("зайвих 200 мм: відтягнуто %.0f мм, %s\n",-w.lo,name(w.f.state)); assert(w.f.state==State::Ready && -w.lo<153); w.run(60,5); assert(w.f.state==State::Feed && w.lack==0); }
  // ретракти слайсера K1: 0,8 мм 40 мм/с і 2 мм 30 мм/с. Їх поглинає хід каретки
  for(float v: {.2f,5.f,18.7f}) for(auto r: {std::pair<float,float>{.8f,40},{2,30}}){ Tube w; w.feed(); w.run(5,v); for(int i=0;i<60;i++){ w.run(r.first/r.second,-r.second); w.run(.1f,0); w.run(r.first/r.second,r.second); w.run(.4f,v);} assert(!w.sawRetract && w.lack==0 && w.over<=0); }
  // довший, 5 мм 60 мм/с: мотор може трохи відступити, але нитки вистачає
  { Tube w; w.feed(); w.run(5,5); for(int i=0;i<60;i++){ w.run(.083f,-60); w.run(.1f,0); w.run(.083f,60); w.run(.4f,5);} printf("ретракти 5 мм: понад хід %.1f мм, нестача %.1f мм\n",w.over,w.lack); assert(w.lack==0 && w.over<=0); }
  // вивантаження K1 (QUIT_MATERIAL): 20 мм уперед і 30 мм назад по 3 мм/с, потім 50 мм назад 33 мм/с. Після паузи й посеред друку
  for(float v: {0.f,5.f,18.7f}) for(float slow=0;slow<10;slow+=.37f){ Tube w; w.feed(); w.run(5,v); w.run(6.7f,3); w.run(slow,-3); w.run(1.5f,-33.3f); w.run(3,0); if(slow==0) printf("вивантаження: понад хід %.1f мм, каретка %.1f, %s\n",w.over,w.p(),name(w.f.state)); assert(w.over<.5f && w.f.state==State::Feed); w.run(20,5); assert(w.lack==0 && w.f.state==State::Feed); }
  { Tube w; w.feed(); w.f.swapping=true; w.q=30; w.run(30,0); assert(!w.sawRetract); }  // іде заміна
  { Tube w; w.feed(); w.com=false; w.run(.2f,0); w.q=30; w.run(30,0); assert(!w.sawRetract); }
  { Tube w; w.feed(); w.q=200; w.run(3,0); assert(w.sawRetract); w.com=false; w.run(.1f,0); float a=w.fed; w.f.swapping=true; w.run(10,0); assert(w.fed==a); }  // кінчик дійшов назад до C
  for(float pull: {.2f,5.f,18.7f,30.f}){ Tube w; w.q=4; w.f.automatic=true; w.run(100,pull); printf("принтер потягнув %.1f мм/с: %s, нестача %.1f мм\n",pull,name(w.f.state),w.lack); assert(w.f.state==State::Feed && w.lack<1); }
  { Tube w; w.feed(); w.run(5,5); w.run(.1f,5,true); w.run(5,5); w.run(3,5,true); w.run(20,5); assert(w.f.state==State::Feed && w.f.automatic && w.lack==0); }  // одиночна кнопка друку не заважає
  // пауза автоматики: мотор стоїть, навіть коли каретка на упорі; знову ввімкнули
  { Tube w; w.feed(); w.run(5,5); w.f.setAutomatic(false); float a=w.fed; w.run(20,0); assert(w.fed==a && w.f.state==State::Ready && !w.f.forgotten()); w.q=2; w.run(3,0); assert(w.fed==a && w.f.forgotten());
    assert(w.f.setAutomatic(true)); w.run(5,5); assert(w.f.state==State::Feed && !w.f.forgotten()); w.f.stop(); w.run(1,0); assert(!w.f.automatic && w.f.state==State::Empty); }
  // ручний режим: трубку натягнули із зайвою ниткою. Назад сам, уперед ні, зі stop і з натиснутою кнопкою стоїть
  for(float extra: {50.f,120.f}){ Tube w; w.feed(); w.f.setAutomatic(false); float a=w.fed; w.q=16+extra; w.run(5,0,true); assert(w.fed>=a-.01f); w.run(40,0); printf("ручний режим, зайвих %.0f мм: відтягнуто %.0f мм, %s, каретка %.1f\n",extra,a-w.fed,name(w.f.state),w.p()); assert(w.f.state==State::Ready && !w.f.automatic && a-w.fed<82 && (extra>80 || w.p()<9)); a=w.fed; w.run(20,0); assert(w.fed==a);
    w.q=2; w.run(20,0); assert(w.fed==a); w.f.stop(); w.q=60; w.run(20,0); assert(w.fed==a); }
  { Tube w; w.feed(); w.f.setAutomatic(false); w.com=false; w.q=60; w.run(20,0); assert(!w.sawRetract); }
  // трубку знято в ручному режимі: каретку рухають руками, мотор стоїть. Забули про паузу: не більше ніж 60 мм
  { Tube w; w.run(.2f,0); w.free=true; for(float q: {16.f,40.f,10.f,5.f,2.f,16.f}){ w.q=q; w.run(10,0); } assert(w.fed==0 && w.lo==0);
    w.q=2; w.f.setAutomatic(true); w.run(20,0); printf("автоматика зі знятою трубкою: %.0f мм, %s\n",w.fed,name(w.f.state)); assert(w.fed<62 && w.f.state==State::Jam); }
  // ручний режим, трубка вільно висить: кнопка випускає нитку, сам мотор стоїть, доки каретка не на упорі. На упорі тягне не більше ніж 80 мм
  { Tube w; w.feed(); w.f.setAutomatic(false); w.free=true; w.q=6; float a=w.fed; w.run(3,0,true); printf("знята трубка, кнопка 3 с: випущено %.0f мм\n",w.fed-a); assert(w.fed-a>50); a=w.fed; for(float q: {6.f,0.f,10.f,15.f}){ w.q=q; w.run(10,0); } assert(fabsf(w.fed-a)<3); a=w.fed; w.q=16; w.run(40,0); assert(a-w.fed>75 && a-w.fed<82); }
  // друга котушка в резерв і перша в порожню трубку: режим лишається або стає ручним
  { Rig r; r.f.automatic=true; r.run(.2,0,false); r.run(.1,0,false,true); r.run(1,0,false); r.run(3,0); assert(r.f.automatic && r.f.state==State::Empty); }
  { First w; w.f.automatic=true; w.run(.2,false); w.run(.1,true); w.run(20,false); assert(!w.f.automatic && w.fed<123.5f); }
  { First w; assert(!w.f.setAutomatic(true)); }
  // кнопки: дотик, утримання, обидві з різницею 0,15 с
  { Buttons b; int both=0, a=0, bb=0; auto go=[&](float s,bool x,bool y){for(int i=0;i<s*500;i++){both+=b.update(.002f,x,y); a+=b.a; bb+=b.b;}};
    go(.1f,true,false); go(.5f,false,false); assert(a==1 && !bb && !both); a=0; go(1,true,false); go(1,true,true); assert(a>700 && bb>300 && !both); go(1,false,false); a=bb=0;
    for(int i=1;i<3;i++){ go(.15f,true,false); go(1,true,true); go(.3f,false,true); go(1,false,false); assert(both==i && !a && !bb); } }
  { First w; w.ok=false; w.run(.2,false); w.run(30,true); assert(w.f.motorOn() && w.fed>200); w.run(.3,false); float f0=w.fed; w.run(5,false); assert(w.fed==f0 && w.f.speed==0); }  // без каретки: лише поки тримають
  // хвіст вийшов із шестерень: мотор крутиться вхолосту, поки принтер тягне останні 45 мм до датчика
  for(float pull: {.2f,1.f,5.f,18.7f}){ Rig r; r.run(.2,0); r.go(); r.run(30,pull); r.jam=true; r.run(45/pull,pull); State mid=r.f.state; r.run(.2,pull,false); printf("хвіст за %.1f мм/с: %s, потім %s\n",pull,name(mid),name(r.f.state)); assert(r.f.state==State::Done); assert(mid==State::Tail || mid==State::Feed); }
  { Rig r; r.run(.2,0); r.go(); r.run(30,5); r.jam=true; r.run(6,5); assert(r.f.state==State::Tail); r.jam=false; r.run(3,5); assert(r.f.state==State::Feed); }  // мотор прослизнув і знову взяв
  { Rig r; r.run(.2,0); r.go(); r.run(1,5); r.run(.02,5,false); r.run(1,5); assert(r.f.state==State::Feed); r.run(1,5,true,false,false); assert(r.f.state==State::NoSensor);}
  { Carriage c; float last=-1,x; auto h=[](float d){return 1.65f+.9f*powf(1+d*d/16,-1.5f);}; c.ratio(h(-2),h(-14),c.atRear); c.ratio(h(14),h(2),c.atFront);
    for(float y=-2;y<=14;y+=1){assert(c.position(h(y),h(y-12),x)); assert(x>=last); last=x;} assert(!c.position(1.65f,1.65f,x)); }
  { Config c; const Field&f=FIELDS[4]; assert(setField(c,f,"0,65")&&fabsf(c.runAmps-.65f)<1e-6f); assert(setField(c,f,"99")&&c.runAmps==.7f); for(auto t:{"","abc","1x","nan","inf"}) assert(!setField(c,f,t)); assert(c.runAmps==.7f);
    Config d; for(auto&g:FIELDS){float v=g.at(d);assert(v>=g.min&&v<=g.max);} assert(d.feed.jamMm==150); }
  // старий спільний inv дістається обом моторам, а нові inva й invb його перекривають
  { auto read=[](std::map<std::string,float> m){ Config c; loadFields(c,[&](const char*k,float no){auto i=m.find(k); return i==m.end()?no:i->second;}); return c; };
    Config none=read({}), old=read({{"inv",1},{"run",.6f}}), mixed=read({{"inv",1},{"inva",0},{"invb",1}});
    assert(!none.invertDir[0]&&!none.invertDir[1]); assert(old.invertDir[0]==1&&old.invertDir[1]==1&&old.runAmps==.6f); assert(!mixed.invertDir[0]&&mixed.invertDir[1]==1); }
  { Rig r; r.run(.2,0); r.go(); r.run(1,5); r.f.stop(); float a=r.fed; r.run(2,5); assert(r.fed==a && r.f.state==State::Empty); }
  // ручна подача: точна відстань у обидва боки, упор, кінець нитки, затор, каретки не видно
  for(float mm: {100.f,-30.f,0.5f}){ Rig r; r.run(.2,0); assert(!r.f.move(mm,20,true,r.fed)); r.p=2; r.run(10,mm>0?20:0); printf("feed %g: подано %.2f, %s\n",mm,r.fed,text(r.f.moveEnd)); assert(r.f.moveEnd==MoveEnd::Ok && fabsf(r.fed-mm)<.1f && r.f.state==State::Empty); }
  { Rig r; r.run(.2,0); assert(!r.f.move(200,20,true,r.fed)); r.run(10,0); assert(r.f.moveEnd==MoveEnd::Blocked && r.hi<16); }
  { Rig r; r.run(.2,0); assert(!r.f.move(200,20,true,r.fed)); r.run(1,20); r.run(1,20,false); assert(r.f.moveEnd==MoveEnd::NoFilament); }
  { Rig r; r.run(.2,0); r.jam=true; r.p=0; assert(!r.f.move(400,20,true,r.fed)); r.run(30,0); assert(r.f.moveEnd==MoveEnd::Jam && r.f.state==State::Jam && r.fed<152); }
  { Rig r; r.run(.2,0); assert(r.f.move(60,20,false,r.fed)); assert(!r.f.move(200,20,true,r.fed)); assert(r.f.move(5,20,true,r.fed)); r.run(10,20,true,false,false); assert(r.f.moveEnd==MoveEnd::NoSensor && r.fed<52); }
  { Rig r; assert(!r.f.move(200,20,true,0)); r.run(10,20,false); printf("заправляння без нитки: %.0f мм, %s\n",r.fed,text(r.f.moveEnd)); assert(r.f.moveEnd==MoveEnd::NoFilament && r.fed>=100 && r.fed<102); }
  { Rig r; assert(!r.f.move(150,20,true,0)); r.run(3,20,false); r.run(9,20,true); assert(r.f.moveEnd==MoveEnd::Ok); }
  { Rig r; r.run(.2,0); assert(r.f.move(501,20,true,0)&&r.f.move(10,0,true,0)); assert(!r.f.move(100,20,true,r.fed)); r.run(1,20); r.f.stop(); float a=r.fed; r.run(1,0); assert(r.fed==a && r.f.moveEnd==MoveEnd::Stopped); }
  { using cli::Op; auto p=[](const char*s){return cli::parse(s);}; assert(p("").op==Op::None); assert(p(" FEED -20,5 7").op==Op::Feed && p("feed -20,5").a==-20.5f && p("feed 5").b==10);
    for(auto s:{"feed","feed x","feed 0","feed 5 -1","feed 1 2 3","watch 5","set run","set nope 1","set run x","reg 5","status 1","json","1 2 3 4 5","щось"}) assert(p(s).op==Op::Bad && *p(s).error);
    assert(p("b feed 5").ch==1 && p("A jog").ch==0 && p("b regs").ch==1); for(auto s:{"b","b stop","b set run 1","c feed 5","b feed"}) assert(p(s).op==Op::Bad);
    assert(p("stop now").op==Op::Stop && p("0").what=='0' && p("N").what=='n' && p("cal front").what=='1' && p("watch off").a==0 && p("reg sg_result").reg==0x41);
    for(auto&g:FIELDS){char b[32]; snprintf(b,32,"get %s",g.key); assert(p(b).field==&g); snprintf(b,32,"set %s 1",g.key); assert(p(b).op==Op::Set);}
    cli::Line l; int done=0; for(int i=0;i<200;i++) done+=l.put('x'); assert(!done && l.put('\n') && l.over); for(char c:{'s','x','\b'}) assert(!l.put(c)); assert(l.put('\r') && !l.over && p(l.text).op==Op::Stop && !l.put('\n')); }
  // Wi-Fi: розбір, межі, резервна мережа, кнопка
  { NetConfig n; char t[160]; auto text = [&](Wifi m, bool lost) { wifiText(t, sizeof t, m, n, "1.2.3.4", lost); return t; };
    assert(strstr(text(Wifi::Client, false), "адреса 1.2.3.4") && strstr(text(Wifi::Standard, true), "Немає зв'язку") && !strstr(text(Wifi::Standard, false), "Немає") && strstr(text(Wifi::Ap, false), "«Podavach»")); }
  { NetConfig n; assert(!strcmp(n.host,"podavach") && !setHost(n,"Feeder-2.local") && !strcmp(n.host,"feeder-2") && !setHost(n,"x"));
    for(auto s:{"",".local","-a","a-","a b","a.b","подавач","a\"b","abcdefghijabcdefghijabcdefghijabc"}) assert(setHost(n,s) && !strcmp(n.host,"x"));
    auto r=cli::parse("wifi name Feeder.local"); assert(r.what=='n' && !strcmp(r.ssid,"feeder") && cli::parse("wifi name a_b").op==cli::Op::Bad && cli::parse("wifi name").op==cli::Op::Bad); }
  { auto p=[](const char*s){return cli::parse(s);}; auto r=p("wifi client \"Моя \\\"мережа\\\"\" 12345678"); assert(r.what=='c' && !strcmp(r.ssid,"Моя \"мережа\"") && !strcmp(r.pass,"12345678"));
    assert(p("wifi client Open").what=='c' && p("wifi").what=='i' && p("wifi on").what==1 && p("wifi off").what==0);
    for(auto s:{"wifi ap X","wifi ap X 1234567","wifi client \"\" 12345678","wifi client \"X","wifi client \"X\"y","wifi nope"}) assert(p(s).op==cli::Op::Bad);
    char big[200]; snprintf(big,200,"wifi client %033d 12345678",0); assert(p(big).op==cli::Op::Bad); snprintf(big,200,"wifi client %032d %063d",0,0); assert(p(big).what=='c'); snprintf(big,200,"wifi client %032d %064d",0,0); assert(p(big).op==cli::Op::Bad); }
  { WifiPlan w; uint32_t t=1000; auto go=[&](int s,bool want,bool cl,bool link,bool guests=false,uint32_t idle=0){bool on=true; for(int i=0;i<s*10;i++){t+=100; on&=w.update(t,want,cl,link,guests,idle);} return on;};
    go(1,true,false,false); assert(w.mode==Wifi::Ap); assert(!go(601,true,false,false,false,700000)); go(1,false,false,false); assert(w.mode==Wifi::Off);
    go(1,true,false,false);
    w.reload(); go(5,true,true,false); assert(w.mode==Wifi::Connecting); go(5,true,true,true); assert(w.mode==Wifi::Client); assert(go(3600,true,true,true,false,9000000) && w.mode==Wifi::Client);
    go(30,true,true,false); assert(w.mode==Wifi::Client); go(40,true,true,false); assert(w.mode==Wifi::Standard); go(3000,true,true,false,true); assert(w.mode==Wifi::Standard); go(302,true,true,false); assert(w.mode==Wifi::Connecting); go(25,true,true,false); assert(w.mode==Wifi::Standard);
    uint32_t turn=w.turn; w.hold(); go(1,true,true,false); assert(w.mode==Wifi::Standard && w.turn!=turn); go(605,true,true,true,false,700000); assert(w.mode==Wifi::Client && !w.forced); }
  { BootButton b; bool on=false, std=false; auto hold=[&](float s){for(float t=0;t<s;t+=.002f) assert(b.update(.002f,true,on,std)==0); return b.hint;}; auto up=[&]{return b.update(.002f,false,on,std);};
    auto rest=[&](float s){for(float t=0;t<s;t+=.002f) assert(up()==0); return b.hint;};
    assert(hold(.2f)==Hint::On && up()==BootButton::Toggle); on=true; assert(rest(.9f)==Hint::On && rest(.2f)==Hint::None);
    for(bool st:{false,true}) { on=true; std=st; Hint net=st?Hint::Standard:Hint::On; assert(hold(9)==net && up()==BootButton::Toggle); on=std=false; assert(rest(.45f)==net && rest(.1f)==Hint::Off && rest(.4f)==Hint::Off && rest(.1f)==Hint::None); }
    assert(hold(12)==Hint::Standard && up()==BootButton::StandardNet && rest(.9f)==Hint::Standard && rest(.2f)==Hint::None);
    on=true; assert(hold(21)==Hint::BlinkOwn && up()==BootButton::ResetAdmin && rest(.9f)==Hint::BlinkOwn && rest(.2f)==Hint::None); std=true; assert(hold(25)==Hint::BlinkStandard && up()==BootButton::ResetAdmin); }
  // індикатор: режими різняться і без кольору, лише яскравістю в часі
  { auto see=[](Show s,Hint h){std::string p; for(uint32_t t=0;t<12000;t+=20){Color c=light(s,h,t,.4f); p+=s==Show::Idle&&h==Hint::None?char('a'+c.g/8):char('0'+(c.r+c.g+c.b?1:0));} return p;};
    std::string seen[7];
    for(int i=0;i<7;i++){ seen[i]=see((Show)i,Hint::None); for(int j=0;j<i;j++) assert(seen[i]!=seen[j]); }
    const Color blue={0,0,255}, yellow={255,170,0}, dark={0,0,0};
    for(int i=0;i<5;i++) assert(light((Show)i,Hint::On,400,1)==blue && light((Show)i,Hint::Off,0,1)==dark && light((Show)i,Hint::Standard,400,1)==yellow && light((Show)i,Hint::BlinkOwn,0,1)==blue && light((Show)i,Hint::BlinkOwn,400,1)==dark && light((Show)i,Hint::BlinkStandard,0,1)==yellow);
    assert(light(Show::Feed,Hint::None,0,0)==dark);
    Dual d; bool fil[2]={false,false}, ok[2]={true,true}, c=true; auto show=[&](State x){d.ch[0].state=x; return showOf(d,c,fil,ok);};
    assert(show(State::Empty)==Show::Manual && show(State::Jam)==Show::Trouble && show(State::NotLoaded)==Show::Trouble && show(State::Load)==Show::Feed);
    d.now.active=0; d.now.automatic=true; assert(show(State::Empty)==Show::Idle && show(State::Tail)==Show::Swap && show(State::Feed)==Show::Feed);
    d.now.phase=Phase::Ended; d.swap.state=Swap::WaitClear; assert(show(State::Out)==Show::Swap); c=false; assert(show(State::Out)==Show::Refill); d.swap.state=Swap::Slip; assert(show(State::Out)==Show::Trouble);
    d=Dual(); ok[1]=false; assert(show(State::Empty)==Show::Manual); fil[1]=true; assert(show(State::Empty)==Show::Trouble); ok[0]=false; fil[1]=false; assert(show(State::Empty)==Show::Trouble); }
  puts("усе пройшло"); }
