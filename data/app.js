'use strict';

function savedHiddenCards(){try{const value=JSON.parse(localStorage.getItem('hiddenCards')||'[]');return new Set(Array.isArray(value)?value:[])}catch{return new Set()}}
const state={system:{},sensor:{},history:[],historyCapacity:180,historyRange:'86400',historyTimeMode:'uptime',historyMeta:{},chartCdn:false,settings:{},crypto:[],cryptoMeta:{refreshing:false},marketFilter:'all',logs:[],hidden:savedHiddenCards()};
const chartInstances={};
const inflight=new Set();
const $=(s,r=document)=>r.querySelector(s);
const $$=(s,r=document)=>Array.from(r.querySelectorAll(s));
const esc=v=>String(v==null?'':v).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const fmt=(v,d=1)=>v!=null&&Number.isFinite(Number(v))?Number(v).toFixed(d).replace('.',','):'—';
const bytes=v=>{const n=Number(v);return !Number.isFinite(n)?'—':n>1048576?fmt(n/1048576)+' МБ':Math.round(n/1024)+' КБ'};
const duration=s=>{s=Math.max(0,Number(s)||0);const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return d?d+'д '+h+'ч':h+'ч '+m+'м'};
const age=ms=>{
  const seconds=Math.max(0,Math.floor((Number(ms)||0)/1000));
  return seconds<60?seconds+' с':seconds<3600?Math.floor(seconds/60)+' мин':pcLength(seconds);
};
const wifiQuality=rssi=>{const n=Number(rssi);return !Number.isFinite(n)?0:Math.max(0,Math.min(100,n>=-50?100:n<=-100?0:2*(n+100)))};

function toast(message,type='success'){message=String(message||'Неизвестная ошибка').slice(0,180);if($$('.toast').some(item=>item.dataset.message===message))return;const n=document.createElement('div');n.className='toast '+type;n.dataset.message=message;n.textContent=message;$('#toasts').append(n);setTimeout(()=>n.remove(),4200)}
async function api(path,options={}){
  const read=!options.method||options.method==='GET';
  const controller=read?new AbortController():null;
  const timer=read?setTimeout(()=>controller.abort(),path.includes('/wifi/scan')?18000:path.includes('history')?30000:10000):0;
  let response,text;
  try{
    response=await fetch(path,{cache:'no-store',...options,signal:controller?.signal});
    text=await response.text();
  }catch{throw new Error('Нет связи с устройством')}finally{clearTimeout(timer)}
  let data={};
  if((response.headers.get('content-type')||'').includes('application/json')){
    try{data=JSON.parse(text)}catch{throw new Error('Неполный ответ устройства')}
  }else if(response.ok){throw new Error('Неожиданный формат ответа устройства')}
  if(!response.ok){
    const error=new Error(data.message||('HTTP '+response.status));
    error.status=response.status;
    throw error
  }
  return data
}
async function postSettings(payload,retry=true){const headers={'Content-Type':'application/json'},password=sessionStorage.getItem('adminPassword');if(password)headers['X-Admin-Password']=password;try{return await api('/api/settings',{method:'POST',headers:headers,body:JSON.stringify(payload)})}catch(error){if(error.status===403&&retry){const entered=prompt('Введите текущий пароль администратора/OTA');if(entered){sessionStorage.setItem('adminPassword',entered);return postSettings(payload,false)}}throw error}}
async function postForm(path,payload,retry=true){const headers={},password=sessionStorage.getItem('adminPassword');if(password)headers['X-Admin-Password']=password;try{return await api(path,{method:'POST',headers:headers,body:new URLSearchParams(payload)})}catch(error){if(error.status===403&&retry){const entered=prompt('Введите текущий пароль администратора/OTA');if(entered){sessionStorage.setItem('adminPassword',entered);return postForm(path,payload,false)}}throw error}}
async function guarded(key,action){if(inflight.has(key))return;inflight.add(key);try{return await action()}finally{inflight.delete(key)}}
function setOps(id,title,detail,tone=''){const node=$('#'+id);node.textContent=title;node.nextElementSibling.textContent=detail;node.closest('.ops-command').className='ops-command '+tone+(id==='opsHealth'?' health':'')}

