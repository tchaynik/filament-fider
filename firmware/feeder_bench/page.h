// Вигляд сторінок: стилі, схема подавача і скрипти. Без зовнішніх файлів, бо в мережі подавача інтернету немає.
// Хто що може бачити, вирішує web.h.
#pragma once

namespace web {
const char HEAD[] = R"HTML(<!doctype html><html lang=uk><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Подавач</title><style>
@font-face{font-family:Onest;src:url(/latin.woff2);font-weight:400 800;font-display:swap}
@font-face{font-family:Onest;src:url(/cyrillic.woff2);font-weight:400 800;font-display:swap;unicode-range:U+400-4FF}
:root{color-scheme:light dark;--bg:#e6ecf1;--top:#fff;--ink:#14283a;--soft:#4d6274;--line:#b9c6d1;--a:#1769d2;--b:#e8811a;--bad:#b91f2b;--on:#fff}
@media(prefers-color-scheme:dark){:root{--bg:#142230;--top:#1e3041;--ink:#eaf1f6;--soft:#a5b7c5;--line:#40566a;--a:#5ba3ff;--b:#ffa04a;--bad:#ff8088;--on:#142230}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:400 1.0625rem/1.45 Onest,system-ui,sans-serif;font-variant-numeric:tabular-nums}
header,main{max-width:60rem;margin:auto;padding:0 1.25rem}
header{display:flex;flex-wrap:wrap;gap:0 1.25rem;padding-top:.5rem}
header a{margin-right:.25rem;color:var(--soft);text-decoration:none;padding:.6rem 0;border-bottom:3px solid transparent}
header a[aria-current]{color:var(--ink);font-weight:700;border-color:var(--ink)}
main{padding-top:1.25rem;padding-bottom:3rem}
h1{font-size:clamp(1.7rem,7vw,2.5rem);line-height:1.12;font-weight:800;letter-spacing:-.02em;margin:0;text-wrap:balance}
h2{font-size:1.5rem;line-height:1.2;font-weight:700;margin:2.5rem 0 .5rem}
p{margin:.5rem 0;max-width:38rem}a{color:inherit}.soft{color:var(--soft)}
button,.button{display:inline-block;text-decoration:none;font:inherit;font-weight:700;min-height:3rem;padding:.6rem 1.25rem;border:2px solid var(--ink);border-radius:.6rem;background:none;color:var(--ink);cursor:pointer;touch-action:manipulation}
button.main{background:var(--ink);color:var(--on)}button.bad{border-color:var(--bad);color:var(--bad)}
button:active{transform:translateY(1px)}button:disabled{opacity:.45;cursor:default}
:focus-visible{outline:3px solid var(--a);outline-offset:2px}
form,fieldset{border:0;margin:0;padding:0}
label.field{display:block;max-width:26rem;margin:1rem 0;font-weight:700}
.field small{display:block;font-size:1rem;font-weight:400;color:var(--soft)}
input,select{display:block;width:100%;margin-top:.35rem;font:inherit;min-height:3rem;padding:.5rem .75rem;border:2px solid var(--line);border-radius:.6rem;background:var(--top);color:var(--ink)}
input[type=radio]{display:inline-block;width:1.2rem;min-height:0;height:1.2rem;margin:0 .6rem 0 0;vertical-align:-.15rem}
label.pick{display:flex;align-items:center;padding:.6rem 0}.pick input{flex:none}legend{padding:0;margin-top:1rem;color:var(--soft)}h1+details{margin-top:1.25rem}
.note{border-left:4px solid var(--ink);padding:.25rem 0 .25rem .9rem;font-weight:700}.note.bad{border-color:var(--bad);color:var(--bad)}
details{border-top:1px solid var(--line);padding:.25rem 0}summary{padding:.75rem 0;font-weight:700;cursor:pointer}summary span{font-weight:400;color:var(--soft);margin-left:.75rem}
.row{display:flex;flex-wrap:wrap;gap:.75rem;margin:1rem 0}
ol.steps{padding-left:1.4rem;max-width:38rem}ol.steps li{padding:.6rem 0 .6rem .4rem}ol.steps button{display:block;margin-top:.5rem}
.wizard{list-style:none;counter-reset:n;padding:0;margin:1.5rem 0;max-width:40rem}.wizard>li{counter-increment:n;position:relative;padding:0 0 1.5rem 3.25rem}
.wizard>li:not(:last-child)::after{content:"";position:absolute;left:1.05rem;top:2.4rem;bottom:.1rem;width:3px;background:var(--line)}
.wizard>li::before{content:counter(n);position:absolute;left:0;width:2.25rem;height:2.25rem;line-height:2rem;text-align:center;font-weight:800;border:2px solid var(--line);border-radius:50%;color:var(--soft)}
.wizard>.here::before{background:var(--ink);border-color:var(--ink);color:var(--on)}.wizard>.done::before{content:"\2713";border-color:var(--ink);color:var(--ink)}
.wizard h2{margin:0;padding-top:.2rem;font-size:1.25rem}.wizard>li:not(.here):not(.done) h2{color:var(--soft);font-weight:400}.wizard ol{padding-left:1.3rem}.wizard ol li{padding:.4rem 0}
.wizard code{font:700 1rem ui-monospace,monospace;overflow-wrap:anywhere;background:var(--top);padding:.15rem .4rem;border-radius:.3rem}.copy{min-height:2.5rem;padding:.3rem .8rem;margin:.25rem 0 0 .4rem}
.person{display:flex;flex-wrap:wrap;gap:.5rem 1rem;align-items:center;justify-content:space-between;max-width:40rem;border-top:1px solid var(--line);padding:.6rem 0}
.log{list-style:none;padding:0;max-width:46rem}.log li{display:grid;grid-template-columns:9rem 1fr;gap:.1rem 1rem;border-top:1px solid var(--line);padding:.6rem 0}.log time{color:var(--soft)}.log span{grid-column:2}
@media(max-width:30rem){.log li{grid-template-columns:1fr}.log span{grid-column:1}}
a.main{background:var(--ink);color:var(--on)}
/* головна */
.say{display:flex;gap:.9rem;align-items:flex-start}.say i{flex:none;width:1.4rem;height:1.4rem;margin-top:.3rem;border-radius:50%;border:2px solid var(--ink);background:var(--top)}
#hint{min-height:2.8em}
#act{max-width:26rem}#act button{flex:1 1 100%}#told{min-height:1.45em;margin:0}
#way{display:block;width:100%;max-width:26rem;margin:1rem auto 0}
.two{display:grid;grid-template-columns:1fr 1fr;gap:1.25rem;max-width:26rem;margin:.5rem auto 0}
.two h2{margin:0;font-size:1.25rem;border-top:5px solid var(--c);padding-top:.5rem}.two p{margin:.1rem 0}.two button{width:100%;margin-top:.6rem;padding:.6rem .25rem}
@media(min-width:52rem){#home{display:grid;grid-template-columns:1fr 26rem;column-gap:3rem;align-items:start}#home #seen{grid-column:2}#home #talk{padding-top:2rem}}
#way text{font:700 14px Onest,system-ui,sans-serif;fill:var(--soft)}#way .big{font-size:30px;font-weight:800;fill:var(--ink);text-anchor:middle}
#way .tube{stroke:var(--line);stroke-width:12;fill:none;stroke-linecap:round}#way .f{fill:none;stroke-width:5;stroke-linecap:round}
#way .go{fill:none;stroke:var(--top);stroke-width:2;stroke-dasharray:3 13}
#way .part{fill:var(--top);stroke:var(--ink);stroke-width:2.5}#way .off{stroke-dasharray:4 4;stroke:var(--bad)}
#way .dot{fill:var(--top);stroke:var(--ink);stroke-width:2.5}#way .dot.on{fill:var(--ink)}
.feed{background:#00b53c!important}.swap{background:#fff!important;animation:two 1s infinite}.refill{background:#8b2cf0!important;animation:half 2s infinite}
.manual{background:#25b8a4!important;animation:wink 2s infinite}.forgotten{background:#25b8a4!important;animation:half 1s infinite}
.trouble{background:#e8242f!important;animation:half .6s infinite}.idle{background:#4a9e63!important;animation:breathe 4s infinite}
@keyframes half{50%,to{background:var(--bg)}0%,49.9%{}}@keyframes wink{0%,90%{}90.1%,to{background:var(--bg)}}
@keyframes two{12%,24%{background:var(--soft)}0%,11.9%,24.1%,36%{}36.1%,to{background:var(--soft)}}@keyframes breathe{50%{opacity:.45}}
@media(prefers-reduced-motion:reduce){.say i{animation:none!important}}
</style>
)HTML";

// Команда та сама, що й через USB. Права перевіряє плата, а не сторінка.
const char SCRIPT[] = R"HTML(<script>
const $=x=>document.getElementById(x)
function c(x,done){$('told').textContent='Виконую...';fetch('/cli',{method:'POST',body:x}).then(r=>r.ok?r.text():'{"error":"Немає доступу, увійдіть знову"}')
.then(t=>{const e=JSON.parse(t.split('\n')[0]).error;$('told').textContent=e?'Не вийшло: '+e:done||'Виконано'}).catch(()=>$('told').textContent="Немає зв'язку з подавачем")}
function poll(show){let busy=0;const ask=()=>{if(busy||document.hidden)return;busy=1;fetch('/state',{signal:AbortSignal.timeout(4000)}).then(r=>{if(r.status==401)location='/login';return r.json()}).then(show).catch(()=>show(null)).finally(()=>busy=0)};ask();setInterval(ask,500)}
</script>)HTML";

const char HOME_TOP[] = R"HTML(<div id=home><section id=talk><div class=say><i id=lamp></i><h1 id=now>З'єднання...</h1></div><p id=hint></p>)HTML";
const char HOME_BUTTONS[] = R"HTML(<div class=row id=act><button class=main id=auto disabled>Увімкнути автоматику</button><button class=bad onclick="c('stop','Мотори зупинено')">Зупинити</button></div><p id=told role=status></p>)HTML";
// Шлях нитки згори вниз, як у подавачі: котушки, шестерні, датчики A і B, Y-з'єднувач, датчик C, каретка, принтер.
const char HOME_WAY[] = R"HTML(</section><section id=seen>
<svg id=way viewBox="0 0 360 440" role=img aria-label="Схема: дві котушки, датчики, каретка, принтер">
<path class=tube d="M130 78V210C130 250 180 240 180 282V412M230 78V210C230 250 180 240 180 282"/>
<g id=s0><circle class=part cx=78 cy=78 r=60 /><circle id=w0 cx=78 cy=78 r=44 fill=none stroke-width=18 /><circle class=part cx=78 cy=78 r=29 /><path id=r0 d="M78 21v10M78 125v10M21 78h10M125 78h10" stroke=var(--ink) stroke-width=2.5 /></g>
<g id=s1><circle class=part cx=282 cy=78 r=60 /><circle id=w1 cx=282 cy=78 r=44 fill=none stroke-width=18 /><circle class=part cx=282 cy=78 r=29 /><path id=r1 d="M282 21v10M282 125v10M225 78h10M329 78h10" stroke=var(--ink) stroke-width=2.5 /></g>
<text class=big x=78 y=88>A</text><text class=big x=282 y=88>B</text>
<path class=f id=u0 stroke=var(--a) d="M130 78V212"/><path class=f id=u1 stroke=var(--b) d="M230 78V212"/>
<path class=f id=d0 stroke=var(--a) pathLength=100 d="M130 212C130 250 180 240 180 282"/><path class=f id=d1 stroke=var(--b) pathLength=100 d="M230 212C230 250 180 240 180 282"/>
<path class=f id=t0 d="M180 282V340"/><path class=f id=t1 d="M180 340V408"/>
<path class=go id=g0 d="M130 78V212C130 250 180 240 180 282V408"/><path class=go id=g1 d="M230 78V212C230 250 180 240 180 282V408"/>
<g id=m0><circle class=part cx=117 cy=172 r=11 /><circle class=part cx=143 cy=172 r=11 /><path id=k0 d="M117 164v16M109 172h16" stroke=var(--ink) stroke-width=2 /></g>
<g id=m1><circle class=part cx=217 cy=172 r=11 /><circle class=part cx=243 cy=172 r=11 /><path id=k1 d="M243 164v16M235 172h16" stroke=var(--ink) stroke-width=2 /></g>
<circle class=dot id=e0 cx=130 cy=212 r=7 /><circle class=dot id=e1 cx=230 cy=212 r=7 /><circle class=dot id=e2 cx=180 cy=284 r=7 />
<text x=112 y=217 text-anchor=end>датчик A</text><text x=248 y=217>датчик B</text><text x=196 y=289>датчик C</text>
<path d="M146 308v74M214 308v74" stroke=var(--line) stroke-width=3 stroke-linecap=round /><rect class=part id=car x=142 y=334 width=76 height=20 rx=5 />
<text x=230 y=318>бракує</text><text x=230 y=350>запас нитки</text><text x=230 y=382>забагато</text>
<path class=part d="M128 406h104v16h-34l-18 14-18-14h-34z"/><text x=118 y=419 text-anchor=end>принтер</text></svg>
<div class=two><div style=--c:var(--a)><h2>Котушка A</h2><p id=c0></p><p class=soft id=v0></p>)HTML";
const char HOME_JOG_A[] = R"HTML(<button onclick="c('a jog','Нитку A протягнуто')">Протягнути A</button>)HTML";
const char HOME_MID[] = R"HTML(</div><div style=--c:var(--b)><h2>Котушка B</h2><p id=c1></p><p class=soft id=v1></p>)HTML";
const char HOME_JOG_B[] = R"HTML(<button onclick="c('b jog','Нитку B протягнуто')">Протягнути B</button>)HTML";
const char HOME_SCRIPT[] = R"HTML(</div></div></section></div><script>
const L='AB',N=['idle','feed','swap','refill','manual','forgotten','trouble'],col=i=>i<0?'var(--soft)':i?'var(--b)':'var(--a)'
let S=null,at=[0,0],fail=0
function say(s){
 const h=s.ch,o=s.active,n=1-o,bad=i=>h[i].s
 for(const i of [0,1]){
  if(bad(i)=='JAM')return['Затор у каналі '+L[i],'Перевірте котушку й трубку, потім натисніть кнопку '+L[i]+' на подавачі.']
  if(bad(i)=='NOT_LOADED')return['Нитка '+L[i]+' не дійшла до датчика','Підріжте кінчик рівно, вставте до шестерень і натисніть кнопку '+L[i]+' ще раз.']
  if(bad(i)=='NO_SENSOR')return['Каретку не видно','Перевірте магніт і датчики Холла, потім натисніть кнопку '+L[i]+'.']
  if(h[i].in&&!h[i].drv&&h[1-i].drv)return['Драйвер '+L[i]+' не відповідає','У каналі '+L[i]+' є нитка, але мотор не працює. Перевірте живлення й дроти драйвера.']}
 if(s.auto){
  if(s.swap=='NOT_REACHED')return['Нова нитка не дійшла до виходу','Перевірте, чи не застряг кінчик, і натисніть кнопку будь-якого каналу.']
  if(s.swap=='SLIP')return['Мотор прослизає','Нитка не рухається. Перевірте притиск і натисніть кнопку будь-якого каналу.']
  if(s.swap=='NO_SENSOR')return['Каретку не видно','Друк на паузі. Перевірте магніт і датчики Холла, потім натисніть кнопку каналу.']}
 if(!h[0].drv&&!h[1].drv)return['Драйвери моторів не відповідають','Перевірте живлення 24 В і дроти. Налаштування й Wi-Fi працюють і без них.']
 if(s.waiting)return['Чекаю на мотори','Автоматику було ввімкнено. Вона продовжить, щойно запрацюють драйвери й каретка.']
 if(s.auto){
  if(s.swap=='WAIT_CLEAR')return s.c?['Котушка '+L[o]+' закінчилась','Принтер допрацьовує залишок. '+(h[n].in?'Котушка '+L[n]+' готова.':'Заправте котушку '+L[n]+'.')]:['Потрібна нова котушка','Вставте нитку в будь-який канал і натисніть його кнопку. Якщо принтер став на паузу, продовжте друк на ньому.']
  if(['CHASE','PRESS','BACK','NUDGE'].includes(s.swap))return['Замінюю котушку','Нова нитка '+L[s.owner]+' доганяє залишок попередньої. Робити нічого не треба.']
  if(s.swap=='TAIL_OUT'||bad(o)=='TAIL')return['Котушка '+L[o]+' закінчується',h[n].in?'Далі подавач сам перейде на '+L[n]+'.':'Заправте котушку '+L[n]+', щоб друк не зупинився.']
  return['Подає з котушки '+L[o],h[n].in?'Котушка '+L[n]+' чекає на заміну.':'Резерву немає. Заправте котушку '+L[n]+', і друк не зупиниться.']}
 for(const i of [0,1]){if(bad(i)=='LOAD')return['Заправляю нитку '+L[i],'Тримайте кнопку, доки нитка дійде до принтера. Щоб зупинити, натисніть ще раз.'];if(bad(i)=='MANUAL')return['Протягую нитку '+L[i],'']}
 if(s.forgotten)return['Принтер тягне нитку, а подавач стоїть','Увімкніть автоматику, інакше друк залишиться без нитки.']
 if(s.c)return['Нитка в трубці','Перед друком увімкніть автоматику.']
 return['Заправте котушку','Вставте нитку в канал A або B і натисніть його кнопку на подавачі.']}
function word(s,i){const x=s.ch[i];if(!x.drv)return'Мотор не відповідає';if(s.auto&&i!=s.active&&x.v)return'Доганяє'
 return{LOAD:'Заправляється',READY:'У трубці',START:'Перевіряє нитку',FEED:'Подає',RETRACT:'Відтягує зайве',TAIL:'Закінчується',DONE:'Закінчилась',OUT:'Порожньо',NOT_LOADED:'Нитка не дійшла',JAM:'Затор',NO_SENSOR:'Каретку не видно',MANUAL:'Протягується'}[x.s]
 ||(!x.in?'Порожньо':s.owner==i&&s.c?'У трубці':'Готова')}
const see=(x,on)=>$(x).style.visibility=on?'':'hidden'
function show(s){
 if(!s){if(++fail>2){$('now').textContent="Немає зв'язку з подавачем";$('hint').textContent='Перевірте, чи телефон у тій самій мережі й чи ввімкнено подавач.';$('lamp').className='';S=null}return}
 fail=0;S=s;const t=say(s),h=s.ch
 if($('now').textContent!=t[0])$('now').textContent=t[0]
 $('hint').textContent=t[1];$('lamp').className=N[s.lamp]
 const b=$('auto');if(b){b.disabled=false;b.textContent=s.auto?'Вимкнути автоматику':'Увімкнути автоматику';b.onclick=()=>s.auto?c('auto off','Автоматику вимкнено'):c('auto on','Автоматику ввімкнено')}
 const own=s.owner<0&&h[0].in!=h[1].in?+h[1].in:s.owner,moved=own!=s.active&&s.active>=0
 for(const i of [0,1]){
  const x=h[i],busy=['LOAD','MANUAL'].includes(x.s)
  $('c'+i).textContent=word(s,i)+(x.v?' '+Math.abs(x.v).toFixed(1).replace('.',',')+' мм/с':'');$('v'+i).textContent='подано '+(Math.abs(x.fed)<1000?Math.round(x.fed)+' мм':(x.fed/1000).toFixed(1).replace('.',',')+' м')
  $('w'+i).setAttribute('stroke',x.in||busy?col(i):'var(--bg)');see('u'+i,x.in||busy);$('e'+i).classList.toggle('on',!!x.in)
  const d=$('d'+i),full=s.c&&own==i;see('d'+i,full||x.in);d.style.strokeDasharray=full?(x.in?'none':'0 45 55'):'12 200'
  see('g'+i,x.v&&(x.in||busy));$('g'+i).style.clipPath=full?'none':'inset(0 0 60% 0)'
  for(const e of $('m'+i).querySelectorAll('circle'))e.classList.toggle('off',!x.drv)}
 $('e2').classList.toggle('on',!!s.c);see('t0',s.c);see('t1',s.c||moved);$('t0').setAttribute('stroke',col(own));$('t1').setAttribute('stroke',col(moved?s.active:own))
 $('car').style.transform='translateY('+(s.posOk?s.pos*56-28:0)+'px)';$('car').classList.toggle('off',!s.posOk)}
$('car').style.transition='transform .5s linear'
if(!matchMedia('(prefers-reduced-motion:reduce)').matches){let last=0;requestAnimationFrame(function f(t){const dt=Math.min(.1,(t-last)/1e3);last=t
 if(S)for(const i of [0,1]){const v=S.ch[i].v;if(!v)continue;at[i]+=v*dt*2;const q=(i?1:-1)*at[i]*3
  $('g'+i).style.strokeDashoffset=-at[i];$('k'+i).setAttribute('transform','rotate('+q*2+' '+(i?243:117)+' 172)');$('r'+i).setAttribute('transform','rotate('+-q/2+' '+(i?282:78)+' 78)')}
 requestAnimationFrame(f)})}
poll(show)</script>)HTML";

const char UPGRADE_FORM[] = R"HTML(<p>Вимкніть автоматику: під час оновлення, близько хвилини, подавач не працює, а кнопки не діють. Після перезапуску ввімкніть її знову.</p>
<form id=up method=post action=/update enctype=multipart/form-data><label class=field>Файл прошивки<small>firmware.bin, після збирання лежить у .pio/build/feeder. Віконце входу в мережу може не дати вибрати файл, тоді відкрийте сторінку у звичайному браузері.</small><input id=file name=file type=file accept=.bin required></label>
<button class=main id=go>Оновити</button></form><p id=told role=status></p>
<p class=soft>Не вимикайте живлення. Якщо зв'язок обірветься, лишиться попередня версія. Якщо нова не запуститься, плата сама повернеться до попередньої.</p>
<script>const $=x=>document.getElementById(x),tell=t=>$('told').textContent=t
function back(){let n=0;const t=setInterval(()=>{if(++n>90){clearInterval(t);return tell('Плата не відповідає. Перевірте, чи телефон або комп\'ютер у тій самій мережі, і відкрийте сторінку знову.')}
fetch('/update/state',{signal:AbortSignal.timeout(1800)}).then(r=>r.status==401?'ok':r.text()).then(s=>{if(s=='trial')tell('Нова версія запустилась, плата її перевіряє...');else{clearInterval(t);location='/update?ok=1'}}).catch(()=>{})},2000)}
$('up').onsubmit=e=>{e.preventDefault();$('go').disabled=true;const x=new XMLHttpRequest;x.open('POST','/update')
x.upload.onprogress=p=>tell(p.loaded<p.total?'Завантажую: '+Math.round(p.loaded/p.total*100)+'%':'Перевіряю файл...')
x.onload=()=>{if(x.status==200){tell('Записано, плата перезапускається...');setTimeout(back,5000)}else{$('go').disabled=false;const p=new DOMParser().parseFromString(x.responseText,'text/html').querySelector('main p');tell(p?p.textContent:'Не вдалося')}}
x.onerror=()=>{$('go').disabled=false;tell('Зв\'язок обірвався. Працює попередня версія.')};x.send(new FormData($('up')))}</script>)HTML";
const char CALIBRATION[] = R"HTML(<h2>Каретка</h2><p>Каретка показує подавачу, чи вистачає нитки. Навчіть його крайніх положень: один раз після складання.</p>
<p>Зараз: <b id=pos>...</b></p><ol class=steps><li>Заберіть каретку з магнітом подалі від датчиків.<button onclick="c('cal zero','Запам\'ятав без магніта')">Каретку забрано</button>
<li>Поставте каретку й відсуньте до котушок, до упору.<button onclick="c('cal rear','Запам\'ятав заднє положення')">Каретка біля котушок</button>
<li>Пересуньте до принтера, до упору.<button onclick="c('cal front','Запам\'ятав переднє положення')">Каретка біля принтера</button></ol><p id=told role=status></p>)HTML";
const char CALIBRATION_SCRIPT[] = R"HTML(<script>poll(s=>$('pos').textContent=!s?"немає зв'язку":!s.hall?"датчики Холла не під'єднано":!s.posOk?'магніта не видно':s.pos<.05?'біля котушок':s.pos>.95?'біля принтера':Math.round(s.pos*100)+'% шляху до принтера')</script>)HTML";

const char TG_INTRO[] = R"HTML(<p>Подавач напише вам, коли котушка закінчилась і друк перейшов на іншу, коли нитки не лишилося зовсім, коли стався затор або збій. А ви зможете спитати бота, що відбувається, або зупинити подачу. Чотири кроки, близько п'яти хвилин.</p>)HTML";
const char TG_READY[] = R"HTML(<p class=note>Усе працює.</p><p>Подавач напише, коли в режимі автоматики:</p><ul><li>котушка закінчилась і друк перейшов на іншу</li><li>нитка закінчилась, а резерву немає</li><li>стався затор або збій подачі</li></ul><p class=soft>Без інтернету подача працює як завжди, а повідомлення надійдуть, коли зв'язок повернеться.</p>)HTML";
const char TG_WIFI[] = R"HTML(<p>Зараз подавач не у вашій домашній мережі, тож інтернету в нього немає.</p><ol><li>Натисніть кнопку нижче, виберіть «Подавач заходить у вашу домашню мережу», впишіть її назву й пароль, збережіть.</li>
<li>Поверніть телефон у домашню мережу.</li><li>Відкрийте <b>http://podavach.local</b>. Не відкривається? Знайдіть адресу пристрою podavach у списку роутера.</li><li>Увійдіть, відкрийте Налаштування, потім Сповіщення в Telegram. Майстер продовжить із другого кроку.</li></ol>
<p><a class="button main" href=/wifi>Під'єднати до домашньої мережі</a></p>)HTML";
const char TG_BOT_A[] = R"HTML(<p>Бот це адресат, від якого вам писатиме подавач. Його безкоштовно створює сам Telegram, у чаті з BotFather. BotFather пише англійською, але відповідати треба лише тричі.</p>
<ol><li>Відкрийте BotFather і натисніть <b>Start</b>.<br><a class=button target=_blank rel=noreferrer href=https://t.me/BotFather>Відкрити BotFather</a><br><span class=soft>Справжній має синю позначку й ім'я @BotFather.</span></li>
<li>Надішліть йому <code>/newbot</code><button type=button class=copy>Скопіювати</button></li>
<li>Він спитає назву (choose a name). Надішліть будь-яку, наприклад <code>Подавач</code><button type=button class=copy>Скопіювати</button></li>
<li>Він спитає ім'я (choose a username). Воно має бути вільним і закінчуватися на bot. Можна взяти це: <code>)HTML";
const char TG_BOT_B[] = R"HTML(</code><button type=button class=copy>Скопіювати</button><br><span class=soft>Відповів «already taken»? Змініть кілька літер і надішліть знову.</span></li>
<li>Він надішле повідомлення з токеном після слів «Use this token to access the HTTP API». Це довгий рядок такого вигляду: <code>123456789:AAH...</code> Натисніть на нього в Telegram, він скопіюється.</li>
<li>Поверніться сюди, вставте токен і натисніть кнопку.</li></ol>
<form method=post action=/telegram><label class=field>Токен<input name=token autocomplete=off autocapitalize=none spellcheck=false maxlength=80 required></label><button class=main name=do value=token>Перевірити токен</button></form>
<p class=soft>Токен це ключ до бота, нікому його не показуйте. Він зберігається лише в пам'яті подавача.</p>)HTML";
const char TG_PEOPLE[] = R"HTML(<h2>Хто під'єднаний</h2><p>Кожен під'єднується сам: входить сюди під своїм ім'ям, відкриває Профіль і бере там код. Права в Telegram такі самі, як на сторінці: перегляд може лише /status, оператор і вище ще /pause та /resume. Інші люди в групі з ботом нічого не можуть.</p>)HTML";
const char LOG_SCRIPT[] = R"HTML(<script>const list=document.querySelector('.log'),told=document.getElementById('told');let busy=0
const times=()=>list.querySelectorAll('[data-t]').forEach(x=>x.textContent=new Date(x.dataset.t*1000).toLocaleString('uk',{day:'numeric',month:'short',hour:'2-digit',minute:'2-digit',second:'2-digit'}))
function fresh(){if(busy||document.hidden)return;busy=1;fetch('/log',{signal:AbortSignal.timeout(4000)}).then(r=>r.text()).then(t=>{const n=new DOMParser().parseFromString(t,'text/html').querySelector('.log')
if(!n)return location='/login';told.hidden=true;list.innerHTML=n.innerHTML;times()}).catch(()=>{told.hidden=false;told.textContent="Немає зв'язку з подавачем, записи можуть бути застарілі"}).finally(()=>busy=0)}
times();setInterval(fresh,3000);document.addEventListener('visibilitychange',fresh)</script>)HTML";
const char TG_SCRIPT[] = R"HTML(';
document.querySelectorAll('.copy').forEach(b=>b.onclick=()=>{const t=document.createElement('textarea');t.value=b.previousElementSibling.textContent;document.body.append(t);t.select();const ok=document.execCommand('copy');t.remove();b.focus();b.textContent=ok?'Скопійовано':'Виділіть і скопіюйте'})
setInterval(()=>{const t=document.querySelector('[name=token]');if(document.hidden||t&&t.value)return;fetch('/telegram/state').then(r=>r.ok?r.text():mark).then(x=>{if(x!=mark)location.reload()}).catch(()=>{})},1500)
</script>)HTML";
const char LOGIN[] = R"HTML(<h1>Вхід у подавач</h1><form method=post action=/login><label class=field>Ім'я<input name=name autocapitalize=none autocomplete=username required></label>
<label class=field>Пароль<input name=pass type=password autocomplete=current-password required></label><button class=main>Увійти</button></form>)HTML";
}  // namespace web
