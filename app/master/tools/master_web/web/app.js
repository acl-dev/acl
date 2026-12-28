'use strict';
const $ = id => document.getElementById(id);
const esc = v => String(v ?? '').replace(/[&<>"']/g, c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const paths={
 book:'M12 6Q7 3 2 5v14q5-2 10 1 5-3 10-1V5q-5-2-10 1v14',
 chevron:'M9 5l7 7-7 7',
 home:'M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z',
 server:'M3 4h18v6H3zM3 14h18v6H3zM6 7h1m-1 10h1',
 stack:'m2 7 10-5 10 5-10 5zM2 12l10 5 10-5M2 17l10 5 10-5',
 process:'M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3M9 19v3m6-3v3',
 tune:'M3 6h5m4 0h9M3 12h10m4 0h4M3 18h3m4 0h11M8 4h4v4H8zm5 6h4v4h-4zM6 16h4v4H6z',
 alarm:'M18 8a6 6 0 0 0-12 0c0 7-3 7-3 9h18c0-2-3-2-3-9M10 21h4',
 audit:'M6 4H4v17h16V4h-3M8 3h8v4H8zM8 11h8m-8 5h6',
 pulse:'M2 12h5l3-8 4 16 3-8h5',
 config:'M6 2h9l5 5v15H4V2zM14 2v6h6M8 12h8m-8 4h5',
 refresh:'M20 10a8 8 0 0 0-14-4L3 9m0-6v6h6m-5 5a8 8 0 0 0 14 4l3-3m0 6v-6h-6',
 logout:'M10 4H4v16h6m6-13 5 5-5 5M8 12h13',
 menu:'M3 6h18M3 12h18M3 18h18', close:'M6 6l12 12m0-12L6 18',
 eye:'M2 12C8 2 16 2 22 12 16 22 8 22 2 12M15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0',
 node:'M8 3h8v6H8zm-6 13h7v5H2zm13 0h7v5h-7zM12 9v4M5 16v-3h14v3',
 arrow:'M5 12h14m-6-6 6 6-6 6', check:'M4 13l5 5L20 6',
 time:'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M12 7v5l4 2',
 search:'M17 10a7 7 0 1 1-14 0 7 7 0 1 1 14 0m-2 5 6 6',
 more:'M6 12h.1m5.9 0h.1m5.9 0h.1'
};
const icon=k=>`<svg class="ico" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="${paths[k]}"/></svg>`;
document.querySelectorAll('button[data-action]').forEach(b=>b.innerHTML=icon(b.dataset.action==='reveal'?'eye':b.dataset.action));
$('nodes').insertAdjacentHTML('afterbegin',icon('server'));
const helpButton=document.querySelector('header [data-page="help"]');
if(helpButton)helpButton.innerHTML=icon('book');

let token='',user,node='',page='overview',tab='',keyword='',generation=0,timer,toastTimer,busy=false;
let data={},historyPoints=[],refs=[],writing=false;
const foldedByNode=new Map(),searchFolds=new Set(),pickedServices=new Set();
const role=k=>user?.roles.split(',').some(x=>x==='admin'||x===k);
const canEdit=()=>role('resource_admin'), canObserve=()=>canEdit()||role('operator')||role('auditor')||role('monitor');
let basket=[],needsRecovery=false;
const canAudit=()=>role('auditor')&&user.groups==='*';
const pages=()=>Object.keys(sections).filter(p=>{
 if(['alerts','policies'].includes(p))return canObserve();
 if(p==='audit')return canAudit();
 if(p==='metrics')return role('monitor')&&user.groups==='*';
 if(p==='releases')return role('reviewer')&&user.groups==='*'&&user.nodes==='*';
 if(['files','accounts','groups'].includes(p))return role('admin')&&user.groups==='*'&&user.nodes==='*';
 if(p==='config')return role('admin')&&user.groups==='*';
 return true;
});
const prettyTime=t=>t?new Date(+t*1000).toLocaleString(locale,{hourCycle:'h23'}):'—';
const clock=(date=new Date())=>date.toLocaleTimeString(locale,{hourCycle:'h23'});
let lastUpdate;
function updateTimestamp(){
 $('updated').textContent=!lastUpdate?'':locale==='en'?'Updated '+clock(lastUpdate):clock(lastUpdate)+tr(' 更新');
}
const number=(v,d=1)=>Number(v).toLocaleString(locale,{maximumFractionDigits:d});
const fmt=(v,s='')=>v==='max'?tr('不限'):v==null?'—':number(v,2)+s;
const bytes=n=>n==='max'?tr('不限'):n==null?'—':n>=1073741824?number(n/1073741824,2)+' GiB':number(n/1048576)+' MiB';
const name=path=>(path||'').split('/').pop().replace(/\.(cf|conf)$/,'');
const identity=r=>r.target||(r.pid?'pid:'+r.pid:r.kind==='group'?r.group:r.conf);
const title=r=>r.pid?'PID '+r.pid:r.kind==='group'?r.group:name(r.conf)||r.name;
const target=id=>id.startsWith('/')?{path:id}:id.startsWith('pid:')?{pid:Number(id.slice(4))}:{group:id};
const match=(...values)=>!keyword||values.join(' ').toLowerCase().includes(keyword.toLowerCase());
function toast(text){
 clearTimeout(toastTimer);
 ($('dialog').open?$('dialog'):document.body).append($('toast'));
 $('toast').textContent=text;$('toast').hidden=false;
 toastTimer=setTimeout(()=>$('toast').hidden=true,4000);
}
function logout(){
 foldedByNode.clear();searchFolds.clear();pickedServices.clear();
 token='';user=null;basket=[];needsRecovery=false;generation++;clearInterval(timer);data={};refs=[];historyPoints=[];
 $('quota-help').close();$('confirmation').close();$('shell').hidden=true;$('login').hidden=false;$('dialog').close();$('view').replaceChildren();
 $('dialog-body').replaceChildren();$('token').value='';$('token').type='password';revealLabel();$('token').focus();
}
async function request(cmd,params={},host=node){
 const cred=token;
 const res=await fetch('/api',{method:'POST',headers:{'Content-Type':'application/json',Authorization:'Bearer '+cred},
  body:JSON.stringify({node:host,cmd,...params}),signal:AbortSignal.timeout(cmd==='config_publish'?65000:26000)});
 if(res.status===401&&cred===token){logout();$('login-error').textContent=tr('令牌无效或已撤销，请重新登录');}
 if(res.ok&&(cmd==='metrics'||cmd==='help_read'))return await res.text();
 const out=await res.json();
 if(cmd==='release_list'&&token===cred)needsRecovery=!!out.pending;
 if(cmd==='config_read'||cmd==='config_list'){
  const remote=res.headers.get('X-Master-Web-Source')==='peer';
  if(cmd==='config_read'){
   out.remote=remote;
   if(res.headers.get('X-Master-Web-Approval')==='1')out.approval=1;
  }
  else for(const item of out.data||[])item.remote=remote;
 }
 if(out.msg)out.msg=apiMessage(out.msg);
 if(!res.ok||out.status!==200){const err=Error(out.msg||tr('请求失败，请刷新确认'));err.status=res.status;throw err}
 return out;
}
$('signin').onsubmit=async e=>{
 e.preventDefault();const btn=e.target.querySelector('[type=submit]');
 btn.disabled=true;$('login-error').textContent='';token=$('token').value.trim();
 try{
  user=await request('session',{},'');
  if(!user.data?.length)throw Error(tr('该账号未分配节点'));
  $('token').value='';$('login').hidden=true;$('shell').hidden=false;
  $('node').innerHTML=user.data.map(n=>`<option>${esc(n.id)}</option>`).join('');
  $('username').textContent=user.name;$('avatar').textContent=user.name[0].toUpperCase();
 $('roles').textContent=roleText(user.roles);
  changeNode(user.data[0].id);
 }catch(err){$('login-error').textContent=err.message;token='';user=null;}
 finally{btn.disabled=false;}
};
function navigation(){
 $('nav').innerHTML=pages().map(p=>{
  const [label,key,section]=sections[p];
  return (section?`<small>${section}</small>`:'')+`<button data-page="${p}" class="${p===page?'active':''}">${icon(key)}${label}${p==='alerts'&&data.alerts?.length?`<span class="count">${data.alerts.length}</span>`:''}</button>`;
 }).join('');
}
function changeNode(id){
 node=id;$('node').value=node;historyPoints=[];data={};go('overview');
}
$('node').onchange=e=>changeNode(e.target.value);
function schedule(){
 clearInterval(timer);
 const interval=$('interval');
 interval.parentElement.hidden=page==='help';
 if(page!=='help'&&+interval.value)timer=setInterval(()=>{
  if(!document.hidden&&!document.querySelector('dialog[open]')&&!busy)refresh();
 },+interval.value*1000);
}
$('interval').onchange=schedule;
function go(next,selected='',anchor=''){
 if(!pages().includes(next))return;
 searchFolds.clear();pickedServices.clear();
 data={};refs=[];$('state').textContent=tr('连接中');$('state').className='';page=next;tab=selected||({resources:'tree',alerts:'active',audit:'resource'}[next]||'');keyword='';
 $('shell').classList.remove('open');$('page').textContent=$('title').textContent=sections[page][0];
 lastUpdate=null;updateTimestamp();$('warning').hidden=true;$('view').innerHTML=empty(tr('正在读取节点数据…'),'refresh');
 navigation();filters();schedule();refresh(anchor);window.scrollTo(0,0);
}
function filters(){
 if(page==='help')return $('filters').replaceChildren();
 const choices={resources:{tree:tr('全部层级'),group:tr('资源组'),service:tr('服务'),worker:'Worker'},alerts:{active:tr('当前告警'),history:tr('历史事件')},audit:{resource:tr('资源审计'),migration:tr('迁移事务'),web:tr('Web 操作')}}[page];
 const input=['overview','config','nodes'].includes(page)?'':`<input id="search" type="search" aria-label="${tr("搜索")}" placeholder="${page==='metrics'?tr('搜索指标名称、原始指标名或标签'):tr('搜索名称、路径、PID 或关键词')}">`;
 $('filters').innerHTML=(choices?'<div class="tabs">'+Object.entries(choices).map(([k,v])=>`<button data-tab="${k}" class="${tab===k?'active':''}">${v}</button>`).join('')+'</div>':'')+input;
 if(page==='services'){
  $('search').placeholder=tr('搜索名称、路径或进程编号');
  $('search').insertAdjacentHTML('afterend',serviceListHelp('search'));
 }
 if($('search'))$('search').oninput=e=>{keyword=e.target.value.trim();searchFolds.clear();render()};
}
async function refresh(anchor=''){
 const epoch=++generation,host=node;
 if(page==='help'){
  busy=false;
  if(typeof loadHelp!=='function'){
   $('view').innerHTML=empty(tr('文档渲染组件未加载，请检查静态文件。'),'book');
   return;
  }
  return loadHelp(epoch,anchor);
 }
 busy=true;
 const items={};
 if(['overview','services'].includes(page))Object.assign(items,{services:'list',catalog:'catalog'});
 if(['overview','services','resources'].includes(page))items.resources='resource_list';
 if(canObserve()&&['overview','alerts'].includes(page))items.alerts='resource_alerts';
 if(page==='alerts'&&tab==='history')items.history='resource_history';
 if(page==='policies')items.policies='resource_overrides';
 if(page==='audit')items.audit=tab==='web'?'web_audit':'resource_audit';
 if(page==='releases')items.releases='release_list';
 if(page==='groups')Object.assign(items,{groups:'group_list',resources:'resource_list',services:'list',files:'config_list',catalog:'catalog'});
 if(page==='files')items.files='config_list';
 if(canConfigure()&&['overview','services','resources','files'].includes(page))items.groups='group_list';
 if(page==='accounts')items.accounts='user_list';
 if(page==='config')items.config='master_config';
 if(page==='metrics')items.metrics='metrics';
 const next={},errors=[];
 try{
  if(page==='nodes'){
   next.nodes=await Promise.all(user.data.map(async({id})=>{
    try{const r=await request('list',{},id);return {id,services:r.data||[]}}catch(e){return{id,error:e.message}}
   }));
  }else await Promise.all(Object.entries(items).map(async([key,cmd])=>{
   try{const r=await request(cmd,{},host);if(key==='groups'){
    next.liveConfig=r.live_config===1;next.noDirectory=!!r.no_directory;
    next.online=r.online===1&&!next.noDirectory;next.batch=next.online&&r.batch===1;
    next.members=new Map((r.members||[]).map(m=>[m.path,m]));
   }next[key]=cmd==='metrics'?r:r.data||[]}
   catch(e){
    if(key==='metrics'&&epoch===generation)await diagnoseMetrics(next,host,e);
    else if(key!=='groups'||page==='groups')errors.push(cmd+' · '+e.message);
    next[key]=null;
   }
  }));
  if(epoch!==generation||!user||document.querySelector('dialog[open]'))return;
  const online=page==='metrics'?next.metrics!=null||!!next.probe:page==='nodes'?next.nodes.some(r=>r.id===host&&!r.error):Object.keys(items).some(k=>k!=='catalog'&&(k!=='groups'||page==='groups')&&next[k]!=null);
  $('state').textContent=online?(page==='files'?tr('配置管理'):page==='accounts'?tr('本机管理'):tr('在线')):tr('连接异常');$('state').className=online?'online':'offline';
  $('warning').hidden=!errors.length;$('warning').textContent=errors.join(' / ');
  lastUpdate=new Date();updateTimestamp();
  data=next;
  if(page==='overview'&&next.resources){
   const services=next.resources.filter(r=>r.kind==='service');
   const sum=key=>{const vals=services.map(r=>r[key]).filter(n=>typeof n==='number');return vals.length?vals.reduce((a,b)=>a+b,0):null};
   historyPoints.push({time:clock(),cpu:sum('cpu_usage_percent'),memory:sum('memory_current')});
   historyPoints=historyPoints.slice(-60);
  }
  navigation();render();
 }finally{if(epoch===generation)busy=false;}
}
const empty=(text,ico='stack')=>`<div class="empty">${icon(ico)}<b>${esc(text)}</b></div>`;
function action(label,kind,obj,cls='link'){
 const id=refs.push(obj)-1;
 return `<button class="${cls}" data-action="${kind}" data-index="${id}">${esc(label)}</button>`;
}
function panel(label,content,extra='',count=null){
 return `<section class="panel"><div class="bar"><h2>${esc(label)}${count==null?'':` <small>${count}</small>`}</h2>${extra}</div>${content}</section>`
}
function table(headers,rows,message=tr('暂无匹配记录'),heading=esc){
 if(!rows.length)return empty(message,'search');
 return `<div class="scroll"><table><thead><tr>${headers.map((h,i)=>`<th>${heading(h,i)}</th>`).join('')}</tr></thead><tbody>${rows.map(cells=>'<tr>'+cells.map(v=>`<td>${v}</td>`).join('')+'</tr>').join('')}</tbody></table></div>`;
}
const status=(text,color='')=>`<span class="dot status ${color}">${esc(text)}</span>`;
function cell(label,sub,ico='server',depth=0){
 return `<div class="cell" style="padding-left:${depth*14}px"><span class="tile">${icon(ico)}</span><div><b title="${esc(label)}">${esc(label)}</b><small title="${esc(sub)}">${esc(sub)}</small></div></div>`;
}
function usage(used,limit,memory=false){
 const show=memory?bytes:n=>fmt(n,'%'),ratio=limit>0&&used!=null?used/limit:null;
 const bar=ratio==null?'':`<div class="meter"><i style="width:${Math.max(0,Math.min(100,ratio*100))}%;background:${ratio>=.9?'#db5052':memory?'#0fab94':'#5178ef'}"></i></div>`;
 return show(used)+(limit==null?'':` <small>/ ${show(limit)}</small>`)+bar;
}
function overviewDefinitions(){
 return {
  services:[tr('服务总数'),tr('当前节点返回的可见服务数量，包含待命服务。下方服务状态还会补入仅在启动目录登记的已停止服务，因此数量可能不同。')],
  workers:[tr('工作进程数'),tr('当前节点可见服务的工作进程总数，包括空闲和忙碌的进程。线程不单独计数。点击卡片可查看工作进程的资源用量。')],
  groups:[tr('资源组数'),tr('资源监控返回的可见资源组数量。父组和子组分别计数，同组内的服务不会增加组数。')],
  alerts:[tr('当前告警'),tr('当前仍未恢复的可见告警条数。同一对象的不同指标可分别告警。概览最多列出五条，点击卡片可查看全部。')],
  running:[tr('运行中服务'),tr('至少有一个工作进程的可见服务数。一个服务即使有多个工作进程也只计一次。')],
  cpu:[tr('处理器使用率'),tr('最近采样间隔内各可见服务的处理器使用率之和。100% 表示占用一个逻辑核心，多核并行时可超过 100%。不再叠加资源组或工作进程的用量。')],
  memory:[tr('内存用量'),tr('各可见服务当前内存用量之和，只汇总有有效读数的服务。资源组与工作进程的读数不重复计入。')],
  samples:[tr('有效采样数'),tr('每次概览刷新成功读取资源列表时记录一个采样点，最多保留最近 60 个。此处只统计该指标有读数的点。切换节点后重新计数。')],
  service:[tr('服务名称'),tr('显示配置文件去掉扩展名后的名称，下方是监听地址或配置路径。区分同名服务时请在详情中核对完整配置路径。')],
  state:[tr('状态'),tr('运行中表示已有工作进程，待命表示服务已加载但暂无工作进程。已停止表示服务只出现在启动目录中。此状态不代表业务健康检查结果。')],
  group:[tr('资源组'),tr('从顶层资源组到服务所属组的路径。服务受所在组及各级父组的额度约束。横线表示未取得组路径。')],
  processes:[tr('进程数'),tr('左侧是当前工作进程数，右侧是服务设置的最大进程数。没有上限读数时只显示当前值。此处不统计线程。')],
  cpuLimit:[tr('处理器 / 上限'),tr('当前处理器使用率与服务额度。100% 对应一个逻辑核心。进度条表示已用额度占比，达到 90% 时变红，颜色不代表已经触发告警。')],
  memoryLimit:[tr('内存 / 上限'),tr('当前内存用量与服务的内存硬上限。进度条表示已使用的额度比例，达到 90% 时变红。未设置本层上限时仍可能受上级资源组限制。')],
  serviceAction:[tr('操作'),tr('点击详情查看服务配置、工作进程和可用操作。概览最多显示八项服务，点击全部服务可查看完整列表。')],
  target:[tr('目标'),tr('发生告警的资源组、服务或工作进程。下方的组路径或配置路径可帮助定位对象。')],
  threshold:[tr('用量 / 阈值'),tr('左侧是最近一次有效采样中用量占本层额度的百分比，右侧是配置的告警阈值。内存不足事件显示新增事件数和被终止的进程数。')],
  alertAction:[tr('操作'),tr('点击详情查看本条告警的对象、触发指标、采样值和时间，便于核对超限原因。')],
  event:[tr('状态'),recordFields.event[1]],
  metric:[tr('指标'),recordFields.metric[1]],
  timestamp:[tr('发生时间'),recordFields.timestamp[1]]
 };
}
function overviewHelp(key){
 return `<button type="button" class="link overview-help" data-overview-help="${key}"
  aria-label="${esc(overviewFields[key][0])} ${tr('说明')}" aria-haspopup="dialog">${tr('说明')}</button>`;
}
function overviewHeading(key){
 return esc(overviewFields[key][0])+' '+overviewHelp(key);
}
function chart(key,color){
 const label=overviewHeading(key);
 const points=historyPoints,vals=points.map(p=>p[key]).filter(n=>n!=null),last=points.at(-1)?.[key];
 const show=key==='cpu'?n=>fmt(n,'%'):bytes;
 if(!vals.length)return `<div class="panel chart"><h2>${label}</h2>${empty(tr('等待有效采样'),'pulse')}</div>`;
 const peak=Math.max(...vals), max=key==='cpu'?Math.max(10,Math.ceil(peak/10)*10):Math.max(16777216,Math.ceil(peak/16777216)*16777216);
 const x=i=>Math.round(1000*i/Math.max(points.length-1,1)),y=n=>138-130*n/max;
 const coords=points.map((p,i)=>p[key]==null?null:[x(i),y(p[key])]);
 const segs=[];let part=[];
 for(const c of coords){if(c)part.push(c);else if(part.length){segs.push(part);part=[]}}
 if(part.length)segs.push(part);
 const lines=segs.map(seg=>{
  const d='M'+seg.join(' L'),end=seg.at(-1);
  return `<path d="${d} L${end[0]} 138 L${seg[0][0]} 138Z" fill="url(#${key})"/><path d="${d}" fill="none" stroke="${color}" stroke-width="2.4" vector-effect="non-scaling-stroke" stroke-linejoin="round"/><path d="M${end}h.1" stroke="${color}" stroke-linecap="round" stroke-width="6" vector-effect="non-scaling-stroke"/>`;
 }).join('');
 return `<section class="panel chart"><div class="bar"><h2>${label}</h2><small>${tr("服务合计 · ")}${countLabel(vals.length,tr(" 个采样"),"sample")} ${overviewHelp("samples")}</small></div>
 <strong>${show(last)}</strong><div style="position:relative;padding-left:58px">
 ${[1,.75,.5,.25,0].map(v=>`<small style="position:absolute;left:0;top:${y(max*v)-9}px;font-size:10px">${show(max*v)}</small>`).join('')}
 <svg class="plot" viewBox="0 0 1000 145" preserveAspectRatio="none"><defs><linearGradient id="${key}" x2="0" y2="1"><stop stop-color="${color}" stop-opacity=".22"/><stop offset="1" stop-color="${color}" stop-opacity=".02"/></linearGradient></defs>
 ${[8,40.5,73,105.5,138].map(h=>`<path d="M0 ${h}H1000" vector-effect="non-scaling-stroke" stroke="#e6ebf3" stroke-dasharray="4 4"/>`).join('')}${lines}</svg></div>
 <div class="axis"><span>${points[0].time}</span><span>${points.length>1?points.at(-1).time:tr('首次采样')}</span></div></section>`;
}

function services(){
 const active=data.services||[], present=new Set(active.map(s=>s.conf));
 const stopped=data.services?(data.catalog||[]).filter(s=>!present.has(s.conf)).map(s=>({...s,stopped:true})):[];
 return [...active,...stopped].map(s=>({...s,resource:data.resources?.find(r=>r.kind==='service'&&r.conf===s.conf),
  managed:data.catalog?.some(r=>r.conf===s.conf)}));
}
function serviceListDefinitions(){
 return {
  ...overviewFields,
  owner:serviceFields.owner,
  serviceAction:[tr('操作'),tr('详情显示服务配置和工作进程。资源设置修改配置，在线调额调整运行中的额度。启动、停止和重启会改变服务状态。可用操作取决于账号权限和服务状态，当前管理控制台不能在此停止自身。')],
  search:[tr('搜索服务'),tr('按配置文件路径、程序路径、监听地址、资源组路径或工作进程编号筛选当前节点上的服务。支持部分匹配，清空后显示全部可见服务。')],
  reason:[tr('操作原因'),tr('说明本次操作的原因，方便在操作审计中追溯变更。')+ ' '+tr('可留空，最多输入 64 个字符。请勿填写密码或令牌等敏感信息。')],
  signum:[tr('信号（Linux）'),tr('信号会发送给该服务的所有子进程。挂断信号常用于通知进程重读配置，两个用户信号的用途由程序定义，终止信号用于请求退出。实际行为取决于服务的信号处理方式，发送前请核对服务文档。')]
 };
}
function serviceListHelp(key){
 const label=serviceListFields[key][0];
 return `<button type="button" class="link service-help" data-service-help="${key}"
  aria-label="${esc(label)} ${tr('说明')}" aria-haspopup="dialog">${tr('说明')}</button>`;
}
function serviceHeading(key){
 return esc(serviceListFields[key][0])+' '+serviceListHelp(key);
}
function serviceInput(key,id,input){
 return `<div class="quota-field"><div><label for="${id}">${esc(serviceListFields[key][0])}</label>
  ${serviceListHelp(key)}</div>${input}</div>`;
}
function serviceSignal(){
 const signals=[[1,'SIGHUP',tr('挂断')],[10,'SIGUSR1',tr('用户信号一')],
  [12,'SIGUSR2',tr('用户信号二')],[15,'SIGTERM',tr('请求终止')]];
 const options=signals.map(([id,name,label])=>`<option value="${id}">${label} (${name})</option>`);
 return serviceInput('signum','service-signal',`<select name="signum" id="service-signal">${options.join('')}</select>`);
}
document.addEventListener('click',e=>{
 const button=e.target.closest('[data-service-help]');
 if(!button)return;
 const [label,meaning]=serviceListFields[button.dataset.serviceHelp];
 helpWindow(label+' · '+tr('服务管理'),`<p>${esc(meaning)}</p>`);
});
function serviceTable(overview){
 const list=services().filter(s=>match(s.conf,s.path,s.name,s.resource?.group_path||s.group_path,data.members?.get(s.conf)?.configured_group,...(s.procs||[]).map(p=>p.pid)));
 const rows=(overview?list.slice(0,8):list).map(s=>{
  const member=!overview&&data.members?.get(s.conf);
  const r=s.resource||{},ops=[action(tr('详情'),'detail',s)];
  if(member&&!data.liveConfig)ops.push(applyButton(member));
  if(!overview)ops.push(resourceActions(s.resource||{kind:'service',conf:s.conf}));
  if(!overview&&role('operator')){
   if(!s.stopped)ops.push(action(tr('重启'),'restart',s));
   if(!s.is_self)ops.push(action(s.stopped?tr('启动'):tr('停止'),s.stopped?'start':'stop',s,s.stopped?'link':'link warn'));
  }
  const cells=[cell(name(s.conf),s.name||s.conf),s.stopped?status(tr('已停止'),'grey'):s.proc_total?status(tr('运行中')):status(tr('待命'),'gold'),
   member?membershipText(member):esc(r.group_path||s.group_path||'—'),fmt(s.proc_total)+(s.proc_max?` <small>/ ${s.proc_max}</small>`:''),
   usage(r.cpu_usage_percent,r.cpu_limit_percent),usage(r.memory_current,r.memory_max,true)];
  if(!overview)cells.push(esc(s.owner||'—'));
  return cells.concat(`<div class="actions">${ops.join('')}</div>`);
 });
 const headers=['service','state','group','processes','cpuLimit','memoryLimit'];
 if(!overview)headers.push('owner');
 headers.push('serviceAction');
 const message=data.services?tr('没有匹配的服务'):tr('服务数据不可用');
 return panel(overview?tr('服务状态'):tr('服务列表'),table(headers,rows,message,overview?overviewHeading:serviceHeading),
  overview?`<button data-page="services" class="link">${tr("全部服务 ")}${icon('arrow')}</button>`:'',list.length);
}
function overview(){
 const active=data.services,resources=data.resources;
 const stats=[
  ['services',active?.length,'server','services','#315fea','#eaf0ff'],
  ['workers',active?.reduce((n,s)=>n+Number(s.proc_total||0),0),'process','resources','#078879','#ddf7ef','worker'],
  ['groups',resources?.filter(r=>r.kind==='group').length,'stack','resources','#7651cd','#f1ecff','group'],
  canObserve()?['alerts',data.alerts?.length,'alarm','alerts','#d67816','#fff2de']:
   ['running',active?.filter(s=>Number(s.proc_total)>0).length,'pulse','services','#d67816','#fff2de']
 ];
 const cards=stats.map(([field,value,key,to,color,tint,view])=>`<div class="card">
  <div><div class="card-title"><button class="card-open" data-page="${to}" data-sub="${view||''}"
   aria-label="${esc(overviewFields[field][0])} ${value??'—'}">${esc(overviewFields[field][0])}</button>
   ${overviewHelp(field)}</div><strong>${value??'—'}</strong></div>
  <div class="tile" style="--tone:${color};--tint:${tint}">${icon(key)}</div></div>`);
 return '<div class="cards">'+cards.join('')+'</div>'+
  `<div class="charts">${chart('cpu','#3969eb')}${chart('memory','#0ba78f')}</div>`+
  serviceTable(true)+(data.alerts?.length?alertTable(data.alerts.slice(0,5),true):'');
}
const canConfigure=()=>role('admin')&&user.nodes==='*'&&user.groups==='*';
function resourceActions(r){
 const config=canConfigure()&&r.kind==='service'?action(tr('资源设置'),'quota',r):'';
 const live=canEdit()&&r.state==='active'?action(tr('在线调额'),'edit',r):'';
 const pending=r.kind==='service'?quotaApplyAction(data.members?.get(r.conf)):'';
 const group=r.kind==='group'&&data.online&&data.groups?.find(g=>g.id===r.group);
 return config+(group?action(tr('资源设置'),'edit-group',group):'')+pending+live;
}
function foldedResources(){
 if(keyword)return searchFolds;
 const scope=page+':'+node;
 if(!foldedByNode.has(scope))foldedByNode.set(scope,new Set());
 return foldedByNode.get(scope);
}
function resourceTree(list){
 const roots=[],index=new Map(),branches=[],visible=[],folded=foldedResources();
 const entries=list.map(r=>{
  const path=r.group_path||r.group||'';
  const key=r.kind==='group'?'g:'+path:r.pid?'p:'+r.pid:'s:'+r.conf;
  const parent=r.pid?'s:'+r.conf:'g:'+(r.kind==='group'?path.split('/').slice(0,-1).join('/'):path);
  const item={key,parent,r,children:[]};
  index.set(key,item);
  return item;
 });
 for(const item of entries){
  const parent=index.get(item.parent);
  (parent&&parent!==item?parent.children:roots).push(item);
 }
 // Keep the path to matching workers, even inside a previously folded group.
 function matches(item){
  const r=item.r;
  item.children=item.children.filter(matches);
  if(page==='groups'&&data.batch)item.paths=r.eligible?[r.conf]:item.children.flatMap(c=>c.paths);
  return item.children.length||match(r.group_path,r.conf,r.pid,title(r),r.file?.id,data.members?.get(r.conf)?.configured_group);
 }
 function visit(item,depth){
  const {key,r,children}=item;
  const open=!folded.has(key);
  const toggle=children.length?
   `<button class="tree-toggle" data-action="fold" data-fold="${esc(key)}" aria-expanded="${open}" aria-label="${open?tr('折叠'):tr('展开')} ${esc(title(r))}">${icon('chevron')}</button>`:
   '<span class="tree-spacer"></span>';
  visible.push({r,depth,toggle,paths:item.paths});
  if(open)children.forEach(child=>visit(child,depth+1));
 }
 roots.filter(matches).forEach(root=>visit(root,0));
 for(const item of entries)if(item.children.length)branches.push(item.key);
 return {visible,branches};
}
function resources(){
 const tree=tab==='tree';
 const list=(data.resources||[]).filter(r=>tree||(r.kind===tab&&match(r.group_path,r.conf,r.pid)));
 const order=r=>[r.group_path||'~',r.conf||'',r.pid||''].join('\x01');
 list.sort((a,b)=>order(a)<order(b)?-1:order(a)>order(b)?1:0);
 const {visible,branches}=tree?resourceTree(list):{visible:list.map(r=>({r})),branches:[]};
 const rows=visible.map(({r,depth,toggle})=>{
  const actions=action(tr('详情'),'resource',r)+resourceActions(r);
  const label=cell(title(r),r.kind==='group'?r.group_path:r.conf,r.pid?'process':r.kind==='group'?'stack':'server');
  return [tree?`<div class="tree-row" style="padding-left:${depth*16}px">${toggle}${label}</div>`:label,
   esc(labels[r.kind]),status(labels[r.state]||r.state,r.state==='active'?'':'grey')+quotaStatus(r),fmt(r.proc_total),
   usage(r.cpu_usage_percent,r.cpu_limit_percent),usage(r.memory_current,r.memory_max,true),
   fmt(r.tasks_current)+' / '+fmt(r.tasks_max),fmt(r.oom_kill),actions];
 });
 const controls=branches.length?action(tr('全部展开'),'expand-all',branches)+action(tr('全部折叠'),'fold-all',branches):'';
 return panel(tr('资源用量'),table([tr('对象'),tr('类型'),tr('状态'),tr('进程'),tr('CPU / 上限'),tr('内存 / 上限'),tr('任务 / 上限'),tr('OOM 击杀'),tr('操作')],rows),
  `<div class="tree-tools"><small>${tr("父级用量已包含子级")}</small>${controls}</div>`,rows.length);
}
function policyGuide(){
 const modes=[
  ['timed',tr('适合高峰扩容。到期后自动尝试恢复下层额度。')],
  ['temporary',tr('适合短期测试。仅对当前绑定有效，主进程重启后失效。')],
  ['permanent',tr('适合长期调整。重启后仍生效，仅支持资源组和服务。')]
 ];
 const next=canConfigure()
  ?tr('如果服务显示“未纳管”，先在“资源设置”中设置并应用基础额度。')
  :tr('如果服务显示“未纳管”，请联系全局管理员设置并应用基础额度。');
 return `<div class="policy-guide">
  <h3>${tr('当前没有可见的额度覆盖')}</h3>
  <p>${tr('通过“在线调额”可以直接调整资源组、服务或独立 Worker 的 CPU、内存等上限，无需重启服务。这里仅列出在线调额策略，初次安装时通常为空。请到“资源监控”查看当前上限。')}</p>
  <div class="policy-modes">${modes.map(([mode,text])=>
   `<div><b>${labels[mode]}</b><p>${text}</p></div>`).join('')}</div>
  ${canEdit()?`<h3>${tr('示例：高峰期提高服务的 CPU 上限，持续 30 分钟')}</h3>
   <ol>
    <li>${tr('进入“资源监控”，在已绑定的服务旁点击“在线调额”。')}</li>
    <li>${tr('额度层选择“限时”，有效期填 1800 秒，填写新的 CPU 上限和调整原因，确认后应用。')}</li>
    <li>${tr('回到“额度策略”查看到期时间。如需提前结束，点击“恢复”，只选择“限时”层。')}</li>
   </ol><p>${next}</p>`:
   `<p>${tr('当前账号可查看策略。在线调额和恢复需要管理员或资源管理员权限。')}</p>`}
  <button class="primary" data-page="resources">${tr('前往资源监控')}${icon('arrow')}</button>
 </div>`;
}
function policies(){
 const help=`<button class="link" data-page="help" data-sub="master_web"
  data-anchor="${locale==='en'?'quota-policies':'额度策略'}">${icon('book')}${tr('使用说明')}</button>`;
 if(!Array.isArray(data.policies)){
  return panel(tr('额度覆盖'),`<div class="policy-guide">
   <p>${tr('无法读取额度策略，请检查节点连接和访问权限后重试。')}</p>
   <button data-action="refresh">${icon('refresh')}${tr('重新检测')}</button></div>`,help);
 }
 if(!data.policies.length)return panel(tr('额度覆盖'),policyGuide(),help,0);
 const rows=data.policies.filter(r=>match(...Object.values(r))).map(r=>[
  cell(name(r.target),r.target,'tune'),esc(r.permanent||'—'),esc(r.temporary||'—'),esc(r.timed||'—'),
  r.pending_restore?status(tr('等待安全恢复'),'gold'):prettyTime(r.expires_at),
  action(tr('详情'),'policy',r)+(canEdit()?action(tr('恢复'),'reset',r):'')]);
 const content=rows.length?table([tr('目标'),tr('永久'),tr('临时'),tr('限时'),tr('到期时间'),tr('操作')],rows):
  `<div class="empty">${icon('search')}<b>${tr('暂无匹配记录')}</b>
   <button class="link" data-page="policies">${tr('清除搜索')}</button></div>`;
 return panel(tr('额度覆盖'),content,`<div class="tree-tools"><small>${tr('优先级从高到低为限时、临时、永久、配置')}</small>${help}</div>`,rows.length);
}

const policyLayers=['permanent','temporary','timed'];
function policyValue(key,value){
 if(key==='target'){
  if(value.startsWith('pid:'))return tr('工作进程 · ')+value.slice(4);
  return (value.startsWith('/')?tr('服务'):tr('资源组'))+' · '+value;
 }
 if(key==='expires_at')return Number(value)?prettyTime(value):tr('无');
 if(key==='pending_restore')return Number(value)?tr('是'):tr('否');
 if(key==='memory_oom_group')return value.toLowerCase()==='yes'?tr('已开启'):tr('已关闭');
 if(key==='cpu_percent')return value+'%';
 if(key==='cpu_period_us'||key==='cpu_burst_us')return value+tr(' 微秒');
 if(key.startsWith('memory_'))return value.replace(/^(\d+)([kmg](?:ib)?)?$/i,
  (_,n,u)=>n+' '+(u?u[0].toUpperCase()+'iB':tr('字节')));
 return value;
}
function policyLabel(key){
 if(Object.hasOwn(policyFields,key))return policyFields[key][0];
 if(key==='cpu_percent')return tr('处理器使用上限');
 if(key==='memory_swap_max')return tr('交换空间上限');
 if(key==='memory_oom_group')return tr('整组终止策略');
 return Object.hasOwn(quotaFields,key)?quotaFields[key][0].split(' (')[0].replace('CPU ',locale==='en'?'CPU ':tr('处理器')):key;
}
function policyRow(key,raw,text,layer=''){
 const label=policyLabel(key);
 const scope=layer?policyLabel(layer)+' · ':'';
 return `<dt class="${layer?'policy-item':''}"><span title="${esc(key)}">${esc(label)}</span>
  <button type="button" class="link" data-policy="${esc(key)}" data-layer="${esc(layer)}"
   aria-haspopup="dialog" aria-label="${esc(scope+label)} ${tr("说明")}">${tr("说明")}</button></dt>
  <dd class="mono" data-raw="${esc(raw)}">${esc(text)}</dd>`;
}
function policyDetails(r){
 const rows=[];
 for(const key of Object.keys(policyFields)){
  if(r[key]==null)continue;
  const raw=String(r[key]);
  if(!policyLayers.includes(key)){
   rows.push(policyRow(key,raw,policyValue(key,raw)));
   continue;
  }
  const entries=raw.trim().split(/\s+/).filter(Boolean);
  const empty=key==='permanent'&&r.target.startsWith('pid:')?tr('不适用'):tr('未设置');
  rows.push(policyRow(key,raw,entries.length?countLabel(entries.length,' 项','item'):empty));
  for(const item of entries){
   const pos=item.indexOf('=');
   const k=pos<0?item:item.slice(0,pos),v=pos<0?'':item.slice(pos+1);
   rows.push(policyRow(k,v,policyValue(k,v),key));
  }
 }
 modal(tr('额度策略'),`<p class="sub">${tr("同一参数按限时、临时、永久、原配置的顺序取值。上级资源组的限制仍然有效。")}</p>
  <dl class="stat-fields">${rows.join('')}</dl>`+controls(r));
}
function showPolicyHelp(button){
 const {policy:key,layer}=button.dataset;
 const cell=button.closest('dt').nextElementSibling;
 const raw=cell.dataset.raw;
 const meaning=!layer?policyFields[key][1]:Object.hasOwn(quotaFields,key)?
  quotaHelp[key][0]:tr('当前节点返回的附加额度参数，控制台尚未收录其说明。');
 const scope=layer?policyLabel(layer):tr('额度策略');
 const note=layer?`<p class="sub">${tr("这里显示本层设置值。请在「资源详情」中查看实际生效的额度。")}</p>`:'';
 helpWindow(policyLabel(key)+' · '+scope,`<p>${esc(meaning)}</p>${note}
  <h3>${layer?tr('本层设置值'):tr('当前值')}</h3><p>${esc(cell.textContent)}</p>
  <h3>${tr("接口原始值")}</h3><p><code>${esc(key)} = ${esc(raw||tr('（空）'))}</code></p>`);
}
function alertTable(items,overview=false){
 const rows=items.filter(r=>match(...Object.values(r),labels[r.event],labels[r.metric])).map(r=>[
  status(overview?recordValue('event',r.event):labels[r.event]||r.event,r.event==='recovered'?'':'red'),
  cell(r.pid?(overview?tr('进程编号')+' ':'PID ')+r.pid:r.kind==='group'?r.group:name(r.conf),r.group_path||r.conf,'alarm'),
  esc(overview&&r.metric==='cpu'?tr('处理器'):labels[r.metric]||r.metric),r.event==='oom'?`${tr("触发 ")}${fmt(r.oom_delta)}${tr(" · 击杀 ")}${fmt(r.oom_kill_delta)}`:fmt(r.usage_percent,'%')+' / '+fmt(r.threshold_percent,'%'),
  prettyTime(r.timestamp),action(tr('详情'),'record',r)]);
 const headers=overview?['event','target','metric','threshold','timestamp','alertAction']:
  [tr('状态'),tr('目标'),tr('指标'),tr('用量 / 阈值'),tr('发生时间'),tr('操作')];
 return panel(!overview&&tab==='history'?tr('历史事件'):tr('当前告警'),
  table(headers,rows,tr('暂无告警事件'),overview?overviewHeading:esc),'',rows.length);
}
function migrationHistory(){
 const latest=new Map();
 for(const r of data.audit||[]){
  if(!r.transaction)continue;
  if(!latest.has(r.transaction))latest.set(r.transaction,{...r});
  else if(r.status===102){
   const last=latest.get(r.transaction);
   for(const key of ['target','before','after','request','source','action'])last[key]=r[key];
  }
 }
 const rows=[...latest.values()].filter(r=>match(...Object.values(r))).map(r=>{
  const result=r.msg==='preflight passed'?tr('预检查通过'):r.msg==='committed'?tr('已提交'):
   r.msg?.includes('after interruption')?tr('启动时已恢复'):r.status===102?tr('待核实'):
   r.msg?.startsWith('rolled back')?tr('已回退'):r.msg?.includes('incomplete')?tr('回退不完整'):tr('未提交');
  return [cell(r.transaction,prettyTime(r.timestamp),'audit'),esc(labels[r.action]||r.action),
   esc(r.source),esc(r.before||'—'),esc(r.after||r.target),status(result,r.status===200?'':r.status===102?'grey':'red'),
   action(tr('详情'),'record',r)];
 });
 return panel(tr('迁移事务'),table([tr('事务号'),tr('操作'),tr('来源'),tr('原路径'),tr('目标'),tr('结果'),tr('操作详情')],rows,tr('暂无迁移记录')),
  `<small>${tr("按事务号合并最近的资源审计记录")}</small>`,rows.length);
}
function audit(){
 if(tab==='migration')return migrationHistory();
 const rows=(data.audit||[]).filter(r=>match(...Object.values(r))).map(r=>[
  prettyTime(r.timestamp),esc(r.user||r.source),esc(labels[r.action]||r.action),
  r.transaction?cell(r.target,r.transaction):esc(r.target||'—'),esc(labels[r.mode]||r.mode||'—'),esc(r.reason||'—'),
  status(r.msg==='preflight passed'?tr('预检查通过'):r.status===200?tr('成功'):r.status===102?tr('请求'):r.status+tr(' 失败'),r.status===200?'':r.status===102?'grey':'red'),action(tr('详情'),'record',r)]);
 return panel(tab==='web'?tr('Web 操作记录'):tr('资源变更审计'),table([tr('时间'),tr('来源'),tr('操作'),tr('目标'),tr('模式'),tr('原因'),tr('结果'),tr('详情')],rows),'',rows.length);
}
// The exporter uses cores, ratios and seconds instead of percentages and microseconds.
function metricDefinitions(){
 const definitions={
  active_alerts:[tr('当前超限告警数'),
   tr('当前对象尚未恢复的阈值告警数量。内存不足事件单独记录，不计入此值。')],
  info:[tr('资源标识与绑定状态'),
   tr('样本值固定为 1。请查看标签中的 kind、group、conf、pid 和 state 来识别对象及其绑定状态。')],
  cpu_usage_cores:[tr('处理器用量（核）'),
   tr('最近采样间隔内消耗的处理器时间除以经过时间。1 表示一个逻辑核心，0.5 表示半个核心，多核并行时可大于 1。'),tr('逻辑核心')],
  cpu_limit_cores:[tr('处理器上限（核）'),
   tr('本层允许使用的逻辑核心数。0.8 表示一个核心的 80%。未设置有限上限时不导出该指标，上级限制仍然有效。'),tr('逻辑核心')],
  cpu_throttled_ratio:[tr('处理器限流周期比例'),
   tr('最近采样间隔内发生限流的调度周期数占比。0.2 表示 20% 的周期发生过限流，不能据此推断限流持续时间。'),tr('比例')],
  memory_usage_ratio:[tr('内存用量占比'),
   tr('当前内存用量除以本层内存硬上限。0.8 表示已使用本层额度的 80%。本层没有有限上限时不导出该指标。'),tr('比例')],
  pressure_stall_seconds_total:[tr('资源压力累计停顿时长'),
   tr('按资源和停顿模式累计任务等待时间。resource 指明处理器、内存或读写。mode 为 some 时表示至少一个活跃任务停顿，full 表示全部活跃任务停顿。'),tr('秒')]
 };
 const aliases={
  group_depth:'group_depth',services:'services',direct_services:'direct_services',workers:'proc_total',
  cpu_usage_seconds_total:'cpu_usage_usec',cpu_user_seconds_total:'cpu_user_usec',
  cpu_system_seconds_total:'cpu_system_usec',cpu_periods_total:'cpu_periods',
  cpu_throttled_periods_total:'cpu_throttled_count',cpu_throttled_seconds_total:'cpu_throttled_usec',
  memory_usage_bytes:'memory_current',memory_limit_bytes:'memory_max',memory_high_bytes:'memory_high',
  memory_peak_bytes:'memory_peak',swap_usage_bytes:'memory_swap_current',swap_limit_bytes:'memory_swap_max',
  memory_high_events_total:'memory_high_events',memory_limit_events_total:'memory_max_events',
  oom_events_total:'oom',oom_kills_total:'oom_kill',oom_group_kills_total:'oom_group_kill',
  local_oom_events_total:'local_oom',local_oom_kills_total:'local_oom_kill',
  local_oom_group_kills_total:'local_oom_group_kill',
  tasks:'tasks_current',tasks_limit:'tasks_max',tasks_limit_events_total:'tasks_max_events',
  io_read_bytes_total:'io_read_bytes',io_written_bytes_total:'io_write_bytes',
  io_reads_total:'io_read_ops',io_writes_total:'io_write_ops'
 };
 for(const [suffix,key] of Object.entries(aliases)){
  const [label,description]=statFields[key];
  const unit=suffix.endsWith('_seconds_total')?tr('秒'):/_bytes(_total)?$/.test(suffix)?tr('字节'):'';
  definitions[suffix]=[label,description,unit];
 }
 return new Map(Object.entries(definitions).map(([k,v])=>['acl_master_resource_'+k,v]));
}

function metricHelp({name,label,description,unit,type,value,tags}){
 const counter=type==='counter';
 const typeName=counter?tr('计数器'):type==='gauge'?tr('瞬时值'):type;
 const hint=counter?tr('计数器按时间累计，控制组重建后可能重置。'):
  type==='gauge'?tr('瞬时值反映采集时的状态或最近一个采样间隔的读数。'):'';
 const reading=unit?value+' '+unit:value;
 helpWindow(label+' · Prometheus',`<p>${esc(description)}</p>
  ${hint?`<p class="sub">${esc(hint)}</p>`:''}
  <dl><dt>${tr('采样值')}</dt><dd class="mono">${esc(reading)}</dd>
  ${type?`<dt>${tr('类型')}</dt><dd>${esc(typeName)}</dd>`:''}
  <dt>${tr('原始指标名')}</dt><dd class="mono">${esc(name)}</dd>
  <dt>${tr('标签')}</dt><dd class="mono">${esc(tags||'—')}</dd></dl>`);
}

// Probe the same node only after a failed scrape. Older masters do not
// report the switch, and monitoring-only accounts cannot read main.cf.
async function diagnoseMetrics(next,host,err){
 next.metricsError=err.message;
 if(!user||err.status===403)return;
 const admin=role('admin');
 try{
  const r=await request(admin?'master_config':'list',{},host);
  next.probe=admin?(Array.isArray(r.data)?Object.assign({},...r.data):r.data):{};
 }catch{next.probe=null}
}
function metricGuide(){
 const cfg=data.probe;
 const retry=`<button class="primary" data-action="refresh">${icon('refresh')}${tr('重新检测')}</button>`;
 const guide=(title,content,link='')=>panel(title,`<div class="metric-guide">${content}
  <div class="actions">${link}${retry}</div></div>`);
 if(data.metrics!=null)return guide(tr('指标导出已开启，暂无采样数据'),
  tr('请在资源监控中确认该节点已加载服务或资源组，稍后重新检测。'),
  `<button data-page="resources">${tr('资源监控')}</button>`);
 if(!cfg)return guide(tr('无法读取节点指标'),
  `<p>${tr('请先在节点管理中检查所选节点的连接和访问权限。')}</p>
  <p class="sub">${esc(data.metricsError)}</p>`,
  `<button data-page="nodes">${tr('节点管理')}</button>`);
 const link=role('admin')?`<button data-page="config">${tr('查看主配置')}</button>`:'';
 if(String(cfg.resource_prometheus)==='1')return guide(tr('指标导出已开启，但读取失败'),
  tr('请检查管理地址及代理是否允许 GET /metrics，并查看 acl_master 日志。'),link);
 const title=String(cfg.resource_prometheus)==='0'?tr('此节点尚未开启指标导出'):tr('节点在线，请检查指标导出设置');
 const dir=String(cfg.config_directory||'').replace(/\/+$/,'');
 const standard='/opt/soft/acl-master/conf';
 const path=dir?dir+'/main.cf':standard+'/main.cf';
 const command=!dir||dir===standard?'<pre>sudo sh /opt/soft/acl-master/sh/master.sh reload</pre>':
  `<p>${tr('自定义安装请核对主进程 PID，再向该 acl_master 发送 SIGHUP。')}</p>`;
 return guide(title,`<p>${tr('本页直接读取 acl_master 的实时指标，无需另装 Prometheus。请由管理员在目标节点操作。')}</p>
  <ol>
   <li><b>${tr('编辑主配置文件')}</b>
    <p>${dir?'':tr('标准安装示例')} <code>${esc(path)}</code></p>
    <p>${tr('找到 resource_prometheus，去掉行首的 # 并将值改为 1。没有此项时添加一行，避免重复。')}</p>
    <pre>resource_prometheus = 1</pre></li>
   <li><b>${tr('保存并重载目标实例')}</b>
    <p>${tr('请先核对实例路径。重载会同时读取其他已保存的配置变更。')}</p>${command}</li>
   <li><b>${tr('返回此页，点击「重新检测」')}</b>
    <p>${tr('指标复用现有管理地址，无需开放新端口。')}</p></li>
  </ol>`,link);
}
function metrics(){
 const samples=/^[^#\s]/m.test(data.metrics||'');
 $('search').hidden=!samples;
 if(!samples)return metricGuide();
 const definitions=metricDefinitions(),help=new Map(),types=new Map(),rows=[];
 for(const sample of (data.metrics||'').split(/\r?\n/)){
  if(!sample)continue;
  if(sample.startsWith('#')){
   const meta=sample.match(/^#\s+(HELP|TYPE)\s+(\S+)\s+(.+)$/);
   if(meta)(meta[1]==='HELP'?help:types).set(meta[2],meta[3]);
   continue;
  }
  const parts=sample.match(/^([^\s{]+)(\{.*\})?\s+(\S+)/);
  if(!parts)continue;
  const [,name,tags='',value]=parts;
  const [label,description,unit]=definitions.get(name)||[name,help.get(name)||tr('节点没有提供此指标的说明。')];
  if(!match(sample,label))continue;
  const item={name,tags,value,label,description,unit,type:types.get(name)};
  const link=`<button type="button" class="link" data-action="metric-help" data-index="${refs.push(item)-1}"
   aria-haspopup="dialog" aria-label="${esc(label)} ${tr('说明')}">${tr('说明')}</button>`;
  const heading=`<div class="metric-title"><b>${esc(label)}</b>${link}</div>`+
   (label===name?'':`<small class="metric-key">${esc(name)}</small>`);
  rows.push([heading,esc(value),`<span title="${esc(tags)}">${esc(tags)}</span>`,action(tr('详情'),'record',{sample})]);
 }
 return '<div class="metric-list">'+panel(tr('Prometheus 指标'),table([tr('指标名'),tr('采样值'),tr('标签'),tr('操作')],rows),
  data.metrics?`<button data-action="export">${tr("导出文本")}</button>`:'')+'</div>';
}

function mainConfigDefinitions(){
 return {
  resource_prometheus:[tr('启用指标导出'),tr('设为 1 后可在管理地址通过 GET /metrics 读取指标。')],
  resource_monitor_all:[tr('完整资源监控'),tr('在受管控制组中启用可用的处理器、内存、任务和读写统计。')],
  daemon_directory:[tr('服务程序目录'),tr('服务配置中的 master_command 使用相对路径时，acl_master 从此目录查找可执行程序。绝对路径直接使用。')],
  file_exts:[tr('服务配置文件扩展名'),tr('扫描服务配置目录时，只加载扩展名匹配的文件。多个扩展名可用逗号、分号或空白分隔，开头的点可省略。')],
  log_file:[tr('主进程日志文件'),tr('acl_master 主进程的日志路径。排查服务启动、重载或子进程异常退出问题时，可先查看此文件。')],
  manage_addr:[tr('管理接口地址'),tr('acl_master 接收管理请求的地址，可以是本地套接字路径或网络地址。它与浏览器访问的 master_web 监听地址用途不同。')],
  pid_file:[tr('主进程编号文件'),tr('保存当前 acl_master 主进程编号的文件。管理多个实例时，可结合此文件和管理接口地址核对目标实例。')],
  queue_directory:[tr('运行工作目录'),tr('acl_master 的工作目录，用于存放运行文件和资源额度策略等实例数据。多个实例应各自使用独立的目录。')],
  reload_timeout:[tr('服务重载超时'),tr('主配置中记录的重载反馈等待时间，单位为毫秒。管理请求中的超时参数决定实际等待时间。超时后请核对服务状态。')],
  scan_subdir:[tr('扫描子目录'),tr('启用时，扫描服务配置目录也会查找子目录中的配置文件。关闭时只扫描指定目录的当前层。文件仍须匹配允许的扩展名。')],
  config_directory:[tr('主配置目录'),tr('当前节点加载 main.cf 主配置文件的目录。')],
  service_directory:[tr('服务配置目录'),tr('启动或重载时，acl_master 自动扫描此目录中匹配扩展名的服务配置文件。已自动加载的文件无需再写入服务清单。')],
  service_file:[tr('服务清单文件'),tr('指定额外加载的服务配置文件清单，可用于登记自动扫描目录之外的服务。每行的第一个字段是服务配置文件路径。')],
  service_throttle_time:[tr('故障重试间隔'),tr('服务进程启动失败或异常退出触发暂停时，acl_master 等待指定秒数再尝试创建进程，避免连续失败时频繁拉起。')],
  start_timeout:[tr('服务启动超时'),tr('主配置中记录的启动反馈等待时间，单位为毫秒。实际等待时间由管理请求指定。超时后请先检查进程状态再决定是否重试。')],
  stop_kill:[tr('停止时终止子进程'),tr('设为 true、yes 或 on 时，acl_master 在正常停止时终止受管子进程并执行资源清理。此设置无法在主进程被强制杀死时执行。')]
 };
}
function mainConfigValue(key,value){
 if(value==='')return tr('未设置');
 if(key==='reload_timeout'||key==='start_timeout')return value+' '+tr('毫秒');
 if(key==='service_throttle_time')return value+' '+tr('秒');
 if(['scan_subdir','stop_kill','resource_prometheus','resource_monitor_all'].includes(key)){
  const enabled=/^(1|yes|true|on)$/i.test(value);
  return (enabled?tr('已开启'):tr('已关闭'))+' ('+value+')';
 }
 return value;
}
function mainConfigPanel(config){
 const row=Array.isArray(config)?Object.assign({},...config):config;
 const content=row&&Object.keys(row).length?detailFields(row,'config'):empty(tr('配置不可用'));
 return panel(tr('acl_master 当前配置'),content,`<small>${tr('只读')}</small>`);
}
function render(){
 if(!user||!Object.keys(data).length)return;
 refs=[];
 const host=$('view'),scrolls=Array.from(host.querySelectorAll('.scroll'),x=>x.scrollLeft);
 const focus=document.activeElement.dataset?.fold,checkFocus=document.activeElement.dataset?.pick;
 switch(page){
 case 'overview':host.innerHTML=overview();break;
 case 'services':host.innerHTML=serviceTable(false);break;
 case 'resources':host.innerHTML=resources();break;
 case 'alerts':host.innerHTML=alertTable((tab==='active'?data.alerts:data.history)||[]);break;
 case 'groups':
  host.innerHTML=groupTable();
  host.querySelectorAll('[data-partial]').forEach(input=>input.indeterminate=true);
  break;
 case 'policies':host.innerHTML=policies();break;
 case 'audit':host.innerHTML=audit();break;
 case 'metrics':host.innerHTML=metrics();break;
 case 'nodes':host.innerHTML=nodeTable();break;
 case 'releases':host.innerHTML=releaseTable();break;
 case 'accounts':host.innerHTML=accountTable();break;
 case 'files':host.innerHTML=configTable();break;
 case 'config':host.innerHTML=mainConfigPanel(data.config);break;
 }
 host.querySelectorAll('.scroll').forEach((el,i)=>el.scrollLeft=scrolls[i]||0);
 if(checkFocus)Array.from(host.querySelectorAll('[data-pick]')).find(b=>b.dataset.pick===checkFocus)?.focus({preventScroll:true});
 if(focus)Array.from(host.querySelectorAll('[data-fold]')).find(b=>b.dataset.fold===focus)?.focus({preventScroll:true});
}

$('dialog').oncancel=e=>{if(writing)e.preventDefault()};
const resizeEdges=['n','e','s','w','ne','se','sw','nw'];
function prepareWindow(box){
 box.removeAttribute('style');
 box.classList.remove('positioned','compact-height');
 const content=box.querySelector('.dialog-content');
 const scroll=document.createElement('div');
 scroll.className='modal-scroll';
 content.replaceWith(scroll);
 scroll.append(content);
 const actions=content.querySelector('.actions:not(:empty)');
 if(actions)actions.insertAdjacentHTML('beforebegin','<div class="actions-gap"></div>');
 if(box.querySelector(':scope > [data-edge]'))return;
 for(const edge of resizeEdges){
  const grip=document.createElement('span');
  grip.dataset.edge=edge;
  grip.setAttribute('aria-hidden','true');
  box.append(grip);
 }
}

function windowBounds(){
 return {width:document.documentElement.clientWidth-16,height:window.innerHeight-16};
}
function placeWindow(box,x,y,width,height){
 const bounds=windowBounds();
 width=Math.min(width,bounds.width);
 height=Math.min(height,bounds.height);
 const left=Math.max(8,Math.min(x,bounds.width+8-width));
 const top=Math.max(8,Math.min(y,bounds.height+8-height));
 box.classList.add('positioned');
 box.classList.toggle('compact-height',height<355);
 Object.assign(box.style,{left:left+'px',top:top+'px',width:width+'px',height:height+'px'});
}
function enableWindow(box){
 let drag;
 box.addEventListener('pointerdown',e=>{
  if(drag||e.button!==0||!e.isPrimary||e.target.closest('button'))return;
  const edge=e.target.dataset.edge;
  if(!edge&&!e.target.closest('.modal-header'))return;
  e.preventDefault();
  const rect=box.getBoundingClientRect();
  drag={edge:edge||'',rect,x:e.clientX,y:e.clientY,id:e.pointerId};
  box.setPointerCapture(e.pointerId);
  box.style.cursor=edge?edge+'-resize':'move';
 });
 box.addEventListener('pointermove',e=>{
  if(!drag||drag.id!==e.pointerId)return;
  const {rect,edge}=drag,dx=e.clientX-drag.x,dy=e.clientY-drag.y;
  if(!edge)return placeWindow(box,rect.left+dx,rect.top+dy,rect.width,rect.height);
  const bounds=windowBounds();
  let {left,right,top,bottom}=rect;
  const minW=Math.min(360,rect.width),minH=Math.min(260,rect.height);
  if(edge.includes('w'))left=Math.max(8,Math.min(left+dx,right-minW));
  if(edge.includes('e'))right=Math.min(bounds.width+8,Math.max(right+dx,left+minW));
  if(edge.includes('n'))top=Math.max(8,Math.min(top+dy,bottom-minH));
  if(edge.includes('s'))bottom=Math.min(bounds.height+8,Math.max(bottom+dy,top+minH));
  placeWindow(box,left,top,right-left,bottom-top);
 });
 function stop(){
  if(!drag)return;
  const {id}=drag;
  drag=null;
  box.style.cursor='';
  if(box.hasPointerCapture(id))box.releasePointerCapture(id);
 }
 for(const event of ['pointerup','pointercancel','lostpointercapture','close']){
  box.addEventListener(event,stop);
 }
 window.addEventListener('resize',()=>{
  if(!box.open||!box.classList.contains('positioned'))return;
  stop();
  const r=box.getBoundingClientRect();
  placeWindow(box,r.left,r.top,r.width,r.height);
 });
}
enableWindow($('dialog'));
enableWindow($('confirmation'));
enableWindow($('quota-help'));

function dialogHeading(label,key,id,button){
 const [heading,...rest]=label.split(' · ');
 return `<div class="modal-header">
  <span class="modal-symbol">${icon(key)}</span>
  <h2 id="${id}" ${id==='modal-title'?'tabindex="-1" autofocus':''}>${esc(heading)}${rest.length?'<small title="'+esc(rest.join(' · '))+'">'+esc(rest.join(' · '))+'</small>':''}</h2>
  <button type="button" class="flat" ${button} aria-label="${tr("关闭")}">${icon('close')}</button>
 </div>`;
}
function ask(label,message,accept,danger=true){
 const box=$('confirmation');
 if(writing||box.open)return;
 box.classList.toggle('caution',danger);
 box.innerHTML=dialogHeading(tr('确认')+label,danger?'alarm':'check','confirm-title','id="dismiss"')+
  `<div class="dialog-content"><p id="confirm-message">${esc(message)}</p>
   <div class="actions"><button id="decline" autofocus>${tr("取消")}</button>
   <button id="accept" class="${danger?'danger':'primary'}">${tr("确认")}${esc(label)}</button></div></div>`;
 $('dismiss').onclick=$('decline').onclick=()=>box.close();
 $('accept').onclick=()=>{box.close();accept()};
 prepareWindow(box);
 box.showModal();
}
function modal(label,html){
 generation++;busy=false;
 const box=$('dialog'),body=$('dialog-body');
 body.innerHTML=`<div class="dialog-content">${html}</div>`;
 const danger=body.querySelector('.actions .danger:not([hidden])')&&!body.querySelector('#plan');
 const key=danger?'alarm':body.querySelector('#migration,#membership,#commit-migration,#move-live')?'node':
  body.querySelector('#source,#plan,#draft')?'config':body.querySelector('#account-form,#new-token')?'process':
  body.querySelector('#quota-settings,#mode')?'tune':body.querySelector('#operation')?'server':'audit';
 box.classList.toggle('caution',!!danger);
 body.insertAdjacentHTML('afterbegin',dialogHeading(label,key,'modal-title','data-action="close"'));
 prepareWindow(box);
 if(!box.open)box.showModal();
 else $('modal-title').focus({preventScroll:true});

}
function controls(r){
 return canEdit()?`<div class="actions">${action(tr('恢复额度'),'reset',r,'')+action(tr('调整额度'),'edit',r,'primary')}</div>`:'';
}

function processHeading(label,index){
 return `${esc(label)} <button type="button" class="link" data-process-help="${index}"
  aria-label="${esc(label)} ${tr("说明")}" aria-haspopup="dialog">${tr("说明")}</button>`;
}
function showProcessHelp(button){
 const [label,meaning,key]=processFields[button.dataset.processHelp];
 helpWindow(label+tr(' · 工作进程'),`<p>${esc(meaning)}</p>`+
  (key?`<h3>${tr("接口字段")}</h3><p><code>${esc(key)}</code></p>`:''));
}
function serviceValue(key,value,unit){
 if(key==='start')return Number(value)?prettyTime(value):tr('未提供');
 if(key==='version'&&value==='none')return tr('未设置');
 if(key==='type')return [tr('无监听'),tr('本地套接字'),tr('网络套接字'),tr('命名管道'),tr('套接字（本地或网络）'),tr('数据报套接字')][value]??value;
 if(key.startsWith('check_')&&Object.hasOwn(serviceFields,key))return [true,1,'1','true'].includes(value)?tr('已开启'):tr('已关闭');
 return unit?value+' '+unit:value;
}
function serviceDetails(s){
 const procs=(s.procs||[]).map(p=>[esc(p.pid),prettyTime(p.start),data.resources?.some(r=>r.pid===p.pid)?action(tr('查看资源'),'resource',{kind:'worker',pid:p.pid}):tr('共享服务额度')]);
 const ops=[resourceActions(s.resource||{kind:'service',conf:s.conf})];
 if(s.resource?.state==='active')ops.push(action(tr('资源详情'),'resource',s.resource,''));
 if(role('operator')){
  const commands=s.stopped?['start']:s.is_self?['reload','restart']:['reload','restart','stop',...(role('admin')?['signal','kill']:[])];
  commands.forEach(k=>ops.push(action(labels[k],k,s,['kill','stop'].includes(k)?'warn':'')));
 }
 modal(tr('服务详情 · ')+name(s.conf),detailFields(s,'service')+
  table(processFields.map(([label])=>label),procs,tr('当前没有运行中的工作进程'),processHeading)+`<div class="actions">${ops.join('')}</div>`);
}
// Each entry describes a resource_stat reading, not an editable setting.

function statValue(key,value,unit){
 if(value==='max'&&['tasks_max','cpu_limit_percent'].includes(key))return tr('不限');
 if(key==='kind')return {group:tr('资源组'),service:tr('服务'),worker:tr('工作进程')}[value]||value;
 if(key==='state')return {active:tr('已绑定'),inactive:tr('未激活'),unmanaged:tr('未纳管'),unavailable:tr('不可用')}[value]||value;
 if(key==='override_mode')return labels[value]||value;
 if(key==='expires_at')return prettyTime(value);
 if(key==='memory_oom_group')return Number(value)?tr('已开启'):tr('已关闭');
 if(['runtime_override','pending_restore'].includes(key))return Number(value)?tr('是'):tr('否');
 if(/^memory_(current|max|peak|high|low|min|swap_max|swap_current)$/.test(key))return bytes(value);
 if(unit)return number(value,2)+(unit==='%'?'%':' '+unit);
 return value;
}
function recordDefinitions(){
 return {
  timestamp:[tr('记录时间'),tr('按浏览器本地时间显示事件发生或操作记录的时间。当前告警显示首次确认超限的时间。')],
  kind:[tr('对象类型'),tr('告警针对的资源组、服务或单个工作进程，决定用量和阈值的统计范围。')],
  pid:[tr('进程编号'),tr('事件发生时工作进程的系统编号。进程退出后编号可能被复用，请结合时间和配置路径核对。')],
  group:[tr('资源组名称'),tr('事件涉及的资源组，或服务、工作进程在事件发生时所属的组。')],
  group_path:[tr('资源组路径'),tr('事件发生时从顶层组到目标组的层级路径。迁移后当前路径可能不同。')],
  conf:[tr('服务配置路径'),tr('服务配置文件的完整路径，用于唯一标识服务。工作进程记录显示所属服务的路径。')],
  event:[tr('事件类型'),tr('超限表示连续两次有效采样达到阈值，恢复表示连续两次低于阈值。内存不足事件依据内核计数变化单独记录。')],
  metric:[tr('监控指标'),tr('说明触发事件的资源类型。任务数包括进程和线程，内存不足事件归入内存指标。')],
  usage_percent:[tr('资源使用率'),tr('用量占本层额度的百分比。当前告警显示最近有效采样，历史记录显示确认超限或恢复时的采样。')],
  threshold_percent:[tr('告警阈值'),tr('触发告警的额度使用比例。例如处理器上限为两个逻辑核心，阈值为 80% 时，使用 1.6 个核心即达到阈值。')],
  oom_delta:[tr('内存不足事件增量'),tr('本次采样窗口内新增的内存不足事件数，通常包含下级控制组。发生事件不一定会终止进程。')],
  oom_kill_delta:[tr('内存不足终止进程数'),tr('本次采样窗口内因内存不足被内核终止的进程数量。一次事件可能终止多个进程。')],
  oom_group_kill_delta:[tr('整组终止次数增量'),tr('本次采样窗口内因内存不足发生整组终止的次数，按事件计数。')],
  local_oom_delta:[tr('本层内存不足事件增量'),tr('仅统计当前层新增的内存不足事件，排除下级汇总。原始值为 -1 表示内核未提供可用的本层计数。')],
  transaction:[tr('迁移事务编号'),tr('用于关联同一次迁移的请求、执行结果和异常恢复记录。迁移事务列表按此编号合并显示。')],
  user:[tr('操作账号'),tr('提交此次 Web 操作的登录账号，或执行后台任务使用的账号。')],
  node:[tr('目标节点'),tr('此次操作针对的管理节点标识，可用来区分不同的管理实例。')],
  source:[tr('操作来源'),tr('记录请求来自哪里，例如客户端地址、发布任务或自动恢复流程。')],
  target:[tr('操作目标'),tr('此次操作涉及的对象，例如资源组名、服务配置路径、进程编号或配置文件标识。')],
  action:[tr('操作类型'),tr('记录请求执行的操作。预检查仅验证条件，实际执行结果请核对状态码和结果消息。')],
  mode:[tr('额度调整模式'),tr('永久、临时和限时分别表示不同的额度层。恢复时选择全部会清除所有覆盖层。迁移记录中的永久表示持久化变更。')],
  status:[tr('操作状态码'),tr('102 表示已记录请求，尚不能确认最终结果。200 表示该步骤成功。其他状态请结合结果消息核对。')],
  reason:[tr('操作原因'),tr('操作人填写的原因或系统记录的关联信息。保留原文，便于追溯。')],
  request:[tr('请求内容'),tr('操作提交的参数，例如申请调整的额度或待迁移的服务。请与变更前后的记录对照。')],
  before:[tr('变更前'),tr('操作前记录的控制组额度或原归属路径。控制文件中的内存值通常以字节表示，处理器时间以微秒表示。')],
  after:[tr('变更后'),tr('操作后记录的额度或目标路径。预检查通过不代表已执行迁移，请结合状态码及结果消息判断。')],
  msg:[tr('结果消息'),tr('管理进程返回的原始结果或错误信息。可结合事务编号查看相关的请求和恢复记录。')],
  expires_at:[tr('额度到期时间'),tr('该记录关联的限时额度截止时间，按浏览器本地时间显示。0 表示没有到期时间。恢复操作可能记录原来的截止时间。')],
  sample:[tr('指标样本'),tr('节点返回的原始指标行，包含指标名、可选标签及采样值。')]
 };
}
function recordValue(key,value){
 if(key==='timestamp')return prettyTime(value);
 if(key==='expires_at')return Number(value)?prettyTime(value):tr('无');
 if(key==='local_oom_delta'&&Number(value)===-1)return tr('不可用');
 if(key==='usage_percent'||key==='threshold_percent')return fmt(value,'%');
 if(key==='kind')return statValue(key,value);
 if(key==='event'&&value==='oom')return tr('内存不足');
 if(['action','event','mode','metric'].includes(key)&&Object.hasOwn(labels,value))return labels[value];
 return value;
}


function detailSchema(kind){
 if(kind==='config')return [mainConfigDefinitions(),mainConfigValue,tr('主配置')];
 if(kind==='record')return [recordFields,recordValue,tr('记录详情')];
 if(kind==='service')return [serviceFields,serviceValue,tr('服务详情')];
 return [statFields,statValue,tr('资源详情')];
}
function detailFields(row,kind='resource'){
 const [definitions,format]=detailSchema(kind);
 const items=Object.entries(row).filter(([k,v])=>k!=='base_fields'&&v!=null&&(kind==='config'||v!=='')&&typeof v!=='object'&&
  (kind!=='service'||!['managed','stopped','is_self','env','notify_addr','notify_recipients'].includes(k)));
 return `<dl class="stat-fields" data-detail="${kind}">`+items.map(([key,value])=>{
  const [label,,unit]=Object.hasOwn(definitions,key)?definitions[key]:[key];
  return `<dt><span title="${esc(key)}">${esc(label)}</span>
   <button class="link" type="button" data-stat="${esc(key)}" aria-haspopup="dialog"
    aria-label="${esc(label)} ${tr("说明")}">${tr("说明")}</button></dt>
   <dd class="mono" data-raw="${esc(value)}">${esc(format(key,value,unit))}</dd>`;
 }).join('')+'</dl>';
}
function showStatHelp(button){
 const key=button.dataset.stat;
 const [definitions,,title]=detailSchema(button.closest('dl').dataset.detail);
 const [label,meaning,unit]=Object.hasOwn(definitions,key)?definitions[key]:[key,tr('此字段由当前节点返回，控制台尚未收录其说明。')];
 const cell=button.closest('dt').nextElementSibling;
 const raw=cell.dataset.raw;
 const hint=unit===tr('微秒')?tr('1000000 微秒等于 1 秒。'):
  cell.textContent===tr('不限')&&raw==='max'?tr('本层未设置此限制，仍可能受到上级限制。'):'';
 helpWindow(label+' · '+title,`<p>${esc(meaning)}</p>
  ${hint?'<p class="sub">'+esc(hint)+'</p>':''}
  <h3>${tr("当前值")}</h3><p>${esc(cell.textContent)}</p>
  <h3>${tr("接口原始值")}</h3><p><code>${esc(key)} = ${esc(raw)}</code></p>`);
}

async function resourceDetails(s){
 const id=identity(s);
 modal(tr('资源详情'),empty(tr('读取中…'),'refresh'));
 const epoch=generation;
 try{
  const result=await request('resource_stat',target(id));
  if(!$('dialog').open||epoch!==generation)return;
  const r=result.data?.find(v=>identity(v)===id);
  if(!r)throw Error(tr('资源已退出'));
  modal(tr('资源详情 · ')+title(r),`<p class="sub">${esc(id)}</p>`+quotaStatus(r)+comparisonTable(r)+detailFields(r)+`<div class="actions">${resourceActions(r)}${canEdit()&&r.state==='active'?action(tr('恢复额度'),'reset',r):''}</div>`);
 }catch(e){if($('dialog').open&&epoch===generation)modal(tr('资源详情'),empty(e.message))}
}

function editor(r,reset){
 const id=identity(r), modes=['temporary',...(!id.startsWith('pid:')?['permanent']:[]),'timed'];
 if(reset)modes.unshift('all');
 const scope=id.startsWith('pid:')?'worker':id.startsWith('/')?'service':'group';
 const tip=reset?tr('删除所选层的额度覆盖，恢复下层有效值。')+(scope==='worker'?'':tr('选择全部将清除永久设置。')):
  tr('只填写要修改的字段。100% 表示一个 CPU 核心。')+
  (scope==='worker'?tr('当前 worker 退出后调整失效。'):tr('永久修改跨重启生效。'))+tr('限时修改到期后尝试恢复。');
 const inputs=Object.entries(quotaFields).map(([k,[label,hint]])=>
  quotaField(k,label,`<input id="quota-${k}" name="${k}" placeholder="${tr("例如 ")}${hint}" maxlength="40">`));
 const modeOptions=modes.map(m=>`<option value="${m}">${labels[m]}</option>`).join('');
 modal(reset?tr('恢复资源额度'):tr('调整资源额度'),`<form id="operation" data-scope="${scope}" data-reset="${reset?'yes':'no'}">
  <p>${tr("节点 ")}<b>${esc(node)}</b> &nbsp; / &nbsp; <code>${esc(id)}</code></p>
  <p class="sub">${tip}</p>
  <div class="grid">
   ${quotaField('mode',tr('额度层'),`<select id="mode" name="mode">${modeOptions}</select>`,'mode')}
   ${reset?'':`<div id="ttl-label" hidden>${quotaField('ttl',tr('有效期（秒）'),
    '<input id="quota-ttl" type="number" min="1" max="31536000" name="ttl" value="3600" disabled>')}</div>`}
  </div>
  ${reset?'':`<div class="grid">${inputs.slice(0,6).join('')}</div><details><summary>${tr("高级参数")}</summary><div class="grid">${inputs.slice(6).join('')}</div></details>`}
  ${reasonAndButtons(reset?tr('确认恢复'):tr('应用调整'),reset,true)}
 </form>`);
 if(!reset)$('mode').onchange=()=>{
  const timed=$('mode').value==='timed',input=$('operation').elements.ttl;
  $('ttl-label').hidden=!timed;input.disabled=!timed;input.required=timed;
 };
 bindOperation(values=>{
  const payload={...target(id),mode:values.mode,reason:values.reason};
  if(!reset){
   payload.limits=Object.fromEntries(Object.entries(values).filter(([k,v])=>Object.hasOwn(quotaFields,k)&&v));
   if(!Object.keys(payload.limits).length)throw Error(tr('请至少填写一项额度'));
   if(values.ttl)payload.ttl=Number(values.ttl);
  }
  return request(reset?'resource_reset':'resource_set',payload);
 });
}
function reasonAndButtons(button,danger,quota=false){
 const input=`<input id="quota-reason" name="reason" maxlength="64" placeholder="${tr("可选，写入审计记录")}">`;
 return `${quota?quotaField('reason',tr('操作原因'),input):serviceInput('reason','quota-reason',input)}
  <div role="alert" class="alert-text" id="op-error"></div>
  <div class="actions"><button type="button" data-action="close">${tr("取消")}</button>
  <button type="submit" class="${danger?'danger':'primary'}">${button}</button></div>`;
}
function bindOperation(fn){
 $('operation').onsubmit=async e=>{
  e.preventDefault();
  const form=e.target,submit=form.querySelector('[type=submit]');
  if(writing)return;
  const values=Object.fromEntries([...new FormData(form)].map(([k,v])=>[k,v.trim()]));
  writing=submit.disabled=true;
  try{
   await fn(values);
   if(!user)return;
   $('dialog').close();toast(tr('操作已提交，正在刷新节点状态'));refresh();
  }catch(err){
   if($('op-error'))$('op-error').textContent=err.message;
  }finally{writing=submit.disabled=false}
 };
}
function confirmService(op,r){
 const label=labels[op];
 const tip={start:tr('将按节点上的原配置启动该服务。'),reload:tr('将通知服务进程重新加载配置。'),restart:tr('现有进程会被替换，可能短暂中断请求。'),stop:tr('将停止服务并移出运行列表。'),kill:tr('将强制停止此服务，未完成的请求可能丢失。'),signal:tr('信号将发送给该服务的所有子进程。')}[op];
 const warning=!r.managed&&['stop','kill'].includes(op)?`<p class="warn">${tr("该服务未列入 Web 启动目录，停止后须由管理员登记才能从网页启动。")}</p>`:'';
 modal(tr('确认')+label,`<form id="operation"><p>${esc(node)} / <code>${esc(r.conf)}</code></p><p>${tip}</p>${warning}
 ${op==='signal'?serviceSignal():''}
 ${reasonAndButtons(tr('确认')+label,['kill','stop','signal'].includes(op))}</form>`);
 bindOperation(values=>request(op,{path:r.conf,...values}));
}
document.addEventListener('click',e=>{
 const b=e.target.closest('[data-action],[data-page],[data-tab]');
 if(!b||b.disabled)return;
 if(b.dataset.page)return go(b.dataset.page,b.dataset.sub,b.dataset.anchor);
 if(b.dataset.tab)return go(page,b.dataset.tab);
 const k=b.dataset.action,r=refs[b.dataset.index];
 switch(k){
 case 'fold':{
  const folded=foldedResources(),key=b.dataset.fold;
  if(!folded.delete(key))folded.add(key);
  render();break;
 }
 case 'expand-all':case 'fold-all':{
  const folded=foldedResources();
  folded.clear();
  if(k==='fold-all')r.forEach(key=>folded.add(key));
  render();break;
 }
 case 'menu':$('shell').classList.toggle('open');break;
 case 'reveal':
  $('token').type=$('token').type==='password'?'text':'password';
  revealLabel();break;
 case 'logout':logout();break;
 case 'refresh':refresh();break;
 case 'close':if(!writing)$('dialog').close();break;
 case 'node':changeNode(r.id);break;
 case 'detail':serviceDetails(r);break;
 case 'resource':resourceDetails(r);break;
 case 'quota':openQuota(r);break;
 case 'apply-quota':applyQuota(r);break;
 case 'new-group':case 'edit-group':groupForm(r);break;
 case 'delete-group':groupDelete(r);break;
 case 'apply-groups':applyGroups();break;
 case 'move-tree':migrationForm(r);break;
 case 'move-many':migrationForm();break;
 case 'clear-picks':pickedServices.clear();render();break;
 case 'assign-group':assignGroup(r);break;
 case 'apply-member':applyMembership(r);break;
 case 'edit':case 'reset':editor(r,k==='reset');break;
 case 'policy':policyDetails(r);break;
 case 'metric-help':metricHelp(r);break;
 case 'record':modal(tr('记录详情'),detailFields(r,'record'));break;
 case 'file':openFile(r);break;
 case 'draft':draftForm();break;
 case 'plan':planDetail(r.id);break;
 case 'recover':ask(tr('恢复事务'),tr('将检查未完成的事务，并尝试恢复原配置及运行状态。'),()=>planAction('recover',{}));break;
 case 'create':case 'update':case 'rotate':case 'delete':accountForm(k,r);break;
 case 'export':{
  const link=document.createElement('a');
  link.href=URL.createObjectURL(new Blob([data.metrics],{type:'text/plain'}));
  link.download=node+'.prom';link.click();setTimeout(()=>URL.revokeObjectURL(link.href),3000);break;
 }
 default:confirmService(k,r);
 }
});

function nodeDefinitions(){
 return {
  id:[tr('节点标识'),tr('访问文件中登记的节点名称，用于区分不同的管理实例。这里只列出当前账号获准访问的节点。标识不一定是主机名或网络地址。')],
  connection:[tr('连接状态'),tr('在线表示最近一次服务列表查询成功，不代表所有服务都正常。查询失败可能是连接超时、节点不可用或账号权限不足。请查看节点标识下方的错误信息。')],
  services:[tr('可见服务数'),tr('本次查询返回的服务数量，包含当前没有工作进程的服务。资源组权限受限时只统计授权范围内的服务。0 表示没有可见服务，横线表示未取得数据。')],
  workers:[tr('工作进程数'),tr('当前账号可见的各服务工作进程数之和，包括空闲和忙碌的进程。主进程和工作进程内的线程不单独计入。横线表示未取得数据。')],
  action:[tr('操作'),tr('点击「进入节点」切换到该节点的运行概览。后续服务查询和管理操作将针对选中的节点。切换本身不会重启服务或修改配置。')]
 };
}
function nodeTable(){
 const fields=nodeDefinitions();
 function workerCount(services){
  if(!services||services.some(s=>s.proc_total==null))return '—';
  const total=services.reduce((sum,s)=>sum+Number(s.proc_total),0);
  return Number.isFinite(total)?fmt(total):'—';
 }
 const rows=(data.nodes||[]).map(n=>[
  cell(n.id,n.error?apiMessage(n.error):tr('服务管理进程（acl_master）'),'node'),
  status(n.error?tr('查询失败'):tr('在线'),n.error?'red':''),
  fmt(n.services?.length),workerCount(n.services),
  action(tr('进入节点'),'node',n)
 ]);
 const heading=key=>{
  const [label]=fields[key];
  return `${esc(label)} <button type="button" class="link node-help" data-node-help="${key}"
   aria-haspopup="dialog" aria-label="${esc(label)} ${tr('说明')}">${tr('说明')}</button>`;
 };
 return panel(tr('已授权节点'),table(Object.keys(fields),rows,undefined,heading));
}

function accountDefinitions(){
 return {
  name:[tr('账号'),tr('本机管理用户的唯一名称。可使用英文字母、数字、下划线、点和短横线，最长 128 个字符。创建后不能在修改权限时改名。')],
  roles:[tr('角色'),tr('至少选择一个角色。多个角色的权限合并生效，访问范围仍受节点和资源组限制。点击各角色旁的说明查看具体权限。')],
  nodes:[tr('节点范围'),tr('填写已登记的节点标识，多个标识用英文逗号分隔且不能重复。单独填写 * 表示全部节点。此项限制可访问的节点，不会创建新节点。')],
  groups:[tr('资源组范围'),tr('填写组名而非层级路径，多个组名用英文逗号分隔。授权父组包含下级组。单独填写 * 表示全部资源组，指定组名时无法访问未纳管服务。')],
  actions:[tr('操作'),tr('全局管理员可管理其他账号，不能在此修改自己的账号。含发布审批员角色的账号由访问文件维护。修改权限保留原令牌，轮换令牌会使原令牌失效，删除账号会撤销访问。')],
  token:[tr('新令牌'),tr('新建账号或轮换后只显示一次。请妥善保存并通过安全渠道交给对应用户。关闭后无法在用户列表中找回，遗失时需要重新轮换。')],
  rotate:[tr('轮换令牌'),tr('为当前选定的账号生成新令牌，保留角色和访问范围。原令牌立即失效，使用它的客户端需要更新。')],
  delete:[tr('删除用户'),tr('从本机访问文件中移除此账号并撤销令牌。此操作不会删除受管服务或资源组。')],
  admin:[roleNames.admin,tr('在授权范围内拥有各角色权限，包括发送信号和强制停止。查看主配置需要全部资源组权限。管理用户、配置、资源组及执行发布还要求节点范围和资源组范围均为 *。')],
  viewer:[roleNames.viewer,tr('可查看授权范围内的服务、进程和资源用量。单独授予此角色不含告警、审计和变更权限。')],
  monitor:[roleNames.monitor,tr('可查看服务、资源用量、告警和额度策略。资源组范围为 * 时还可查看 Prometheus 指标。')],
  operator:[roleNames.operator,tr('可查看服务、资源、告警和额度策略，并启动、停止、重启或重载服务。强制停止和发送信号需要管理员权限。')],
  resource_admin:[roleNames.resource_admin,tr('可查看资源、告警和额度策略，并在线调整或恢复额度。创建资源组和迁移服务需要全局管理员权限。')],
  auditor:[roleNames.auditor,tr('可查看服务、资源、告警和额度策略。查看操作审计还要求资源组范围为 *，因为记录可能涉及整个节点。')],
  reviewer:[tr('发布审批员'),tr('节点和资源组范围均为 * 时，可查看发布单并按审批策略审核他人提交的变更。不能审批自己的发布单。此角色通过访问文件配置。')],
  config_agent:[tr('节点配置代理'),tr('用于节点间配置请求，需在访问文件中单独配置，限定一个节点且资源组范围为 *。不能用于用户管理或普通服务操作。')],
  unknown:[tr('自定义角色'),tr('此角色未收录在当前界面中。请核对访问文件和对应版本的授权规则。')]
 };
}
function accountRole(key){
 return Object.hasOwn(roleNames,key)||key==='config_agent'||key==='reviewer'?key:'unknown';
}
function roleText(roles){
 return roles.split(',').map(k=>accountFields[accountRole(k)][0]).join(' · ');
}
function accountHelp(key){
 const label=accountFields[key][0];
 return `<button type="button" class="link account-help" data-account-help="${key}"
  aria-label="${esc(label)} ${tr('说明')}" aria-haspopup="dialog">${tr('说明')}</button>`;
}
function accountHeading(key){
 return `<span class="account-heading">${esc(accountFields[key][0])} ${accountHelp(key)}</span>`;
}
function accountInput(key,id,input){
 return `<div class="account-input"><div class="account-heading">
  <label for="${id}">${esc(accountFields[key][0])}</label>${accountHelp(key)}</div>${input}</div>`;
}
function accountRoles(roles){
 return '<div class="account-roles">'+roles.split(',').map(k=>{
  const key=accountRole(k);
  return accountHeading(key)+(key==='unknown'?`<small>${esc(k)}</small>`:'');
 }).join('')+'</div>';
}
document.addEventListener('click',e=>{
 const button=e.target.closest('[data-account-help]');
 if(!button)return;
 const [label,meaning]=accountFields[button.dataset.accountHelp];
 helpWindow(label+' · '+tr('用户与权限'),`<p>${esc(meaning)}</p>`);
});
function accountTable(){
 const people=data.accounts||[];
 const rows=people.filter(r=>match(r.name,r.roles,roleText(r.roles),r.groups,r.nodes)).map(r=>[
  cell(r.name,r.name===user.name?tr('当前账号'):'','process'),
  accountRoles(r.roles),
  esc(r.nodes==='*'?tr('全部节点'):r.nodes),esc(r.groups==='*'?tr('全部资源组'):r.groups),
  r.name===user.name?status(tr('已登录')):r.roles.split(',').includes('reviewer')?status(tr('文件维护'),'grey'):action(tr('修改权限'),'update',r)+action(tr('换令牌'),'rotate',r)+action(tr('删除'),'delete',r,'link warn')
 ]);
 return panel(tr('全局用户'),table(['name','roles','nodes','groups','actions'],rows,undefined,accountHeading),
  people.length?action(tr('新建用户'),'create',{revision:people[0].revision},'primary'):'',people.length);
}

$('dialog').addEventListener('close',()=>{
 if(!$('dialog').open){
  if($('dialog').contains($('toast')))document.body.append($('toast'));
  $('dialog-body').replaceChildren();
 }
});
async function adminWrite(cmd,payload){
 if(writing)return;
 writing=true;
 const buttons=[...$('dialog').querySelectorAll('button')];
 buttons.forEach(b=>b.disabled=true);
 try{
  const result=await request(cmd,payload);
  if(cmd==='group_batch_move')pickedServices.clear();
  if(result.token){
   modal(tr('请保存新令牌'),`<p>${tr("用户 ")}<b>${esc(payload.id)}</b>${tr(" 的令牌仅显示一次，请通过安全渠道交付。")}</p>
    ${accountHeading('token')}
    <textarea readonly id="new-token" rows="3" aria-label="${tr("新令牌")}"></textarea>
    <div class="actions"><button class="primary" data-action="close">${tr("已保存")}</button></div>`);
   $('new-token').value=result.token;
   $('new-token').select();
   $('dialog').addEventListener('close',()=>{if(user)refresh()},{once:true});
  }else{
   $('dialog').close();
   toast(result.msg||(cmd.startsWith('user_')?tr('账号变更已生效'):cmd==='config_backup'?tr('已备份当前版本'):tr('已写入配置并备份原文件，请按需重载或重启')));
   refresh();
  }
 }catch(e){
  if($('admin-error'))$('admin-error').textContent=e.message;
  if(['config_publish','resource_config_apply'].includes(cmd)&&(!e.status||[424,503,502].includes(e.status))){
   modal(tr('请核对发布结果'), '<p>'+esc(e.message)+`</p><p class="sub">${tr("请重新读取最新配置和服务状态，避免重复提交。")}</p><button data-action="close">${tr("关闭")}</button>`);
  }
 }finally{writing=false;buttons.forEach(b=>b.disabled=false)}
}

function accountForm(op,r){
 const cmd='user_'+op,edit=op==='create'||op==='update';
 const checks=Object.entries(roleNames).map(([k,v])=>`<div class="account-choice">
  <label><input type="checkbox" name="roles" value="${k}"
   ${(r.roles||'viewer').split(',').includes(k)?'checked':''}>${esc(v)}</label>${accountHelp(k)}</div>`).join('');
 const identity=op==='create'?accountInput('name','account-name',
  '<input id="account-name" name="id" required maxlength="128" pattern="[A-Za-z0-9_.\\-]+">'):
  `<div class="account-summary"><div>${accountHeading('name')}<strong>${esc(r.name)}</strong></div>
   <div>${accountHeading('roles')}${accountRoles(r.roles)}</div></div>`;
 modal(labels[cmd],`<form id="account-form">
  ${identity}
  ${edit?`<fieldset><legend>${tr("角色（可多选）")} ${accountHelp('roles')}</legend>${checks}</fieldset>
   <div class="grid">
    ${accountInput('nodes','account-nodes',`<input id="account-nodes" name="nodes" required value="${esc(r.nodes||node)}">`)}
    ${accountInput('groups','account-groups',`<input id="account-groups" name="groups" required value="${esc(r.groups||'*')}">`)}
   </div>
   <p class="sub">${tr("多个名称用英文逗号分隔，* 表示全部。授权父组包含下级。可用节点为 ")}${esc(user.data.map(n=>n.id).join(locale==='en'?', ':'、'))}${locale==='en'?'.':'。'}</p>
   <p class="warn" id="admin-warning">${tr("同时拥有全部节点和全部资源组的管理员可编辑配置、管理所有用户。")}</p>`:
   `<p class="warn">${accountHeading(op)} ${op==='rotate'?tr('原令牌将立即失效，请及时交付新令牌。'):tr('删除后该用户将立即失去访问权限。')}</p>`}
  <div role="alert" id="admin-error" class="alert-text"></div>
  <div class="actions"><button type="button" data-action="close">${tr("取消")}</button>
  <button class="${edit?'primary':'danger'}">${tr("确认")}${labels[cmd]}</button></div></form>`);
 $('account-form').onsubmit=e=>{
  e.preventDefault();
  const form=new FormData(e.target);
  const payload={id:r.name||form.get('id'),revision:r.revision};
  if(edit){
   payload.roles=form.getAll('roles').join(',');
   if(!payload.roles){$('admin-error').textContent=tr('请至少选择一个角色');return}
   for(const k of ['groups','nodes'])payload[k]=form.get(k).split(',').map(v=>v.trim()).join(',');
  }
  adminWrite(cmd,payload);
 };
}

function membership(file){
 const m=data.members?.get(file?.path);
 return m&&m.id===file.id&&!file.remote?m:null;
}
function groupName(id){
 return data.groups?.find(g=>g.id===id)?.lineage||id||tr('未分组');
}
function membershipText(m){
 if(!m)return '';
 const configured=esc(groupName(m.configured_group)),active=esc(groupName(m.active_group));
 return `<div class="membership-state"><span>${tr('实际所属组')} · <b>${active}</b></span>
  <span>${tr('配置所属组')} · ${configured} ${m.pending?status(tr('待生效'),'gold'):''}</span>${data.liveConfig&&m.quota_pending?status(tr('资源额度待生效'),'gold'):''}</div>`;
}
function applyButton(m){
 if(data.liveConfig)return quotaApplyAction(m);
 return m?.can_move&&m.pending?action(tr('立即生效'),'apply-member',m):'';
}
async function applyMembership(m){
 modal(tr('立即生效'),empty(tr('读取服务配置…'),'refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:m.id});
  if(epoch!==generation||!$('dialog').open)return;
  if(doc.revision!==m.revision||doc.remote||doc.approval)throw Error(tr('文件已更新，请重新打开'));
  await confirmMove(m,doc,m.configured_group,doc.content,$('dialog-body'));
 }catch(err){if(epoch===generation&&$('dialog').open)modal(tr('立即生效'),empty(err.message))}
}
async function confirmMove(m,doc,id,content,origin){
 const payload={id:m.id,revision:doc.revision,group:id||'-'};
 const epoch=generation;
 if(!m.can_move||id===m.active_group)throw Error(tr('配置中的所属组没有变化'));
 await request('group_move_check',payload);
 if(!origin.isConnected||epoch!==generation||!$('dialog').open)return;
 const saved=doc.content===content;
 modal(tr('确认在线迁移 · ')+m.id,`<p>${esc(groupName(m.active_group))} → ${esc(groupName(id))}</p>
  <p class="sub">${tr('预检查通过。迁移时会再次核实进程和目标额度。原组内存记账可能延迟释放。')}</p>
  ${saved?esc(tr('按已保存的资源组配置迁移，其他参数不变。')):diffText(doc.content,content)}
  <div id="admin-error" class="alert-text"></div>
  <div class="actions file-actions"><button data-action="close">${tr('取消')}</button>
  <button id="move-live" class="primary">${saved?tr('立即生效'):tr('在线迁移并保存')}</button></div>`);
 $('move-live').onclick=()=>adminWrite('group_service_move',payload);
}
function configTable(){
 const rows=(data.files||[]).filter(f=>f.id&&match(f.id,f.path,membership(f)?.configured_group,membership(f)?.active_group)).map(f=>[
  cell(f.id,(f.remote?tr('远端 · '):tr('本机 · '))+node,'config'),esc(f.path)+membershipText(membership(f)),f.publish?status(f.publish===2?tr('节点发布程序'):tr('重启服务')):status(tr('仅保存'),'grey'),action(tr('编辑与版本'),'file',f)+applyButton(membership(f))
 ]);
 return panel(tr('配置文件'),table([tr('标识'),tr('节点文件路径'),tr('发布策略'),tr('操作')],rows,
  keyword?tr('没有匹配的配置'):tr('未发现可管理的配置，请检查节点的本机管理套接字')),basket.length?action(tr('待提交 · ')+basket.length,'draft',{},'primary'):`<small>${tr("预览差异后可加入发布单")}</small>`,rows.length);
}

// Bound the LCS matrix for unusually long files. Always show the full changed block.
function diffText(before,after,fields=null){
 if(before===after)return empty(tr('两个版本内容相同'),'check');
 const a=before.split('\n'),b=after.split('\n');
 let start=0,x=a.length,y=b.length;
 while(start<x&&start<y&&a[start]===b[start])start++;
 while(x>start&&y>start&&a[x-1]===b[y-1]){x--;y--}
 const width=y-start+1,size=width*(x-start+1);
 const lcs=size<=2000000?new Uint32Array(size):null;
 const at=(i,j)=>(i-start)*width+j-start;
 if(lcs)for(let i=x-1;i>=start;i--)for(let j=y-1;j>=start;j--){
  lcs[at(i,j)]=a[i]===b[j]?1+lcs[at(i+1,j+1)]:Math.max(lcs[at(i+1,j)],lcs[at(i,j+1)]);
 }
 let i=start,j=start,added=0,removed=0;
 const lines=[];
 function line(kind,num,text){
  lines.push(`<span class="${kind}">${fields?releaseDiffLabel(fields,text,num+1):''}${String(num+1).padStart(5)} ${kind==='del'?'−':kind==='add'?'+':' '} ${esc(text.replace(/\r$/,'␍'))}</span>`);
 }
 while(i<x||j<y){
  if(i<x&&j<y&&a[i]===b[j]){line('same',i,a[i]);i++;j++}
  else if(i<x&&(j===y||!lcs||lcs[at(i+1,j)]>=lcs[at(i,j+1)])){line('del',i,a[i]);removed++;i++}
  else{line('add',j,b[j]);added++;j++}
 }
 return `<p>${tr("当前文件 → 待写入版本　新增 ")}${added}${tr(" 行，删除 ")}${removed}${tr(" 行")}</p><pre class="diff">${lines.join('')}</pre>`;
}

async function openFile(file){
 modal(file.id,empty(tr('读取配置与历史版本…'),'refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  fileEditor(file,doc);
 }catch(e){if(epoch===generation&&$('dialog').open)modal(file.id,empty(e.message))}
}

function fileDefinitions(){
 const fields={
  ...mainConfigDefinitions(),
  default_process_limit:[tr('默认进程上限'),tr('服务未单独指定上限时使用的进程数限制。')],
  owner_user:[tr('属主用户'),tr('指定实例的属主账号，需核对运行目录的访问权限。')],
  owner_group:[tr('属主用户组'),tr('指定实例所属用户组，用于核对文件和目录权限。')],
  waiting_on_stop:[tr('停止时等待子进程'),tr('控制主进程停止时是否等待子进程退出。')],
  process_name:[tr('主进程名称'),tr('用于在进程列表中识别管理进程。')],
  resource_group_directory:[tr('资源组配置目录'),tr('加载资源组定义的目录，应与服务扫描目录分开。')],
  resource_cgroup_root:[tr('控制组根目录'),tr('指定 Linux cgroup v2 的根路径，用于创建受管控制组。')],
  resource_orphan_policy:[tr('遗留进程处理策略'),tr('启动时如何处理上次运行遗留的进程。默认 refuse 会拒绝接管。')],
  resource_orphan_timeout:[tr('遗留进程退出超时'),tr('启动清理时等待遗留进程退出的秒数。')],
  resource_cleanup_interval:[tr('资源清理间隔'),tr('定期清理闲置控制组的时间间隔，单位为秒。')],
  resource_monitor_all:[tr('完整资源监控'),tr('在受管控制组中启用可用的处理器、内存、任务和读写统计。')],
  resource_history_limit:[tr('告警历史条数上限'),tr('限制保留的告警历史记录数量，范围为 1 到 10000。')],
  resource_history_ttl:[tr('告警历史保存期限'),tr('默认按秒计算，可加 s、m、h 或 d。设为 0 表示不按时间过期。')],
  resource_prometheus:[tr('启用指标导出'),tr('设为 1 后可在管理地址通过 GET /metrics 读取指标。')],
  master_resource_scope:[tr('资源额度作用范围'),tr('process 模式将基础额度应用到每个工作进程。服务总额度模式下可另设工作进程额度。')],
  master_disable:[tr('禁用服务'),tr('启用此开关后，管理进程不再启动该服务。')],
  master_service:[tr('服务监听地址'),tr('指定监听的网络地址、本地套接字或服务标识，格式取决于服务类型。')],
  master_stop_kill:[tr('停止时发送终止信号'),tr('停止服务时向子进程发送 SIGTERM，通知其退出。')],
  master_stop_wait:[tr('等待服务退出'),tr('配合 master_stop_kill 使用，决定发送终止信号后是否等待退出。')],
  master_reuseport:[tr('端口复用'),tr('在支持 SO_REUSEPORT 的系统上允许多个监听套接字共享端口。')],
  master_reuseport_listen:[tr('主进程参与监听'),tr('开启端口复用时，指定主进程是否也监听该地址，用于兼容旧版服务。')],
  master_nonblock:[tr('非阻塞监听'),tr('指定监听套接字是否使用非阻塞模式，避免接收连接时阻塞。')],
  master_fastopen:[tr('快速建立连接'),tr('在系统支持时启用 TCP Fast Open，减少建立连接时的等待。')],
  master_private:[tr('私有套接字'),tr('决定本地套接字放在私有目录还是公共目录。')],
  master_unpriv:[tr('降低运行权限'),tr('指定是否以非特权身份运行服务，需确保仍可访问所需文件。')],
  master_chroot:[tr('隔离根目录'),tr('控制是否用 chroot 限制服务可见的文件系统范围。')],
  master_wakeup:[tr('定时唤醒间隔'),tr('触发型服务两次唤醒之间的秒数，短横线表示不定时唤醒。')],
  master_log:[tr('服务日志文件'),tr('记录服务运行日志的文件路径，用于排查启动和请求处理问题。')],
  master_args:[tr('启动参数'),tr('传给服务进程的启动选项，需与服务程序支持的参数一致。')],
  master_env:[tr('服务环境变量'),tr('通过 SERVICE_ENV 向服务进程传递环境设置。')],
  master_notify_addr:[tr('异常通知地址'),tr('服务进程异常退出时接收通知的监控服务地址。')],
  master_notify_recipients:[tr('通知收件人'),tr('指定进程异常通知的邮件接收者。')],
  master_parent_death_signal:[tr('父进程退出信号'),tr('管理进程退出后向子进程发送 TERM 或 KILL。none 表示不发送。')],
  master_check_limit:[tr('资源限制检查（旧拼写）'),tr('当前管理进程读取 master_check_limits，请核对配置键名。')],
  web_access_file:[tr('访问控制文件'),tr('指定管理界面读取账号、权限及节点设置的文件。请限制该文件的访问权限。')],
  guard_manager:[tr('监控管理端地址'),tr('指定监控服务上报事件的目标管理端地址。')],
  access_allow:[tr('客户端访问范围'),tr('限定允许连接的客户端地址范围。all 表示允许所有地址。')],
  buf_size:[tr('读取缓冲区大小'),tr('读取数据时使用的缓冲区大小，单位为字节。')],
  idle_limit:[tr('进程空闲超时'),tr('工作进程连续空闲多长时间后退出，单位为秒。')],
  owner:[tr('进程运行账号'),tr('指定工作进程运行时使用的系统账号。')],
  queue_dir:[tr('进程工作目录'),tr('工作进程运行时所在的目录，用于解析相对路径。')],
  quick_abort:[tr('快速退出'),tr('主进程停止时是否立即退出而不等待已有连接处理完成。')],
  rw_timeout:[tr('读写超时'),tr('读写操作允许等待的时间，单位为秒。')],
  event_mode:[tr('事件引擎'),tr('选择处理网络事件的机制，如 kernel、poll 或 select。')],
  share_stack:[tr('共享协程栈'),tr('控制协程是否共享栈空间，以减少大量协程的内存占用。')],
  stack_size:[tr('栈空间大小'),tr('设置运行栈的大小，单位为字节。过小可能导致栈溢出。')],
  threads:[tr('工作线程数'),tr('指定每个服务进程启动的工作线程数量。')],
  max_threads:[tr('最大线程数'),tr('限制单个服务进程可使用的工作线程数量。')],
  use_limit:[tr('进程连接处理上限'),tr('进程累计处理指定数量的连接后主动退出，便于定期更换进程。')],
  wait_limit:[tr('退出等待上限'),tr('未启用快速退出时，等待已有连接结束的最长时间，单位为秒。')],
  pid_dir:[tr('进程编号目录'),tr('存放服务进程编号文件的目录。')],
  max_accept:[tr('每轮接收连接上限'),tr('一次事件处理循环最多接收的连接数量。')],
  delay_sec:[tr('事件等待秒数'),tr('事件循环等待时间的秒数部分，与微秒部分相加。')],
  delay_usec:[tr('事件等待微秒数'),tr('事件循环等待时间的微秒部分，与秒数部分相加。')]
 };
 for(const [key,name] of Object.entries({
  type:'type',owner:'owner',command:'path',version:'version',maxproc:'proc_max',
  prefork:'proc_prefork',check_cpu:'check_cpu',check_io:'check_io',check_mem:'check_mem',
  check_fds:'check_fds',check_limits:'check_limits',check_net:'check_net'
 }))fields['master_'+key]=serviceFields[name];
 for(const key of ['delay_sec','delay_usec'])fields['event_'+key]=fields[key];
 fields.schedule_event=fields.event_mode;
 fields.stacksize=fields.stack_size;
 for(const [key,label] of Object.entries({
  master_resource_group:tr('所属资源组'),resource_group:tr('资源组名称'),
  resource_parent:tr('父资源组'),oom_score_adj:tr('OOM 分数调整')
 }))fields[key]=[label,...quotaHelp[key]];
 fields.master_oom_score_adj=fields.oom_score_adj;
 for(const [key,[label]] of Object.entries({...quotaFields,...alertFields})){
  for(const prefix of ['master_','resource_','master_worker_']){
   const scope=prefix==='master_worker_'?tr('工作进程额度')+' · ':'';
   fields[prefix+key]=[scope+label,...quotaHelp[key]];
  }
 }
 return fields;
}

// Keep the original lines, including comments and line endings, as the draft.
function fileParameters(editor,getDraft,update){
 const fields=fileDefinitions(),list=$('file-params');
 const params=$('param-mode'),source=$('source-mode');
 function renderLines(text){
  const lines=text.split(/(\r?\n)/),rows=[];
  for(let i=0;i<lines.length;i+=2){
   const match=lines[i].match(/^\s*([\w.-]+)\s*=/);
   if(!match)continue;
   const [prefix,key]=match,rest=lines[i].slice(prefix.length);
   const comment=rest.search(/(?:^|\s)#/);
   const body=comment<0?rest:rest.slice(0,comment);
   const value=body.trim(),offset=value?body.indexOf(value):body.length;
   const start=prefix+body.slice(0,offset),end=rest.slice(offset+value.length);
   const [label]=fileDefinition(fields,key);
   const row=document.createElement('div'),id='file-value-'+i;
   row.innerHTML=`<div><label for="${id}">${esc(label)}</label>
    <button type="button" class="link" aria-haspopup="dialog"
     aria-label="${esc(label)} ${esc(key)} ${tr('说明')}">${tr('说明')}</button>
    <small>${esc(key)}</small></div><input id="${id}" autocomplete="off" spellcheck="false">`;
   const input=row.querySelector('input');
   input.value=value;
   input.readOnly=editor.readOnly;
   input.oninput=()=>{
    const gap=input.value&&end.startsWith('#')?' ':'';
    lines[i]=start+input.value+gap+end;
    update(lines.join(''));
   };
   row.querySelector('button').onclick=()=>fileHelp(key,i/2+1);
   rows.push(row);
  }
  list.replaceChildren(...rows);
  if(!rows.length)list.textContent=tr('没有可显示的参数，请查看原文。');
  return rows.length;
 }
 function display(raw){
  list.hidden=raw;
  editor.hidden=!raw;
  for(const b of [params,source]){
   const active=b===source?raw:!raw;
   b.classList.toggle('active',active);
   b.setAttribute('aria-pressed',active);
  }
 }
 source.onclick=()=>display(true);
 params.onclick=()=>{
  renderLines(editor.readOnly?editor.value:getDraft());
  display(false);
 };
 display(!renderLines(getDraft()));
 return text=>{if(!list.hidden)renderLines(text)};
}

function groupEdit(file,doc,text){
 const m=membership(file);
 if(!m?.can_move||doc.approval||doc.remote||text===doc.content)return null;
 try{
  const old=quotaModel(doc.content),id=quotaModel(text).value('master_resource_group');
  if(old.value('master_resource_group')===id)return null;
  // Never silently discard changes unrelated to the group assignment.
  const other=value=>value.replace(/^[ \t]*master_resource_group[ \t]*=[^#\n]*(?:\n|$)/gim,'');
  const onlyGroup=old.update([['master_resource_group',id]])===text||
   other(doc.content)===other(text);
  return {m,id,onlyGroup};
 }catch{return null}
}
function fileEditor(file,doc,candidate=doc.content){
 const base={id:file.id,revision:doc.revision};
 const versions=(doc.data||[]).filter(v=>v.version).sort((a,b)=>b.timestamp-a.timestamp);
 const options=versions.map(v=>`<option value="${esc(v.version)}">${prettyTime(v.timestamp)} · ${esc(labels[v.action]+(v.action==='config_backup'?'':tr('前')))} · ${esc(v.user)} · ${esc(v.version.slice(0,6))}</option>`).join('');
 modal((doc.remote?tr('远程配置 · '):tr('配置管理 · '))+file.id,`<p class="sub">${esc(node)} / ${esc(file.path)}</p>
  <p class="sub">${tr("历史保留 · ")}${doc.keep_count?doc.keep_count+tr(' 份'):tr('不限数量')} · ${doc.keep_days?doc.keep_days+tr(' 天'):tr('不限时间')}</p>
  <div class="grid"><label>${tr("比较来源")}<select id="version"><option value="">${tr("编辑当前文件")}</option>${options}</select></label>
  <button id="backup">${tr("备份当前文件")}</button></div>
  <div class="file-modes"><div class="tabs"><button id="param-mode">${tr('参数视图')}</button>
   <button id="source-mode">${tr('原文编辑')}</button></div>
  ${quotaType(doc.content)?`<button id="quota-form">${tr("资源设置")}</button>`:''}
  </div><div id="file-params"></div>
  <textarea aria-label="${tr("配置内容")}" id="source" spellcheck="false" wrap="off"></textarea>
  <div id="comparison"></div><div class="alert-text" role="alert" id="admin-error"></div>
  <div class="actions file-actions"><button data-action="close">${tr("取消")}</button><button id="validate">${tr("参数校验")}</button><button id="compare">${tr("预览差异")}</button>
  <button class="primary" id="save-move" hidden>${tr("在线迁移并保存")}</button><button class="primary" id="enqueue" hidden>${tr("加入发布单")}</button><button class="primary" id="commit" hidden>${tr("确认保存")}</button><button id="publish" class="danger" hidden>${tr("发布并重启")}</button></div>`);
 const editor=$('source'),version=$('version'),commit=$('commit'),compare=$('compare');
 if(doc.publish===2)$('publish').textContent=tr('发布并验证');
 editor.value=candidate;
 let draft=candidate,preview=null;
 if($('quota-form'))$('quota-form').onclick=()=>{
  if(version.value)return toast(tr('请先选择编辑当前文件'));
  try{quotaForm(file,doc,draft)}catch(e){$('admin-error').textContent=e.message}
 };
 function invalidate(){
  preview=null;$('save-move').hidden=commit.hidden=$('publish').hidden=$('enqueue').hidden=true;$('comparison').replaceChildren();$('admin-error').textContent='';
 }
 function show(text){
  preview=text;
  $('comparison').innerHTML=diffText(doc.content,text);
  commit.hidden=text===doc.content||!!doc.approval;
  $('enqueue').hidden=!doc.publish||text===doc.content;
  $('publish').hidden=!doc.publish||commit.hidden;
  if(doc.approval)$('comparison').insertAdjacentHTML('afterbegin',`<p class="sub">${tr("此文件需要其他账号审批，请加入发布单。")}</p>`);
  const edit=!version.value&&groupEdit(file,doc,text);
  commit.textContent=version.value?tr('确认回滚'):edit?tr('仅保存'):tr('确认保存');
  const move=$('save-move');
  move.hidden=!edit||!edit.onlyGroup||edit.id===edit.m.active_group;
  if(edit&&!edit.onlyGroup&&edit.id!==edit.m.active_group)$('comparison').insertAdjacentHTML('afterbegin',`<p class="warn">${tr('还修改了其他参数，请先仅保存，再点击立即生效迁移资源组。')}</p>`);
  move.onclick=async()=>{
   move.disabled=true;
   try{
    await request('config_validate',{...base,content:text});
    if(move.isConnected&&preview===text)await confirmMove(edit.m,doc,edit.id,text,move);
   }catch(err){if(move.isConnected)$('admin-error').textContent=err.message}
   finally{move.disabled=false}
  };
  $('comparison').scrollIntoView({block:'nearest'});
 }
 const refreshParams=fileParameters(editor,()=>draft,text=>{
  draft=text;editor.value=text;invalidate();
 });
 editor.oninput=()=>{
  draft=doc.content.includes('\r\n')?editor.value.replace(/\n/g,'\r\n'):editor.value;
  invalidate();
 };
 version.onchange=async()=>{
  const id=version.value;
  invalidate();compare.hidden=editor.readOnly=!!id;
  if(!id){editor.value=draft;refreshParams(draft);return}
  version.disabled=true;editor.value='';refreshParams('');
  try{
   const previous=await request('config_read',{id:file.id,version:id});
   if(!version.isConnected)return;
   if(previous.revision!==doc.revision)throw Error(tr('文件已更新，请重新打开'));
   editor.value=previous.previous;refreshParams(previous.previous);show(previous.previous);
  }catch(e){if(version.isConnected)$('admin-error').textContent=e.message}
  finally{version.disabled=false}
 };
 compare.onclick=()=>show(draft);
 if(candidate!==doc.content)show(candidate);
 const payload=()=>version.value?{...base,version:version.value}:{...base,content:draft};
 $('validate').onclick=async()=>{
  const button=$('validate'),sent=payload();
  button.disabled=true;
  try{
   const r=await request('config_validate',sent);
   if(button.isConnected&&JSON.stringify(sent)===JSON.stringify(payload())){
    $('admin-error').textContent='';toast(r.msg);
   }
  }catch(e){if(button.isConnected)$('admin-error').textContent=e.message}
  finally{button.disabled=false}
 };
 $('enqueue').onclick=()=>{
  if(!doc.publish||preview===null)return;
  const i=basket.findIndex(t=>t.node===node&&t.id===file.id);
  if(i===-1&&basket.length>=32){$('admin-error').textContent=tr('一张发布单最多包含 32 项');return}
  const target={...base,node,content:preview};
  if(i===-1)basket.push(target);else basket[i]=target;
  $('dialog').close();render();toast(tr('已加入发布单，可继续添加配置或切换节点'));
 };
 $('publish').onclick=()=>{
  if(preview===null||!doc.publish)return;
  const effect=doc.publish===2?tr('执行节点发布程序，可能影响该实例下的全部服务'):tr('重启服务，可能短暂中断请求');
  ask(tr('发布配置'),tr('将替换 ')+file.path+tr(' 并')+effect+tr('。检查失败时将尝试恢复原文件并重新应用。'),
   ()=>adminWrite('config_publish',payload()));
 };
 $('backup').onclick=async()=>{
  if(writing)return;
  writing=true;$('backup').disabled=true;
  try{
   await request('config_backup',base);
   const latest=await request('config_read',{id:file.id});
   if(!version.isConnected)return;
   if(latest.revision!==doc.revision)throw Error(tr('文件已更新，请重新打开'));
   version.length=1;
   for(const v of latest.data||[])if(v.version)
    version.add(new Option(prettyTime(v.timestamp)+' · '+labels[v.action]+' · '+v.user+' · '+v.version.slice(0,6),v.version));
   version.value='';version.onchange();
   toast(tr('已备份当前磁盘版本'));
  }catch(e){if(version.isConnected)$('admin-error').textContent=e.message}
  finally{writing=false;if(version.isConnected)$('backup').disabled=false}
 };
 commit.onclick=()=>{
  if(preview===null)return;
  if(version.value)adminWrite('config_restore',{...base,version:version.value});
  else adminWrite('config_save',{...base,content:preview});
 };
}

function releaseDefinitions(){
 return {
  id:[tr('发布单编号'),tr('系统为发布单分配的唯一标识，用于查询进度和核对操作记录。')],
  reason:[tr('变更说明'),tr('简述本次修改的目的、影响范围和验证方式，供审批与后续核查。')],
  state:[tr('状态'),tr('发布单显示整个流程的进度。单个目标的状态只反映该节点上这一份配置的处理结果。')],
  mode:[tr('方式'),tr('顺序发布一次执行全部目标。手动灰度在首批后暂停。自动发布逐批执行并检查健康状态。')],
  done:[tr('已发布'),tr('左侧是当前已发布成功的目标数，右侧是目标总数。已恢复的目标不计入成功数。')],
  author:[tr('提交人'),tr('创建发布单的账号。需要审批时，提交人不能审批自己的发布单。')],
  reviewer:[tr('审批人'),tr('记录通过或驳回发布单的账号。空白可能表示尚未审批或无需审批。')],
  executor:[tr('执行人'),tr('负责执行发布操作的账号，用于区分提交、审批与实际执行。')],
  updated:[tr('更新时间'),tr('最近一次保存发布单状态的时间，按浏览器本地时间显示。')],
  created:[tr('创建时间'),tr('发布单首次提交的时间，不代表已经开始执行。')],
  order:[tr('顺序'),tr('按目标在清单中的顺序执行。配置灰度首批时，排在前面的目标会优先发布。')],
  node:[tr('节点'),tr('执行配置变更的管理节点，同名配置在不同节点上是不同的发布目标。')],
  config:[tr('配置'),tr('当前节点登记的配置标识，与节点一起确定发布目标。')],
  canary:[tr('灰度首批数量'),tr('首批数量必须小于目标总数。填 0 时，手动模式一次发布全部目标，自动模式使用每批数量。')],
  review:[tr('审批'),tr('可要求另一账号审批。选择遵循节点策略仍须满足节点的强制审批要求。')],
  on_failure:[tr('推进方式'),tr('手动模式由操作人推进。自动模式下，健康检查失败可暂停并保留已发布内容，或回滚已发布目标。暂停后继续会先重新检查。')],
  batch:[tr('每批数量'),tr('每批最多发布 1 到 32 个目标。单独设置的灰度数量只影响第一批。')],
  observe:[tr('观察秒数'),tr('每批结束后持续检查所有已发布目标，包括最后一批。可设 1 到 300 秒。')],
  interval:[tr('批间额外等待秒数'),tr('有下一批时，在观察时间上增加 0 到 300 秒，期间继续健康检查。最后一批不增加等待。')],
  decision:[tr('审批意见'),tr('填写通过或驳回的理由，供提交人和执行人核对。')],
  health_failure:[tr('最近一次检查失败'),tr('上次健康检查未通过的目标与原因。继续前请核对该目标当前状态。')],
  detail:[tr('执行结果'),tr('节点返回的处理信息，可用于定位发布、健康检查或回滚失败的原因。')],
  health_policy:[tr('健康检查策略'),tr('执行节点为此配置登记的检查条件。策略若在发布过程中改变，检查会失败。')],
  address:[tr('探测地址'),tr('在目标节点本机探测。仅有地址和端口时检查连接，带路径时发送 HTTP GET 并要求返回 2xx。短横线表示不探测地址。')],
  cpu:[tr('处理器使用率阈值'),tr('按服务处理器额度计算使用率，达到或超过阈值即失败。0 表示关闭此项检查。')],
  memory:[tr('内存使用率阈值'),tr('服务内存使用率达到或超过设定百分比时检查失败。0 表示关闭此项检查。')],
  oom:[tr('内存耗尽事件检查'),tr('开启后比较连续采样的内存耗尽事件和终止进程计数。计数变化或无法读取时检查失败。')],
  exits:[tr('允许退出的工作进程数'),tr('累计统计连续采样中消失的工作进程编号。超过允许数量时检查失败，0 表示不允许退出。')]
 };
}
function releaseLabel(key,control=''){
 const [label]=releaseFields[key];
 return `<span class="release-label">${control?`<label for="${control}">${esc(label)}</label>`:esc(label)}
  <button type="button" class="link" data-release-help="${key}" aria-haspopup="dialog"
   aria-label="${esc(label)} ${tr('说明')}">${tr('说明')}</button></span>`;
}
function releaseHeading(key){
 return key==='actions'?tr('操作'):releaseLabel(key);
}
function releaseValues(entries){
 return '<div class="release-values">'+entries.map(([key,value])=>
  `<div>${releaseLabel(key)}<strong>${esc(value??'—')}</strong></div>`).join('')+'</div>';
}
function planSummary(p){
 const values=[['id',p.id],['state',releaseLabels[p.state]||p.state],
  ['author',p.author],['reviewer',p.reviewer||'—'],['executor',p.executor||'—']];
 if(p.created)values.push(['created',prettyTime(p.created)]);
 if(p.updated)values.push(['updated',prettyTime(p.updated)]);
 values.push(['canary',p.canary||0],['on_failure',!p.batch?tr('手动'):
  p.on_failure==='pause'?tr('自动 · 健康检查失败暂停'):tr('自动 · 健康检查失败回滚')]);
 if(p.batch)values.push(['batch',p.batch],['observe',p.observe],['interval',p.interval]);
 if(p.decision)values.push(['decision',p.decision]);
 return releaseValues(values)+(p.health_failure?
  `<p class="warn">${releaseLabel('health_failure')} ${esc(apiMessage(p.health_failure))}</p>`:'');
}
function healthValues(spec){
 if(!spec)return '';
 const parts=spec.trim().split(/\s+/);
 if(parts.length!==5)return releaseValues([['health_policy',spec]]);
 const [address,cpu,memory,oom,exits]=parts;
 const threshold=v=>Number(v)?v+'%':tr('已关闭');
 return releaseValues([['address',address==='-'?tr('已关闭'):address],['cpu',threshold(cpu)],
  ['memory',threshold(memory)],['oom',Number(oom)?tr('已开启'):tr('已关闭')],['exits',exits]]);
}
function fileDefinition(fields,key){
 const name=key.toLowerCase().replace(/^(fiber|ioctl)_/,'');
 return Object.hasOwn(fields,name)?fields[name]:
  [tr('自定义参数'),tr('此参数由对应程序定义。请对照该程序的配置文档确认含义和取值。')];
}
function fileHelp(key,line){
 const [label,meaning,rule,example]=fileDefinition(fileDefinitions(),key);
 helpWindow(label+' · '+tr('配置管理'),
  `<p><code>${esc(key)}</code> · ${tr('所在行')} ${line}</p><p>${esc(meaning)}</p>`+
  (rule?`<h3>${tr('设置说明')}</h3><p>${esc(rule)}</p>`:'')+
  (example?`<h3>${tr('配置示例')}</h3><p><code>${esc(key)} = ${esc(example)}</code></p>`:''));
}
function releaseDiffLabel(fields,text,line){
 const key=text.match(/^\s*([\w.-]+)\s*=/)?.[1];
 if(!key)return '';
 const [label]=fileDefinition(fields,key);
 return `<b>${esc(label)} <button class="link" type="button" data-diff-help="${esc(key)}"
  data-line="${line}" aria-haspopup="dialog" aria-label="${esc(label)} ${tr('说明')}">${tr('说明')}</button></b>`;
}
document.addEventListener('click',e=>{
 const b=e.target.closest('[data-release-help],[data-diff-help]');
 if(!b)return;
 if(b.dataset.diffHelp)return fileHelp(b.dataset.diffHelp,Number(b.dataset.line));
 const [label,meaning]=releaseFields[b.dataset.releaseHelp];
 helpWindow(label+' · '+tr('发布中心'),`<p>${esc(meaning)}</p>`);
});
function releaseState(s){
 return status(releaseLabels[s]||s,['paused','rejected','attention','failed','uncertain'].includes(s)?'red':
  ['ready','pending','observing','running','applying','reverting'].includes(s)?'gold':['cancelled','rolled_back','waiting'].includes(s)?'grey':'');
}
function releaseGuide(next){
 const modes=[
  [tr('顺序发布'),tr('手动模式下首批填 0，按顺序连续发布全部目标。')],
  [tr('手动灰度'),tr('先发布少量目标，检查业务后再继续或回滚首批。')],
  [tr('自动灰度'),tr('分批发布并检查健康状态，检查失败时按设置暂停或回滚。')]
 ];
 return `<div class="policy-guide">
  <h3>${basket.length?tr('有变更待提交'):tr('尚无发布单')}</h3>
  <p>${tr('发布中心集中管理多个节点的配置变更，可审批、分批执行和跟踪结果。这里显示已提交的发布单。')}</p>
  <div class="policy-modes">${modes.map(([title,text])=>
   `<div><b>${title}</b><p>${text}</p></div>`).join('')}</div>
  ${canConfigure()?`<h3>${tr('首次发布：先选一个测试服务')}</h3>
   <ol>
    <li>${tr('在“配置管理”选择发布策略为“重启服务”或“节点发布程序”的配置，点击“编辑与版本”。')}</li>
    <li>${tr('修改内容后点击“预览差异”，核对无误后点击“加入发布单”。')}</li>
    <li>${tr('打开“待提交”，填写原因，选择手动模式，首批填 0，提交发布单。默认由另一账号审批。')}</li>
    <li>${tr('审批通过后，管理员在“查看发布单”中点击“执行发布”。这一步可能重启服务，请确认后再操作。')}</li>
   </ol>
   ${basket.length?`<p>${tr('草稿仅保存在当前页面，刷新浏览器或退出登录会丢失。')}</p>`:
    `<p>${tr('如果配置均为“仅保存”，请先在节点的 .deploy 文件中设置发布规则。')}
     <button class="link" data-page="help" data-sub="master_web"
      data-anchor="${locale==='en'?'deployment-policy':'配置发布策略'}">${tr('配置发布策略')}</button></p>`}
   ${next}`:
   `<h3>${tr('如何审批发布单')}</h3>
    <p>${tr('请等待管理员提交发布单。打开待审批的发布单，核对目标节点、配置差异和健康检查规则，再选择“通过审批”或“驳回”。')}</p>
    <p>${tr('只能按审批规则审核他人的发布单。审批通过后仍需管理员启动发布。')}</p>`}
 </div>`;
}
function releaseTable(){
 const help=`<button class="link" data-page="help" data-sub="master_web"
  data-anchor="${locale==='en'?'releases':'发布中心'}">${icon('book')}${tr('使用说明')}</button>`;
 const title=tr('全局发布记录');
 if(!Array.isArray(data.releases)){
  return panel(title,`<div class="policy-guide">
   <p>${tr('无法读取发布记录，请检查连接和访问权限后重试。')}</p>
   <button data-action="refresh">${icon('refresh')}${tr('重新检测')}</button></div>`,help);
 }
 const next=!canConfigure()?'':basket.length?action(tr('待提交 · ')+basket.length,'draft',{},'primary'):
  `<button class="primary" data-page="files">${tr('选择配置')}${icon('arrow')}</button>`;
 const recover=canConfigure()?action(tr('恢复检查'),'recover',{},''):'';
 const history=data.releases.length>0;
 const controls=`<div class="actions">${help}${recover}${history?next:''}</div>`;
 const warning=needsRecovery?`<p class="warn">${tr('发现未完成事务或损坏记录，请核对后执行恢复检查。')}</p>`:'';
 if(!history)return warning+panel(title,releaseGuide(next),controls,0);
 const list=data.releases.filter(p=>p.id&&match(p.id,p.author,p.reason,p.reviewer,releaseLabels[p.state],...(p.targets||[]).map(t=>t.node+'/'+t.id)))
  .sort((a,b)=>b.updated-a.updated);
 const rows=list.map(p=>[cell(p.reason,p.id,'stack'),releaseState(p.state),p.batch?tr('自动 · 每批 ')+p.batch:p.canary?tr('灰度 · 首批 ')+p.canary:tr('顺序发布'),
  (p.targets||[]).filter(t=>t.state==='done').length+' / '+p.targets.length,esc(p.author),esc(p.reviewer||'—'),
  prettyTime(p.updated),action(tr('查看发布单'),'plan',p)]);
 const content=rows.length?table(['reason','state','mode','done','author','reviewer','updated','actions'],rows,undefined,releaseHeading):
  `<div class="empty">${icon('search')}<b>${tr('暂无匹配记录')}</b>
   <button class="link" data-page="releases">${tr('清除搜索')}</button></div>`;
 return warning+panel(title,content,controls,rows.length);
}
function draftForm(){
 const rows=basket.map((t,i)=>[i+1,esc(t.node),esc(t.id),`<button type="button" class="link" data-drop="${i}">${tr("移除")}</button>`]);
 modal(tr('提交发布单'),`<form id="draft">
  <p class="sub">${tr("按下表顺序发布。手动模式下，首批数量为 0 时连续发布全部目标，非零时首批完成后暂停。")}</p>
  ${table(['order','node','config','actions'],rows,undefined,releaseHeading)}
  <div class="release-field">${releaseLabel('reason','release-reason')}<input id="release-reason" name="reason" required maxlength="80" placeholder="${tr("例如 调整收件服务 CPU 上限")}"></div>
  <div class="grid"><div class="release-field">${releaseLabel('canary','release-canary')}<input type="number" id="release-canary" name="canary" required min="0" max="${basket.length-1}" value="0"></div>
  <div class="release-field">${releaseLabel('review','release-review')}<select id="release-review" name="review"><option value="1">${tr("由另一账号审批")}</option><option value="0">${tr("遵循节点强制策略")}</option></select></div></div>
  <div class="release-field">${releaseLabel('on_failure','auto-mode')}<select id="auto-mode"><option value="">${tr("手动")}</option><option value="pause">${tr("自动 · 健康检查失败暂停")}</option><option value="rollback">${tr("自动 · 健康检查失败回滚")}</option></select></div>
  <fieldset id="auto-options" disabled hidden>
   <p class="sub">${tr("首批为 0 时按每批数量执行。每批检查全部已发布目标，最后一批也会观察。暂停后须重新检查。")}</p>
   <div class="grid"><div class="release-field">${releaseLabel('batch','release-batch')}<input id="release-batch" name="batch" type="number" min="1" max="32" required value="1"></div>
   <div class="release-field">${releaseLabel('observe','release-observe')}<input id="release-observe" name="observe" type="number" min="1" max="300" required value="15"></div>
   <div class="release-field">${releaseLabel('interval','release-interval')}<input id="release-interval" name="interval" type="number" min="0" max="300" required value="0"></div></div>
  </fieldset>
  <div id="admin-error" class="alert-text"></div><div class="actions"><button type="button" data-action="close">${tr("继续添加")}</button>
  <button class="primary">${tr("提交发布单")}</button></div></form>`);
 $('draft').querySelectorAll('[data-drop]').forEach(b=>b.onclick=()=>{
  basket.splice(+b.dataset.drop,1);
  render();
  if(basket.length)draftForm();else $('dialog').close();
 });
 $('auto-mode').onchange=e=>{$('auto-options').hidden=$('auto-options').disabled=!e.target.value};
 $('draft').onsubmit=e=>{
  e.preventDefault();
  const args=Object.fromEntries(new FormData(e.target));
  if($('auto-mode').value)args.on_failure=$('auto-mode').value;
  planAction('create',{...args,targets:basket});
 };
}
async function planAction(op,args){
 if(writing)return;
 writing=true;
 const buttons=[...$('dialog').querySelectorAll('button')];
 buttons.forEach(b=>b.disabled=true);
 try{
  const r=await request('release_'+op,args);
  if(!user)return;
  if(op==='create')basket=[];
  $('dialog').close();toast(r.msg);go('releases');
 }catch(e){if($('dialog').open&&$('admin-error'))$('admin-error').textContent=e.message;else toast(e.message)}
 finally{buttons.forEach(b=>b.disabled=false);writing=false}
}
async function planDetail(id){
 modal(tr('发布单'),empty(tr('读取中…'),'refresh'));
 const epoch=generation;
 try{
  const p=await request('release_detail',{id});
  if(epoch!==generation||!$('dialog').open)return;
  const reviewing=p.state==='pending'&&p.author!==user.name;
  const ops=[];
  if(reviewing)ops.push(['reject',tr('驳回'),'danger'],['approve',tr('通过审批'),'primary']);
  if(role('admin')){
   if(['pending','ready','observing','paused'].includes(p.state))ops.push(['cancel',p.state==='paused'?tr('回滚已发布目标'):p.state==='observing'?tr('回滚首批'):tr('取消发布单'),'danger']);
   if(p.state==='ready')ops.push(['run',p.batch?tr('启动自动发布'):p.canary?tr('发布首批'):tr('执行发布'),'primary']);
   if(p.state==='paused')ops.push(['promote',tr('重新检查并继续'),'primary']);
   if(p.state==='observing')ops.push(['promote',tr('继续发布剩余目标'),'primary']);
  }
  const fields=fileDefinitions();
  modal(tr('发布单 · ')+p.reason,`<div id="plan">
   ${planSummary(p)}
   ${p.targets.map((t,i)=>`<details ${i===0?'open':''}><summary>${releaseState(t.state)}　${i+1}. ${esc(t.node)} / ${esc(t.id)} ${i<p.canary?tr(' · 灰度首批'):''}</summary>
    ${healthValues(t.health_policy)}
    ${t.detail?`<p class="sub">${releaseLabel('detail')} ${esc(apiMessage(t.detail))}</p>`:''}
    ${diffText(t.original,t.content,fields)}</details>`).join('')}
   ${reviewing?`<div class="release-field">${releaseLabel('decision','decision')}<input id="decision" maxlength="80"></div>`:''}
   <div class="alert-text" id="admin-error"></div><div class="actions file-actions">${ops.map(([op,label,cls])=>`<button class="${cls}" data-op="${op}">${label}</button>`).join('')}</div></div>`);
  $('plan').querySelectorAll('[data-op]').forEach(b=>b.onclick=()=>{
   ask(b.textContent,tr('发布单 · ')+p.reason+' ('+id+')',
    ()=>planAction(b.dataset.op,{id,reason:$('decision')?.value||''}),b.classList.contains('danger'));
  });
 }catch(e){if(epoch===generation&&$('dialog').open)modal(tr('发布单'),empty(e.message))}
}

// Persistent limits use the ordinary revision, diff, approval and publish flow.
function quotaType(text){
 if(/^[ \t]*master_(command|type)\s*=/im.test(text))return 'service';
 return /^[ \t]*resource_group\s*=/im.test(text)?'group':'';
}
async function openQuota(r){
 modal(tr('资源设置'),empty(tr('读取服务配置…'),'refresh'));
 const epoch=generation;
 try{
  const files=await request('config_list');
  if(epoch!==generation||!$('dialog').open)return;
  const matches=(files.data||[]).filter(f=>f.path===r.conf);
  if(matches.length!==1)throw Error(tr('无法匹配服务配置，请检查服务状态和目录权限 ')+r.conf);
  const file=matches[0],doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  if(quotaType(doc.content)!=='service')throw Error(tr('未识别服务配置，请在配置管理中核对文件'));
  quotaForm(file,doc,doc.content);
 }catch(e){if(epoch===generation&&$('dialog').open)modal(tr('资源设置'),empty(e.message))}
}

function quotaModel(text){
 const type=quotaType(text),group=type==='group';
 if(!type)throw Error(tr('请从服务或资源组配置进入资源设置'));
 const newline=text.includes('\r\n')?'\r\n':'\n',lines=text.split(newline);
 const sections=group?[['resource_',tr('资源组总额度')]]:[['master_',tr('服务总额度')],['master_worker_',tr('每个 worker 的额度')]];
 const keys=new Set(),values=new Map();
 for(const [prefix] of sections)
  for(const key of Object.keys({...quotaFields,...alertFields}))keys.add(prefix+key);
 if(group)keys.add('resource_parent');
 if(!group)for(const key of ['master_resource_group','master_oom_score_adj','oom_score_adj','master_resource_scope'])keys.add(key);
 let opening=-1,closing=-1,indent='';
 lines.forEach((line,i)=>{
  if(/^\s*#/.test(line))return;
  if(/^\s*(?:service\s+[^\s{]+\s*)?\{\s*(?:#.*)?$/i.test(line)){
   if(opening!==-1||closing!==-1)throw Error(tr('存在多个配置块，请使用文本编辑器'));
   opening=i;
  }
  if(/^\s*\}\s*(?:#.*)?$/.test(line)){
   if(closing!==-1||opening===-1)throw Error(tr('无法定位配置块，请检查花括号'));
   closing=i;
  }
  const m=line.match(/^(\s*)([\w]+)(\s*=\s*)([^#]*?)(\s*(?:#.*)?)$/);
  if(!m)return;
  if(!indent)indent=m[1];
  const key=m[2].toLowerCase();
  if(!keys.has(key))return;
  if(values.has(key))throw Error(tr('请先移除重复配置 ')+key);
  values.set(key,{i,value:m[4],start:m[1]+m[2]+m[3],suffix:m[5]});
 });
 if(opening!==-1&&closing===-1)throw Error(tr('配置块缺少结束括号'));
 const value=k=>values.get(k)?.value||'';
 const process=value('master_resource_scope').toLowerCase()==='process';
 if(process)sections.splice(0,2,['master_',tr('每个 worker 的额度（process 模式）')]);
 function update(entries){
  const copy=lines.slice(),added=[];
  for(const [key,raw] of entries){
   const v=raw.trim(),old=values.get(key);
   if(!keys.has(key)||v===value(key))continue;
   if(v&&!/^[a-zA-Z0-9_.+-]+$/.test(v))throw Error(key+tr(' 含有无效字符'));
   if(old)copy[old.i]=v?old.start+v+old.suffix:old.suffix.trim()?indent+old.suffix.trim():null;
   else if(v)added.push(indent+key+' = '+v);
  }
  const at=closing>=0?closing:lines.length-Number(lines.at(-1)==='');
  copy.splice(at,0,...added);
  return copy.filter(line=>line!==null).join(newline);
 }
 return {group,sections,value,update,score:values.has('oom_score_adj')?'oom_score_adj':'master_oom_score_adj'};
}
const liveColumns=[
 ['cpu_percent','cpu_limit_percent',v=>fmt(v,'%')],
 ['memory_max','memory_max',bytes],
 ['tasks_max','tasks_max',v=>fmt(v)]
];
function inherited(r,key){
 let limit=r[key],source='';
 const parents=(r.group_path||'').split('/');
 if(r.kind==='group')parents.pop();
 const list=data.resources||[];
 const ancestors=parents.filter(Boolean).map(id=>list.find(p=>p.kind==='group'&&p.group===id));
 if(r.kind==='worker')ancestors.push(list.find(p=>p.kind==='service'&&p.conf===r.conf));
 for(const p of ancestors){
  if(typeof p?.[key]==='number'&&(typeof limit!=='number'||p[key]<limit)){
   limit=p[key];source=p.kind==='service'?name(p.conf):p.group;
  }
 }
 return {limit,source};
}
function quotaStatus(r){
 const m=r.kind==='service'&&data.members?.get(r.conf);
 const upper=r.state==='active'&&liveColumns.some(([,k])=>inherited(r,k).source);
 const pending=m&&((data.liveConfig&&m.quota_pending)||m.pending);
 const parts=[];
 if(pending)parts.push(status(tr('待生效'),'gold'));
 if(r.override_mode)parts.push(status(tr('策略覆盖'),'gold'));
 if(upper)parts.push(status(tr('受上级限制'),'grey'));
 if(!parts.length&&m&&data.liveConfig&&r.state==='active')parts.push(status(tr('已生效')));
 return parts.length?'<div class="quota-flags">'+parts.join('')+'</div>':'';
}
function comparisonTable(r){
 if(!r)return '';
 const m=data.members?.get(r.conf);
 const g=r.kind==='group'&&data.groups?.find(x=>x.id===r.group);
 const config=g?g.content:m?.quota_fields;
 const prefix=g?'resource_':m?.process_scope?(r.kind==='worker'?'master_':'none_'):
  r.kind==='worker'?'master_worker_':'master_';
 const settings=new Map();
 for(const line of (config||'').split('\n')){
  const match=line.match(/^\s*([\w]+)\s*=\s*([^#]+)/);
  if(match)settings.set(match[1].toLowerCase(),match[2].trim());
 }
 const rows=liveColumns.map(([key,k,format])=>{
  const {limit,source}=inherited(r,k);
  const value=settings.get(prefix+key);
  const saved=config==null?'—':value?esc(value)+(key==='cpu_percent'?'%':''):tr('不限');
  return [esc(quotaFields[key][0]),saved,format(r[k]),format(limit)+(source?' · '+esc(source):'')];
 });
 return '<div class="quota-compare">'+table([tr('参数'),tr('配置值'),tr('本层运行上限'),tr('层级有效上限')],rows)+
  '<p class="sub">'+tr('上级额度由下属服务和进程共享。实际可用量还取决于其他成员的用量。')+'</p></div>';
}
function quotaApplyAction(m){
 return data.liveConfig&&m?.can_move&&(m.quota_pending||m.pending)?action(tr('立即生效'),'apply-quota',m):'';
}
async function applyQuota(m){
 modal(tr('立即生效'),empty(tr('读取服务配置…'),'refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:m.id});
  if(epoch!==generation||!$('dialog').open)return;
  if(doc.revision!==m.revision||doc.remote||doc.approval)throw Error(tr('文件已更新，请重新打开'));
  await previewQuota(m,doc,doc.content,$('dialog-body'));
 }catch(err){if(epoch===generation&&$('dialog').open)modal(tr('立即生效'),empty(err.message))}
}
async function previewQuota(file,doc,content,origin){
 const payload={id:file.id,revision:doc.revision,content};
 const epoch=generation;
 await request('resource_config_check',payload);
 if(epoch!==generation||!origin.isConnected||!$('dialog').open)return;
 const same=content===doc.content;
 const label=same?tr('立即生效'):tr('保存并立即生效');
 const r=data.resources?.find(v=>v.kind==='service'&&v.conf===file.path);
 modal(label+' · '+file.id,`<p class="sub">${esc(file.path)}</p>
  ${same?comparisonTable(r):diffText(doc.content,content)}
  <p>${tr('预检查通过。将更新服务、资源组归属和所有 worker 的基础额度，不重启进程。')}</p>
  <p class="sub">${tr('已有动态额度覆盖优先于配置。')}${tr('迁移后已有内存可能仍计入原组，直到释放。')}</p>
  <div class="alert-text" id="admin-error"></div>
  <div class="actions file-actions"><button data-action="close">${tr('取消')}</button>
  <button class="primary" id="apply-config">${label}</button></div>`);
 $('apply-config').onclick=()=>adminWrite('resource_config_apply',payload);
}
function quotaForm(file,doc,draft){
 const model=quotaModel(draft);
 const {input,sections}=quotaControls(model);
 const m=membership(file);
 const live=data.liveConfig&&m?.can_move&&!doc.remote&&!doc.approval&&!model.group;
 const current=data.resources?.find(r=>r.kind==='service'&&r.conf===file.path);
 const restart=doc.publish===1&&!doc.approval;
 const tip=live?tr('基础额度、告警和所属组可在线更新。OOM 分数调整需重启服务。'):
  doc.approval?tr('此文件需要其他账号审批，请加入发布单。'):
  doc.publish===2?tr('发布时将执行节点发布程序。'):tr('此文件仅支持保存，之后需按服务要求重启或重载。');
 modal(tr('资源设置 · ')+file.id,`<form id="quota-settings">
  <p class="sub">${esc(node)} / ${esc(file.path)}</p>
  ${live?comparisonTable(current):''}
  <p>${tr("100% 表示一个 CPU 核心。内存可填 256M、1G 等，纯数字为字节。清空已有值会删除对应配置。")}</p>
  ${model.group?'':`<div class="grid">${input('master_resource_group',[tr('所属资源组'),tr('已存在的资源组名')])}${input(model.score,[tr('OOM 分数调整'),tr('-1000 至 1000')])}</div>`}
  ${sections}
  <p class="sub">${tip}${tr("已有动态额度覆盖优先于配置。")}</p>
  <div class="alert-text" role="alert" id="quota-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">${tr("取消")}</button>
  ${live?`<button type="button" id="quota-save">${tr('仅保存')}</button>`:''}
  ${restart?`<button type="button" id="quota-restart" class="danger">${tr('保存并重启')}</button>`:''}
  <button class="primary" type="submit">${live?tr('保存并立即生效'):tr('校验并预览差异')}</button></div></form>`);
 const form=$('quota-settings');
 async function submit(mode){
  const entries=new FormData(form);
  const buttons=[...form.querySelectorAll('.actions button')];
  buttons.forEach(b=>b.disabled=true);
  try{
   const content=model.update(entries);
   if(content===doc.content&&!(mode==='live'&&(m.quota_pending||m.pending)))throw Error(tr('资源配置没有变化'));
   if(mode==='live'){
    if(draft!==doc.content&&content!==quotaModel(doc.content).update(entries))
     throw Error(tr('当前服务已有其他配置变更，请先保存或撤销，再在线应用资源额度。'));
    if(entries.get(model.score).trim()!==quotaModel(doc.content).value(model.score))
     throw Error(tr('OOM 分数调整需重启，请选择仅保存或保存并重启。'));
    return await previewQuota(file,doc,content,form);
   }
   const payload={id:file.id,revision:doc.revision,content};
   await request('config_validate',payload);
   if(!form.isConnected||!$('dialog').open)return;
   if(mode==='editor')return fileEditor(file,doc,content);
   const reboot=mode==='restart',label=reboot?tr('保存并重启'):tr('仅保存');
   modal(label+' · '+file.id,diffText(doc.content,content)+
    `<p class="sub">${reboot?tr('发布并重启后生效，可能短暂中断服务。'):tr('仅写入配置文件，不改变运行额度。')}</p>
     <div class="alert-text" id="admin-error"></div>
     <div class="actions"><button data-action="close">${tr('取消')}</button>
     <button id="confirm-quota" class="${reboot?'danger':'primary'}">${label}</button></div>`);
   $('confirm-quota').onclick=()=>adminWrite(reboot?'config_publish':'config_save',payload);
  }catch(err){if(form.isConnected)$('quota-error').textContent=err.message}
  finally{buttons.forEach(b=>b.disabled=false)}
 }
 form.onsubmit=e=>{e.preventDefault();submit(live?'live':'editor')};
 if(live)$('quota-save').onclick=()=>submit('save');
 if(restart)$('quota-restart').onclick=()=>submit('restart');
}
function quotaField(key,label,field,id='quota-'+key){
 return `<div class="quota-field">
  <div><label for="${id}" title="${key}">${esc(label)}</label>
   <button type="button" class="link" data-help="${key}" aria-haspopup="dialog"
    aria-label="${esc(label)} ${tr("说明")}">${tr("说明")}</button></div>
  ${field}</div>`;
}

function onlineHelp(key,form){
 const worker=form.dataset.scope==='worker',reset=form.dataset.reset==='yes';
 if(key==='mode'){
  if(reset)return [tr('清除所选层的所有调额记录，让仍有效的其他层或原配置接管。'),
   worker?tr('选择全部会删除当前 worker 的临时和限时额度。'):tr('选择全部会一并清除永久、临时和限时额度。只想提前结束限时调整时，请仅选限时。'),tr('限时')];
  return [worker?tr('单个 worker 只能选择临时或限时。进程退出后，两种调整都失效，新 worker 使用配置中的默认额度。'):
   tr('临时调整在重载或重启后可能失效。永久调整跨重启保留。限时调整在到期后尝试恢复下层额度。'),
   tr('同一参数优先采用限时值，其次是临时值，')+(worker?tr('最后使用原配置。'):tr('再其次是永久值，最后使用原配置。'))+tr('调额不会改写原配置文件。'),tr('临时')];
 }
 if(key==='ttl')return [tr('指定限时额度持续的秒数。3600 秒表示一小时。同一目标只有一个限时层，再次设置会更新整层的到期时间。'),
  tr('填 1～31536000 的整数。到期后恢复仍有效的下层额度。若当前用量过高，系统会暂时保留现值并定期重试。'),'3600'];
 if(key==='reason')return [tr('说明本次操作的原因，方便在操作审计中追溯变更。'),
  tr('可留空，最多输入 64 个字符。请勿填写密码或令牌等敏感信息。'),reset?tr('高峰结束，恢复常规额度'):tr('业务高峰，临时扩容')];
 const [meaning,rule,example]=quotaHelp[key];
 const rules={
  cpu_percent:rule+tr(' 单独调整时保留当前 CPU 周期。'),
  cpu_period_us:tr('填 1000～1000000 的整数，单位为微秒。调整周期时必须同时填写 CPU 上限。'),
  cpu_burst_us:tr('填非负整数，单位为微秒。填 0 关闭突发。不能超过调整后的单周期配额，非零值需要内核支持。'),
  memory_swap_max:tr('填 0 禁止使用 Swap。')+capacityUnit,
  memory_oom_group:tr('填 yes 开启或 no 关闭。开启后可能连带终止同一范围内的其他进程。'),
  memory_high:rule+tr(' 调低高水位可能触发回收，增加请求延迟。')
 };
 const check=['memory_max','memory_swap_max','tasks_max'].includes(key)?
  tr(' 低于当前用量的上限会被拒绝，缩容时请预留余量。'):'';
 return [meaning,(rules[key]||rule)+check+tr(' 留空不修改此项。'),example];
}

function showQuotaHelp(button){
 const key=button.dataset.help;
 const field=key.replace(/^(master_worker_|master_|resource_)/,'');
 const online=button.closest('#operation[data-scope]');
 const [meaning,rule,example]=online?onlineHelp(key,online):quotaHelp[key]||quotaHelp[field];
 const scope=online?labels[online.dataset.scope]+' · '+(online.dataset.reset==='yes'?tr('恢复额度'):tr('在线调额')):
  button.closest('.quota-section')?.querySelector('summary').textContent||
  (key.startsWith('resource_')?tr('资源组配置'):tr('服务配置'));
 const label=button.previousElementSibling.textContent;
 helpWindow(label+' · '+scope,`<p>${esc(meaning)}</p><h3>${tr("设置说明")}</h3><p class="sub">${esc(rule)}</p>
   <h3>${online?tr('填写示例'):tr('配置示例')}</h3>
   <p><code>${online?'':esc(key)+' = '}${esc(example)}</code></p>`);
}
function helpWindow(title,html){
 const box=$('quota-help');
 box.innerHTML=dialogHeading(title,'tune','help-title','data-dismiss')+
  `<div class="dialog-content">${html}
   <div class="actions"><button type="button" class="primary" data-dismiss autofocus>${tr("知道了")}</button></div>
  </div>`;
 prepareWindow(box);
 box.showModal();
}
$('view').addEventListener('click',e=>{
 const overviewButton=e.target.closest('[data-overview-help]');
 if(overviewButton){
  const [label,meaning]=overviewFields[overviewButton.dataset.overviewHelp];
  return helpWindow(label+' · '+tr('运行概览'),`<p>${esc(meaning)}</p>`);
 }
 const help=e.target.closest('[data-node-help]');
 if(help){
  const [label,meaning]=nodeDefinitions()[help.dataset.nodeHelp];
  return helpWindow(label+' · '+tr('节点管理'),`<p>${esc(meaning)}</p>`);
 }
 const button=e.target.closest('[data-stat]');
 if(button)showStatHelp(button);
});
$('dialog').addEventListener('click',e=>{
 const policy=e.target.closest('[data-policy]');
 if(policy)return showPolicyHelp(policy);
 const proc=e.target.closest('[data-process-help]');
 if(proc)return showProcessHelp(proc);
 const stat=e.target.closest('[data-stat]');
 if(stat)return showStatHelp(stat);
 const button=e.target.closest('[data-help]');
 if(button)showQuotaHelp(button);
});
$('quota-help').addEventListener('click',e=>{
 if(e.target.closest('[data-dismiss]'))$('quota-help').close();
});

function quotaControls(model){
 const input=(key,[label,hint])=>{
  const value=model.value(key);
  const field=hint==='yes / no'?
   `<select id="quota-${key}" name="${key}">${['','yes','no'].map((v,i)=>`<option value="${v}" ${value.toLowerCase()===v?'selected':''}>${[tr('未设置'),tr('是'),tr('否')][i]}</option>`).join('')}</select>`:
   `<input id="quota-${key}" name="${key}" value="${esc(value)}" placeholder="${esc(hint)}" maxlength="128">`;
  return quotaField(key,label,field);
 };
 const sections=model.sections.map(([prefix,label],i)=>{
  const fields=items=>`<div class="grid">${items.map(([key,desc])=>input(prefix+key,desc)).join('')}</div>`;
  const quota=Object.entries(quotaFields);
  return `<details class="quota-section" ${i?'':'open'}><summary>${label}</summary>
   ${fields(quota.slice(0,6))}
   <details><summary>${tr("高级限制")}</summary>${fields(quota.slice(6))}</details>
   <details><summary>${tr("告警阈值与 OOM 通知")}</summary>${fields(Object.entries(alertFields))}</details></details>`;
 }).join('');
 return {input,sections};
}

function migrationFiles(){
 const running=new Set((data.resources||[]).filter(r=>r.kind==='service').map(r=>r.conf));
 const self=new Set((data.services||[]).filter(s=>s.is_self).map(s=>s.conf));
 return (data.files||[]).filter(f=>membership(f)?.can_move&&!f.approval&&running.has(f.path)&&!self.has(f.path));
}

$('view').addEventListener('change',e=>{
 const input=e.target.closest('[data-pick]');
 if(!input||page!=='groups')return;
 const paths=refs[input.dataset.index],next=new Set(pickedServices);
 for(const path of paths)input.checked?next.add(path):next.delete(path);
 if(next.size>32)toast(tr('一次最多迁移 32 个服务'));
 else{
  pickedServices.clear();
  next.forEach(path=>pickedServices.add(path));
 }
 render();
});

function migrationPicker(r,paths){
 if(!paths?.length)return '';
 const count=paths.filter(p=>pickedServices.has(p)).length;
 const group=r.kind==='group';
 const label=group?tr('选择 ')+r.group+tr(' 下全部可迁移服务'):tr('选择 ')+(r.file?.id||name(r.conf));
 return `<input type="checkbox" data-pick="${esc(group?'g:'+r.group_path:'s:'+r.conf)}"
  data-index="${refs.push(paths)-1}" aria-label="${esc(label)}" title="${esc(label)}"
  ${count===paths.length?'checked':count?'data-partial':''}>`;
}

function groupTable(){
 if(!data.groups||data.noDirectory)return empty(tr('资源组目录不可用，请检查节点的 groups 配置'));
 const groups=[...data.groups].sort((a,b)=>a.lineage.localeCompare(b.lineage));
 const live=data.resources||[],running=new Map(live.filter(r=>r.kind==='group').map(r=>[r.group,r]));
 const byName=new Map(groups.map(g=>[g.id,g]));
 const files=new Map((data.files||[]).map(f=>[f.path,f]));
 const catalog=new Map((data.catalog||[]).map(s=>[s.conf,s]));
 const active=new Map(live.filter(s=>s.kind==='service').map(s=>[s.conf,s]));
 const eligible=new Set(migrationFiles().map(f=>f.path));
 if(data.files&&data.resources)for(const path of pickedServices)if(!eligible.has(path))pickedServices.delete(path);
 const list=groups.map(g=>({kind:'group',group:g.id,group_path:g.lineage,g}));
 const counts=new Map(),extra=new Map();
 const paths=new Set([...catalog.keys(),...active.keys()]);
 for(const conf of [...paths].sort()){
  const service=active.get(conf),source=service||catalog.get(conf);
  const current=source.group_path||source.group||'';
  const id=source.group||current.split('/').pop();
  const parent=byName.get(id)?.lineage||(!id||id==='-'?'@':current);
  if(!byName.has(id)&&!extra.has(parent)){
   const group=parent==='@'?tr('未分组'):parent;
   extra.set(parent,{kind:'group',group,group_path:parent});
  }
  counts.set(parent,(counts.get(parent)||0)+1);
  list.push({kind:'service',conf,group_path:parent,service,file:files.get(conf),eligible:eligible.has(conf)});
 }
 list.push(...extra.values());
 const {visible,branches}=resourceTree(list);
 const rows=visible.map(({r,depth,toggle,paths})=>{
  const {g,service:s,file:f}=r,group=r.kind==='group';
  const total=counts.get(r.group_path)||0;
  const picker=migrationPicker(r,paths);
  const label=group?cell(r.group,g?.lineage||(tr('直属服务 · ')+total),'stack'):cell(f?.id||name(r.conf),r.conf);
  const object=`<div class="tree-row" style="padding-left:${depth*16}px">${toggle}${label}</div>`;
  let state,detail,cpu='—',memory='—',tasks='—',ops='';
  if(g){
   const liveGroup=running.get(g.id),info=quotaModel(g.content);
   state=!liveGroup?tr('待加载'):liveGroup.group_path!==g.lineage?tr('路径待更新'):liveGroup.state==='active'?tr('运行中'):tr('无活动服务');
   detail=countLabel(total,' 个直属服务','direct service');
   const percent=info.value('resource_cpu_percent');
   cpu=percent?esc(percent)+'%':'—';
   memory=esc(info.value('resource_memory_max')||'—');
   tasks=esc(info.value('resource_tasks_max')||'—');
   ops=action(tr('编辑'),'edit-group',g)+(data.batch?action(tr('迁移整组'),'move-tree',g):'')+action(tr('删除'),'delete-group',g,'link warn');
  }else if(group){
   state=r.group_path==='@'?tr('未分组'):tr('未登记组');
   detail=countLabel(total,' 个直属服务','direct service');
  }else{
   state=!s?(data.resources?tr('已停止'):tr('状态未知')):s.proc_total?tr('运行中'):tr('待命');
   detail=!f?tr('配置不可用'):f.approval?tr('需审批'):f.publish===1?tr('可发布'):f.publish===2?tr('自定义发布'):tr('仅保存');
   if(s){
    cpu=fmt(s.cpu_limit_percent,'%');memory=bytes(s.memory_max);tasks=fmt(s.tasks_max);
    ops=action(tr('详情'),'resource',s);
   }
   if(f){
    const m=membership(f);
    detail=membershipText(m)+(m?.can_move?tr('可在线迁移'):detail);
    ops+=applyButton(m)+action(tr('设置所属组'),'assign-group',f);
   }
  }
  const cells=[object,status(state,state===tr('运行中')?'':'grey'),detail,cpu,memory,tasks,ops];
  if(data.batch)cells.unshift(picker);
  return cells;
 });
 const headers=[tr('资源组 / 服务'),tr('状态'),tr('直属服务 / 发布策略'),tr('CPU 上限'),tr('内存上限'),tr('任务上限'),tr('操作')];
 if(data.batch)headers.unshift(tr('选择'));
 const controls=branches.length?action(tr('全部展开'),'expand-all',branches)+action(tr('全部折叠'),'fold-all',branches):'';
 const selected=pickedServices.size;
 const batch=data.batch?(selected?action(tr('清空选择'),'clear-picks',{}):'')+
  action(tr('批量迁移')+(selected?' ('+selected+')':''),'move-many',{},selected?'primary':''):'';
 const bar=`<div class="tree-tools">${controls}${batch}${data.online?'':action(tr('重载实例'),'apply-groups',{},'')}${action(tr('新建资源组'),'new-group',{},'primary')}</div>`;
 const removed=[...running.keys()].filter(id=>!byName.has(id));
 const hint=data.batch?tr('勾选服务可跨组批量迁移。勾选组会选中其下匹配的可迁移服务，迁移整个层级请点「迁移整组」。'):
  data.online?tr('组配置立即生效并保存。'):tr('组配置保存在磁盘，变更后请重载实例。');
 return '<p class="sub">'+hint+`${tr(" 组行显示配置额度，服务行显示运行上限。")}</p>`+
  (removed.length?`<p class="warn">${tr("运行中仍有已删除的组，等待重载 · ")}`+esc(removed.join(locale==='en'?', ':'、'))+'</p>':'')+
  '<div class="group-tree">'+panel(tr('资源组与服务'),table(headers,rows,tr('暂无匹配的资源组或服务')),bar,countLabel(groups.length,' 组','group')+' · '+countLabel(paths.size,' 服务','service'))+'</div>';
}
function groupOptions(selected,exclude){
 return (data.groups||[]).filter(g=>!exclude||!g.lineage.split('/').includes(exclude))
  .sort((a,b)=>a.lineage.localeCompare(b.lineage))
  .map(g=>`<option value="${esc(g.id)}" ${selected===g.id?'selected':''}>${esc(g.lineage)}</option>`).join('');
}

function groupForm(g){
 const editing=!!g.id;
 const model=quotaModel(g.content||'resource_group = new_group\n');
 modal(editing?tr('修改资源组 · ')+g.id:tr('新建资源组'),`<form id="quota-settings">
  <div class="grid">${quotaField('resource_group',tr('组名'),`<input id="quota-resource_group" name="id" required maxlength="128" value="${esc(g.id||'')}" ${editing?'readonly':''} placeholder="${tr("例如 mail")}">`)}
  ${quotaField('resource_parent',tr('父组'),`<select id="quota-resource_parent" name="resource_parent" ${editing&&data.online?'disabled':''}><option value="">${tr("无（顶层）")}</option>${groupOptions(g.parent,g.id)}</select>`)}</div>
  <p class="sub">${tr("父组额度由所有子组和直属服务共享。100% 为一个 CPU 核心，内存可填 256M 或 1G。留空表示不设置该项。")}</p>
  ${editing?comparisonTable(data.resources?.find(v=>v.kind==='group'&&v.group===g.id)):''}
  ${quotaControls(model).sections}
  <div class="alert-text" role="alert" id="admin-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">${tr("取消")}</button>
   <button class="primary" type="submit">${data.online?tr('保存并立即生效'):tr('保存组配置')}</button></div></form>`);
 $('quota-settings').onsubmit=e=>{
  e.preventDefault();
  try{
   const entries=new FormData(e.target),id=entries.get('id').trim();
   if(!/^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,127}$/.test(id))throw Error(tr('组名仅支持字母、数字、下划线、连字符和非开头的点'));
   let content=model.update(entries);
   if(!editing)content=content.replace('resource_group = new_group','resource_group = '+id);
   if(content===g.content)throw Error(tr('配置没有变化'));
   adminWrite((data.online?'group_live_':'group_')+(editing?'update':'create'),{id,content,revision:g.revision});
  }catch(err){$('admin-error').textContent=err.message}
 };
}

function groupDelete(g){
 modal(tr('删除资源组'),`<p>${tr("确认删除 ")}<b>${esc(g.lineage)}</b>${tr(" 的配置？请先迁出服务、移除子组及额度覆盖。")}</p>
  <div id="admin-error" class="alert-text"></div><div class="actions">
  <button data-action="close">${tr("取消")}</button><button id="delete-group" class="danger">${tr("确认删除")}</button></div>`);
 $('delete-group').onclick=()=>adminWrite(data.online?'group_live_delete':'group_delete',{id:g.id,revision:g.revision});
}

async function assignGroup(file){
 modal(tr('设置所属组'),empty(tr('读取服务配置…'),'refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  const model=quotaModel(doc.content),current=model.value('master_resource_group');
  if(model.group)throw Error(tr('请选择服务配置'));
  const running=data.resources?.find(r=>r.kind==='service'&&r.conf===file.path);
  const m=membership(file);
  const online=data.online&&running&&m?.can_move&&!doc.approval&&!doc.remote;
  modal(tr('设置所属组 · ')+file.id,`<form id="membership">
   <p class="sub">${esc(file.path)}</p>${m?membershipText({...m,configured_group:current,pending:current!==m.active_group}):esc(tr('配置中的组 · ')+groupName(current))}
   <label>${tr("目标资源组")}<select name="group"><option value="">${tr("不加入资源组")}</option>${groupOptions(current)}</select></label>
   <p class="sub">${online?tr('在线迁移会保留进程、服务和 worker 额度，并保存配置。已分配的内存可能继续计入原组，直到释放。'):tr('通过原配置发布流程修改归属，保留服务及 worker 自身额度。')}</p>
   <div class="alert-text" id="admin-error"></div><div class="actions">
   <button type="button" data-action="close">${tr("取消")}</button><button class="primary">${online?tr('迁移预检查'):tr('校验并预览差异')}</button></div></form>`);
  $('membership').onsubmit=async e=>{
   e.preventDefault();
   const form=e.target,id=form.elements.group.value;
   try{
    const group=data.groups.find(g=>g.id===id);
    if(id&&!data.resources?.some(r=>r.kind==='group'&&r.group_path===group?.lineage))
     throw Error(tr('目标组尚未加载，请先重载实例'));
    const content=model.update([['master_resource_group',id]]);
    if(content===doc.content&&(!online||id===m.active_group))throw Error(tr('配置中的所属组没有变化'));
    await request('config_validate',{id:file.id,revision:doc.revision,content});
    if(!form.isConnected||!$('dialog').open)return;
    if(!online||id===m.active_group)return fileEditor(file,doc,content);
    await confirmMove(m,doc,id,content,form);
   }catch(err){if(form.isConnected)$('admin-error').textContent=err.message}
  };
 }catch(err){if(epoch===generation&&$('dialog').open)modal(tr('设置所属组'),empty(err.message))}
}

function applyGroups(){
 ask(tr('重载实例'),tr('将重载 ')+node+tr(' 的 acl_master，重新读取主配置、全部服务及资源组。可能拉起已停止的服务并短暂中断控制台和其他服务。'),reloadGroups);
}
async function reloadGroups(){
 writing=true;
 const host=node;
 try{
  await request('group_apply');
  toast(tr('已请求重载，请核对资源监控中的实际额度'));
 }catch(e){toast(e.status?e.message:tr('连接中断，请刷新核对实例状态'))}
 finally{
  writing=false;
  setTimeout(()=>{if(user&&host===node&&page==='groups')refresh()},3000);
 }
}
function migrationForm(g){
 const tree=!!g,services=(data.resources||[]).filter(s=>s.kind==='service');
 const eligible=migrationFiles();
 const files=pickedServices.size?eligible.filter(f=>pickedServices.has(f.path)):eligible;
 const affected=tree?services.filter(s=>(s.group_path||'').split('/').includes(g.id)):[];
 const title=tree?tr('迁移整组 · ')+g.lineage:tr('批量迁移服务');
 const prefix=tree?'group_tree_':'group_batch_';
 const describe=s=>[esc(s.conf),esc(s.group_path||tr('未分组')),fmt(s.proc_total)];
 const choices=files.map((f,i)=>{
  const s=services.find(x=>x.conf===f.path);
  return `<label><input type="checkbox" name="members" value="${i}" ${pickedServices.has(f.path)?'checked':''}><span>${esc(f.id)} <em>${esc(s.group_path||tr('未分组'))}</em></span><small>${esc(f.path)}</small></label>`;
 }).join('');
 modal(title,`<form id="migration">
  ${tree?`<p>${tr("将同时迁移所有子组及以下服务，保留各层额度。")}</p>`+table([tr('配置路径'),tr('当前资源组'),tr('进程数')],affected.map(describe),tr('当前无运行服务')):
   '<fieldset><legend>'+(pickedServices.size?tr('已选服务 · ')+files.length:tr('选择 1 至 32 个服务'))+'</legend>'+ (choices||tr('没有可在线迁移的服务'))+'</fieldset>'}
  <label>${tree?tr('新父组'):tr('目标资源组')}<select name="dest">
  <option value="-">${tree?tr('提升为顶层组'):tr('移出资源组')}</option>${groupOptions(g?.parent,g?.id)}</select></label>
  <p class="sub">${tr("迁移会保存配置。已分配的内存可能继续计入原组，直到释放。")}</p>
  <div class="alert-text" id="admin-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">${tr("取消")}</button><button class="primary">${tr("迁移预检查")}</button></div></form>`);
 const form=$('migration'),epoch=generation;
 form.onsubmit=async e=>{
  e.preventDefault();
  const button=form.querySelector('.primary');
  button.disabled=true;
  try{
   const dest=form.elements.dest.value;
   const selected=new FormData(form).getAll('members').map(i=>files[i]);
   const args={id:tree?g.id:dest};
   if(tree){
    if(dest===(g.parent||'-'))throw Error(tr('请选择不同的父组'));
    Object.assign(args,{parent:dest,revision:g.revision});
   }else{
    if(!selected.length||selected.length>32)throw Error(tr('请选择 1 至 32 个服务'));
    const unchanged=selected.find(f=>(services.find(s=>s.conf===f.path)?.group||'-')===dest);
    if(unchanged)throw Error(unchanged.id+tr(' 已在目标位置，请取消勾选或更换目标'));
    const revisions=[];
    for(const f of selected){
     if(!form.isConnected||epoch!==generation)return;
     const doc=await request('config_read',{id:f.id});
     if(doc.approval)throw Error(f.id+tr(' 需要审批，不能批量迁移'));
     revisions.push(f.id+':'+doc.revision);
    }
    args.members=revisions.join(',');
   }
   if(!form.isConnected||epoch!==generation)return;
   const check=await request(prefix+'check',args);
   if(!form.isConnected||!$('dialog').open||epoch!==generation)return;
   const target=data.groups.find(x=>x.id===dest)?.lineage||(tree?tr('顶层'):tr('未分组'));
   const items=tree?affected:services.filter(s=>selected.some(f=>f.path===s.conf));
   modal(title,`<p class="verified">${icon('check')}${tr("预检查通过 · ")}${esc(check.transaction)}</p>
    <p>${tree?tr('新父组'):tr('目标资源组')} · <b>${esc(target)}</b></p>
    ${table([tr('服务配置'),tr('原组'),tr('进程数')],items.map(describe),tr('当前无运行服务'))}
    <div id="admin-error" class="alert-text"></div><div class="actions file-actions">
    <button data-action="close">${tr("取消")}</button><button class="primary" id="commit-migration">${tr("确认迁移并保存")}</button></div>`);
   $('commit-migration').onclick=()=>adminWrite(prefix+'move',args);
  }catch(err){if(form.isConnected)$('admin-error').textContent=err.message}
  finally{button.disabled=false}
 };
}
// Rebuild localized labels only when the language changes.
let serviceListFields,overviewFields,accountFields,releaseFields,roleNames,sections,labels,recordFields,policyFields,serviceFields,processFields,statFields,quotaFields,releaseLabels,alertFields,capacityUnit,thresholdRule,quotaHelp;
function localizeLabels(){
 releaseFields=releaseDefinitions();
 roleNames={admin:tr('管理员'),monitor:tr('监控'),viewer:tr('只读'),operator:tr('运维'),resource_admin:tr('资源管理员'),auditor:tr('审计员')};
 accountFields=accountDefinitions();
 sections={
  overview:[tr('运行概览'),'home',tr('工作台')],services:[tr('服务管理'),'server'],resources:[tr('资源监控'),'stack'],
  groups:[tr('资源组管理'),'stack'],policies:[tr('额度策略'),'tune'],alerts:[tr('告警事件'),'alarm',tr('监控与审计')],metrics:['Prometheus','pulse'],
  audit:[tr('操作审计'),'audit'],nodes:[tr('节点管理'),'node',tr('系统')],config:[tr('主配置'),'config'],files:[tr('配置管理'),'tune'],accounts:[tr('用户与权限'),'process'],releases:[tr('发布中心'),'stack'],
  help:[tr('在线帮助'),'book']
 };
 labels={resource_config_apply:tr('保存并立即生效'),resource_config_check:tr('资源配置预检查'),resource_group_move:tr('整组迁移'),resource_service_batch:tr('批量迁移'),migration_recovery:tr('迁移恢复'),group_tree_move:tr('整组迁移'),group_batch_move:tr('批量迁移'),config_publish:tr('发布配置'),config_validate:tr('参数校验'),config_restore:tr('回滚配置'),config_save:tr('保存配置'),config_backup:tr('手动备份'),user_create:tr('新建用户'),user_update:tr('修改权限'),user_rotate:tr('轮换令牌'),user_delete:tr('删除用户'),group:tr('资源组'),service:tr('服务'),worker:'Worker',permanent:tr('永久'),temporary:tr('临时'),timed:tr('限时'),all:tr('全部'),high:tr('超限'),recovered:tr('已恢复'),oom:'OOM',cpu:'CPU',memory:tr('内存'),tasks:tr('任务数'),start:tr('启动'),stop:tr('停止'),reload:tr('重载'),restart:tr('重启'),signal:tr('发送信号'),kill:tr('强制停止'),set:tr('调整额度'),reset:tr('恢复额度'),expire:tr('到期恢复'),resource_set:tr('调整额度'),resource_reset:tr('恢复额度'),active:tr('已绑定'),unmanaged:tr('未纳管'),inactive:tr('空闲'),unavailable:tr('不可用')};
 recordFields=recordDefinitions();
 overviewFields=overviewDefinitions();
 for(const prefix of ['resource_group_','group_','group_live_']){
  labels[prefix+'create']=tr('创建资源组');
  labels[prefix+'update']=tr('修改资源组');
  labels[prefix+'delete']=tr('删除资源组');
 }
 Object.assign(labels,{
  resource_service_move:tr('迁移服务'),group_service_move:tr('迁移服务'),
  group_move_check:tr('服务迁移预检查'),resource_migrate_check:tr('服务迁移预检查'),
  group_tree_check:tr('整组迁移预检查'),group_batch_check:tr('批量迁移预检查'),
  group_apply:tr('重载实例'),config_recover:tr('恢复配置'),
  release_create:tr('提交发布单'),release_recover:tr('恢复发布事务'),
  release_approve:tr('通过审批'),release_reject:tr('驳回'),release_cancel:tr('取消发布单'),
  release_promote:tr('继续发布'),release_run:tr('执行发布'),release_result:tr('发布结果')
 });
 policyFields={
  target:[tr('调额对象'),tr('这条策略作用于一个资源组、一项服务或单个工作进程。资源组按组名标识，服务按配置文件完整路径标识，工作进程按进程编号标识。')],
  permanent:[tr('永久额度'),tr('保存在管理进程的策略文件中，重启后仍可生效，不改写服务配置。单个工作进程不能设置永久额度。')],
  temporary:[tr('临时额度'),tr('覆盖同一参数的永久值和原配置。重新加载配置、解除绑定或重启管理进程后可能失效。单个工作进程的调整随进程退出而失效。')],
  timed:[tr('限时额度'),tr('同一参数优先使用限时值。到期后尝试恢复仍有效的临时值、永久值或原配置。再次指定有效期会更新整个限时层的截止时间。')],
  expires_at:[tr('限时额度到期时间'),tr('按浏览器本地时间显示。原始值是以秒为单位的时间戳，0 表示没有到期时间。到期时会检查当前用量，实际恢复可能延迟。')],
  pending_restore:[tr('等待安全恢复'),tr('显示“是”表示到期恢复尚未成功，系统将自动重试。请核对内存、交换空间和任务数是否超过恢复后的上限。')]
 };
 serviceFields={
  status:[tr('查询状态码'),tr('管理接口返回的服务查询结果。200 表示查询成功。判断服务是否有进程在运行，请查看工作进程数。')],
  name:[tr('服务名称或地址'),tr('管理进程记录的服务名称。根据服务类型，这里可能是网络监听地址、本地套接字路径或服务标识。')],
  type:[tr('服务类型'),tr('表示服务接收请求的方式。无监听服务由管理进程启动，不依赖监听端口。套接字服务可以使用网络地址或本地路径。')],
  start:[tr('服务启动时间'),tr('管理进程记录的服务启动时间，按浏览器本地时间显示。未记录时显示“未提供”。各工作进程的启动时间见下方进程表。')],
  owner:[tr('运行用户'),tr('服务配置指定的工作进程运行账号，用于控制进程可访问的文件和系统资源。')],
  path:[tr('程序路径'),tr('管理进程启动服务时执行的程序路径。同一个程序可以配合不同配置文件运行多个服务。')],
  conf:[tr('配置文件路径'),tr('配置文件的完整路径是服务的唯一标识。启动、停止、重启及调额前，可用此路径核对目标服务。')],
  group_path:[tr('资源组路径'),tr('服务在启动目录中登记的资源组层级，从顶层资源组一直到直接所属组。')],
  version:[tr('服务版本'),tr('管理进程记录的服务版本标识。未指定版本时显示“未设置”。')],
  proc_max:[tr('最大进程数'),tr('服务允许同时运行的工作进程数量上限。控制组的任务数上限还会统计线程，两项限制分别生效。')],
  proc_prefork:[tr('预启动进程数'),tr('服务配置中指定的预先启动工作进程数量。预启动可减少首批请求等待进程创建的时间。')],
  proc_total:[tr('工作进程数'),tr('管理进程当前跟踪的该服务工作进程总数，包含空闲和忙碌的进程。为 0 时服务仍可能在等待请求。')],
  proc_avail:[tr('空闲进程数'),tr('管理进程记录的可用于接收工作的进程数。此值不能直接反映处理器是否空闲。')],
  throttle_delay:[tr('故障重试间隔'),tr('当管理进程因启动故障暂停创建新进程时，等待指定秒数后再解除暂停。此项与处理器限流无关。'),tr('秒')],
  listen_fd_count:[tr('监听描述符数'),tr('管理进程为该服务打开的监听文件描述符数量。无监听服务可以为 0。该值不代表已建立的连接数。')]
 };
 for(const [key,label,subject] of [
  ['fds',tr('文件描述符检查'),tr('进程打开的文件和套接字等描述符')],
  ['mem',tr('内存检查'),tr('进程的内存占用')],
  ['cpu',tr('处理器检查'),tr('进程的处理器使用情况')],
  ['io',tr('读写检查'),tr('进程的输入输出活动')],
  ['net',tr('网络检查'),tr('进程的网络活动')],
  ['limits',tr('资源限制检查'),tr('进程的系统资源限制')]
 ]){
  serviceFields['check_'+key]=[label,`${tr("服务配置项 master_check_")}${key}${tr(" 的开关，指示是否检查")}${subject}${tr("。这里显示配置状态，不能据此判断是否超限。")}`];
 }
 serviceListFields=serviceListDefinitions();
 processFields=[
  [tr('进程编号'),tr('操作系统为工作进程分配的编号。进程重启后编号可能改变，旧编号也可能被复用。'),'procs[].pid'],
  [tr('启动时间'),tr('本行工作进程的启动时间，按浏览器本地时间显示。进程重新拉起后，此时间会更新。'),'procs[].start'],
  [tr('资源'),tr('“查看资源”可打开该进程的资源详情。“共享服务额度”表示当前列表没有对应的独立进程资源记录。')]
 ];
 statFields={
  kind:[tr('对象类型'),tr('当前统计对象是资源组、服务或单个工作进程。组额度由整棵子树共享，服务额度由该服务的进程共享。')],
  pid:[tr('进程编号'),tr('当前工作进程的系统编号。进程重启后编号可能改变，操作前请核对服务配置路径。')],
  group:[tr('资源组名称'),tr('当前资源组的名称，或服务和工作进程直接加入的资源组。')],
  group_path:[tr('资源组路径'),tr('从顶层资源组到当前组的完整层级路径。路径中的各级额度都会约束当前对象。')],
  parent_group:[tr('父资源组'),tr('资源组路径中当前组的上一级。顶层资源组没有父组。')],
  group_depth:[tr('资源组层级'),tr('资源组路径包含的层数。顶层为第 1 层，每进入一个子组增加 1 层。')],
  services:[tr('服务总数'),tr('当前组及所有下级资源组内的服务数量。一个服务有多个工作进程时仍只计一次。')],
  direct_services:[tr('直属服务数'),tr('直接归属当前组的服务数量，不含下级组中的服务。')],
  proc_total:[tr('工作进程数'),tr('当前对象包含的工作进程数量。资源组汇总下级组的进程，线程不单独计入。')],
  conf:[tr('服务配置路径'),tr('服务配置文件的完整路径。acl_master 用它唯一标识服务。')],
  cgroup:[tr('内核控制组路径'),tr('当前对象在 Linux 控制组文件系统中的目录。内核通过该目录提供资源额度、用量和事件计数。')],
  state:[tr('资源管理状态'),tr('已绑定表示控制组可用。未激活表示组尚无活动绑定，未纳管表示未绑定独立控制组，不可用表示无法访问绑定目录。')],
  override_mode:[tr('最高生效额度层'),tr('同一字段按限时、临时、永久、原配置的优先级取值。这里显示最高覆盖层，其他字段仍可能取自较低层。')],
  runtime_override:[tr('运行额度已调整'),tr('当前有效额度与已加载的配置额度存在差异。可在额度策略中查看各层调整。')],
  expires_at:[tr('限时额度到期时间'),tr('按浏览器本地时间显示。到期时系统尝试恢复下层额度，若用量过高，恢复可能延迟。')],
  pending_restore:[tr('等待恢复额度'),tr('限时额度已到期但暂时无法恢复。系统会重试，可核对内存、交换空间及任务数是否超过恢复后的上限。')],
  sample_usec:[tr('采样间隔'),tr('最近两次有效采样之间实际经过的时间。处理器使用率由这一段时间内的用量增量计算。'),tr('微秒')],
  cpu_usage_percent:[tr('处理器使用率'),tr('最近采样间隔内实际消耗的处理器时间除以经过时间。100% 表示占用一个逻辑核心，多核并行时可超过 100%。'),'%'],
  cpu_limit_percent:[tr('处理器使用上限'),tr('本层每周期可用的处理器时间占周期时长的比例。100% 对应一个逻辑核心。即使本层不限，仍受上级额度约束。'),'%'],
  cpu_throttled_percent:[tr('处理器受限周期占比'),tr('最近采样间隔内，发生限流的调度周期数占全部统计周期数的百分比。例如 20% 表示每 10 个周期约有 2 个发生限流。'),'%'],
  cpu_period_us:[tr('处理器调度周期'),tr('内核按此周期补充处理器时间额度。例如周期为 100000 微秒、上限为 80% 时，每周期可用 80000 微秒。'),tr('微秒')],
  cpu_burst_us:[tr('处理器突发额度'),tr('允许短时额外使用的处理器时间上限，用于吸收短暂高峰。0 表示未启用突发额度。'),tr('微秒')],
  cpu_weight:[tr('处理器权重'),tr('同级任务竞争处理器时的相对分配权重。数值越大，竞争时通常分得越多，仍受额度上限约束。')],
  cpu_usage_usec:[tr('累计处理器用时'),tr('所有任务累计消耗的处理器时间，包含用户态和内核态。多个核心的用时会相加。'),tr('微秒')],
  cpu_user_usec:[tr('累计用户态用时'),tr('任务在用户空间执行应用代码所消耗的处理器时间。'),tr('微秒')],
  cpu_system_usec:[tr('累计内核态用时'),tr('内核为任务执行系统调用等工作所消耗的处理器时间。'),tr('微秒')],
  cpu_periods:[tr('累计调度周期数'),tr('内核记录的处理器带宽调度周期总数。可与受限周期数的增量一起判断限流频率。')],
  cpu_throttled_count:[tr('累计受限周期数'),tr('内核记录的发生处理器限流的周期总数。持续增长说明任务反复触及可用时间额度。')],
  cpu_throttled_usec:[tr('累计限流时长'),tr('任务因处理器额度不足受到限流的累计时间。并行执行时多个核心的限流时间可能累加。'),tr('微秒')],
  memory_current:[tr('当前内存用量'),tr('内核记入本控制组及其下级的内存，包括匿名内存、文件缓存和部分内核内存。')],
  memory_max:[tr('内存硬上限'),tr('本层内存用量的硬限制。达到上限且回收不足时可能触发内存不足事件并终止进程。')],
  memory_usage_percent:[tr('内存使用率'),tr('当前内存用量除以本层内存硬上限。未设置有限上限时无法计算该比例。'),'%'],
  memory_peak:[tr('内存峰值'),tr('内核自开始统计或重置峰值以来记录的最高内存用量，可用于评估高峰期需要的额度。')],
  memory_high:[tr('内存高水位'),tr('超过此值时内核会加强回收并限制内存分配速度，应用延迟可能上升。')],
  memory_low:[tr('内存低水位'),tr('内核尽量保护此范围内的内存。其他可回收内存不足时，仍可能回收受保护部分。')],
  memory_min:[tr('内存最低保护量'),tr('内核为本层提供的强保护额度。实际受保护的内存还取决于上级额度及同级分配。')],
  memory_swap_current:[tr('当前交换空间用量'),tr('当前对象占用的交换空间。持续增长并伴随内存压力时，可检查内存是否不足。')],
  memory_swap_max:[tr('交换空间上限'),tr('本层可使用的交换空间上限。0 表示禁止使用交换空间。')],
  memory_high_events:[tr('高水位限速次数'),tr('内存用量超过高水位，任务被限速并进入直接回收的累计次数。一次持续超限可能被记录多次。')],
  memory_max_events:[tr('触及内存硬上限次数'),tr('内核记录的内存分配即将突破硬上限的累计次数。回收成功时不一定终止进程。')],
  memory_oom_group:[tr('整组终止策略'),tr('开启时，内核在内存不足时可将该控制组及下级的可终止进程整体终止。该开关不控制事件通知。')],
  oom_score_adj:[tr('内存不足评分调整值'),tr('服务配置的进程终止评分调整量。正值增加内存不足时被选中的可能性，负值降低可能性，实际选择还受内存用量等因素影响。')],
  tasks_current:[tr('当前任务数'),tr('内核计入本层及其下级的任务数量，包含进程和线程，因此可能大于工作进程数。')],
  tasks_max:[tr('任务数上限'),tr('本层允许的任务数上限。达到上限后创建新进程或线程可能失败。')],
  tasks_max_events:[tr('任务数超限次数'),tr('内核因任务数限制拒绝创建新任务的累计次数。增长时可检查线程池及工作进程数量。')]
 };
 for(const [key,label,meaning] of [
  ['oom',tr('内存不足事件次数'),tr('内核进入内存不足处理的累计次数。一次事件不一定会终止进程。')],
  ['oom_kill',tr('内存不足终止进程数'),tr('因内存不足被内核终止的进程累计数量。一次事件可能终止多个进程。')],
  ['oom_group_kill',tr('内存不足整组终止次数'),tr('因内存不足发生整组终止的累计次数，按事件计数。')]
 ]){
  statFields[key]=[label,meaning+tr(' 通常包含下级控制组的事件。')];
  statFields['local_'+key]=[tr('本层')+label,meaning+tr(' 仅统计内核在当前层记录的事件，排除下级汇总。')];
 }
 for(const [key,label] of [['read',tr('读取')],['write',tr('写入')]]){
  statFields['io_'+key+'_bytes']=[tr('累计')+label+tr('字节数'),tr('内核汇总所有块设备的')+label+tr('数据量。相邻两次读数之差除以间隔秒数可估算每秒速率。'),tr('字节')];
  statFields['io_'+key+'_ops']=[tr('累计')+label+tr('次数'),tr('内核汇总所有块设备的')+label+tr('操作次数。相邻两次读数之差除以间隔秒数可估算每秒操作数。')];
 }
 for(const [resource,name] of [['cpu',tr('处理器')],['memory',tr('内存')],['io',tr('读写')]]){
  for(const [type,level,who] of [['some',tr('部分'),tr('至少一个')],['full',locale==='en'?'Full':tr('全部'),tr('全部')]]){
   const prefix=resource+'_pressure_'+type+'_';
   const text=locale==='en'?(type==='some'?'at least one active task':'all active tasks')+' stalled waiting for '+name:
    who+'活跃任务因等待'+name+'资源而停顿';
   for(const seconds of [10,60,300]){
    statFields[prefix+'avg'+seconds]=[name+tr('压力（')+level+' · '+seconds+tr(' 秒）'),
     locale==='en'?`Moving average of the percentage of time ${text} over the last ${seconds} seconds. Higher values indicate more contention.`:
      '最近 '+seconds+' 秒内，'+text+'的时间占比（移动平均）。数值越高，等待越明显。','%'];
   }
   statFields[prefix+'total_usec']=[name+tr('停顿总时长（')+level+(locale==='en'?')':'）'),locale==='en'?'Total time '+text+' over the entire tracking period.':text+'的累计时长。该计数覆盖整个统计期间。',tr('微秒')];
  }
 }
 quotaFields={cpu_percent:[tr('CPU 上限 (%)'),'80'],cpu_weight:[tr('CPU 权重'),'1–10000'],memory_max:[tr('内存硬上限'),'256M'],memory_high:[tr('内存高水位'),'192M'],tasks_max:[tr('任务数上限'),'64'],memory_swap_max:[tr('Swap 上限'),'0'],cpu_period_us:[tr('CPU 周期 (μs)'),'100000'],cpu_burst_us:[tr('CPU 突发 (μs)'),'0'],memory_low:[tr('内存低水位'),'64M'],memory_min:[tr('内存最低保护'),'32M'],memory_oom_group:[tr('整组 OOM'),'yes / no']};
 releaseLabels={paused:tr('健康检查未通过 · 已暂停'),pending:tr('待审批'),ready:tr('待执行'),observing:tr('灰度观察中'),completed:tr('发布成功'),
  running:tr('发布中'),rejected:tr('已驳回'),cancelled:tr('已取消'),rolled_back:tr('已回滚'),attention:tr('需人工核对'),
  reverting:tr('回滚中'),waiting:tr('待发布'),done:tr('已发布'),applying:tr('发布中'),restored:tr('已恢复'),failed:tr('失败'),uncertain:tr('需核对')};
 alertFields={
  alert_cpu_percent:[tr('CPU 告警 (%)'),'80'],alert_memory_percent:[tr('内存告警 (%)'),'85'],
  alert_tasks_percent:[tr('任务数告警 (%)'),'90'],alert_oom:[tr('OOM 事件通知'),'yes / no']
 };
 capacityUnit=tr('可填整数字节或带 K、M、G、KiB、MiB、GiB 的整数，按 1024 进制换算。');
 thresholdRule=tr('填 1～100 的整数，填 0 或留空关闭。连续两次采样达到阈值时告警，连续两次低于阈值时通知恢复。');
 quotaHelp={
  resource_group:[tr('标识当前资源组。服务和子组通过组名引用它。'),
   tr('组名必须唯一。创建后不能在此处改名。'),'demo_apps'],
  resource_parent:[tr('指定上级资源组，让同一父组下的服务和子组共享父组额度。'),
   tr('留空表示顶层组。不能选自身或后代。在线调整父组请使用「迁移整组」。'),'demo_east'],
  master_resource_group:[tr('让当前服务和同组的其他服务共享组额度。服务和 worker 的独立限制仍然生效。'),
   tr('填写已存在的组名，不要填写完整层级路径。留空表示不加入资源组。'),'demo_apps'],
  oom_score_adj:[tr('内存耗尽时，正值让进程更容易被选中终止，负值降低被选中的可能性。内存占用也会影响结果，不能保证终止顺序。'),
   tr('填 −1000 到 1000 的整数。留空继承 acl_master 的值，0 清除调整。−1000 排除该进程，避免对全组使用。重启 worker 后生效。'),'300'],
  cpu_percent:[tr('限制本层可用的 CPU 时间。100 表示一个逻辑 CPU，200 表示两个。多个任务共享本层额度。'),
   tr('填正数，最多两位小数，不加百分号。每周期可用时间至少为 1000 微秒。'),'80'],
  cpu_weight:[tr('CPU 繁忙时按权重在同级之间分配可用时间。权重 200 与 100 的两方同时竞争时，前者通常可分得约两倍时间。'),
   tr('填 1～10000 的整数，默认 100。权重不保证最低算力，也不能突破 CPU 上限。'),'200'],
  memory_max:[tr('限制本层的内存总用量。触及上限且回收不足时，可能触发 OOM 并终止进程。'),
   tr('必须大于 0。')+capacityUnit,'256M'],
  memory_high:[tr('超过高水位后，内核会加强内存回收并限制分配速度。用它在达到硬上限前减缓内存增长。'),
   tr('允许短时超出。设置了同层内存硬上限时，高水位不能高于该上限。')+capacityUnit,'192M'],
  tasks_max:[tr('限制本层的进程和线程总数。达到上限后，创建新进程或线程可能失败。'),
   tr('填正整数。为每个 worker 的辅助线程预留空间。服务的 worker 数量仍由 master_maxproc 单独控制。'),'64'],
  memory_swap_max:[tr('限制本层可使用的交换空间，减少换页带来的延迟。该额度与内存硬上限分开计算。'),
   tr('填 0 禁止使用 Swap，留空则不在本层显式限制。')+capacityUnit,'0'],
  cpu_period_us:[tr('指定 CPU 额度的结算周期。周期为 100000 微秒且 CPU 上限为 80 时，每周期可用 80000 微秒。'),
   tr('填 1000～1000000 的整数，单位为微秒，默认 100000。必须同时设置本层 CPU 上限。'),'100000'],
  cpu_burst_us:[tr('允许把此前未用完的部分 CPU 时间用于短时突发负载，适合偶尔出现请求高峰的服务。'),
   tr('填非负整数，单位为微秒，默认 0。必须有同层 CPU 上限，且不能超过单周期配额。非零值需要内核支持。'),'10000'],
  memory_low:[tr('内存紧张时，内核会优先回收其他可回收内存，尽量保留本层低水位以内的用量。'),
   tr('保护效果受上级额度影响，内存紧张时仍可能被回收。')+capacityUnit,'64M'],
  memory_min:[tr('为关键任务提供比低水位更强的保护。内核通常不会回收有效保护范围内的内存。'),
   tr('实际保护量受上级额度约束。设置过高会减少可回收内存，增加 OOM 风险。')+capacityUnit,'32M'],
  memory_oom_group:[tr('开启后，本层发生 OOM 并被选中整体终止时，内核会一起终止本层及其下级可被终止的进程，适合必须一起退出的任务。'),
   tr('选是（yes）或否（no），默认否。组级开启可能连带终止其他服务，普通负分不能避免。仅需通知时请用「OOM 事件通知」。'),'no'],
  alert_cpu_percent:[tr('按实际 CPU 使用量占本层 CPU 上限的比例告警。例如上限为 200，阈值为 80，使用量达到 1.6 个逻辑 CPU 即达到阈值。'),
   tr('启用时须配置同层 CPU 上限。')+thresholdRule,'80'],
  alert_memory_percent:[tr('按当前内存用量占本层内存硬上限的比例告警。例如硬上限为 1G，阈值为 75 时，达到 768M 即达到阈值。'),
   tr('启用时须配置同层内存硬上限。')+thresholdRule,'75'],
  alert_tasks_percent:[tr('按进程和线程总数占本层任务数上限的比例告警，便于提前发现线程增长或进程堆积。'),
   tr('启用时须配置同层任务数上限。')+thresholdRule,'90'],
  alert_oom:[tr('监测内存不足和进程被 OOM 终止的事件。每个采样窗口合并通知新增事件，便于排查异常退出。'),
   tr('选是（yes）或否（no），默认否。需要内存控制器。可以独立开启，不会改变 OOM 终止策略。'),'yes']
 };
}

const preference='acl.master_web.language';
let locale='zh-CN';
try{if(localStorage.getItem(preference)==='en')locale='en'}catch{}
function countLabel(n,suffix,singular){
 return locale==='en'?n+' '+singular+(n===1?'':'s'):n+suffix;
}
function tr(text){
 return locale==='en'&&Object.hasOwn(english,text)?english[text]:text;
}
const quotaErrors={
 'worker inventory changed or unsafe quota':'进程状态已变化或额度不安全，请检查内存用量、任务数和已有策略。',
 'unsafe or stale service configuration':'配置版本已变化或文件权限不安全，请刷新后重试。',
 'only quota, alert and group settings can be applied live':'在线应用仅支持额度、告警阈值和资源组归属。其他修改请另行保存或发布。',
 'invalid resource settings or unknown group':'资源参数无效或目标资源组尚未加载。',
 'quota transaction rolled back':'保存失败，原有额度已恢复。',
 'incomplete quota rollback':'额度回滚未完成，请立即核对配置和实际额度。'
};
const messageKeys=Object.keys(serverMessages).sort((a,b)=>b.length-a.length);
function apiMessage(message){
 if(typeof message==='string'&&locale!=='en'&&Object.hasOwn(quotaErrors,message))return quotaErrors[message];
 if(typeof message!=='string'||locale!=='en'||!/[\u4e00-\u9fff]/.test(message))return message;
 let result=message;
 for(const key of messageKeys)if(result.includes(key))result=result.replaceAll(key,serverMessages[key]);
 return result;
}

// Capture only the original shell, before any account or node data is rendered.
const shellTranslations=[];
function collectShellText(){
 const walk=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);
 while(walk.nextNode()){
  const node=walk.currentNode,original=node.data,key=original.trim();
  if(Object.hasOwn(english,key))shellTranslations.push(()=>node.data=original.replace(key,tr(key)));
 }
 for(const attr of ['title','aria-label','placeholder']){
  for(const el of document.querySelectorAll('['+attr+']')){
   const key=el.getAttribute(attr);
   if(Object.hasOwn(english,key))shellTranslations.push(()=>el.setAttribute(attr,tr(key)));
  }
 }
}
function revealLabel(){
 const button=$('signin').querySelector('[data-action=reveal]');
 button.title=tr($('token').type==='password'?'显示令牌':'隐藏令牌');
 button.setAttribute('aria-label',button.title);
}
function applyLocale(){
 document.documentElement.lang=locale;
 localizeLabels();
 shellTranslations.forEach(update=>update());
 revealLabel();
 for(const b of document.querySelectorAll('.language')){
  b.lang=locale==='en'?'zh-CN':'en';
  b.textContent=locale==='en'?'中文':'English';
  b.title=locale==='en'?'Switch to Chinese':'切换到英文';
 }
 if(!user)return;
 $('roles').textContent=roleText(user.roles);
 $('page').textContent=$('title').textContent=sections[page][0];
 if(page==='help')return go('help',tab);
 const state=$('state');
 state.textContent=state.className==='online'?(page==='files'?tr('配置管理'):page==='accounts'?tr('本机管理'):tr('在线')):
  state.className==='offline'?tr('连接异常'):tr('连接中');
 updateTimestamp();
 const query=$('search')?.value;
 navigation();filters();
 if($('search'))$('search').value=query||'';
 if(Object.keys(data).length)render();
 else $('view').innerHTML=empty(tr('正在读取节点数据…'),'refresh');
}
function changeLanguage(language){
 locale=language;
 try{localStorage.setItem(preference,locale)}catch{}
 $('login-error').textContent='';
 applyLocale();
}
collectShellText();
for(const button of document.querySelectorAll('.language')){
 button.onclick=()=>changeLanguage(locale==='en'?'zh-CN':'en');
}
applyLocale();