function openTab(id){if(id==='charts')id='sensors';const target=document.getElementById(id);if(!target||!target.classList.contains('tab'))return;$$('.tab').forEach(t=>t.classList.toggle('active',t===target));$$('.nav-item').forEach(i=>i.classList.toggle('active',i.dataset.tab===id));$('#sidebar').classList.remove('open');history.replaceState(null,'','#'+id);window.scrollTo({top:0,behavior:'instant'});if(ready){if(id==='sensors')loadChartLibrary();refreshAll()}}
function initNavigation(){$$('.nav-item').forEach(i=>i.addEventListener('click',()=>openTab(i.dataset.tab)));$$('[data-go]').forEach(i=>i.addEventListener('click',()=>openTab(i.dataset.go)));$('#menuToggle').addEventListener('click',()=>$('#sidebar').classList.toggle('open'));$('.brand').addEventListener('click',event=>{event.preventDefault();openTab('overview')});const id=location.hash.slice(1);if(id)openTab(id)}
const modeLabels={auto:'Авто',light:'Светлая',dark:'Тёмная'};
const skyLabels={night:'Ночь',dawn:'Рассвет',day:'День',dusk:'Закат'};
const climate={mode:'auto',phase:null,light:null,trend:0,last:0,indoor:null};
function prefRead(key){
  try{return localStorage.getItem('vrg.'+key)}catch{return null}
}
function prefWrite(key,value){
  try{localStorage.setItem('vrg.'+key,value);return true}catch{return false}
}
function climatePhase(light,now,lit,threshold){
  if(light==null){climate.light=null;climate.trend=0;return null}
  const previous=climate.phase;
  if(climate.light!=null&&now-climate.last<120000&&Math.abs(light-climate.light)>=4)
    climate.trend=light>climate.light?1:-1;
  else if(now-climate.last>=120000)climate.trend=0;
  climate.last=now;
  climate.light=light;
  const limit=Number.isFinite(threshold)?threshold:40;
  if(!lit&&light<=Math.round(limit*(previous==='night' ? .47:.33)))return 'night';
  if(lit&&light>=Math.round(limit+(100-limit)*(previous==='day' ? .32:.42)))return 'day';
  if(previous==='night')climate.trend=1;
  if(previous==='day')climate.trend=-1;
  if(climate.trend)return climate.trend>0?'dawn':'dusk';
  const d=state.system,hour=d.timeSynchronized?new Date((d.epoch+d.utcOffsetSeconds)*1000).getUTCHours():new Date().getHours();
  return hour<12?'dawn':'dusk';
}
function renderClimate(data,update=true){
  if(update)climate.indoor=data;
  const c=climate.indoor,root=document.documentElement;
  const light=Number.isFinite(c?.percent)?c.percent:null;
  const temp=Number.isFinite(c?.roomTemperature)?c.roomTemperature:null;
  const humidity=Number.isFinite(c?.roomHumidity)?c.roomHumidity:null;
  const phase=climatePhase(light,Date.now(),c?.lit,c?.threshold);
  const prevPhase=climate.phase;
  if(phase&&prevPhase&&phase!==prevPhase)recordUi(skyLabels[phase]+' · свет '+light+' %');
  climate.phase=phase;
  const automatic=climate.mode==='auto';
  const fallback=state.system.darkTheme===false?'light':'dark';
  const palette=automatic?(light==null?fallback:c.lit?'light':'dark'):climate.mode;
  const before=root.dataset.theme;
  root.dataset.theme=palette;
  const scene=phase||(palette==='light'?'day':'night');
  const crossing=matchMedia('(prefers-reduced-motion: reduce)').matches?null:prevPhase==='night'&&phase==='day'?'dawn':prevPhase==='day'&&phase==='night'?'dusk':null;
  if(crossing){
    clearTimeout(climate.transition);
    root.dataset.phase=crossing;
    climate.transition=setTimeout(()=>{if(climate.phase===phase){root.dataset.phase=scene;$('#skyPhase').textContent=skyLabels[scene]}climate.transition=0},2000);
  }else if(!climate.transition||prevPhase!==phase)root.dataset.phase=scene;
  const label=phase?skyLabels[root.dataset.phase]:'Климат дома';
  const thermal=temp==null?'#88b6d2':temp<19?'#f7b672':temp>26?'#80cfff':'#86ddd4';
  const mist=humidity==null ? .12 : Math.max(.035,Math.min(.62,(humidity-12)/122));
  root.style.setProperty('--mist',String(mist));
  root.style.setProperty('--thermal',thermal);
  root.style.setProperty('--glint',String(.26+(light??25)*.006));
  root.style.setProperty('--orb-y',(phase==='night'?44:phase?Math.round(132-.99*light):50)+'px');
  root.style.setProperty('--light-gain',(light==null?0:Math.round(light*.09))+'%');
  $('#skyPhase').textContent=label;
  const comfort=[];
  if(light!=null)comfort.push(c.lit?'Светло':'Темно');
  if(temp!=null)comfort.push(temp<19?'прохладно':temp>26?'жарко':'тепло');
  if(humidity!=null)comfort.push(humidity<35?'сухо':humidity>65?'влажно':'умеренная влажность');
  $('#skyStatus').textContent=!c?'Нет связи с ESP':comfort.join(' · ')||'Ждём показаний';
  $('#skyTemp').textContent=temp==null?'—':fmt(temp);
  $('#skyHumidity').textContent=humidity==null?'—':fmt(humidity,0);
  $('#skyLight').textContent=light??'—';
  $('#navLight').textContent=light==null?'A0 —':(c.lit?'Светло':'Темно')+' · '+light+' %';
  $('#navClimate').textContent=temp==null?'Климат —':fmt(temp)+' °C · '+fmt(humidity,0)+' %';
  $('#themeModeTag').textContent=modeLabels[climate.mode];
  if(document.activeElement!==$('#themeMode'))$('#themeMode').value=climate.mode;
  const title='Тема · '+modeLabels[climate.mode]+'. Переключить тему';
  $('#themeToggle').title=title;
  $('#themeToggle').setAttribute('aria-label',title);
  if(before!==palette){
    $('meta[name="theme-color"]').content=palette==='dark'?'#0c182a':'#eef4f7';
    if(ready){drawAllCharts()}
  }
}
function initTheme(){
  const setMode=mode=>{
    climate.mode=Object.prototype.hasOwnProperty.call(modeLabels,mode)?mode:'auto';
    if(!prefWrite('mode',climate.mode)&&ready)toast('Не удалось запомнить тему','error');
    renderClimate(null,false);
  };
  setMode(prefRead('mode'));
  $('#themeMode').onchange=e=>setMode(e.target.value);
  $('#themeToggle').onclick=()=>setMode(({auto:'light',light:'dark',dark:'auto'})[climate.mode]);
}
function initTabGroups(){
  $$('[data-switch]').forEach(group=>{
    const tabs=$$('[role=tab]',group);
    const select=target=>{
      for(const tab of tabs){
        const selected=tab===target;
        tab.setAttribute('aria-selected',String(selected));
        tab.tabIndex=selected?0:-1;
        document.getElementById(tab.getAttribute('aria-controls')).hidden=!selected;
      }
      if(group.dataset.switch==='ambient'){
        if(target.id==='ambient-light-tab'){delete loaded.moduleHistory;if(polling)refreshPending=true;else poll()}
        else requestAnimationFrame(drawAllCharts);
      }
      if(group.dataset.switch==='config'&&target.id==='config-light-tab'&&activeTab()==='settings'){
        delete loaded.gpio;poll();
      }
    };
    tabs.forEach((tab,i)=>{
      tab.onclick=()=>select(tab);
      tab.onkeydown=event=>{
        const next={ArrowLeft:(i+tabs.length-1)%tabs.length,ArrowRight:(i+1)%tabs.length,Home:0,End:tabs.length-1}[event.key];
        if(next===undefined)return;
        event.preventDefault();select(tabs[next]);tabs[next].focus();
      };
    });
  });
  $$('[data-config]').forEach(button=>button.onclick=()=>openConfig(button.dataset.config));
}
function openConfig(name){
  openTab('settings');
  const button=$('#config-'+name+'-tab');
  button.click();
  button.closest('[role=tablist]').scrollIntoView({block:'start'});
}
const weather={enabled:true,busy:false,next:0,current:null};
function outsideLabel(code){
  if(code===0)return 'Ясно';
  if(code===1)return 'Малооблачно';
  if(code===2)return 'Переменная облачность';
  if(code===3)return 'Пасмурно';
  if([45,48].includes(code))return 'Туман';
  if([56,57,66,67].includes(code))return 'Ледяной дождь';
  if([51,53,55].includes(code))return 'Морось';
  if([61,63,65,80,81,82].includes(code))return 'Дождь';
  if([71,73,75,77,85,86].includes(code))return 'Снег';
  if([95,96,99].includes(code))return 'Гроза';
  return 'Прогноз';
}
function paintWeather(){
  const item=weather.current,ageMs=item?Date.now()-item.time*1000:Infinity;
  const valid=weather.enabled&&ageMs>=-900000&&ageMs<6*3600000;
  const stale=valid&&ageMs>45*60000;
  $('#weatherNav').classList.toggle('stale',stale);
  $('#outsideTemp').textContent=valid?(item.temp>0?'+':'')+fmt(item.temp,0)+'°':'—';
  const time=valid?new Date(item.time*1000).toLocaleTimeString('ru-RU',{timeZone:'Europe/Samara',hour:'2-digit',minute:'2-digit'}):'';
  $('#outsideDetail').textContent=!weather.enabled?'Обновление выключено':valid?
    outsideLabel(item.code)+' · '+time+(stale?' · устарело':''):weather.busy?'Получаем погоду':'Нет свежих данных';
}
async function loadWeather(){
  if(!weather.enabled||weather.busy||Date.now()<weather.next||document.hidden||uploading)return;
  weather.busy=true;
  paintWeather();
  const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),9000);
  try{
    const response=await fetch('https://api.open-meteo.com/v1/forecast?latitude=53.51&longitude=49.42&current=temperature_2m,weather_code&timeformat=unixtime&forecast_days=1',{
      credentials:'omit',referrerPolicy:'no-referrer',signal:controller.signal});
    if(!response.ok)throw new Error('Погода недоступна');
    const {current:d}=await response.json();
    if(!weather.enabled)return;
    if(!Number.isFinite(d?.temperature_2m)||!Number.isInteger(d.time)||!Number.isInteger(d.weather_code))throw new Error('Неполная сводка');
    weather.current={temp:d.temperature_2m,code:d.weather_code,time:d.time,loaded:Date.now()};
    prefWrite('togliatti',JSON.stringify(weather.current));
    recordUi('Тольятти · '+fmt(weather.current.temp)+' °C · '+outsideLabel(d.weather_code));
    weather.next=Date.now()+900000;
  }catch{weather.next=Date.now()+300000;recordUi('Погода недоступна','warning')}
  finally{clearTimeout(timer);weather.busy=false;paintWeather()}
}
function initWeather(){
  weather.enabled=prefRead('showWeather')!=='0';
  $('#weatherEnabled').checked=weather.enabled;
  try{
    const saved=JSON.parse(prefRead('togliatti'));
    if(Number.isFinite(saved?.temp)&&Number.isInteger(saved.time)&&Number.isFinite(saved.loaded)&&saved.loaded<=Date.now()){
      weather.current=saved;weather.next=saved.loaded+900000;
    }
  }catch{}
  $('#weatherEnabled').onchange=e=>{
    weather.enabled=e.target.checked;
    prefWrite('showWeather',weather.enabled?'1':'0');
    paintWeather();loadWeather();
  };
  paintWeather();loadWeather();
}
function updateCdnStatus(){
  const label=$('#cdnState');
  label.textContent=state.chartCdn?'ApexCharts':'Локально';
  label.classList.toggle('ready',state.chartCdn);
  const engine=$('#chartEngine');
  engine.textContent=state.chartCdn?'ApexCharts':'Локальный график';
  engine.className='badge '+(state.chartCdn?'ok':'');
}
function initCdnStatus(){updateCdnStatus();if(activeTab()==='sensors')loadChartLibrary()}
function loadChartLibrary(){if($('#richCharts'))return;const script=document.createElement('script');script.id='richCharts';script.src='https://cdn.jsdelivr.net/npm/apexcharts@8.6.0/dist/apexcharts.min.js';script.async=true;script.onload=()=>{state.chartCdn=typeof window.ApexCharts==='function';updateCdnStatus();drawAllCharts()};script.onerror=()=>{state.chartCdn=false;updateCdnStatus();drawAllCharts()};document.head.appendChild(script);setTimeout(updateCdnStatus,1200)}
const pad2=v=>String(Math.floor(v)).padStart(2,'0');
const uiIcon=id=>'<svg class="line-icon" viewBox="0 0 24 24" aria-hidden="true"><use href="#i-'+id+'"/></svg>';
const resetLabels=['Подача питания','Сторожевой таймер','Исключение','Программный сторожевой таймер','Программный перезапуск','Выход из сна','Внешний сброс'];
function clockLabel(t,withDate=false,seconds=true){
  if(!t)return '—';
  const date=new Date((t+Number(state.system.utcOffsetSeconds||0))*1000);
  return (withDate?pad2(date.getUTCDate())+'.'+pad2(date.getUTCMonth()+1)+' ':'')+
    pad2(date.getUTCHours())+':'+pad2(date.getUTCMinutes())+(seconds?':'+pad2(date.getUTCSeconds()):'');
}
function runningClock(s){
  const n=Math.max(0,Number(s)||0),days=Math.floor(n/86400);
  return (days?days+' дн. ':'')+pad2(n%86400/3600)+':'+pad2(n%3600/60)+':'+pad2(n%60);
}
function formatUtcOffset(seconds){const hours=seconds/3600;return(hours>=0?'+':'')+hours}
function updateClock(){
  const d=state.system,local=new Date();
  const elapsed=state.systemLoadedAt?Math.min(25,Math.max(0,Math.floor((Date.now()-state.systemLoadedAt)/1000))):0;
  const date=d.timeSynchronized&&d.epoch?new Date((d.epoch+elapsed+Number(d.utcOffsetSeconds||0))*1000):null;
  const time=date?clockLabel(d.epoch+elapsed):'—';
  $('#clock').textContent=time;
  $('#clock').title='Часы ESP · UTC'+formatUtcOffset(d.utcOffsetSeconds||0);
  const tab=activeTab(),up=Number(d.uptimeSeconds)+elapsed;
  if(tab==='overview')$('#homeUptime').textContent=Number.isFinite(up)?runningClock(up):'—';
  if(tab==='diagnostics'){
    $('#diagUptime').textContent=Number.isFinite(up)?runningClock(up):'—';
    $('#scopeScreen').textContent=time;
    $('#diagTime').textContent=date?date.toLocaleDateString('ru-RU',{timeZone:'UTC'})+' · '+time:'Ожидание NTP';
    $('#diagTimeState').textContent=date?'NTP · UTC'+formatUtcOffset(Number(d.utcOffsetSeconds||0)):'';
    $('#browserTime').textContent=local.toLocaleTimeString('ru-RU');
  }
  if(tab==='wifi')$('#radioTime').textContent=d.wifiConnected&&Number.isFinite(d.wifiUptime)?runningClock(d.wifiUptime+elapsed):'—';
  if(tab==='crypto'&&state.marketLoadedAt)$('#marketLastUpdate').textContent=age(Date.now()-state.marketLoadedAt)+' назад';
  if(tab==='sensors'&&state.sensorLoadedAt){
    const s=state.sensor,ms=Number(s.lastReadAgeMs||0)+Date.now()-state.sensorLoadedAt;
    const part=s.valid?Math.max(0,1-ms/Math.max(1,s.intervalMs*2)):0;
    $('#sensorAge').textContent=s.valid?age(ms):'нет значения';
    $('#freshCaption').textContent=s.valid?'Замер '+age(ms)+' назад · '+(ms>s.intervalMs*2?'показание устарело':'шаг '+Math.round(s.intervalMs/1000)+' с'):'Нет данных от датчика';
    $('#freshMeter').style.width=part*100+'%';
    $('#freshMeter').className=part===0?'bad':part<.45?'low':'';
  }
}
function updateSystemPanels(d,quality){
  const boot=d.bootEpoch||(d.epoch?d.epoch-d.uptimeSeconds:0);
  $('#homeStart').textContent=$('#diagBoot').textContent=boot?'Запуск '+clockLabel(boot,true)+' · UTC'+formatUtcOffset(d.utcOffsetSeconds):'Ожидаем синхронизацию часов';
  $('#homePc').textContent='Мой ПК · '+(!d.pcConfigured?'не задан':d.pcChecked?(d.pcOnline?'в сети':'нет ответа'):'ожидание');
  $('.overview-instrument').classList.toggle('unlinked',!d.wifiConnected);
  $('.wifi-instrument').classList.toggle('unlinked',!d.wifiConnected);
  $('#radioDb').textContent=d.wifiConnected?d.rssi:'—';
  $('#radioName').textContent=d.wifiConnected?d.ssid+' · '+d.ip:'Нет подключения к роутеру';
  $('#radioScore').textContent=d.wifiConnected?quality+'%':'—';
  $('#radioChannel').textContent=d.wifiConnected?d.channel:'—';
  $('#radioDrops').textContent=$('#diagDrops').textContent=d.wifiDrops??'—';
  $('#radioMeter').style.width=(d.wifiConnected?quality:0)+'%';
  $('#radioMeter').className=quality<30?'bad':quality<55?'low':'';
  $('#diagStack').textContent=d.freeStack+' Б';
  $('#diagWifiAge').textContent=d.wifiConnected&&Number.isFinite(d.wifiUptime)?runningClock(d.wifiUptime):'—';
  $('#diagSync').textContent=boot&&Number.isFinite(d.firstSyncSeconds)?clockLabel(boot+d.firstSyncSeconds,true)+' · через '+d.firstSyncSeconds+' с':'ожидание';
  $('#diagCount').textContent=d.historyStorageReady?d.historyStoredPoints+' · до 90 дней':'нет архива';
  $('#diagPc').textContent=d.pcHistoryReady?'Доступна':'Нет записи';
  $('#diagLastSample').textContent=clockLabel(d.diagnosticSample,true);
  $('#diagUsed').style.width=(d.filesystemTotal?100*d.filesystemUsed/d.filesystemTotal:0)+'%';
  $('#scopeNeedle').style.transform='rotate('+(-65+Math.max(0,Math.min(100,d.heapFragmentation))*1.3)+'deg)';
  $('#otaVersion').textContent=d.version;
  $('#otaLock').textContent=d.otaProtected?'Пароль задан':d.otaEnabled?'Проверьте пароль':'Выключена';
  $('#otaSize').textContent=bytes(d.sketchBytes);
  $('#otaFree').textContent=bytes(otaSpace(d));
  $('#otaStorage').textContent=d.filesystemReady?d.historyStoredPoints+' точек':'Нет доступа';
  $('#otaDescription').textContent=d.otaProtected?'OTA включена · доступ по паролю':'Проверьте настройки доступа перед загрузкой';
  $('.ota-instrument').classList.toggle('unlinked',!d.otaProtected);
  if(!uploading)$('#otaUsage').style.width=100*d.sketchBytes/(d.sketchBytes+d.freeSketchBytes)+'%';
  const trouble=!d.filesystemReady||!d.wifiConnected||!d.historyStorageReady;
  setOps('opsHealth',trouble?'Нужна проверка':d.timeSynchronized?'На связи':'Ждём NTP',!d.wifiConnected?'нет Wi-Fi':trouble?'проверьте LittleFS':'версия '+d.version,trouble?'warn':'good');
  setOps('opsNetwork',d.ip||'—',d.wifiConnected?quality+'% · канал '+d.channel:'Режим настройки',d.wifiConnected?'good':'warn');
  setOps('opsMemory',bytes(d.freeHeap),'фрагментация '+d.heapFragmentation+'%');
  $('#navWifi').textContent=d.wifiConnected?d.rssi+' дБм':'Нет сети';
  setOps('opsLight',Number.isFinite(d.percent)?d.percent+' %':'—',Number.isFinite(d.percent)?(d.lit?'Светло':'Темно')+' · A0 '+d.raw:'Датчик выключен');
  $('#archivePoints').textContent=d.historyStorageReady?d.historyStoredPoints:'—';
  $('#navPc').textContent=d.pcChecked?(d.pcOnline?'В сети':'Нет ответа'):'—';
  $('#navPc').classList.toggle('online',!!d.pcOnline&&d.pcChecked);
  renderClimate(d);
  updateClock();
}

async function loadSystem(){
  try{
    const d=await api('/api/system');state.system=d;state.systemLoadedAt=Date.now();
    const connection=$('#connection');connection.className='connection '+(d.wifiConnected?'online':'offline');connection.innerHTML='<i></i>'+(d.wifiConnected?'онлайн':'нет Wi‑Fi');
    $('#deviceName').textContent=d.app;$('#deviceVersion').textContent='версия '+d.version;$('#overviewSsid').textContent=d.ssid||d.apName||'—';$('#overviewRssi').textContent=d.wifiConnected?d.rssi+' дБм':'режим настройки';
    $('#overviewHeap').textContent=bytes(d.freeHeap);$('#overviewFrag').textContent='фрагментация '+d.heapFragmentation+'%';$('#overviewUptime').textContent=duration(d.uptimeSeconds);$('#overviewIp').textContent='IP '+d.ip;
    const quality=wifiQuality(d.rssi);$('#wifiSsidCurrent').textContent=d.ssid||'не подключено';$('#wifiIp').textContent=d.ip;$('#wifiSubnet').textContent=d.subnet||'—';$('#wifiGateway').textContent=d.gateway;$('#wifiDns').textContent=d.dns||'—';$('#wifiMac').textContent=d.mac||'—';$('#wifiRssi').textContent=d.wifiConnected?d.rssi+' дБм':'—';$('#wifiChannel').textContent=d.channel||'—';$('#wifiQualityValue').textContent=d.wifiConnected?quality+'%':'—';$('#wifiSignalRing').style.setProperty('--quality',quality+'%');
    const wifiBadge=$('#wifiBadge');wifiBadge.textContent=d.wifiConnected?'подключено':d.apMode?'режим настройки':'отключено';wifiBadge.className='badge '+(d.wifiConnected?'ok':'warn');
    $('#diagHeap').textContent=bytes(d.freeHeap);$('#diagBlock').textContent=bytes(d.maxFreeBlock);$('#diagFrag').textContent=d.heapFragmentation+'%';$('#diagFs').textContent=d.filesystemReady?bytes(d.filesystemUsed)+' / '+bytes(d.filesystemTotal):'ошибка';
    $('#diagCpu').textContent=d.cpuMHz+' МГц';$('#diagSketch').textContent=bytes(d.sketchBytes)+' · доступно '+bytes(d.freeSketchBytes);$('#diagSdk').textContent=d.sdkVersion||'—';$('#diagFlashSpeed').textContent=Math.round(Number(d.flashSpeedHz||0)/1000000)+' МГц';
    $('#diagChip').textContent=d.chipId;$('#diagFlash').textContent=bytes(d.flashBytes);$('#diagCore').textContent=d.coreVersion||'—';$('#diagVersion').textContent=d.version;$('#diagReset').textContent=(resetLabels[d.resetCode]||d.resetReason)+(d.exceptionPc?' · '+d.exceptionCause+' · 0x'+d.exceptionPc:'');
    const otaBadge=$('#otaBadge');otaBadge.textContent=d.otaEnabled?'включено':'выключено';otaBadge.className='badge '+(d.otaEnabled?'ok':'warn');
    updateSystemPanels(d,quality);
  }catch(error){
    const c=$('#connection');c.className='connection offline';c.innerHTML='<i></i>нет связи';
    for(const id of ['navWifi','navPc'])$('#'+id).textContent='—';
    $('#navPc').classList.remove('online');
    renderClimate(null);
  }
}

async function loadSensor(){
  try{
    const d=await api('/api/sensor');state.sensor=d;const valid=d.valid,stale=d.stale,status=!valid?'НЕТ ДАННЫХ':stale?'УСТАРЕЛО':'СЕЙЧАС';
    state.sensorLoadedAt=Date.now();
    renderClimate({...state.system,...d,roomTemperature:valid&&!stale?d.temperature:null,roomHumidity:valid&&!stale?d.humidity:null});
    $('#diagErrors').textContent=d.errors;
    $('#mercury').style.transform='scaleY('+(valid?Math.max(.05,Math.min(1,d.temperature/50)):0)+')';
    $('#tempState').textContent=status;$('#humidityState').textContent=status;
    const temperature=valid?fmt(d.temperature):'—',humidity=valid?fmt(d.humidity):'—';
    $('#temperature').textContent=temperature;$('#humidity').textContent=humidity;$('#sensorTemperature').textContent=temperature;$('#sensorHumidity').textContent=humidity;
    const fields=[['tempMin','temperatureMin'],['tempAvg','temperatureAvg'],['tempMax','temperatureMax'],['humidityMin','humidityMin'],['humidityAvg','humidityAvg'],['humidityMax','humidityMax']];
    fields.forEach(pair=>$('#'+pair[0]).textContent=valid?fmt(d[pair[1]]):'—');
    $('#overviewReads').textContent=d.validReads+' чтений';$('#overviewErrors').textContent='ошибки '+d.errors;$('#sensorReads').textContent=d.validReads;$('#sensorErrors').textContent=d.errors;$('#sensorInterval').textContent=Math.round(d.intervalMs/1000)+' сек';$('#sensorAge').textContent=valid?age(d.lastReadAgeMs):'нет значения';
    const freshness=$('#sensorFreshness');freshness.textContent=!valid?'нет данных':stale?'устарело':'актуально';freshness.className='badge '+(!valid?'error':stale?'warn':'ok');
    const messages=[];if(!valid)messages.push('DHT11 ещё не вернул корректное измерение');if(stale&&valid)messages.push('Показание устарело');if(valid&&d.temperature>=d.alertTemperatureHigh)messages.push('Температура выше порога '+d.alertTemperatureHigh+' °C');if(valid&&d.humidity>=d.alertHumidityHigh)messages.push('Влажность выше порога '+d.alertHumidityHigh+'%');
    const alert=$('#sensorAlert');alert.textContent=messages.join(' · ');alert.classList.toggle('hidden',messages.length===0);
    setOps('opsSensor',valid?temperature+' °C · '+humidity+'%':'Нет данных',!valid?'DHT11 не отвечает':stale?'значение устарело':'актуальное измерение',!valid?'bad':stale?'warn':'good');
    updateClock();
  }catch(error){$('#sensorAlert').textContent='Не удалось получить данные DHT11';$('#sensorAlert').classList.remove('hidden')}
}

async function loadHistory(){
  const tab=activeTab(),range=tab==='overview'?'10800':state.historyRange;
  try{
    const data=await api('/api/history?seconds='+encodeURIComponent(range));
    if(activeTab()!==tab)return;
    if(tab==='sensors'&&range!==state.historyRange){
      setTimeout(()=>guarded('history',loadHistory),0);
      return;
    }
    state.history=data.points||[];
    state.historyCapacity=data.capacity||180;
    state.historyTimeMode=data.timeMode||'uptime';
    state.historyMeta=data;
    const step=Number(data.resolutionSeconds||60);
    const stepText=step<3600?Math.round(step/60)+' мин':Math.round(step/3600)+' ч';
    $('#historyNotice').textContent=data.limited?'Часы или архив недоступны · показаны данные с запуска':
      data.persistent?'LittleFS · хранение до 90 дней · шаг графика '+stepText:'Оперативная память · шаг '+stepText;
    drawAllCharts();
  }catch(error){
    $('#historyNotice').textContent='История недоступна';
    toast(error.message,'error');
  }
}
function canvasSetup(canvas){const ratio=window.devicePixelRatio||1,rect=canvas.getBoundingClientRect(),width=Math.max(10,rect.width),height=Math.max(10,Number(canvas.getAttribute('height'))||rect.height);canvas.width=width*ratio;canvas.height=height*ratio;const ctx=canvas.getContext('2d');ctx.setTransform(ratio,0,0,ratio,0,0);return{ctx:ctx,width:width,height:height}}
function drawSpark(id,values,color){if(state.chartCdn&&window.ApexCharts){renderApex(id,{chart:{type:'area',height:54,sparkline:{enabled:true},animations:{enabled:false},background:'transparent'},series:[{data:values}],colors:[color],stroke:{curve:'smooth',width:2.5},fill:{type:'gradient',gradient:{opacityFrom:.38,opacityTo:.02,stops:[0,100]}},tooltip:{enabled:false}});return}const canvas=mountCanvas(id);if(!canvas||values.length<2)return;canvas.setAttribute('height',54);const c=canvasSetup(canvas),min=Math.min.apply(null,values),max=Math.max.apply(null,values),range=max-min||1;c.ctx.clearRect(0,0,c.width,c.height);c.ctx.beginPath();values.forEach((v,i)=>{const x=i/(values.length-1)*c.width,y=c.height-5-(v-min)/range*(c.height-10);if(i)c.ctx.lineTo(x,y);else c.ctx.moveTo(x,y)});c.ctx.strokeStyle=color;c.ctx.lineWidth=2;c.ctx.stroke()}
function historyLabel(point,last){const ago=Math.max(0,last-point.t);if(ago<5)return'сейчас';if(ago<60)return'-'+ago+'с';if(ago<3600)return'-'+Math.round(ago/60)+'м';return'-'+(ago/3600).toFixed(1)+'ч'}
function environmentHistoryLabel(point){if(state.historyTimeMode!=='epoch')return historyLabel(point,state.history.length?state.history[state.history.length-1].t:point.t);const shifted=new Date((Number(point.t)+Number(state.system.utcOffsetSeconds||0))*1000),range=Number(state.historyRange);return shifted.toLocaleString('ru-RU',range>=604800?{timeZone:'UTC',day:'2-digit',month:'2-digit'}:range>=86400?{timeZone:'UTC',day:'2-digit',month:'2-digit',hour:'2-digit',minute:'2-digit'}:{timeZone:'UTC',hour:'2-digit',minute:'2-digit'})}
function rangeStats(points,key){
  const values=points.map(point=>Number(point[key])).filter(Number.isFinite);
  if(!values.length)return null;
  const aggregate=state.historyMeta[key+'Stats'];
  const [min,avg,max]=aggregate||[Math.min(...values),values.reduce((sum,value)=>sum+value,0)/values.length,Math.max(...values)];
  return {min,avg,max,last:values[values.length-1]};
}
function setChartStats(prefix,stats,unit){$('#chart'+prefix+'Latest').textContent=stats?fmt(stats.last,1)+' '+unit:'— '+unit;$('#chart'+prefix+'Min').textContent=stats?fmt(stats.min,1)+unit:'—';$('#chart'+prefix+'Avg').textContent=stats?fmt(stats.avg,1)+unit:'—';$('#chart'+prefix+'Max').textContent=stats?fmt(stats.max,1)+unit:'—'}
function destroyRichChart(id){if(chartInstances[id]){chartInstances[id].destroy();delete chartInstances[id]}}
function mountCanvas(id){destroyRichChart(id);const mount=$('#'+id);if(!mount)return null;const height=300;let canvas=mount.querySelector('canvas');if(!canvas){mount.innerHTML='<canvas height="'+height+'"></canvas>';canvas=mount.querySelector('canvas')}else canvas.setAttribute('height',height);return canvas}
function renderApex(id,options){const mount=$('#'+id);if(!mount||!window.ApexCharts)return;if(chartInstances[id]){chartInstances[id].updateOptions(options,false,false);return}mount.innerHTML='';const chart=new ApexCharts(mount,options);chartInstances[id]=chart;chart.render()}
function drawFallbackChart(id,points,key,color,unit){const canvas=mountCanvas(id);if(!canvas)return;const c=canvasSetup(canvas),style=getComputedStyle(document.documentElement),line=style.getPropertyValue('--line').trim(),muted=style.getPropertyValue('--muted').trim(),values=points.map(point=>Number(point[key]));c.ctx.clearRect(0,0,c.width,c.height);c.ctx.font='11px system-ui';c.ctx.fillStyle=muted;c.ctx.strokeStyle=line;bindCanvas(canvas,points,c.width,48,16,p=>fmt(p[key])+' '+unit);if(values.length<2){c.ctx.fillText(values.length?'Нужно ещё одно измерение':'История пока пуста',18,30);return}const pad={left:48,right:16,top:18,bottom:30},minRaw=Math.min(...values),maxRaw=Math.max(...values),spread=maxRaw-minRaw||2,min=minRaw-spread*.15,max=maxRaw+spread*.15,plotH=c.height-pad.top-pad.bottom,plotW=c.width-pad.left-pad.right;for(let i=0;i<5;i++){const y=pad.top+i*plotH/4;c.ctx.beginPath();c.ctx.moveTo(pad.left,y);c.ctx.lineTo(c.width-pad.right,y);c.ctx.stroke();c.ctx.fillText((max-i*(max-min)/4).toFixed(1)+unit,4,y+4)}const coords=values.map((value,index)=>({x:pad.left+index/(values.length-1)*plotW,y:pad.top+(max-value)/(max-min)*plotH}));const gradient=c.ctx.createLinearGradient(0,pad.top,0,c.height-pad.bottom);gradient.addColorStop(0,color+'44');gradient.addColorStop(1,color+'00');c.ctx.beginPath();coords.forEach((p,index)=>index?c.ctx.lineTo(p.x,p.y):c.ctx.moveTo(p.x,p.y));c.ctx.lineTo(coords[coords.length-1].x,c.height-pad.bottom);c.ctx.lineTo(coords[0].x,c.height-pad.bottom);c.ctx.closePath();c.ctx.fillStyle=gradient;c.ctx.fill();c.ctx.beginPath();coords.forEach((p,index)=>index?c.ctx.lineTo(p.x,p.y):c.ctx.moveTo(p.x,p.y));c.ctx.strokeStyle=color;c.ctx.lineWidth=2.4;c.ctx.stroke();c.ctx.fillStyle=muted;c.ctx.fillText(environmentHistoryLabel(points[0]),pad.left,c.height-8);const right=environmentHistoryLabel(points[points.length-1]);c.ctx.fillText(right,c.width-pad.right-c.ctx.measureText(right).width,c.height-8)}
function drawApexEnvironment(id,points,key,color,unit,label){const style=getComputedStyle(document.documentElement),muted=style.getPropertyValue('--muted').trim(),line=style.getPropertyValue('--line').trim(),options={chart:{type:'area',height:300,background:'transparent',toolbar:{show:true,tools:{download:false,selection:false,zoom:true,zoomin:true,zoomout:true,pan:false,reset:true}},animations:{enabled:false}},series:[{name:label,data:points.map(point=>point[key])}],colors:[color],stroke:{curve:'smooth',width:3},fill:{type:'gradient',gradient:{shadeIntensity:.45,opacityFrom:.42,opacityTo:.03,stops:[0,92,100]}},dataLabels:{enabled:false},markers:{size:points.length<24?3:0,hover:{size:6}},grid:{borderColor:line,strokeDashArray:4},xaxis:{categories:points.map(environmentHistoryLabel),tickAmount:Math.min(6,Math.max(2,points.length-1)),labels:{style:{colors:muted},rotate:0,hideOverlappingLabels:true},axisBorder:{color:line},axisTicks:{show:false}},yaxis:{labels:{style:{colors:muted},formatter:value=>fmt(value,1)+unit}},tooltip:{theme:document.documentElement.dataset.theme==='light'?'light':'dark',x:{show:true,formatter:(label,ctx)=>{const p=points[ctx.dataPointIndex];return p&&state.historyTimeMode==='epoch'?clockLabel(p.t,true):label}},y:{formatter:value=>fmt(value,1)+' '+unit}},noData:{text:'История пока пуста',style:{color:muted}}};renderApex(id,options)}
function drawAllCharts(){
  if(activeTab()==='overview'){
    drawSpark('tempSpark',state.history.map(p=>p.temperature),'#46d7db');
    drawSpark('humiditySpark',state.history.map(p=>p.humidity),'#4d9df8');
    return;
  }
  if(activeTab()!=='sensors')return;
  const points=state.history,rich=state.chartCdn&&typeof window.ApexCharts==='function';
  $('#historyPointCount').textContent=points.length+' точек';
  const range=$('[data-history-range].active')?.textContent||'';
  $('#sensorStatCount').textContent=range+' · значений для расчёта '+(state.historyMeta.measured??points.length);
  for(const [name,key,unit,color,title] of [['Temp','temperature','°C','#46d7db','Температура'],['Humidity','humidity','%','#4d9df8','Влажность']]){
    const stats=rangeStats(points,key);
    setChartStats(name,stats,unit);
    for(const field of ['Min','Avg','Max'])$('#table'+name+field).textContent=stats?fmt(stats[field.toLowerCase()]):'—';
    if($('#'+key+'Chart').closest('[role=tabpanel]').hidden)continue;
    if(rich)drawApexEnvironment(key+'Chart',points,key,color,unit,title);
    else drawFallbackChart(key+'Chart',points,key,color,unit);
  }
}
function initHistoryCharts(){
  $$('[data-history-range]').forEach(button=>button.addEventListener('click',()=>{
    state.historyRange=button.dataset.historyRange;
    $$('[data-history-range]').forEach(item=>item.classList.toggle('active',item===button));
    delete loaded.history;delete loaded.moduleHistory;
    if(polling)refreshPending=true;else poll();
  }));
}

const pcView={data:null,periods:[],loadedAt:0,day:'',hour:null,failed:false};
const daySec=86400;
const pcDateKey=(second,offset)=>new Date((second+offset)*1000).toISOString().slice(0,10);
const pcTime=(second,offset)=>new Date((second+offset)*1000).toISOString().slice(11,19);
const pcDateLabel=(second,offset)=>new Date((second+offset)*1000).toLocaleDateString('ru-RU',{timeZone:'UTC',day:'numeric',month:'long'});
function pcLength(seconds){
  const n=Math.max(0,Math.floor(seconds)),d=Math.floor(n/daySec),h=Math.floor(n%daySec/3600),m=Math.floor(n%3600/60);
  return n<60?n+' с':(d?d+' дн. ':'')+(h||d?h+' ч ':'')+m+' мин';
}
function pcEpoch(){
  const p=pcView.data;
  if(!p||!p.epoch)return 0;
  return p.epoch+(pcView.failed?0:Math.min(25,Math.floor((Date.now()-pcView.loadedAt)/1000)));
}
function tickPc(){
  const p=pcView.data;
  if(!p||activeTab()!=='pc'||pcView.failed)return;
  if(!p.ip){
    $('#pc').dataset.status='waiting';
    $('#pcState').textContent='Опрос выключен';
    $('#pcProbe').textContent='Задайте адрес в настройках';
    $('#pcDuration').textContent='—';
    $('#pcSince').textContent='Мониторинг не настроен';
    return;
  }
  const now=pcEpoch(),status=p.checked&&p.ageMs+Date.now()-pcView.loadedAt<45000?(p.online?'online':'offline'):'waiting';
  const page=$('#pc');
  if(page.dataset.status!==status)page.dataset.status=status;
  const statusLabel=status==='online'?'В сети':status==='offline'?'Нет ответа':'Проверяем связь';
  if($('#pcState').textContent!==statusLabel)$('#pcState').textContent=statusLabel;
  $('#pcCounterLabel').textContent=status==='offline'?'Без ответа':'Текущий сеанс';
  const ageNow=Math.max(0,Math.floor((p.ageMs+Date.now()-pcView.loadedAt)/1000));
  $('#pcProbe').textContent=status==='waiting'?'Ожидаем ping':(p.online?(p.ms?p.ms+' мс':'< 1 мс')+' · ':'')+(ageNow?'проверка '+ageNow+' с назад':'только что');
  if(!now||!p.since||status==='waiting'){
    $('#pcDuration').textContent='—';
    $('#pcSince').textContent=!now?'Ожидаем синхронизацию часов ESP':'Ожидаем замер';
    return;
  }
  const elapsed=Math.max(0,now-p.since),d=Math.floor(elapsed/daySec);
  const two=value=>String(Math.floor(value)).padStart(2,'0');
  $('#pcDuration').innerHTML=(d?'<span class="pc-days">'+d+' дн.</span>':'')+two(elapsed%daySec/3600)+'<small> ч</small> '+two(elapsed%3600/60)+'<small> мин</small> '+two(elapsed%60)+'<small> с</small>';
  $('#pcSince').textContent='С '+pcDateLabel(p.since,p.utcOffsetSeconds)+' в '+pcTime(p.since,p.utcOffsetSeconds);
}
function renderPcHistory(reveal=false){
  const p=pcView.data,now=pcEpoch();
  if(!p)return;
  const offset=p.utcOffsetSeconds;
  $('#pcNote').textContent=(p.historyReady?'':'Нет доступа к LittleFS. Сеанс хранится только до перезапуска. ')+
    'Часы ESP · UTC'+formatUtcOffset(offset)+'. Проверка примерно раз в '+Math.round(p.intervalMs/1000)+' с. После двух пропусков появится «Нет ответа». Это бывает и во время сна ПК или при блокировке ping.';
  if(!now){
    $('#pcDayInfo').textContent='Для истории нужна синхронизация времени';
    $('#pcWeekBars').replaceChildren();
    return;
  }
  const today=Math.floor((now+offset)/daySec)*daySec-offset,todayKey=pcDateKey(now,offset);
  const records=pcView.periods.slice();
  if(p.checked&&p.since&&p.since<=now&&p.ageMs<45000)records.push([p.since,now,p.online?1:0]);
  const earliest=records.length?records[0][0]:now;
  const total=from=>records.reduce((sum,[a,b,up])=>sum+(up?Math.max(0,Math.min(now,b)-Math.max(from,a)):0),0);
  for(const [id,days] of [['pcToday',1],['pcWeek',7],['pcMonth',30]]){
    const from=today-(days-1)*daySec;
    $('#'+id).textContent=records.some(([a,b])=>b>from&&a<=now)?pcLength(total(from)):'—';
  }
  const picker=$('#pcDate'),minDay=pcDateKey(earliest,offset);
  picker.max=todayKey;
  picker.min=minDay;
  if(pcView.hour===null&&records.length)pcView.hour=now-earliest<3600;
  const hour=!!pcView.hour;
  const selected=!hour&&pcView.day>=minDay&&pcView.day<=todayKey?pcView.day:todayKey;
  const bars=Array.from({length:7},(_,i)=>{
    const a=today-(6-i)*daySec,b=a+daySec,key=pcDateKey(a,offset);
    const observed=records.some(([start,end])=>start<b&&end>a);
    const n=total(a)-total(b),date=new Date((a+offset)*1000);
    const info=pcDateLabel(a,offset)+' · '+(observed?'в сети '+pcLength(n):'нет замеров');
    const label=date.toLocaleDateString('ru-RU',{weekday:'short',timeZone:'UTC'});
    return '<button type="button" data-day="'+key+'" title="'+info+'" aria-label="'+info+'" aria-pressed="'+(!hour&&selected===key)+'" '+(observed?'':'disabled')+'>'+
      '<b>'+(observed?pad2(n/3600)+':'+pad2(n%3600/60):'—')+'</b>'+
      '<span class="pc-day-column'+(observed?'':' empty-day')+'">'+(n?'<i class="pc-day-fill" style="height:'+(n/daySec*100)+'%"></i>':'')+'</span>'+
      '<span>'+label+' '+date.getUTCDate()+'</span></button>';
  }).join('');
  const week=$('#pcWeekBars');
  if(week.dataset.key!==todayKey+'|'+selected+'|'+hour+'|'+Math.floor(now/60)||reveal){
    week.innerHTML=bars;
    week.dataset.key=todayKey+'|'+selected+'|'+hour+'|'+Math.floor(now/60);
  }
  if(document.activeElement!==picker)picker.value=selected;
  $('#pcPrev').disabled=selected<=minDay;
  $('#pcNext').disabled=selected>=todayKey;
  $('#pcNow').disabled=!hour&&selected===todayKey;
  $('#pcDaily').setAttribute('aria-pressed',String(!hour));
  $('#pcHour').setAttribute('aria-pressed',String(hour));
  const start=hour?now-3600:Date.parse(selected+'T00:00:00Z')/1000-offset;
  const span=hour?3600:daySec,stop=start+span;
  const portions=records.filter(([a,b])=>a<stop&&b>start).map(([a,b,up])=>[Math.max(start,a),Math.min(stop,b),up]);
  const worked=portions.reduce((n,[a,b,up])=>n+(up?b-a:0),0);
  const caption=hour?'За последний час':pcDateLabel(start,offset);
  const info=caption+(portions.length?' · в сети '+pcLength(worked):' · замеров нет');
  $('#pcDayInfo').textContent=info;
  const label=t=>!hour&&t===stop?'24:00:00':pcTime(t,offset);
  const pct=t=>(t-start)*100/span;
  const track=$('#pcTrack');
  track.classList.toggle('reveal',reveal);
  track.classList.toggle('hour',hour);
  track.setAttribute('aria-label',info);
  const marks=hour?4:6;
  $('#pcScale').innerHTML=Array.from({length:marks+1},(_,i)=>
    '<span>'+label(start+span*i/marks).slice(0,hour?5:2)+'</span>').join('');
  const ranges=portions.map(([a,b,up])=>{
    const css=up?'on':'off',name=up?'В сети':'Нет ответа';
    const current=b===now&&p.checked&&a===Math.max(start,p.since);
    const times=label(a)+' — '+(current?'сейчас':label(b));
    return {
      bar:'<i class="'+css+'" style="left:'+pct(a)+'%;width:'+(pct(b)-pct(a))+'%" title="'+name+' · '+times+'"></i>',
      row:'<div class="pc-range '+css+'"><strong>'+name+'</strong><time>'+times+'</time><b>'+pcLength(b-a)+'</b></div>'
    };
  });
  track.innerHTML=ranges.map(r=>r.bar).join('')+(!hour&&selected===todayKey?'<b style="left:'+pct(now)+'%"></b>':'');
  $('#pcPeriods').innerHTML=ranges.length?ranges.reverse().map(r=>r.row).join(''):'<div class="empty">В этот период ESP не получила замеров.</div>';
  if(records.length)$('#pcNote').textContent+=' Первое наблюдение '+pcDateLabel(earliest,offset)+' в '+pcTime(earliest,offset)+'.';
}
async function loadPc(){
  try{
    const previous=pcView.data;
    const data=await api('/api/pc'+(previous?'?rev='+previous.revision:''));
    if(!data.revision)pcView.periods=[];
    else if(data.periods)pcView.periods=data.periods.sort((a,b)=>a[0]-b[0]);
    pcView.data=data;
    pcView.loadedAt=Date.now();
    pcView.failed=false;
    $('#pcIp').textContent=data.ip||'Адрес ПК не задан';
    tickPc();
    renderPcHistory(!previous||previous.revision!==data.revision);
  }catch{
    pcView.failed=true;
    $('#pc').dataset.status='waiting';
    $('#pcState').textContent='Нет связи с ESP';
    $('#pcProbe').textContent='Повторим запрос автоматически';
    $('#pcSince').textContent='Текущее состояние ПК неизвестно';
    $('#pcDuration').textContent='—';
  }
}
function initPc(){
  const picker=$('#pcDate');
  function chooseDay(key){
    pcView.hour=false;
    pcView.day=key===picker.max?'':key;
    picker.value=pcView.day||picker.max;
    renderPcHistory(true);
  }
  $('#pcWeekBars').addEventListener('click',event=>{
    const button=event.target.closest('button[data-day]');
    if(!button||button.disabled)return;
    chooseDay(button.dataset.day);
    $('#pcDayPanel').scrollIntoView({block:'start'});
  });
  picker.addEventListener('change',()=>chooseDay(picker.value));
  $('#pcPrev').addEventListener('click',()=>{if(picker.value){picker.stepDown();chooseDay(picker.value)}});
  $('#pcNext').addEventListener('click',()=>{if(picker.value){picker.stepUp();chooseDay(picker.value)}});
  $('#pcNow').addEventListener('click',()=>chooseDay(''));
  $('#pcDaily').addEventListener('click',()=>chooseDay(pcView.day));
  $('#pcHour').addEventListener('click',()=>{
    pcView.hour=true;
    pcView.day='';
    renderPcHistory(true);
  });
}

let lightDirty=false,lightSaving=false;
function setLightForm(data){
  const f=$('#lightSetup').elements;
  f.enabled.checked=!!data.enabled;
  f.threshold.value=data.threshold;
  f.dark.value=data.dark;
  f.bright.value=data.bright;
  lightDirty=false;
}
function renderLight(){
  const data=state.gpio,f=$('#lightSetup').elements;
  const online=Number.isInteger(data?.raw);
  const dark=f.dark.valueAsNumber,bright=f.bright.valueAsNumber,enabled=f.enabled.checked;
  const threshold=f.threshold.valueAsNumber;
  const bounds=[dark,bright].every(n=>Number.isInteger(n)&&n>=0&&n<=1023)&&dark!==bright;
  const valid=bounds&&Number.isInteger(threshold)&&threshold>=1&&threshold<=99;
  if(data)lightDirty=enabled!==data.enabled||dark!==data.dark||bright!==data.bright||threshold!==data.threshold;
  const pct=online&&enabled&&valid?(lightDirty?
    Math.max(0,Math.min(100,Math.round((data.raw-dark)*100/(bright-dark)))):data.percent):null;
  const dim=pct!=null&&(lightDirty?pct<threshold:!data.lit);
  $('#lightValue').textContent=pct??'—';
  $('#lightMeter').style.width=(pct??0)+'%';
  $('#lightSun').setAttribute('opacity',String(.2+.008*(pct??0)));
  $('.gpio-instrument').classList.toggle('enabled',pct!=null);
  $('.light-row').classList.toggle('dim',dim);
  $('#lightRaw').textContent=online?data.raw+' / 1023':'—';
  $('#lightLimit').textContent=valid&&enabled?threshold+' %':'—';
  $('#lightCaption').textContent=!online?'Нет связи с ESP':!bounds?'Укажите разные значения от 0 до 1023':
    !valid?'Порог от 1 до 99 %':!enabled?'Датчик отключён':
    (dim?'Темно':'Светло')+(lightDirty?' · предпросмотр':' · по калибровке');
  $('#lightScale').textContent=bounds?dark+' / '+bright:'—';
  $('#a0Preview').textContent=online?'A0 · '+data.raw+' из 1023'+(pct==null?'':' · '+pct+' %')+
    (!valid?' · проверьте границы и порог':lightDirty?' · предпросмотр':''):'Показания A0 недоступны';
  const badge=$('#lightMode');
  badge.textContent=!online?'Нет связи':lightSaving?'Сохранение…':!valid?'Проверьте значения':lightDirty?'Не сохранено':enabled?'Сохранено':'Отключено';
  badge.className='badge'+(!online||!valid||lightDirty?' warn':enabled?' ok':'');
  [f.dark,f.bright,f.enabled,f.threshold,$('#lightDefault')].forEach(field=>field.disabled=!data||lightSaving);
  $$('[data-record]',$('#lightSetup')).forEach(btn=>btn.disabled=!online||lightSaving||!enabled);
  $('#lightSave').disabled=!online||!valid||!lightDirty||lightSaving;
  $('#lightUndo').disabled=!lightDirty||lightSaving;
}
async function loadGpio(record){
  if(lightSaving)return;
  try{
    const data=await api('/api/gpio');
    if(lightSaving)return;
    state.gpio=data;
    renderClimate({...state.system,...data});
    if(!lightDirty)setLightForm(data);
    if(record&&Number.isInteger(data.raw))$('#lightSetup').elements[record].value=data.raw;
    $('#gpioAt').textContent=new Date().toLocaleTimeString('ru-RU');
    const pins=data.pins.filter(p=>p.configurable);
    const roles={BOOT:'Загрузка ESP',UART:'Последовательный порт',DHT11:'Датчик DHT11'};
    const label=p=>'<b>'+esc(p.label)+' · GPIO '+esc(p.gpio)+'</b>';
    $('#pinCount').textContent='Доступно · '+pins.length;
    $('#gpioPins').innerHTML=pins.map(p=>'<article>'+label(p)+'<span>'+(p.mode==='output'?'Выход':'Вход')+'</span><strong class="'+(p.state?'high':'')+'">'+(p.state==null?'—':p.state?'1 · HIGH':'0 · LOW')+'</strong></article>').join('');
    $('#gpioReserved').innerHTML=data.pins.filter(p=>!p.configurable).map(p=>'<div>'+label(p)+esc(roles[p.reservation]||p.reservation)+'</div>').join('');
  }catch(error){
    if(state.gpio)state.gpio.raw=null;
    $('#gpioAt').textContent='Нет связи';
    $('#gpioPins').textContent=error.message;
    $('#pinCount').textContent='—';
  }
  renderLight();
}
let moduleRange=86400;
async function loadModuleHistory(){
  const tab=activeTab(),sensors=tab==='sensors';
  if(sensors&&$('#ambient-light').hidden)return;
  const period=sensors?Number(state.historyRange):moduleRange;
  const range=Math.min(604800,period);
  const seconds=range<=3600?3600:range<=86400?86400:604800;
  const card=sensors?$('#ambient-light .trend'):$('#gpio .trend');
  const label=sensors?$('#sensorSunPeriod'):$('#modulePeriod');
  const current=()=>activeTab()===tab&&period===(sensors?Number(state.historyRange):moduleRange);
  try{
    const data=await api('/api/diagnostics/history?modules=1&seconds='+seconds);
    if(!current())return;
    const start=Math.max(state.system.epoch||0,data.sampled||0)-range;
    const points=(data.points||[]).filter(p=>p[0]>=start&&p[2]>=0);
    drawTrend(card,points);
    label.textContent=!state.system.timeSynchronized?'Ожидаем синхронизацию часов ESP':
      !data.archiveReady?'Архив недоступен, показан последний час':!points.length?'Нет замеров света за этот период':
      (period>604800?'Для света доступны последние 7 дней. ':'')+'Последний час по минутам, архив с шагом 15 минут.';
  }catch{
    if(!current())return;
    drawTrend(card,[]);
    label.textContent='Не удалось загрузить историю света';
  }
}
function initGpio(){
  const form=$('#lightSetup'),f=form.elements;
  form.addEventListener('input',renderLight);
  $('#gpioRefresh').onclick=()=>{delete loaded.gpio;delete loaded.moduleHistory;poll()};
  $('#lightDefault').onclick=()=>{f.dark.value=1000;f.bright.value=327;f.enabled.checked=true;renderLight()};
  $$('[data-module-range]').forEach(button=>button.onclick=()=>{
    moduleRange=Number(button.dataset.moduleRange);
    $$('[data-module-range]').forEach(item=>item.setAttribute('aria-pressed',String(item===button)));
    delete loaded.moduleHistory;
    if(inflight.has('moduleHistory')){poll(true);return}
    poll();
  });
  $('#lightUndo').onclick=()=>{setLightForm(state.gpio);renderLight()};
  $$('[data-record]',form).forEach(btn=>btn.onclick=async()=>{
    if(inflight.has('gpio')){toast('Дождитесь обновления A0','warn');return}
    await guarded('gpio',()=>loadGpio(btn.dataset.record));
  });
  form.addEventListener('submit',async event=>{
    event.preventDefault();
    if($('#lightSave').disabled)return;
    const values={enabled:f.enabled.checked?'1':'0',dark:String(f.dark.valueAsNumber),bright:String(f.bright.valueAsNumber),
      threshold:String(f.threshold.valueAsNumber)};
    lightSaving=true;
    renderLight();
    try{
      await postForm('/api/gpio/light',values);
      lightDirty=false;
      toast('Калибровка света сохранена на ESP');
    }catch(error){toast(error.message,'error')}
    finally{lightSaving=false}
    if(!lightDirty)await loadGpio();else renderLight();
  });
}

const marketCacheKey='vrg.market.v2';
const marketGroups={crypto:'Криптовалюта',index:'Индексы',energy:'Энергия',metal:'Металлы'};
const marketLabels={QQQUSDT:'Nasdaq-100 · QQQ',CLUSDT:'Нефть WTI',BZUSDT:'Нефть Brent',XAUUSDT:'Золото',XAGUSDT:'Серебро',COPPERUSDT:'Медь',NATGASUSDT:'Природный газ'};
const marketTime=t=>new Date(t).toLocaleString('ru-RU',{day:'2-digit',month:'2-digit',hour:'2-digit',minute:'2-digit',second:'2-digit'});
const priceOk=p=>Number.isFinite(p)&&p>0;
function customTickers(){
  try{
    const list=JSON.parse(prefRead('tickers'));
    return Array.isArray(list)?Array.from(new Set(list.filter(v=>typeof v==='string'&&/^[A-Z0-9]{1,18}USDT$/.test(v)))).slice(0,16):[];
  }catch{return []}
}
function saveQuotes(){
  const rows=state.crypto.filter(q=>priceOk(q.price)).map(({symbol,label,category,market,price,previous,received})=>
    ({symbol,label,category,market,price,previous,received}));
  try{localStorage.setItem(marketCacheKey,JSON.stringify(rows));state.marketSaveError=false}catch{state.marketSaveError=true}
}
function tickerItem(symbol){return {symbol,label:symbol.slice(0,-4),category:'crypto',market:'spot',custom:true}}
function tickerNote(text,error=false){
  $('#tickerHint').classList.toggle('error',error);
  $('#tickerHint').textContent=text;
}
async function addTicker(event){
  event.preventDefault();
  if(state.cryptoMeta.refreshing||inflight.has('crypto'))return;
  const input=$('#tickerSymbol'),typed=input.value.trim().toUpperCase().replace(/^\$/,'').replace(/\s+/g,'');
  const base=typed.replace(/([\/-]?)USDT$/,'');
  if(!/^[A-Z0-9]{1,18}$/.test(base))return tickerNote('Укажите тикер или пару с USDT, например NEAR или NEAR/USDT.',true);
  const symbol=base+'USDT';
  if(!state.crypto.length||state.marketCatalogError)await guarded('crypto',loadCrypto);
  if(state.marketCatalogError)return tickerNote('Не удалось получить каталог с ESP. Повторите после подключения.',true);
  if(state.crypto.some(q=>q.symbol===symbol))return tickerNote(symbol+' уже есть в списке.',true);
  const list=customTickers();
  if(list.length>=16)return tickerNote('Сохранено 16 своих тикеров. Удалите один, чтобы добавить новый.',true);
  const item=tickerItem(symbol);
  state.cryptoMeta.refreshing=true;
  renderCrypto();
  tickerNote('Запрашиваем '+symbol+'…');
  try{
    await fetchMarket('spot',[item]);
    if(item.error||!priceOk(item.price))return tickerNote(item.error||'Для этой пары нет цены.',true);
    if(!prefWrite('tickers',JSON.stringify([...list,symbol])))return tickerNote('Браузер запретил сохранить список.',true);
    state.crypto.push(item);saveQuotes();
    if(!['all','crypto'].includes(state.marketFilter))$('[data-market-filter=crypto]').click();
    input.value='';
    tickerNote(symbol+' добавлен в этом браузере.');
    recordUi('Добавлен тикер '+symbol);
  }finally{state.cryptoMeta.refreshing=false;renderCrypto()}
}
function removeTicker(symbol){
  if(state.cryptoMeta.refreshing||!state.crypto.some(q=>q.custom&&q.symbol===symbol))return;
  if(!prefWrite('tickers',JSON.stringify(customTickers().filter(s=>s!==symbol))))return tickerNote('Не удалось изменить список.',true);
  state.crypto=state.crypto.filter(q=>!q.custom||q.symbol!==symbol);
  saveQuotes();renderCrypto();
  tickerNote(symbol+' удалён из списка.');
  recordUi('Удалён тикер '+symbol);
}
function storedQuotes(){
  try{
    const rows=JSON.parse(localStorage.getItem(marketCacheKey)||'[]');
    return Array.isArray(rows)?rows.filter(q=>q&&typeof q.symbol==='string'&&/^[A-Z0-9]+USDT$/.test(q.symbol)&&['spot','futures'].includes(q.market)&&
      Object.prototype.hasOwnProperty.call(marketGroups,q.category)&&priceOk(q.price)&&Number.isFinite(q.received)).slice(0,60):[];
  }catch{return []}
}
async function loadCrypto(){
  if(state.crypto.length&&!state.marketCatalogError){renderCrypto();return}
  const custom=customTickers();
  const cache=storedQuotes().map(q=>({...q,custom:q.market==='spot'&&custom.includes(q.symbol)}));
  $('#refreshMarkets').disabled=true;
  if(cache.length){state.crypto=cache;renderCrypto()}
  try{
    const catalog=await api('/api/crypto');
    if(!catalog.quotes?.length)throw new Error('В списке нет инструментов');
    const instruments=catalog.quotes.slice();
    for(const symbol of custom)if(!instruments.some(item=>item.symbol===symbol))instruments.push(tickerItem(symbol));
    state.crypto=instruments.map(({symbol,label,category,market,custom})=>{
      const saved=cache.find(q=>q.symbol===symbol&&q.market===market);
      return {symbol,label,category,market,custom,price:saved?.price,previous:saved?.previous,received:saved?.received};
    });
    state.marketCatalogError='';
  }catch(error){
    state.marketCatalogError=error.message;
    if(!cache.length){
      $('#refreshMarkets').disabled=false;
      $('#marketStatus').textContent='Нет связи';
      $('#marketStatusText').textContent='Список инструментов не получен. Нажмите «Обновить котировки».';
      $('#cryptoGrid').innerHTML='<div class="empty">'+esc(error.message)+'</div>';
      return;
    }
  }
  renderCrypto();
}
async function fetchMarket(market,quotes){
  const spot=market==='spot';
  const url=spot?'https://data-api.binance.vision/api/v3/ticker/price?symbols='+encodeURIComponent(JSON.stringify(quotes.map(q=>q.symbol))):
    'https://fapi.binance.com/fapi/v2/ticker/price';
  const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),11000);
  try{
    const options={signal:controller.signal,cache:'no-store',credentials:'omit',referrerPolicy:'no-referrer'};
    let reply=await fetch(url,options);
    // A delisted spot symbol must not suppress all other prices.
    if(spot&&reply.status===400&&quotes.length>1)reply=await fetch(url.split('?')[0],options);
    if(!reply.ok)throw new Error(reply.status===400&&spot?'Спотовая пара не найдена на Binance.':'HTTP '+reply.status);
    const data=await reply.json();
    if(!Array.isArray(data))throw new Error('Неверный ответ Binance');
    const prices=new Map(data.map(p=>[p.symbol,Number(p.price)])),now=Date.now();
    for(const q of quotes){
      const price=prices.get(q.symbol);
      if(!priceOk(price)){q.error='Нет цены для '+q.symbol;continue}
      q.previous=q.price;
      q.price=price;
      q.received=now;
    }
  }catch(error){
    const reason=error.name==='AbortError'?'Время ожидания истекло':error instanceof TypeError?'Нет связи с Binance':error.message;
    quotes.forEach(q=>q.error=reason);
  }finally{
    clearTimeout(timer);
    quotes.forEach(q=>q.pending=false);
    renderCrypto();
  }
}
async function refreshMarkets(){
  if(state.cryptoMeta.refreshing||inflight.has('crypto'))return;
  if(!state.crypto.length||state.marketCatalogError)await guarded('crypto',loadCrypto);
  if(!state.crypto.length)return;
  state.cryptoMeta.refreshing=true;
  state.marketSaveError=false;
  for(const q of state.crypto){q.pending=true;delete q.error}
  renderCrypto();
  try{
    const groups=['spot','futures'].map(group=>state.crypto.filter(q=>q.market===group));
    await Promise.all(groups.filter(group=>group.length).map(group=>fetchMarket(group[0].market,group)));
    saveQuotes();
  }finally{
    state.cryptoMeta.refreshing=false;
    const good=state.crypto.filter(q=>!q.error&&priceOk(q.price)).length;
    recordUi('Котировки · '+good+' из '+state.crypto.length,good===state.crypto.length?'info':'warning');
    renderCrypto();
  }
}
function renderCrypto(){
  const busy=state.cryptoMeta.refreshing,total=state.crypto.length,button=$('#refreshMarkets');
  const ok=state.crypto.filter(q=>!q.pending&&!q.error&&priceOk(q.price)).length;
  const failed=state.crypto.filter(q=>q.error).length;
  const last=Math.max(0,...state.crypto.map(q=>q.received||0));
  state.marketLoadedAt=last;
  $('#marketStatus').textContent=busy?'Обновление':failed?(ok?'Частично':'Нет ответа'):ok?'Готово':'Ожидание';
  $('#marketProgress').textContent=(ok+failed)+' / '+total;
  $('#marketSucceeded').textContent=ok;
  $('#marketFailed').textContent=failed;
  $('#marketMeter').style.width=100*(ok+failed)/Math.max(1,total)+'%';
  $('#marketMeter').className=failed?'low':'';
  $('#marketLastUpdate').textContent=last?age(Date.now()-last)+' назад':'Ещё не было';
  $('#marketLastUpdate').title=last?marketTime(last):'';
  $('#marketStatusText').textContent=busy?'Получаем цены Binance…':failed?'Часть ответов недоступна. Последние известные цены отмечены.':
    state.marketCatalogError?'Используется сохранённый список инструментов':last?'Данные на '+marketTime(last)+' · время браузера':'Для первого запроса нажмите «Обновить котировки».';
  $('#marketNote').textContent=state.marketSaveError?'Браузер не разрешил сохранить цены. Они доступны до закрытия страницы.':
    'Цены в USDT · браузер запрашивает их напрямую с Binance по HTTPS и хранит последнее значение на этом устройстве.';
  button.disabled=busy;
  $('#addTicker').disabled=busy;
  button.innerHTML=uiIcon('refresh')+(busy?'Получение данных…':'Обновить котировки');
  const visible=state.marketFilter==='all'?state.crypto:state.crypto.filter(q=>q.category===state.marketFilter);
  $('#cryptoGrid').innerHTML=visible.length?visible.map(q=>{
    const digits=q.price<1&&priceOk(q.price)?Math.min(14,Math.max(6,4-Math.floor(Math.log10(q.price)))):q.price<100?4:2,valid=priceOk(q.price);
    const diff=q.price-q.previous,sign=diff>0?'+':'',direction=diff>0?'up':diff<0?'down':'flat';
    const delta=valid&&priceOk(q.previous)?'<div class="crypto-change '+direction+'"><strong>'+sign+fmt(diff,digits)+' USDT</strong><span>'+
      sign+fmt(diff/q.previous*100,2)+'% с прошлого обновления</span></div>':'';
    const detail=q.pending?'Запрос цены…':q.error?esc(q.error)+(valid?' · сохранено '+marketTime(q.received):''):
      valid?marketTime(q.received):'Ожидает обновления';
    return '<article class="crypto-card market-'+esc(q.category)+' '+(q.error?(valid?'warn':'error'):'')+'">'+
      (q.custom?'<button type="button" class="remove-symbol" data-remove-symbol="'+esc(q.symbol)+'" aria-label="Удалить '+esc(q.symbol)+'">×</button>':'')+'<small>'+
      esc(marketGroups[q.category])+' · '+(q.market==='spot'?'Спот':'Фьючерс')+'</small><h3>'+esc(marketLabels[q.symbol]||q.label)+'</h3>'+
      '<span class="market-symbol">'+esc(q.symbol)+'</span><div class="crypto-price">'+(valid?fmt(q.price,digits)+' <em>USDT</em>':'—')+
      '</div>'+delta+'<div class="crypto-meta">'+detail+'</div></article>';
  }).join(''):'<div class="empty">В этой категории нет инструментов</div>';
}
function initMarkets(){
  $('#tickerForm').addEventListener('submit',addTicker);
  $('#cryptoGrid').addEventListener('click',event=>{
    const button=event.target.closest('[data-remove-symbol]');
    if(button)removeTicker(button.dataset.removeSymbol);
  });
  $$('[data-market-filter]').forEach(button=>button.addEventListener('click',()=>{
    state.marketFilter=button.dataset.marketFilter;
    $$('[data-market-filter]').forEach(item=>{
      item.classList.toggle('active',item===button);
      item.setAttribute('aria-pressed',String(item===button));
    });
    renderCrypto();
  }));
}

const clientLog=[];
function recordUi(message,level='info'){
  const time=Math.floor(Date.now()/1000);
  clientLog.push({time,level,message:'Панель · '+message});
  if(clientLog.length>20)clientLog.shift();
  if(['overview','diagnostics'].includes(activeTab()))renderLogs();
}
async function loadLogs(){try{state.logs=(await api('/api/logs')).events||[];renderLogs()}catch(error){toast(error.message,'error')}}
const eventNames={
  'Persistent settings loaded':'Настройки загружены из EEPROM',
  'DHT11 initialized on D7 / GPIO13':'Датчик DHT11 готов · D7 / GPIO13',
  'DHT history file could not be created':'Не удалось создать файл истории DHT11',
  'DHT history file has invalid size':'Неверный размер файла истории DHT11',
  'DHT history file is too large':'Превышен размер файла истории DHT11',
  'DHT history compaction failed':'Не удалось сократить архив датчика',
  'DHT history file could not be opened':'Не удалось открыть историю DHT11',
  'DHT history point could not be saved':'Не удалось записать показание DHT11',
  'DHT history compacted':'Старые замеры исключены из архива',
  'Temperature threshold exceeded':'Температура выше порога',
  'Temperature returned below threshold':'Температура снова в норме',
  'Humidity threshold exceeded':'Влажность выше порога',
  'Humidity returned below threshold':'Влажность снова в норме',
  'Settings storage initialization failed':'Ошибка инициализации памяти настроек',
  'Wi-Fi connection failed; recovery AP started':'Нет связи с роутером, включена точка доступа',
  'Recovery access point active':'Включена точка доступа для настройки',
  'Recovery AP stopped after Wi-Fi reconnect':'Связь восстановлена, точка доступа отключена',
  'Wi-Fi changed; reboot scheduled':'Сеть изменена, ожидается перезапуск',
  'LittleFS mount failed':'Не удалось подключить хранилище LittleFS',
  'PC history unavailable':'История компьютера недоступна',
  'Market refresh requested':'Запрошено обновление котировок',
  'Market refresh completed with errors':'Часть котировок получить не удалось',
  'Market refresh completed':'Котировки обновлены',
  'OTA initialization failed':'Не удалось начать обновление',
  'LittleFS OTA upload started':'Началась загрузка LittleFS',
  'Firmware OTA upload started':'Началась загрузка прошивки',
  'LittleFS image size mismatch':'Размер образа LittleFS не совпадает с разделом',
  'OTA verification failed':'Не удалось проверить образ OTA',
  'OTA upload aborted':'Обновление прервано',
  'OTA completed; reboot scheduled':'Обновление принято, ожидается перезапуск',
  'Wi-Fi connected':'Подключение к Wi-Fi установлено',
  'Wi-Fi disconnected':'Соединение Wi-Fi потеряно',
  'Wi-Fi restored':'Соединение Wi-Fi восстановлено',
  'Persistent DHT history ready':'Открыта история датчика',
  'LittleFS mounted':'Хранилище LittleFS подключено',
  'HTTP dashboard started':'Веб-панель запущена',
  'Internet time synchronized':'Часы синхронизированы по NTP',
  'Settings saved':'Настройки сохранены',
  'Light calibration saved':'Калибровка датчика света сохранена',
  'Light calibration in RAM only':'Настройки света применены, запись в память недоступна',
  'Safe GPIO configuration applied':'Настройки цифровых контактов применены',
  'Diagnostic archive write failed':'Ошибка записи в архив диагностики',
  'DHT11 read failed; last valid value retained':'Ошибка DHT11, сохранено последнее показание',
  'PC history write failed':'Ошибка записи истории ПК'
};
function renderLogs(){
  const levels={info:'Информация',warning:'Внимание',error:'Ошибка'};
  const d=state.system,boot=d.bootEpoch||(d.epoch?d.epoch-d.uptimeSeconds:0);
  const row=e=>{
    const stamp=e.time?clockLabel(e.time,true):boot?clockLabel(boot+e.uptimeSeconds,true):'+'+runningClock(e.uptimeSeconds);
    const message=eventNames[e.message]||String(e.message);
    return '<div class="event '+esc(e.level)+'"><time title="'+(e.time?'Событие панели':'С запуска '+runningClock(e.uptimeSeconds))+'">'+stamp+'</time><b>'+esc(levels[e.level]||e.level)+'</b><span>'+esc(message)+'</span></div>';
  };
  const when=e=>e.time||(boot||Math.floor(Date.now()/1000)-Number(d.uptimeSeconds||0))+e.uptimeSeconds;
  const filter=$('#logFilter').value,events=[...state.logs,...clientLog].sort((a,b)=>when(b)-when(a));
  const filtered=events.filter(e=>!filter||(filter==='important'?e.level!=='info':e.level===filter));
  $('#eventLog').innerHTML=filtered.length?filtered.map(row).join(''):'<div class="empty">Событий по этому фильтру нет</div>';
  $('#recentEvents').innerHTML=events.length?events.slice(0,10).map(row).join(''):'<div class="empty">Журнал пуст</div>';
  $('#logCount').textContent=filtered.length+' из '+events.length+' · ESP до 28 событий · вкладка до 20';
}

const settingLabels={hostname:'имя',sensorIntervalMs:'интервал',alertTemperatureHigh:'температура',alertHumidityHigh:'влажность',utcOffsetSeconds:'часы',darkTheme:'тема'};
function formSettings(){
  const f=$('#settingsForm').elements;
  return {hostname:f.hostname.value.trim(),sensorIntervalMs:f.sensorInterval.valueAsNumber*1000,
    alertTemperatureHigh:f.alertTemperatureHigh.valueAsNumber,alertHumidityHigh:f.alertHumidityHigh.valueAsNumber,
    utcOffsetSeconds:f.utcOffset.valueAsNumber*3600,darkTheme:f.darkTheme.checked};
}
function previewSettings(){
  const values=formSettings(),saved=state.settings;
  const keys=Object.keys(settingLabels).filter(key=>saved[key]!==values[key]);
  const dirty=keys.length>0;
  state.settingsDirty=dirty;
  $('#settingsName').textContent=values.hostname||'Без имени';
  $('#settingsTime').textContent=Number.isFinite(values.utcOffsetSeconds)?'UTC'+formatUtcOffset(values.utcOffsetSeconds):'—';
  $('#settingsStep').textContent=Number.isFinite(values.sensorIntervalMs)?values.sensorIntervalMs/1000+' с':'—';
  $('#settingsTemp').textContent=Number.isFinite(values.alertTemperatureHigh)?values.alertTemperatureHigh+' °C':'—';
  $('#settingsHumidity').textContent=Number.isFinite(values.alertHumidityHigh)?values.alertHumidityHigh+'%':'—';
  $('#settingsSummary').textContent=dirty?'Не сохранено · '+keys.map(k=>settingLabels[k]).join(', '):'Параметры из памяти EEPROM';
  $('#discardSettings').disabled=!dirty;
  $('#discardSettings').textContent=dirty?'Отменить правки':'Все изменения сохранены';
  $('.settings-instrument').classList.toggle('dirty',dirty);
}
function fillSettings(){
  const s=state.settings,f=$('#settingsForm').elements;
  f.hostname.value=s.hostname;
  f.sensorInterval.value=Math.round(s.sensorIntervalMs/1000);
  f.alertTemperatureHigh.value=s.alertTemperatureHigh;
  f.alertHumidityHigh.value=s.alertHumidityHigh;
  f.utcOffset.value=s.utcOffsetSeconds/3600;
  f.darkTheme.checked=s.darkTheme;
  previewSettings();
}
async function loadSettings(){
  try{
    const s=await api('/api/settings');
    state.settings=s;
    if(!state.pcDirty)$('#pcHost').value=s.pcHost||'';
    if(!state.settingsDirty)fillSettings();else previewSettings();
    if(!state.wifiDirty)$('#wifiForm').elements.wifiSsid.value=s.wifiSsid||'';
    if(!state.otaDirty)$('#otaSecurityForm').elements.otaEnabled.checked=s.otaEnabled;
  }catch(error){toast(error.message,'error')}
}
function initForms(){
  const settings=$('#settingsForm');
  settings.addEventListener('input',previewSettings);
  $('#discardSettings').addEventListener('click',fillSettings);
  $('#wifiForm').addEventListener('input',()=>{state.wifiDirty=true});
  $('#otaSecurityForm').addEventListener('input',()=>{state.otaDirty=true});
  settings.addEventListener('submit',async event=>{
    event.preventDefault();
    const values=formSettings();
    try{
      await postSettings(values);
      state.settings={...state.settings,...values};
      previewSettings();
      toast('Настройки сохранены');
      await loadSettings();
      await loadSystem();
    }catch(error){toast(error.message,'error')}
  });
  $('#wifiForm').addEventListener('submit',async event=>{event.preventDefault();const f=event.currentTarget,ssid=f.wifiSsid.value.trim(),password=f.wifiPassword.value;if(!ssid)return;const message='Сохранить сеть «'+ssid+'» и перезагрузить ESP8266? Текущее соединение прервётся.';if(!confirm(message))return;try{await postForm('/api/wifi/connect',{ssid:ssid,password:password,hidden:f.wifiHidden.checked?'1':'0'});f.wifiPassword.value='';toast('Wi‑Fi сохранён. Устройство перезагружается.')}catch(error){toast(error.message,'error')}});
  $('#otaSecurityForm').addEventListener('submit',async event=>{event.preventDefault();const f=event.currentTarget,payload={otaEnabled:f.otaEnabled.checked};if(f.otaPassword.value)payload.otaPassword=f.otaPassword.value;try{await postSettings(payload);if(f.otaPassword.value)sessionStorage.setItem('adminPassword',f.otaPassword.value);f.otaPassword.value='';state.otaDirty=false;toast('Настройки OTA сохранены');loadSystem()}catch(error){toast(error.message,'error')}});
  $('#refreshMarkets').addEventListener('click',refreshMarkets);
  $('#refreshHistory').addEventListener('click',()=>{delete loaded.history;delete loaded.moduleHistory;poll()});$('#refreshDiagnostics').addEventListener('click',()=>refreshAll());$('#refreshAll').addEventListener('click',()=>refreshAll(true));
  $('#pcHost').oninput=()=>{state.pcDirty=true};
  $('#pcConfig').onsubmit=async event=>{
    event.preventDefault();
    const pcHost=$('#pcHost').value.trim(),octets=pcHost.split('.').map(Number);
    const [a,b]=octets;
    if(pcHost&&(octets.length!==4||octets.join('.')!==pcHost||
        !octets.every(n=>Number.isInteger(n)&&n>=0&&n<=255)||
        !(a===10||(a===192&&b===168)||(a===172&&b>=16&&b<=31)))){
      toast('Нужен IPv4 из домашней сети','error');return;
    }
    try{
      await postSettings({pcHost});
      state.pcDirty=false;
      state.settings.pcHost=pcHost;
      delete loaded.pc;
      toast(pcHost?'Адрес ПК сохранён':'Опрос ПК выключен');
      await loadSystem();
    }catch(error){toast(error.message,'error')}
  };
  $('#scanWifi').addEventListener('click',()=>guarded('wifi-scan',scanWifi));
  $('#restartDevice').addEventListener('click',async()=>{if(!confirm('Перезагрузить ESP8266?'))return;const headers={},password=sessionStorage.getItem('adminPassword');if(password)headers['X-Admin-Password']=password;try{await api('/api/restart',{method:'POST',headers:headers});toast('Перезагрузка запланирована')}catch(error){toast(error.message,'error')}});
}
async function scanWifi(){const button=$('#scanWifi'),list=$('#wifiNetworkList');button.disabled=true;list.innerHTML='<div class="empty">Сканирование диапазона 2,4 ГГц…</div>';try{const data=await api('/api/wifi/scan'),networks=data.networks||[];$('#wifiScanMeta').textContent=networks.length+' сетей · только '+data.band;list.innerHTML=networks.length?networks.map((network,index)=>{const quality=wifiQuality(network.rssi),name=network.hidden?'Скрытая сеть':network.ssid;return '<button type="button" class="wifi-network" data-wifi-network="'+index+'"><span class="wifi-bars" style="--signal:'+quality+'%"><i></i></span><span><strong>'+esc(name)+'</strong><small>канал '+network.channel+' · '+network.rssi+' дБм · '+quality+'%</small></span><span class="wifi-security">'+(network.secure?'🔒':'открытая')+'</span></button>'}).join(''):'<div class="empty">Сети 2,4 ГГц не найдены. Для скрытой сети введите SSID вручную.</div>';$$('[data-wifi-network]').forEach(item=>item.addEventListener('click',()=>{const network=networks[Number(item.dataset.wifiNetwork)];state.wifiDirty=true;openConfig('network');if(network.hidden){$('#wifiForm').wifiSsid.focus();$('#wifiForm').wifiHidden.checked=true;toast('Введите имя скрытой сети вручную');return}$('#wifiForm').wifiSsid.value=network.ssid;$('#wifiForm').wifiHidden.checked=false;$('#wifiForm').wifiPassword.focus();$$('.wifi-network').forEach(node=>node.classList.toggle('selected',node===item))}))}catch(error){list.innerHTML='<div class="empty">Сканирование не выполнено: '+esc(error.message)+'</div>'}finally{button.disabled=false}}
function initBackup(){$('#backupSettings').addEventListener('click',async()=>{try{const data=await api('/api/settings'),blob=new Blob([JSON.stringify(data,null,2)],{type:'application/json'}),link=document.createElement('a');link.href=URL.createObjectURL(blob);link.download='vrg-settings-backup.json';link.click();URL.revokeObjectURL(link.href)}catch(error){toast(error.message,'error')}});$('#restoreSettings').addEventListener('change',async event=>{const file=event.target.files[0];if(!file)return;try{const data=JSON.parse(await file.text());delete data.wifiPasswordSaved;await postSettings(data);state.settingsDirty=false;toast('Настройки восстановлены');await loadSettings();await loadSystem()}catch(error){toast('Восстановление не выполнено: '+error.message,'error')}finally{event.target.value=''}})}
function initCards(){const names={temperature:'Температура',humidity:'Влажность',wifi:'Wi‑Fi',memory:'Память',uptime:'Время работы',sensor:'DHT11',archive:'Архив климата'},apply=()=>$$('[data-card]').forEach(card=>card.classList.toggle('hidden',state.hidden.has(card.dataset.card)));$('#customizeCards').addEventListener('click',()=>{$('#cardOptions').innerHTML=Object.entries(names).map(pair=>'<label>'+pair[1]+'<input type="checkbox" data-card-option="'+pair[0]+'" '+(state.hidden.has(pair[0])?'':'checked')+'></label>').join('');$('#cardDialog').showModal()});$('#cardDialog').addEventListener('close',event=>{if(event.currentTarget.returnValue==='cancel')return;$$('[data-card-option]').forEach(input=>input.checked?state.hidden.delete(input.dataset.cardOption):state.hidden.add(input.dataset.cardOption));localStorage.setItem('hiddenCards',JSON.stringify(Array.from(state.hidden)));apply()});apply()}
async function waitForReboot(message){
  const started=Date.now(),chip=state.system.chipId;
  message.textContent='Образ принят. Ожидаем перезапуск ESP…';
  while(Date.now()-started<100000){
    await new Promise(resolve=>setTimeout(resolve,3000));
    try{
      const data=await api('/api/system');
      if((!chip||data.chipId===chip)&&data.uptimeSeconds<=(Date.now()-started)/1000+2){
        message.textContent='ESP в сети · версия '+data.version;
        location.reload();
        return;
      }
    }catch{}
  }
  message.textContent='ESP пока не отвечает. Проверьте питание и подключение к Wi-Fi.';
  uploading=false;
  $('.ota-instrument').classList.remove('busy');
}
function otaSpace(d){
  return Math.max(0,Math.floor((d.freeSketchBytes-4096)/4096)*4096);
}
async function checkImage(){
  const fields=$('#otaUploadForm').elements,note=$('#otaFileNote');
  const file=fields.file.files[0],fs=fields.target.value==='filesystem',d=state.system;
  let error='';
  if(!file){
    note.textContent='Выберите образ для проверки размера и типа.';
    note.className='file-note';
    return false;
  }
  if(!d.otaEnabled||d.otaProtected===false)error='Проверьте разрешение OTA и пароль в разделе защиты.';
  else if(!file.size||!file.name.toLowerCase().endsWith('.bin'))error='Выберите непустой файл .bin.';
  else if(fs&&d.filesystemTotal&&file.size!==d.filesystemTotal)error='Размер не совпадает с разделом LittleFS на ESP.';
  else if(!fs&&file.size>otaSpace(d))error='Файл больше свободного места для прошивки.';
  else{
    try{
      const data=new Uint8Array(await file.slice(0,16).arrayBuffer());
      const valid=fs?String.fromCharCode(...data.slice(8,16))==='littlefs':
        data.length===16&&data[0]===0xe9&&data[1]>0&&data[1]<=16&&data[7]===0x40;
      if(!valid)error='Заголовок не соответствует выбранному типу образа.';
    }catch{error='Не удалось прочитать файл.'}
  }
  if(file!==fields.file.files[0]||fs!==(fields.target.value==='filesystem'))return false;
  note.textContent=error||(bytes(file.size)+' · '+(fs?'размер и заголовок LittleFS подходят, замена сотрёт всю историю':'размер и заголовок ESP подходят'));
  note.className='file-note '+(error?'error':'ok');
  return !error;
}
function initOta(){
  $('#otaUploadForm').addEventListener('change',event=>{
    if(event.target.name!=='password')checkImage();
  });
  $('#otaUploadForm').addEventListener('submit',async event=>{
    event.preventDefault();
    const form=event.currentTarget,fields=form.elements;
    const file=fields.file.files[0],password=fields.password.value,target=fields.target.value;
    if(uploading||!file||!password)return;
    if(!await checkImage()||uploading)return;
    const warning=target==='filesystem'?'Замена LittleFS удалит историю ПК, диагностики и датчика. Для обычного обновления выберите firmware.bin. Продолжить?':
      'Загрузить '+file.name+' и перезагрузить устройство после проверки?';
    if(!confirm(warning))return;
    const xhr=new XMLHttpRequest(),bar=$('#otaProgress'),message=$('#otaProgressText');
    const fail=text=>{uploading=false;$('.ota-instrument').classList.remove('busy');message.textContent=text;toast(text,'error')};
    xhr.open('POST','/api/ota/'+target);
    xhr.setRequestHeader('Authorization','Basic '+btoa(String.fromCharCode(...new TextEncoder().encode('admin:'+password))));
    xhr.timeout=180000;
    xhr.ontimeout=()=>fail('Истекло время загрузки OTA');
    xhr.onerror=()=>fail('Соединение прервано во время OTA');
    xhr.upload.onprogress=e=>{
      if(!e.lengthComputable)return;
      const percent=Math.round(e.loaded/e.total*100);
      bar.style.width=$('#otaUsage').style.width=percent+'%';
      message.textContent=percent<100?'Загрузка '+percent+'%':'Проверяем образ…';
    };
    xhr.onload=()=>{
      if(xhr.status<200||xhr.status>=300){
        fail(xhr.status===401?'Проверьте пароль OTA':'Ошибка OTA · HTTP '+xhr.status);
        return;
      }
      bar.style.width='100%';
      fields.password.value='';
      waitForReboot(message);
    };
    const body=new FormData();
    body.append('file',file);
    uploading=true;
    $('.ota-instrument').classList.add('busy');
    bar.style.width='0%';
    message.textContent='Начинаем загрузку…';
    xhr.send(body);
  });
}

const healthView={seconds:86400,points:[],sampled:0};
const measures={
  heap:[2,1024,1,' КБ'],block:[3,1024,1,' КБ'],stack:[4,1,0,' Б'],
  rssi:[5,1,0,' дБм'],frag:[6,1,0,'%'],errors:[8,1,0,''],
  sun:[2,1,0,' %'],temp:[2,1,1,' °C'],humid:[3,1,1,' %']
};
const bootTime=p=>p[0]-p[1];
function drawTrend(card,points){
  const key=card.dataset.trend,[index,scale,digits,unit]=measures[key];
  const environment=key==='temp'||key==='humid';
  const format=value=>value.toFixed(digits).replace('.',',')+unit;
  const plot=$('.plot',card),svg=$('svg',plot),output=$('output',plot);
  const known=p=>Number.isFinite(p[index])&&(key!=='rssi'||p[index]!==0);
  const values=points.filter(known).map(p=>p[index]/scale);
  const last=points.at(-1),first=points[0];
  $('[data-last]',card).textContent=last&&known(last)?format(last[index]/scale):'—';
  output.hidden=true;
  const grid='<path d="M0 10H500M0 42H500M0 74H500M0 106H500" stroke="var(--line)" stroke-dasharray="3 4" fill="none"/>';
  if(!values.length){
    svg.innerHTML=grid;
    $('[data-stats]',card).textContent=state.system.timeSynchronized?'Нет измерений за период':'Ожидаем часы ESP';
    $('[data-time]',card).textContent='';
    plot.onpointermove=plot.onpointerdown=plot.onkeydown=plot.onfocus=null;
    return;
  }
  const min=Math.min(...values),max=Math.max(...values);
  const avg=values.reduce((sum,n)=>sum+n,0)/values.length;
  const stats='Мин. '+format(min)+' · ср. '+format(avg)+' · макс. '+format(max);
  $('[data-stats]',card).textContent=values.length===1?'Первое измерение':stats;
  const dates=last[0]-first[0]>=86400||clockLabel(first[0],true).slice(0,5)!==clockLabel(last[0],true).slice(0,5);
  $('[data-time]',card).textContent=(last===first?'':clockLabel(first[0],dates,false)+' — ')+clockLabel(last[0],dates,false);
  const coords=[],span=last[0]-first[0];
  let prev=null,line='',dots='',start=0;
  const dot=point=>'<path d="M'+point.x+' '+point.y+'h.01" stroke="var(--trend)" stroke-width="8" stroke-linecap="round" vector-effect="non-scaling-stroke"/>';
  for(const p of points){
    const sameBoot=prev&&Math.abs(bootTime(p)-bootTime(prev))<=5;
    const step=environment?Math.max(180,Number(healthView.climateStep||60)*1.6):
      prev&&prev[0]>=last[0]-3540&&Math.abs(bootTime(p)-bootTime(last))<=5?100:1020;
    const join=sameBoot&&p[0]-prev[0]<=step&&known(p);
    if(!join&&prev&&coords.length-start===1)dots+=dot(coords.at(-1));
    if(!known(p)){prev=null;continue}
    const x=span?+(5+490*(p[0]-first[0])/span).toFixed(2):250;
    const value=p[index]/scale;
    const y=key==='sun'?+(106-.96*value).toFixed(2):max>min?+(106-96*(value-min)/(max-min)).toFixed(2):58;
    if(!join)start=coords.length;
    line+=(join?'L':'M')+x+' '+y;
    coords.push({x,y,value,t:p[0]});
    prev=p;
  }
  if(prev)dots+=dot(coords.at(-1));
  const limit=key==='sun'&&Number.isFinite(last[3])?'<path d="M0 '+(106-.96*last[3])+'h500" stroke="var(--muted)" stroke-dasharray="6 6" vector-effect="non-scaling-stroke" opacity=".8"><title>Порог '+Number(last[3])+' %</title></path>':'';
  svg.innerHTML=grid+limit+'<path d="'+line+'" stroke="var(--trend)" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round" vector-effect="non-scaling-stroke" fill="none"/>'+dots+
    '<path class="cursor" d="M0 0V116"/>';
  bindPlot(plot,coords,output,format,500,$('.cursor',svg));
}
function bindCanvas(canvas,points,width,left,right,describe){
  const mount=canvas.parentElement;
  let output=$('output',mount);
  if(!output){
    output=document.createElement('output');
    mount.append(output);
  }
  canvas.tabIndex=points.length?0:-1;
  canvas.setAttribute('aria-label','Просмотр значений графика стрелками');
  const step=Math.max(1,width-left-right)/Math.max(1,points.length-1);
  const coords=points.map((p,i)=>({x:left+i*step,t:p.t,value:p}));
  bindPlot(canvas,coords,output,describe,width);
}
function bindPlot(plot,coords,output,format,width,cursor){
  output.hidden=true;
  if(!coords.length){
    plot.onpointermove=plot.onpointerdown=plot.onkeydown=plot.onfocus=null;
    return;
  }
  let current=coords.length-1;
  function show(i){
    current=Math.min(coords.length-1,Math.max(0,i));
    const point=coords[current];
    cursor?.setAttribute('transform','translate('+point.x+',0)');
    const time=point.t>=1000000000?clockLabel(point.t,true):'+'+runningClock(point.t);
    output.textContent=time+' · '+format(point.value);
    output.hidden=false;
    const px=plot.clientWidth*point.x/width;
    output.style.left=Math.max(0,Math.min(plot.clientWidth-output.offsetWidth,px-output.offsetWidth/2))+'px';
  }
  plot.onpointermove=plot.onpointerdown=event=>{
    const rect=plot.getBoundingClientRect();
    const x=(event.clientX-rect.left)*width/rect.width;
    let left=0,right=coords.length-1;
    while(left<right){
      const mid=(left+right)>>1;
      if(x>(coords[mid].x+coords[mid+1].x)/2)left=mid+1;else right=mid;
    }
    if(output.hidden||current!==left)show(left);
  };
  plot.onfocus=()=>show(current);
  plot.onpointerleave=plot.onblur=()=>{output.hidden=true};
  plot.onkeydown=event=>{
    if(event.key==='Escape'){output.hidden=true;return}
    const next={ArrowLeft:current-1,ArrowRight:current+1,Home:0,End:coords.length-1}[event.key];
    if(next===undefined)return;
    event.preventDefault();
    show(next);
  };
}
function renderIncidents(points){
  const events=[];
  for(let i=1;i<points.length;i++){
    const a=points[i-1],b=points[i];
    if(Math.abs(bootTime(b)-bootTime(a))>5)continue;
    const drops=b[7]-a[7],errors=b[8]-a[8];
    if(drops<=0&&errors<=0)continue;
    const values=[];
    if(drops>0)values.push('Обрывы Wi-Fi · '+drops);
    if(errors>0)values.push('Ошибки DHT11 · '+errors);
    events.push('<div class="boot-row"><time>'+clockLabel(a[0],true)+' — '+clockLabel(b[0],true)+'</time><span>'+values.join(' / ')+'</span></div>');
  }
  $('#incidentCount').textContent=events.length;
  $('#incidentList').innerHTML=events.length?events.reverse().join(''):'<div class="empty">'+
    (points.length<2?'Нужно два замера за один запуск':'Между замерами новых ошибок не зафиксировано')+'</div>';
}
function renderBoots(points,from){
  const boots=[];
  for(const p of points){
    const t=bootTime(p);
    if(t>=from&&(!boots.length||Math.abs(boots.at(-1).time-t)>5))boots.push({time:t,reason:p[9]});
  }
  $('#bootCount').textContent=boots.length;
  $('#bootList').innerHTML=boots.length?boots.reverse().map(b=>'<div class="boot-row"><time>'+clockLabel(b.time,true)+'</time><span>'+
    (resetLabels[b.reason]||'Другая причина')+'</span></div>').join(''):
    '<div class="empty">'+(points.length?'В выбранном интервале запусков не зафиксировано':'Ждём первую запись')+'</div>';
}
function measurementRows(system,environment){
  const merged=new Map();
  for(const p of system)merged.set(p[0],{t:p[0],light:p[10]>=0?p[10]:null,db:p[5]||null,heap:p[2]});
  for(const p of environment){
    const row=merged.get(p[0])||{t:p[0]};
    row.temperature=p[2];row.humidity=p[3];merged.set(p[0],row);
  }
  return [...merged.values()].sort((a,b)=>b.t-a.t);
}
function showMeasurements(){
  const rows=healthView.rows||[],visible=rows.slice(0,healthView.limit||60);
  $('#journalCount').textContent=visible.length+' из '+rows.length;
  $('#moreMeasurements').classList.toggle('hidden',rows.length<=visible.length);
  $('#measurementLog').innerHTML=visible.length?visible.map(p=>'<tr><td>'+clockLabel(p.t,true)+'</td><td>'+
    (p.light==null?'—':p.light+' %')+'</td><td>'+fmt(p.temperature)+'</td><td>'+
    (p.humidity==null?'—':fmt(p.humidity)+' %')+'</td><td>'+(p.db==null?'—':p.db+' дБм')+
    '</td><td>'+(p.heap==null?'—':bytes(p.heap))+'</td></tr>').join(''):'<tr><td colspan="6">Пока нет данных за этот период</td></tr>';
}
async function loadClimateHistory(points,seconds){
  const pane=$('#history-climate');
  const sun=points.map(p=>[p[0],p[1],p[10]>=0?p[10]:null,p[11]]);
  drawTrend($('[data-trend=sun]',pane),sun);
  let environment=[],note='';
  try{
    const history=await api('/api/history?seconds='+seconds);
    if(history.timeMode==='epoch'){
      healthView.climateStep=history.persistent?history.resolutionSeconds:Math.max(history.resolutionSeconds,Number(state.sensor.intervalMs||120000)/1000);
      environment=(history.points||[]).map(p=>[p.t,p.t,p.temperature,p.humidity]);
      note='DHT11 · шаг '+Math.round(history.resolutionSeconds/60)+' мин. Свет и станция · 1 мин за последний час, далее 15 мин.';
    }else note='Для истории климата нужны часы ESP.';
  }catch{note='История DHT11 недоступна.'}
  if(activeTab()!=='diagnostics'||seconds!==healthView.seconds)return;
  for(const key of ['temp','humid'])drawTrend($('[data-trend='+key+']',pane),environment);
  $('#climateNote').textContent=note+' Прочерк в журнале означает, что в эту секунду замера не было.';
  healthView.rows=measurementRows(points,environment);
  showMeasurements();
}
async function loadHealth(){
  const tab=activeTab(),wifi=tab==='wifi';
  if(!wifi&&tab!=='diagnostics')return;
  const seconds=wifi?3600:healthView.seconds;
  try{
    const data=await api('/api/diagnostics/history?seconds='+seconds);
    if(tab!==activeTab()||(!wifi&&seconds!==healthView.seconds))return;
    const from=Math.max(state.system.epoch||0,data.sampled||0)-seconds;
    const unique=new Map();
    for(const p of data.points||[])if(p[0]>=from)unique.set(p[0],p);
    const points=Array.from(unique.values()).sort((a,b)=>a[0]-b[0]);
    $$('#'+tab+' .trend').filter(card=>!card.closest('#history-climate')).forEach(card=>drawTrend(card,points));
    if(wifi)return;
    healthView.points=points;
    healthView.sampled=data.sampled;
    $('#diagPeriod').textContent='Замеров · '+points.length+(points.length?' · с '+clockLabel(points[0][0],true,false):'')+
      ' · UTC'+formatUtcOffset(state.system.utcOffsetSeconds||0);
    $('#diagArchive').textContent=!state.system.timeSynchronized?'Нужна синхронизация по NTP':
      data.archiveReady?'Последний час по минутам · архив на 7 дней с шагом 15 мин':'LittleFS недоступна · только последний час в памяти';
    $('#diagLastSample').textContent=clockLabel(data.sampled,true);
    renderBoots(points,from);
    renderIncidents(points);
    await loadClimateHistory(points,seconds);
  }catch{
    if(wifi){
      $('#wifi [data-stats]').textContent='Не удалось обновить историю';
    }else{
      $('#diagPeriod').textContent='Ошибка чтения · показаны предыдущие данные';
      $('#diagArchive').textContent='Не удалось получить историю с ESP';
      $('#climateNote').textContent='Последние данные не обновились.';
    }
  }
}
const archiveName='vrg-history.csv';
let lastCsvHandle;
async function downloadArchive(){
  const buttons=[$('#diagDownload'),$('#climateDownload')];
  if(buttons.some(b=>b.disabled))return;
  buttons.forEach(b=>b.disabled=true);
  try{
    if(window.isSecureContext&&typeof window.showSaveFilePicker==='function'&&!lastCsvHandle){
      lastCsvHandle=await window.showSaveFilePicker({suggestedName:archiveName,types:[{description:'CSV',accept:{'text/csv':['.csv']}}]});
    }
    const response=await fetch('/api/history.csv',{cache:'no-store'});
    if(!response.ok)throw new Error('ESP не отдала архив климата');
    const text=await response.text();
    if(!text.startsWith('time_basis,timestamp_seconds,'))throw new Error('Не удалось прочитать архив климата');
    const data=await api('/api/diagnostics/history?seconds=604800');
    const now=state.system.epoch||Math.floor(Date.now()/1000);
    const start=now-90*86400;
    const rows=new Map();
    function rowAt(t){
      if(!Number.isInteger(t)||t<start||t>Math.max(now,data.sampled||0))return null;
      if(!rows.has(t))rows.set(t,['epoch',t,...Array(13).fill('')]);
      return rows.get(t);
    }
    for(const line of text.trim().split(/\r?\n/).slice(1)){
      const [basis,stamp,temp,hum]=line.split(',');
      if(basis==='uptime'&&!state.system.bootEpoch)throw new Error('Для сохранения архива дождитесь синхронизации часов ESP');
      if(!/^-?\d+(\.\d+)?$/.test(temp)||!/^\d+(\.\d+)?$/.test(hum))throw new Error('Неполная строка архива');
      const row=rowAt(Number(stamp)+(basis==='uptime'?state.system.bootEpoch:0));
      if(row){row[2]=temp;row[3]=hum}
    }
    for(const p of data.points||[]){
      const row=rowAt(p[0]);
      if(!row)continue;
      if(p[10]>=0){row[4]=p[10];row[5]=p[11]}
      for(let i=1;i<=9;i++)row[i+5]=p[i];
    }
    if(!rows.size)throw new Error('В архиве пока нет записей с датой');
    const csv=['time_basis,timestamp_seconds,temperature_c,humidity_percent,light_percent,threshold_percent,uptime_s,free_heap_bytes,max_block_bytes,stack_bytes,rssi_dbm,fragmentation_percent,wifi_disconnects,sensor_errors,reset_reason',
      ...[...rows.values()].sort((a,b)=>a[1]-b[1]).map(row=>row.join(','))];
    const blob=new Blob([csv.join('\r\n')+'\r\n'],{type:'text/csv;charset=utf-8'});
    if(lastCsvHandle){
      const out=await lastCsvHandle.createWritable();
      await out.write(blob);await out.close();
    }else{
      const link=document.createElement('a');
      link.href=URL.createObjectURL(blob);link.download=archiveName;link.click();
      setTimeout(()=>URL.revokeObjectURL(link.href),1000);
    }
    recordUi('Экспорт CSV · '+rows.size+' отметок времени');
  }catch(error){
    lastCsvHandle=null;
    if(error.name!=='AbortError')toast(error.message,'error');
  }finally{buttons.forEach(b=>b.disabled=false)}
}
function initHealth(){
  $('#logFilter').addEventListener('change',renderLogs);
  $('#diagDownload').disabled=false;
  for(const id of ['diagDownload','climateDownload'])$('#'+id).addEventListener('click',downloadArchive);
  $('#moreMeasurements').onclick=()=>{healthView.limit=(healthView.limit||60)+100;showMeasurements()};
  $$('[data-diag-range]').forEach(button=>button.addEventListener('click',()=>{
    if(healthView.seconds===Number(button.dataset.diagRange))return;
    healthView.seconds=Number(button.dataset.diagRange);
    $$('[data-diag-range]').forEach(b=>b.setAttribute('aria-pressed',String(b===button)));
    healthView.limit=60;
    $('#diagPeriod').textContent='Запрашиваем историю…';
    delete loaded.health;
    if(!polling)poll();
    else refreshPending=true;
  }));
}

const activeTab=()=>$('.tab.active')?.id||'overview';
const loaders={gpio:loadGpio,moduleHistory:loadModuleHistory,system:loadSystem,sensor:loadSensor,history:loadHistory,
  logs:loadLogs,health:loadHealth,settings:loadSettings,crypto:loadCrypto,pc:loadPc};
const pages={
  overview:['system','sensor','history','logs'],
  sensors:['system','sensor','history','moduleHistory'],pc:['pc','system'],gpio:['gpio','system','moduleHistory'],diagnostics:['system','health','sensor','logs'],
  crypto:['crypto','system'],settings:['settings','system','gpio'],ota:['system','settings'],wifi:['system','health','settings']
};
const intervals={gpio:3000,moduleHistory:60000,system:12000,sensor:6000,history:60000,logs:18000,pc:8000,health:60000};
const loaded={};
let polling=false,refreshPending=false,uploading=false,ready=false;
async function poll(force=false){
  if(document.hidden||uploading)return;
  if(polling){refreshPending=refreshPending||force;return}
  polling=true;
  const tab=activeTab();
  try{
    for(const key of pages[tab]||['system']){
      if(document.hidden||uploading||activeTab()!==tab)break;
      if(key==='gpio'&&tab==='settings'&&$('#config-light').hidden)continue;
      if(key==='moduleHistory'&&tab==='sensors'&&$('#ambient-light').hidden)continue;
      const delay=intervals[key];
      if(!force&&loaded[key]&&(!delay||Date.now()-loaded[key]<delay))continue;
      if(key==='settings'&&!force&&state.settings.hostname)continue;
      await guarded(key,loaders[key]);
      loaded[key]=Date.now();
    }
  }finally{
    polling=false;
    if(refreshPending){refreshPending=false;poll(true)}
  }
}
async function refreshAll(notify=false){
  await poll(true);
  if(notify&&!uploading)toast('Данные запрошены')
}
initNavigation();initTabGroups();initTheme();initCdnStatus();initForms();initMarkets();initHistoryCharts();initBackup();initCards();initOta();initPc();initHealth();initGpio();initWeather();
ready=true;
refreshAll();
document.addEventListener('visibilitychange',()=>{if(!document.hidden){updateClock();paintWeather();loadWeather();poll()}});
setInterval(()=>{if(!document.hidden&&!uploading){updateClock();tickPc();if(Date.now()>=weather.next&&weather.enabled)loadWeather();poll()}},1000);
window.addEventListener('resize',()=>{if(state.chartCdn)return;clearTimeout(window.chartResize);window.chartResize=setTimeout(()=>{drawAllCharts()},120)});
