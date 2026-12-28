'use strict';
const $ = id => document.getElementById(id);
const esc = v => String(v ?? '').replace(/[&<>"']/g, c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const paths={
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
const roleNames={admin:'管理员',monitor:'监控',viewer:'只读',operator:'运维',resource_admin:'资源管理员',auditor:'审计员'};
const sections={
 overview:['运行概览','home','工作台'],services:['服务管理','server'],resources:['资源监控','stack'],
 groups:['资源组管理','stack'],policies:['额度策略','tune'],alerts:['告警事件','alarm','监控与审计'],metrics:['Prometheus','pulse'],
 audit:['操作审计','audit'],nodes:['节点管理','node','系统'],config:['主配置','config'],files:['配置管理','tune'],accounts:['用户与权限','process'],releases:['发布中心','stack']
};
const labels={resource_group_move:'整组迁移',resource_service_batch:'批量迁移',migration_recovery:'迁移恢复',group_tree_move:'整组迁移',group_batch_move:'批量迁移',config_publish:'发布配置',config_validate:'参数校验',config_restore:'回滚配置',config_save:'保存配置',config_backup:'手动备份',user_create:'新建用户',user_update:'修改权限',user_rotate:'轮换令牌',user_delete:'删除用户',group:'资源组',service:'服务',worker:'Worker',permanent:'永久',temporary:'临时',timed:'限时',all:'全部',high:'超限',recovered:'已恢复',oom:'OOM',cpu:'CPU',memory:'内存',tasks:'任务数',start:'启动',stop:'停止',reload:'重载',restart:'重启',signal:'发送信号',kill:'强制停止',set:'调整额度',reset:'恢复额度',expire:'到期恢复',resource_set:'调整额度',resource_reset:'恢复额度',active:'已绑定',unmanaged:'未纳管',inactive:'空闲',unavailable:'不可用'};
let token='',user,node='',page='overview',tab='',keyword='',generation=0,timer,toastTimer,busy=false;
let data={},historyPoints=[],refs=[],writing=false;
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
const prettyTime=t=>t?new Date(+t*1000).toLocaleString('zh-CN',{hour12:false}):'—';
const clock=()=>new Date().toLocaleTimeString('zh-CN',{hour12:false});
const number=(v,d=1)=>Number(v).toLocaleString('zh-CN',{maximumFractionDigits:d});
const fmt=(v,s='')=>v==='max'?'不限':v==null?'—':number(v,2)+s;
const bytes=n=>n==='max'?'不限':n==null?'—':n>=1073741824?number(n/1073741824,2)+' GiB':number(n/1048576)+' MiB';
const name=path=>(path||'').split('/').pop().replace(/\.(cf|conf)$/,'');
const identity=r=>r.target||(r.pid?'pid:'+r.pid:r.kind==='group'?r.group:r.conf);
const title=r=>r.pid?'PID '+r.pid:r.kind==='group'?r.group:name(r.conf)||r.name;
const target=id=>id.startsWith('/')?{path:id}:id.startsWith('pid:')?{pid:Number(id.slice(4))}:{group:id};
const match=(...values)=>!keyword||values.join(' ').toLowerCase().includes(keyword.toLowerCase());
function toast(text){
 clearTimeout(toastTimer);$('toast').textContent=text;$('toast').hidden=false;
 toastTimer=setTimeout(()=>$('toast').hidden=true,4000);
}
function logout(){
 token='';user=null;basket=[];needsRecovery=false;generation++;clearInterval(timer);data={};refs=[];historyPoints=[];
 $('shell').hidden=true;$('login').hidden=false;$('dialog').close();$('view').replaceChildren();
 $('dialog-body').replaceChildren();$('token').value='';$('token').type='password';$('token').focus();
}
async function request(cmd,params={},host=node){
 const cred=token;
 const res=await fetch('/api',{method:'POST',headers:{'Content-Type':'application/json',Authorization:'Bearer '+cred},
  body:JSON.stringify({node:host,cmd,...params}),signal:AbortSignal.timeout(cmd==='config_publish'?65000:26000)});
 if(res.status===401&&cred===token){logout();$('login-error').textContent='令牌无效或已撤销，请重新登录';}
 if(res.ok&&cmd==='metrics')return await res.text();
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
 if(!res.ok||out.status!==200){const err=Error(out.msg||'请求失败，请刷新确认');err.status=res.status;throw err}
 return out;
}
$('signin').onsubmit=async e=>{
 e.preventDefault();const btn=e.target.querySelector('[type=submit]');
 btn.disabled=true;$('login-error').textContent='';token=$('token').value.trim();
 try{
  user=await request('session',{},'');
  if(!user.data?.length)throw Error('该账号未分配节点');
  $('token').value='';$('login').hidden=true;$('shell').hidden=false;
  $('node').innerHTML=user.data.map(n=>`<option>${esc(n.id)}</option>`).join('');
  $('username').textContent=user.name;$('avatar').textContent=user.name[0].toUpperCase();
  $('roles').textContent=user.roles.split(',').map(k=>roleNames[k]||k).join(' · ');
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
function schedule(){clearInterval(timer);if(+$('interval').value)timer=setInterval(()=>{if(!document.hidden&&!$('dialog').open&&!busy)refresh()},+$('interval').value*1000)}
$('interval').onchange=schedule;
function go(next,selected=''){
 if(!pages().includes(next))return;
 data={};refs=[];$('state').textContent='连接中';$('state').className='';page=next;tab=selected||({resources:'tree',alerts:'active',audit:'resource'}[next]||'');keyword='';
 $('shell').classList.remove('open');$('page').textContent=$('title').textContent=sections[page][0];
 $('updated').textContent='';$('warning').hidden=true;$('view').innerHTML=empty('正在读取节点数据…','refresh');
 navigation();filters();schedule();refresh();window.scrollTo(0,0);
}
function filters(){
 const choices={resources:{tree:'全部层级',group:'资源组',service:'服务',worker:'Worker'},alerts:{active:'当前告警',history:'历史事件'},audit:{resource:'资源审计',migration:'迁移事务',web:'Web 操作'}}[page];
 const input=['overview','config','nodes'].includes(page)?'':'<input id="search" type="search" aria-label="搜索" placeholder="搜索名称、路径、PID 或关键词">';
 $('filters').innerHTML=(choices?'<div class="tabs">'+Object.entries(choices).map(([k,v])=>`<button data-tab="${k}" class="${tab===k?'active':''}">${v}</button>`).join('')+'</div>':'')+input;
 if($('search'))$('search').oninput=e=>{keyword=e.target.value.trim();render()};
}
async function refresh(){
 const epoch=++generation,host=node;
 busy=true;
 const items={};
 if(['overview','services'].includes(page))Object.assign(items,{services:'list',catalog:'catalog'});
 if(['overview','services','resources'].includes(page))items.resources='resource_list';
 if(canObserve()&&['overview','alerts'].includes(page))items.alerts='resource_alerts';
 if(page==='alerts'&&tab==='history')items.history='resource_history';
 if(page==='policies')items.policies='resource_overrides';
 if(page==='audit')items.audit=tab==='web'?'web_audit':'resource_audit';
 if(page==='releases')items.releases='release_list';
 if(page==='groups')Object.assign(items,{groups:'group_list',resources:'resource_list',files:'config_list',catalog:'catalog'});
 if(page==='files')items.files='config_list';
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
   try{const r=await request(cmd,{},host);if(key==='groups'){next.online=r.online===1;next.batch=next.online&&r.batch===1}next[key]=cmd==='metrics'?r:r.data||[]}
   catch(e){errors.push(cmd+' · '+e.message);next[key]=null}
  }));
  if(epoch!==generation||!user||$('dialog').open)return;
  const online=page==='nodes'?next.nodes.some(r=>r.id===host&&!r.error):Object.keys(items).some(k=>k!=='catalog'&&next[k]!=null);
  $('state').textContent=online?(page==='files'?'配置管理':page==='accounts'?'本机管理':'在线'):'连接异常';$('state').className=online?'online':'offline';
  $('warning').hidden=!errors.length;$('warning').textContent=errors.join(' / ');
  $('updated').textContent=clock()+' 更新';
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
function table(headers,rows,message='暂无匹配记录'){
 if(!rows.length)return empty(message,'search');
 return `<div class="scroll"><table><thead><tr>${headers.map(h=>`<th>${esc(h)}</th>`).join('')}</tr></thead><tbody>${rows.map(cells=>'<tr>'+cells.map(v=>`<td>${v}</td>`).join('')+'</tr>').join('')}</tbody></table></div>`;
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
function chart(key,label,color){
 const points=historyPoints,vals=points.map(p=>p[key]).filter(n=>n!=null),last=points.at(-1)?.[key];
 const show=key==='cpu'?n=>fmt(n,'%'):bytes;
 if(!vals.length)return `<div class="panel chart"><h2>${label}</h2>${empty('等待有效采样','pulse')}</div>`;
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
 return `<section class="panel chart"><div class="bar"><h2>${label}</h2><small>服务合计 · ${vals.length} 个采样</small></div>
 <strong>${show(last)}</strong><div style="position:relative;padding-left:58px">
 ${[1,.75,.5,.25,0].map(v=>`<small style="position:absolute;left:0;top:${y(max*v)-9}px;font-size:10px">${show(max*v)}</small>`).join('')}
 <svg class="plot" viewBox="0 0 1000 145" preserveAspectRatio="none"><defs><linearGradient id="${key}" x2="0" y2="1"><stop stop-color="${color}" stop-opacity=".22"/><stop offset="1" stop-color="${color}" stop-opacity=".02"/></linearGradient></defs>
 ${[8,40.5,73,105.5,138].map(h=>`<path d="M0 ${h}H1000" vector-effect="non-scaling-stroke" stroke="#e6ebf3" stroke-dasharray="4 4"/>`).join('')}${lines}</svg></div>
 <div class="axis"><span>${points[0].time}</span><span>${points.length>1?points.at(-1).time:'首次采样'}</span></div></section>`;
}


function services(){
 const active=data.services||[], present=new Set(active.map(s=>s.conf));
 const stopped=data.services?(data.catalog||[]).filter(s=>!present.has(s.conf)).map(s=>({...s,stopped:true})):[];
 return [...active,...stopped].map(s=>({...s,resource:data.resources?.find(r=>r.kind==='service'&&r.conf===s.conf),
  managed:data.catalog?.some(r=>r.conf===s.conf)}));
}
function serviceTable(overview){
 const list=services().filter(s=>match(s.conf,s.path,s.name,s.resource?.group_path,...(s.procs||[]).map(p=>p.pid)));
 const rows=(overview?list.slice(0,8):list).map(s=>{
  const r=s.resource||{},ops=[action('详情','detail',s)];
  if(!overview)ops.push(resourceActions(s.resource||{kind:'service',conf:s.conf}));
  if(!overview&&role('operator')){
   if(!s.stopped)ops.push(action('重启','restart',s));
   if(!s.is_self)ops.push(action(s.stopped?'启动':'停止',s.stopped?'start':'stop',s,s.stopped?'link':'link warn'));
  }
  const cells=[cell(name(s.conf),s.name||s.conf),s.stopped?status('已停止','grey'):s.proc_total?status('运行中'):status('待命','gold'),
   esc(r.group_path||s.group_path||'—'),fmt(s.proc_total)+(s.proc_max?` <small>/ ${s.proc_max}</small>`:''),
   usage(r.cpu_usage_percent,r.cpu_limit_percent),usage(r.memory_current,r.memory_max,true)];
  if(!overview)cells.push(esc(s.owner||'—'));
  return cells.concat(`<div class="actions">${ops.join('')}</div>`);
 });
 const headers=['服务名称','状态','资源组','进程数','CPU / 上限','内存 / 上限'];
 if(!overview)headers.push('运行用户');
 return panel(overview?'服务状态':'服务列表',table([...headers,'操作'],rows,data.services?'没有匹配的服务':'服务数据不可用'),
  overview?`<button data-page="services" class="link">全部服务 ${icon('arrow')}</button>`:'',list.length);
}
function overview(){
 const active=data.services,resources=data.resources;
 const stats=[
  ['服务总数',active?.length,'server','services','#315fea','#eaf0ff'],
  ['Worker 进程',active?.reduce((n,s)=>n+(s.proc_total||0),0),'process','resources','#078879','#ddf7ef','worker'],
  ['资源组',resources?.filter(r=>r.kind==='group').length,'stack','resources','#7651cd','#f1ecff','group'],
  canObserve()?['当前告警',data.alerts?.length,'alarm','alerts','#d67816','#fff2de']:['运行中服务',active?.filter(s=>s.proc_total).length,'pulse','services','#d67816','#fff2de']
 ];
 return '<div class="cards">'+stats.map(([label,value,key,to,color,tint,view])=>`<button class="card" data-page="${to}" data-sub="${view||''}"><div><span>${label}</span><strong>${value??'—'}</strong></div><div class="tile" style="--tone:${color};--tint:${tint}">${icon(key)}</div></button>`).join('')+'</div>'+
 `<div class="charts">${chart('cpu','CPU 使用量','#3969eb')}${chart('memory','内存用量','#0ba78f')}</div>`+
 serviceTable(true)+(data.alerts?.length?alertTable(data.alerts.slice(0,5)):'');
}
const canConfigure=()=>role('admin')&&user.nodes==='*'&&user.groups==='*';
function resourceActions(r){
 const config=canConfigure()&&r.kind==='service'?action('资源设置','quota',r):'';
 const live=canEdit()&&r.state==='active'?action('在线调额','edit',r):'';
 return config+live;
}
function resources(){
 const list=(data.resources||[]).filter(r=>(tab==='tree'||r.kind===tab)&&match(r.group_path,r.conf,r.pid));
 const order=r=>[r.group_path||'~',r.conf||'',r.pid||''].join('\x01');
 list.sort((a,b)=>order(a)<order(b)?-1:order(a)>order(b)?1:0);
 const rows=list.map(r=>{
  const depth=tab==='tree'?Math.max(0,(r.group_depth||0)+(r.kind==='group'?-1:r.pid?1:0)):0;
  const actions=action('详情','resource',r)+resourceActions(r);
  return [cell(title(r),r.kind==='group'?r.group_path:r.conf,r.pid?'process':r.kind==='group'?'stack':'server',depth),
   esc(labels[r.kind]),status(labels[r.state]||r.state,r.state==='active'?'':'grey'),fmt(r.proc_total),
   usage(r.cpu_usage_percent,r.cpu_limit_percent),usage(r.memory_current,r.memory_max,true),
   fmt(r.tasks_current)+' / '+fmt(r.tasks_max),fmt(r.oom_kill),actions];
 });
 return panel('资源用量',table(['对象','类型','状态','进程','CPU / 上限','内存 / 上限','任务 / 上限','OOM 击杀','操作'],rows),
  '<small>父级用量已包含子级</small>',rows.length);
}
function policies(){
 const rows=(data.policies||[]).filter(r=>match(...Object.values(r))).map(r=>[
  cell(name(r.target),r.target,'tune'),esc(r.permanent||'—'),esc(r.temporary||'—'),esc(r.timed||'—'),
  r.pending_restore?status('等待安全恢复','gold'):prettyTime(r.expires_at),
  action('详情','policy',r)+(canEdit()?action('恢复','reset',r):'')]);
 return panel('额度覆盖',table(['目标','永久','临时','限时','到期时间','操作'],rows,'未设置额度覆盖'),'<small>优先级从高到低为限时、临时、永久、配置</small>',rows.length);
}
function alertTable(items){
 const rows=items.filter(r=>match(...Object.values(r),labels[r.event],labels[r.metric])).map(r=>[
  status(labels[r.event]||r.event,r.event==='recovered'?'':'red'),
  cell(r.pid?'PID '+r.pid:r.kind==='group'?r.group:name(r.conf),r.group_path||r.conf,'alarm'),
  esc(labels[r.metric]||r.metric),r.event==='oom'?`触发 ${fmt(r.oom_delta)} · 击杀 ${fmt(r.oom_kill_delta)}`:fmt(r.usage_percent,'%')+' / '+fmt(r.threshold_percent,'%'),
  prettyTime(r.timestamp),action('详情','record',r)]);
 return panel(tab==='history'?'历史事件':'当前告警',table(['状态','目标','指标','用量 / 阈值','发生时间','操作'],rows,'暂无告警事件'),'',rows.length);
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
  const result=r.msg==='preflight passed'?'预检查通过':r.msg==='committed'?'已提交':
   r.msg?.includes('after interruption')?'启动时已恢复':r.status===102?'待核实':
   r.msg?.startsWith('rolled back')?'已回退':r.msg?.includes('incomplete')?'回退不完整':'未提交';
  return [cell(r.transaction,prettyTime(r.timestamp),'audit'),esc(labels[r.action]||r.action),
   esc(r.source),esc(r.before||'—'),esc(r.after||r.target),status(result,r.status===200?'':r.status===102?'grey':'red'),
   action('详情','record',r)];
 });
 return panel('迁移事务',table(['事务号','操作','来源','原路径','目标','结果','操作详情'],rows,'暂无迁移记录'),
  '<small>按事务号合并最近的资源审计记录</small>',rows.length);
}
function audit(){
 if(tab==='migration')return migrationHistory();
 const rows=(data.audit||[]).filter(r=>match(...Object.values(r))).map(r=>[
  prettyTime(r.timestamp),esc(r.user||r.source),esc(labels[r.action]||r.action),
  r.transaction?cell(r.target,r.transaction):esc(r.target||'—'),esc(labels[r.mode]||r.mode||'—'),esc(r.reason||'—'),
  status(r.msg==='preflight passed'?'预检查通过':r.status===200?'成功':r.status===102?'请求':r.status+' 失败',r.status===200?'':r.status===102?'grey':'red'),action('详情','record',r)]);
 return panel(tab==='web'?'Web 操作记录':'资源变更审计',table(['时间','来源','操作','目标','模式','原因','结果','详情'],rows),'',rows.length);
}
function metrics(){
 const rows=(data.metrics||'').split('\n').filter(l=>l&&!l.startsWith('#')&&match(l)).map(l=>{
  const i=l.lastIndexOf(' '),k=l.indexOf('{');
  return [esc(l.slice(0,k<0?i:k)),esc(l.slice(i+1)),esc(k<0?'':l.slice(k,i)),action('详情','record',{sample:l})];
 });
 return panel('Prometheus 指标',table(['指标名','采样值','标签','操作'],rows),
  data.metrics?'<button data-action="export">导出文本</button>':'',rows.length);
}
const keys={transaction:'迁移事务',request:'请求内容',conf:'配置路径',path:'程序路径',name:'服务地址',owner:'运行用户',type:'服务类型',start:'启动时间',version:'版本',proc_total:'进程数',proc_avail:'空闲进程',proc_max:'最大进程',proc_prefork:'预启动进程',group:'资源组',group_path:'组路径',pid:'PID',reason:'原因',before:'调整前',after:'调整后',source:'来源',mode:'调整模式',override_mode:'额度来源',permanent:'永久',temporary:'临时',timed:'限时',timestamp:'时间',target:'目标',expires_at:'到期时间',cpu_limit_percent:'CPU 上限 (%)',cpu_usage_percent:'CPU 使用量 (%)',memory_max:'内存上限',memory_current:'当前内存',tasks_max:'任务上限',tasks_current:'当前任务',pending_restore:'等待恢复',event:'事件',metric:'指标',status:'状态码',action:'操作',user:'账号'};
function fields(r){
 return '<dl>'+Object.entries(r||{}).filter(([k,v])=>v!=null&&v!==''&&typeof v!=='object'&&!['managed','stopped','is_self'].includes(k)).map(([k,v])=>{
  if(['timestamp','expires_at','start'].includes(k))v=prettyTime(v);
  if(['memory_current','memory_max','memory_peak','memory_high','memory_low','memory_min','memory_swap_max','memory_swap_current'].includes(k))v=bytes(v);
  return `<dt>${esc(keys[k]||k)}</dt><dd class="mono">${esc(v)}</dd>`;
 }).join('')+'</dl>';
}
function render(){
 if(!user||!Object.keys(data).length)return;
 refs=[];
 const host=$('view'),scrolls=Array.from(host.querySelectorAll('.scroll'),x=>x.scrollLeft);
 switch(page){
 case 'overview':host.innerHTML=overview();break;
 case 'services':host.innerHTML=serviceTable(false);break;
 case 'resources':host.innerHTML=resources();break;
 case 'alerts':host.innerHTML=alertTable((tab==='active'?data.alerts:data.history)||[]);break;
 case 'groups':host.innerHTML=groupTable();break;
 case 'policies':host.innerHTML=policies();break;
 case 'audit':host.innerHTML=audit();break;
 case 'metrics':host.innerHTML=metrics();break;
 case 'nodes':host.innerHTML=panel('已授权节点',table(['节点','连接状态','服务数','进程数','操作'],(data.nodes||[]).map(n=>[
  cell(n.id,n.error||'acl_master','node'),status(n.error?'离线':'在线',n.error?'red':''),fmt(n.services?.length),fmt(n.services?.reduce((a,b)=>a+b.proc_total,0)),action('进入节点','node',n)])));break;
 case 'releases':host.innerHTML=releaseTable();break;
 case 'accounts':host.innerHTML=accountTable();break;
 case 'files':host.innerHTML=configTable();break;
 case 'config':host.innerHTML=panel('acl_master 当前配置',data.config?fields(Array.isArray(data.config)?Object.assign({},...data.config):data.config):empty('配置不可用'),'<small>只读</small>');break;
 }
 host.querySelectorAll('.scroll').forEach((el,i)=>el.scrollLeft=scrolls[i]||0);
}


$('dialog').oncancel=e=>{if(writing)e.preventDefault()};
function modal(label,html){
 generation++;busy=false;
 $('dialog-body').innerHTML=`<div class="bar"><h2>${esc(label)}</h2><button class="flat" data-action="close" aria-label="关闭">${icon('close')}</button></div><div class="dialog-content">${html}</div>`;
 if(!$('dialog').open)$('dialog').showModal();
 $('dialog').scrollTop=0;
}
function controls(r){
 return canEdit()?`<div class="actions">${action('恢复额度','reset',r,'')+action('调整额度','edit',r,'primary')}</div>`:'';
}
function serviceDetails(s){
 const procs=(s.procs||[]).map(p=>[fmt(p.pid),prettyTime(p.start),data.resources?.some(r=>r.pid===p.pid)?action('查看资源','resource',{kind:'worker',pid:p.pid}):'共享服务额度']);
 const ops=[resourceActions(s.resource||{kind:'service',conf:s.conf})];
 if(s.resource?.state==='active')ops.push(action('资源详情','resource',s.resource,''));
 if(role('operator')){
  const commands=s.stopped?['start']:s.is_self?['reload','restart']:['reload','restart','stop',...(role('admin')?['signal','kill']:[])];
  commands.forEach(k=>ops.push(action(labels[k],k,s,['kill','stop'].includes(k)?'warn':'')));
 }
 modal('服务详情 · '+name(s.conf),fields(s)+table(['进程 PID','启动时间','资源'],procs,'当前没有运行中的 worker')+`<div class="actions">${ops.join('')}</div>`);
}
async function resourceDetails(s){
 const id=identity(s);
 modal('资源详情',empty('读取中…','refresh'));
 const epoch=generation;
 try{
  const result=await request('resource_stat',target(id));
  if(!$('dialog').open||epoch!==generation)return;
  const r=result.data?.find(v=>identity(v)===id);
  if(!r)throw Error('资源已退出');
  modal('资源详情 · '+title(r),`<p class="sub">${esc(id)}</p>`+fields(r)+`<div class="actions">${resourceActions(r)}${canEdit()&&r.state==='active'?action('恢复额度','reset',r):''}</div>`);
 }catch(e){if($('dialog').open&&epoch===generation)modal('资源详情',empty(e.message))}
}
const quotaFields={cpu_percent:['CPU 上限 (%)','80'],cpu_weight:['CPU 权重','1–10000'],memory_max:['内存硬上限','256M'],memory_high:['内存高水位','192M'],tasks_max:['任务数上限','64'],memory_swap_max:['Swap 上限','0'],cpu_period_us:['CPU 周期 (μs)','100000'],cpu_burst_us:['CPU 突发 (μs)','0'],memory_low:['内存低水位','64M'],memory_min:['内存最低保护','32M'],memory_oom_group:['整组 OOM','yes / no']};
function editor(r,reset){
 const id=identity(r), modes=['temporary',...(!id.startsWith('pid:')?['permanent']:[]),'timed'];
 if(reset)modes.unshift('all');
 const inputs=Object.entries(quotaFields).map(([k,[label,hint]])=>`<label>${label}<input name="${k}" placeholder="例如 ${hint}" maxlength="40"></label>`);
 const modeOptions=modes.map(m=>`<option value="${m}">${labels[m]}</option>`).join('');
 modal(reset?'恢复资源额度':'调整资源额度',`<form id="operation">
  <p>节点 <b>${esc(node)}</b> &nbsp; / &nbsp; <code>${esc(id)}</code></p>
  <p class="sub">${reset?'删除所选层的额度覆盖，恢复下层有效值。选择全部将清除永久设置。':'只填写要修改的字段。100% 表示一个 CPU 核心。永久修改跨重启生效，限时修改到期后自动恢复。'}</p>
  <div class="grid"><label>额度层<select id="mode" name="mode">${modeOptions}</select></label>
  ${reset?'':'<label id="ttl-label" hidden>有效期（秒）<input type="number" min="1" max="31536000" name="ttl" value="3600" disabled></label>'}</div>
  ${reset?'':`<div class="grid">${inputs.slice(0,6).join('')}</div><details><summary>高级参数</summary><div class="grid">${inputs.slice(6).join('')}</div></details>`}
  ${reasonAndButtons(reset?'确认恢复':'应用调整',reset)}
 </form>`);
 if(!reset)$('mode').onchange=()=>{
  const timed=$('mode').value==='timed',input=$('operation').elements.ttl;
  $('ttl-label').hidden=!timed;input.disabled=!timed;input.required=timed;
 };
 bindOperation(values=>{
  const payload={...target(id),mode:values.mode,reason:values.reason};
  if(!reset){
   payload.limits=Object.fromEntries(Object.entries(values).filter(([k,v])=>Object.hasOwn(quotaFields,k)&&v));
   if(!Object.keys(payload.limits).length)throw Error('请至少填写一项额度');
   if(values.ttl)payload.ttl=Number(values.ttl);
  }
  return request(reset?'resource_reset':'resource_set',payload);
 });
}
function reasonAndButtons(button,danger){
 return `<label>操作原因<input name="reason" maxlength="64" placeholder="可选，写入审计记录"></label>
  <div role="alert" class="alert-text" id="op-error"></div>
  <div class="actions"><button type="button" data-action="close">取消</button>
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
   $('dialog').close();toast('操作已提交，正在刷新节点状态');refresh();
  }catch(err){
   if($('op-error'))$('op-error').textContent=err.message;
  }finally{writing=submit.disabled=false}
 };
}
function confirmService(op,r){
 const label=labels[op];
 const tip={start:'将按节点上的原配置启动该服务。',reload:'将通知服务进程重新加载配置。',restart:'现有进程会被替换，可能短暂中断请求。',stop:'将停止服务并移出运行列表。',kill:'将强制停止此服务，未完成的请求可能丢失。',signal:'信号将发送给该服务的所有子进程。'}[op];
 const warning=!r.managed&&['stop','kill'].includes(op)?'<p class="warn">该服务未列入 Web 启动目录，停止后须由管理员登记才能从网页启动。</p>':'';
 modal('确认'+label,`<form id="operation"><p>${esc(node)} / <code>${esc(r.conf)}</code></p><p>${tip}</p>${warning}
 ${op==='signal'?'<label>信号（Linux）<select name="signum"><option value="1">SIGHUP</option><option value="10">SIGUSR1</option><option value="12">SIGUSR2</option><option value="15">SIGTERM</option></select></label><br>':''}
 ${reasonAndButtons('确认'+label,['kill','stop','signal'].includes(op))}</form>`);
 bindOperation(values=>request(op,{path:r.conf,...values}));
}
document.addEventListener('click',e=>{
 const b=e.target.closest('[data-action],[data-page],[data-tab]');
 if(!b||b.disabled)return;
 if(b.dataset.page)return go(b.dataset.page,b.dataset.sub);
 if(b.dataset.tab)return go(page,b.dataset.tab);
 const k=b.dataset.action,r=refs[b.dataset.index];
 switch(k){
 case 'menu':$('shell').classList.toggle('open');break;
 case 'reveal':$('token').type=$('token').type==='password'?'text':'password';break;
 case 'logout':logout();break;
 case 'refresh':refresh();break;
 case 'close':if(!writing)$('dialog').close();break;
 case 'node':changeNode(r.id);break;
 case 'detail':serviceDetails(r);break;
 case 'resource':resourceDetails(r);break;
 case 'quota':openQuota(r);break;
 case 'new-group':case 'edit-group':groupForm(r);break;
 case 'delete-group':groupDelete(r);break;
 case 'apply-groups':applyGroups();break;
 case 'move-tree':migrationForm(r);break;
 case 'move-many':migrationForm();break;
 case 'assign-group':assignGroup(r);break;
 case 'edit':case 'reset':editor(r,k==='reset');break;
 case 'policy':modal('额度策略',fields(r)+controls(r));break;
 case 'record':modal('记录详情',fields(r));break;
 case 'file':openFile(r);break;
 case 'draft':draftForm();break;
 case 'plan':planDetail(r.id);break;
 case 'recover':if(confirm('检查未完成的事务，并尝试恢复原配置及运行状态？'))planAction('recover',{});break;
 case 'create':case 'update':case 'rotate':case 'delete':accountForm(k,r);break;
 case 'export':{
  const link=document.createElement('a');
  link.href=URL.createObjectURL(new Blob([data.metrics],{type:'text/plain'}));
  link.download=node+'.prom';link.click();setTimeout(()=>URL.revokeObjectURL(link.href),3000);break;
 }
 default:confirmService(k,r);
 }
});


function accountTable(){
 const people=data.accounts||[];
 const rows=people.filter(r=>match(r.name,r.roles,r.groups,r.nodes)).map(r=>[
  cell(r.name,r.name===user.name?'当前账号':'','process'),
  esc(r.roles.split(',').map(k=>k==='reviewer'?'发布审批员':roleNames[k]||k).join(' · ')),
  esc(r.nodes==='*'?'全部节点':r.nodes),esc(r.groups==='*'?'全部资源组':r.groups),
  r.name===user.name?status('已登录'):r.roles.split(',').includes('reviewer')?status('文件维护','grey'):action('修改权限','update',r)+action('换令牌','rotate',r)+action('删除','delete',r,'link warn')
 ]);
 return panel('全局用户',table(['账号','角色','节点范围','资源组范围','操作'],rows),
  people.length?action('新建用户','create',{revision:people[0].revision},'primary'):'',people.length);
}

$('dialog').addEventListener('close',()=>{
 if(!$('dialog').open)$('dialog-body').replaceChildren();
});
async function adminWrite(cmd,payload){
 if(writing)return;
 writing=true;
 const buttons=[...$('dialog').querySelectorAll('button')];
 buttons.forEach(b=>b.disabled=true);
 try{
  const result=await request(cmd,payload);
  if(result.token){
   modal('请保存新令牌',`<p>用户 <b>${esc(payload.id)}</b> 的令牌仅显示一次，请通过安全渠道交付。</p>
    <textarea readonly id="new-token" rows="3" aria-label="新令牌"></textarea>
    <div class="actions"><button class="primary" data-action="close">已保存</button></div>`);
   $('new-token').value=result.token;
   $('new-token').select();
   $('dialog').addEventListener('close',()=>{if(user)refresh()},{once:true});
  }else{
   $('dialog').close();
   toast(result.msg||(cmd.startsWith('user_')?'账号变更已生效':cmd==='config_backup'?'已备份当前版本':'已写入配置并备份原文件，请按需重载或重启'));
   refresh();
  }
 }catch(e){
  if($('admin-error'))$('admin-error').textContent=e.message;
  if(cmd==='config_publish'&&(!e.status||[424,503,502].includes(e.status))){
   modal('请核对发布结果', '<p>'+esc(e.message)+'</p><p class="sub">请重新读取最新配置和服务状态，避免重复提交。</p><button data-action="close">关闭</button>');
  }
 }finally{writing=false;buttons.forEach(b=>b.disabled=false)}
}

function accountForm(op,r){
 const cmd='user_'+op,edit=op==='create'||op==='update';
 const checks=Object.entries(roleNames).map(([k,v])=>`<label><input type="checkbox" name="roles" value="${k}"
  ${(r.roles||'viewer').split(',').includes(k)?'checked':''}>${v}</label>`).join('');
 modal(labels[cmd],`<form id="account-form">
  ${op==='create'?'<label>账号<input name="id" required maxlength="128" pattern="[A-Za-z0-9_.\\-]+"></label>':cell(r.name,r.roles,'process')}
  ${edit?`<fieldset><legend>角色（可多选）</legend>${checks}</fieldset>
   <div class="grid"><label>节点<input name="nodes" required value="${esc(r.nodes||node)}"></label>
   <label>资源组<input name="groups" required value="${esc(r.groups||'*')}"></label></div>
   <p class="sub">多个名称用英文逗号分隔，* 表示全部。授权父组包含下级。可用节点为 ${esc(user.data.map(n=>n.id).join('、'))}。</p>
   <p class="warn" id="admin-warning">同时拥有全部节点和全部资源组的管理员可编辑配置、管理所有用户。</p>`:
   `<p class="warn">${op==='rotate'?'原令牌将立即失效，请及时交付新令牌。':'删除后该用户将立即失去访问权限。'}</p>`}
  <div role="alert" id="admin-error" class="alert-text"></div>
  <div class="actions"><button type="button" data-action="close">取消</button>
  <button class="${edit?'primary':'danger'}">确认${labels[cmd]}</button></div></form>`);
 $('account-form').onsubmit=e=>{
  e.preventDefault();
  const form=new FormData(e.target);
  const payload={id:r.name||form.get('id'),revision:r.revision};
  if(edit){
   payload.roles=form.getAll('roles').join(',');
   if(!payload.roles){$('admin-error').textContent='请至少选择一个角色';return}
   for(const k of ['groups','nodes'])payload[k]=form.get(k).split(',').map(v=>v.trim()).join(',');
  }
  adminWrite(cmd,payload);
 };
}

function configTable(){
 const rows=(data.files||[]).filter(f=>f.id&&match(f.id,f.path)).map(f=>[
  cell(f.id,(f.remote?'远端 · ':'本机 · ')+node,'config'),esc(f.path),f.publish?status(f.publish===2?'节点发布程序':'重启服务'):status('仅保存','grey'),action('编辑与版本','file',f)
 ]);
 return panel('配置文件',table(['标识','节点文件路径','发布策略','操作'],rows,
  keyword?'没有匹配的配置':'请在访问文件旁的 .configs 清单中登记本机配置文件'),basket.length?action('待提交 · '+basket.length,'draft',{},'primary'):'<small>预览差异后可加入发布单</small>',rows.length);
}

// Bound the LCS matrix for unusually long files. Always show the full changed block.
function diffText(before,after){
 if(before===after)return empty('两个版本内容相同','check');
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
  lines.push(`<span class="${kind}">${String(num+1).padStart(5)} ${kind==='del'?'−':kind==='add'?'+':' '} ${esc(text.replace(/\r$/,'␍'))}</span>`);
 }
 while(i<x||j<y){
  if(i<x&&j<y&&a[i]===b[j]){line('same',i,a[i]);i++;j++}
  else if(i<x&&(j===y||!lcs||lcs[at(i+1,j)]>=lcs[at(i,j+1)])){line('del',i,a[i]);removed++;i++}
  else{line('add',j,b[j]);added++;j++}
 }
 return `<p>当前文件 → 待写入版本　新增 ${added} 行，删除 ${removed} 行</p><pre class="diff">${lines.join('')}</pre>`;
}

async function openFile(file){
 modal(file.id,empty('读取配置与历史版本…','refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  fileEditor(file,doc);
 }catch(e){if(epoch===generation&&$('dialog').open)modal(file.id,empty(e.message))}
}

function fileEditor(file,doc,candidate=doc.content){
 const base={id:file.id,revision:doc.revision};
 const versions=(doc.data||[]).filter(v=>v.version).sort((a,b)=>b.timestamp-a.timestamp);
 const options=versions.map(v=>`<option value="${esc(v.version)}">${prettyTime(v.timestamp)} · ${esc(labels[v.action]+(v.action==='config_backup'?'':'前'))} · ${esc(v.user)} · ${esc(v.version.slice(0,6))}</option>`).join('');
 modal((doc.remote?'远程配置 · ':'配置管理 · ')+file.id,`<p class="sub">${esc(node)} / ${esc(file.path)}</p>
  <p class="sub">历史保留 · ${doc.keep_count?doc.keep_count+' 份':'不限数量'} · ${doc.keep_days?doc.keep_days+' 天':'不限时间'}</p>
  <div class="grid"><label>比较来源<select id="version"><option value="">编辑当前文件</option>${options}</select></label>
  <button id="backup">备份当前文件</button></div>
  ${quotaType(doc.content)?'<button id="quota-form">资源设置</button>':''}
  <textarea aria-label="配置内容" id="source" spellcheck="false" wrap="off"></textarea>
  <div id="comparison"></div><div class="alert-text" role="alert" id="admin-error"></div>
  <div class="actions file-actions"><button data-action="close">取消</button><button id="validate">参数校验</button><button id="compare">预览差异</button>
  <button class="primary" id="enqueue" hidden>加入发布单</button><button class="primary" id="commit" hidden>确认保存</button><button id="publish" class="danger" hidden>发布并重启</button></div>`);
 const editor=$('source'),version=$('version'),commit=$('commit'),compare=$('compare');
 if(doc.publish===2)$('publish').textContent='发布并验证';
 editor.value=candidate;
 let draft=candidate,preview=null;
 if($('quota-form'))$('quota-form').onclick=()=>{
  if(version.value)return toast('请先选择编辑当前文件');
  try{quotaForm(file,doc,draft)}catch(e){$('admin-error').textContent=e.message}
 };
 function invalidate(){
  preview=null;commit.hidden=$('publish').hidden=$('enqueue').hidden=true;$('comparison').replaceChildren();$('admin-error').textContent='';
 }
 function show(text){
  preview=text;
  $('comparison').innerHTML=diffText(doc.content,text);
  commit.hidden=text===doc.content||!!doc.approval;
  $('enqueue').hidden=!doc.publish||text===doc.content;
  $('publish').hidden=!doc.publish||commit.hidden;
  if(doc.approval)$('comparison').insertAdjacentHTML('afterbegin','<p class="sub">此文件需要其他账号审批，请加入发布单。</p>');
  commit.textContent=version.value?'确认回滚':'确认保存';
  $('comparison').scrollIntoView({block:'nearest'});
 }
 editor.oninput=()=>{
  draft=doc.content.includes('\r\n')?editor.value.replace(/\n/g,'\r\n'):editor.value;
  invalidate();
 };
 version.onchange=async()=>{
  const id=version.value;
  invalidate();compare.hidden=editor.readOnly=!!id;
  if(!id){editor.value=draft;return}
  version.disabled=true;editor.value='';
  try{
   const previous=await request('config_read',{id:file.id,version:id});
   if(!version.isConnected)return;
   if(previous.revision!==doc.revision)throw Error('文件已更新，请重新打开');
   editor.value=previous.previous;show(previous.previous);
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
  if(i===-1&&basket.length>=32){$('admin-error').textContent='一张发布单最多包含 32 项';return}
  const target={...base,node,content:preview};
  if(i===-1)basket.push(target);else basket[i]=target;
  $('dialog').close();render();toast('已加入发布单，可继续添加配置或切换节点');
 };
 $('publish').onclick=()=>{
  if(preview===null||!doc.publish)return;
  const effect=doc.publish===2?'执行节点发布程序，可能影响该实例下的全部服务':'重启服务，可能短暂中断请求';
  if(confirm('将替换 '+file.path+' 并'+effect+'。检查失败时将尝试恢复原文件并重新应用。确认发布？'))
   adminWrite('config_publish',payload());
 };
 $('backup').onclick=async()=>{
  if(writing)return;
  writing=true;$('backup').disabled=true;
  try{
   await request('config_backup',base);
   const latest=await request('config_read',{id:file.id});
   if(!version.isConnected)return;
   if(latest.revision!==doc.revision)throw Error('文件已更新，请重新打开');
   version.length=1;
   for(const v of latest.data||[])if(v.version)
    version.add(new Option(prettyTime(v.timestamp)+' · '+labels[v.action]+' · '+v.user+' · '+v.version.slice(0,6),v.version));
   version.value='';version.onchange();
   toast('已备份当前磁盘版本');
  }catch(e){if(version.isConnected)$('admin-error').textContent=e.message}
  finally{writing=false;if(version.isConnected)$('backup').disabled=false}
 };
 commit.onclick=()=>{
  if(preview===null)return;
  if(version.value)adminWrite('config_restore',{...base,version:version.value});
  else adminWrite('config_save',{...base,content:preview});
 };
}


const releaseLabels={paused:'健康检查未通过 · 已暂停',pending:'待审批',ready:'待执行',observing:'灰度观察中',completed:'发布成功',
 running:'发布中',rejected:'已驳回',cancelled:'已取消',rolled_back:'已回滚',attention:'需人工核对',
 reverting:'回滚中',waiting:'待发布',done:'已发布',applying:'发布中',restored:'已恢复',failed:'失败',uncertain:'需核对'};
function releaseState(s){
 return status(releaseLabels[s]||s,['paused','rejected','attention','failed','uncertain'].includes(s)?'red':
  ['ready','pending','observing','running','applying','reverting'].includes(s)?'gold':['cancelled','rolled_back','waiting'].includes(s)?'grey':'');
}
function releaseTable(){
 const list=(data.releases||[]).filter(p=>p.id&&match(p.id,p.author,p.reason,p.reviewer,releaseLabels[p.state],...(p.targets||[]).map(t=>t.node+'/'+t.id)))
  .sort((a,b)=>b.updated-a.updated);
 const rows=list.map(p=>[cell(p.reason,p.id,'stack'),releaseState(p.state),p.batch?'自动 · 每批 '+p.batch:p.canary?'灰度 · 首批 '+p.canary:'顺序发布',
  (p.targets||[]).filter(t=>t.state==='done').length+' / '+p.targets.length,esc(p.author),esc(p.reviewer||'—'),
  prettyTime(p.updated),action('查看发布单','plan',p)]);
 const controls=role('admin')?`<div class="actions">${action('恢复检查','recover',{},'')}${basket.length?action('待提交 · '+basket.length,'draft',{},'primary'):'<button class="primary" data-page="files">选择配置</button>'}</div>`:'';
 return (needsRecovery?'<p class="warn">发现未完成事务或损坏记录，请核对后执行恢复检查。</p>':'')+
  panel('全局发布记录',table(['变更说明','状态','方式','已发布','提交人','审批人','更新时间','操作'],rows,'暂无发布单，请从配置管理加入变更'),controls,rows.length);
}
function draftForm(){
 const rows=basket.map((t,i)=>[i+1,esc(t.node),esc(t.id),`<button type="button" class="link" data-drop="${i}">移除</button>`]);
 modal('提交发布单',`<form id="draft">
  <p class="sub">按下表顺序发布。手动模式下，首批数量为 0 时连续发布全部目标，非零时首批完成后暂停。</p>
  ${table(['顺序','节点','配置','操作'],rows)}
  <label>变更说明<input name="reason" required maxlength="80" placeholder="例如 调整收件服务 CPU 上限"></label>
  <div class="grid"><label>灰度首批数量<input type="number" name="canary" required min="0" max="${basket.length-1}" value="0"></label>
  <label>审批<select name="review"><option value="1">由另一账号审批</option><option value="0">遵循节点强制策略</option></select></label></div>
  <label>推进方式<select id="auto-mode"><option value="">手动</option><option value="pause">自动 · 健康检查失败暂停</option><option value="rollback">自动 · 健康检查失败回滚</option></select></label>
  <fieldset id="auto-options" disabled hidden>
   <p class="sub">首批为 0 时按每批数量执行。每批检查全部已发布目标，最后一批也会观察。暂停后须重新检查。</p>
   <div class="grid"><label>每批数量<input name="batch" type="number" min="1" max="32" required value="1"></label>
   <label>观察秒数<input name="observe" type="number" min="1" max="300" required value="15"></label>
   <label>批间额外等待秒数<input name="interval" type="number" min="0" max="300" required value="0"></label></div>
  </fieldset>
  <div id="admin-error" class="alert-text"></div><div class="actions"><button type="button" data-action="close">继续添加</button>
  <button class="primary">提交发布单</button></div></form>`);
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
 modal('发布单',empty('读取中…','refresh'));
 const epoch=generation;
 try{
  const p=await request('release_detail',{id});
  if(epoch!==generation||!$('dialog').open)return;
  const reviewing=p.state==='pending'&&p.author!==user.name;
  const ops=[];
  if(reviewing)ops.push(['reject','驳回','danger'],['approve','通过审批','primary']);
  if(role('admin')){
   if(['pending','ready','observing','paused'].includes(p.state))ops.push(['cancel',p.state==='paused'?'回滚已发布目标':p.state==='observing'?'回滚首批':'取消发布单','danger']);
   if(p.state==='ready')ops.push(['run',p.batch?'启动自动发布':p.canary?'发布首批':'执行发布','primary']);
   if(p.state==='paused')ops.push(['promote','重新检查并继续','primary']);
   if(p.state==='observing')ops.push(['promote','继续发布剩余目标','primary']);
  }
  modal('发布单 · '+p.reason,`<div id="plan">
   <p class="sub">${esc(id)}</p><p>${releaseState(p.state)}　提交人 ${esc(p.author)} · 审批人 ${esc(p.reviewer||'—')} · 执行人 ${esc(p.executor||'—')}</p>
   ${p.batch?`<p>自动发布 · 首批 ${p.canary||p.batch} · 每批 ${p.batch} · 观察 ${p.observe} 秒 · 间隔 ${p.interval} 秒 · 检查失败${p.on_failure==='pause'?'暂停':'回滚'}</p>`:''}
   ${p.health_failure?'<p class="warn">最近一次检查失败　'+esc(p.health_failure)+'</p>':''}
   ${p.decision?'<p>审批意见　'+esc(p.decision)+'</p>':''}
   ${p.targets.map((t,i)=>`<details ${i===0?'open':''}><summary>${releaseState(t.state)}　${i+1}. ${esc(t.node)} / ${esc(t.id)} ${i<p.canary?' · 灰度首批':''}</summary>
    ${t.health_policy?'<p class="sub">探测地址 / CPU% / 内存% / OOM 检查 / 允许退出数　'+esc(t.health_policy)+'</p>':''}
    <p class="sub">${esc(t.detail)}</p>${diffText(t.original,t.content)}</details>`).join('')}
   ${reviewing?'<label>审批意见<input id="decision" maxlength="80"></label>':''}
   <div class="alert-text" id="admin-error"></div><div class="actions file-actions">${ops.map(([op,label,cls])=>`<button class="${cls}" data-op="${op}">${label}</button>`).join('')}</div></div>`);
  $('plan').querySelectorAll('[data-op]').forEach(b=>b.onclick=()=>{
   if(confirm('确认'+b.textContent+'？'))planAction(b.dataset.op,{id,reason:$('decision')?.value||''});
  });
 }catch(e){if(epoch===generation&&$('dialog').open)modal('发布单',empty(e.message))}
}


// Persistent limits use the ordinary revision, diff, approval and publish flow.
function quotaType(text){
 if(/^[ \t]*master_(command|type)\s*=/im.test(text))return 'service';
 return /^[ \t]*resource_group\s*=/im.test(text)?'group':'';
}
async function openQuota(r){
 modal('资源设置',empty('读取服务配置…','refresh'));
 const epoch=generation;
 try{
  const files=await request('config_list');
  if(epoch!==generation||!$('dialog').open)return;
  const matches=(files.data||[]).filter(f=>f.path===r.conf);
  if(matches.length!==1)throw Error('请先在该节点的 .configs 清单中唯一登记服务路径 '+r.conf);
  const file=matches[0],doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  if(quotaType(doc.content)!=='service')throw Error('未识别服务配置，请在配置管理中核对文件');
  quotaForm(file,doc,doc.content);
 }catch(e){if(epoch===generation&&$('dialog').open)modal('资源设置',empty(e.message))}
}
const alertFields={
 alert_cpu_percent:['CPU 告警 (%)','80'],alert_memory_percent:['内存告警 (%)','85'],
 alert_tasks_percent:['任务数告警 (%)','90'],alert_oom:['OOM 事件通知','yes / no']
};
function quotaModel(text){
 const type=quotaType(text),group=type==='group';
 if(!type)throw Error('请从服务或资源组配置进入资源设置');
 const newline=text.includes('\r\n')?'\r\n':'\n',lines=text.split(newline);
 const sections=group?[['resource_','资源组总额度']]:[['master_','服务总额度'],['master_worker_','每个 worker 的额度']];
 const keys=new Set(),values=new Map();
 for(const [prefix] of sections)
  for(const key of Object.keys({...quotaFields,...alertFields}))keys.add(prefix+key);
 if(group)keys.add('resource_parent');
 if(!group)for(const key of ['master_resource_group','master_oom_score_adj','oom_score_adj','master_resource_scope'])keys.add(key);
 let opening=-1,closing=-1,indent='';
 lines.forEach((line,i)=>{
  if(/^\s*#/.test(line))return;
  if(/^\s*(?:service\s+[^\s{]+\s*)?\{\s*(?:#.*)?$/i.test(line)){
   if(opening!==-1||closing!==-1)throw Error('存在多个配置块，请使用文本编辑器');
   opening=i;
  }
  if(/^\s*\}\s*(?:#.*)?$/.test(line)){
   if(closing!==-1||opening===-1)throw Error('无法定位配置块，请检查花括号');
   closing=i;
  }
  const m=line.match(/^(\s*)([\w]+)(\s*=\s*)([^#]*?)(\s*(?:#.*)?)$/);
  if(!m)return;
  if(!indent)indent=m[1];
  const key=m[2].toLowerCase();
  if(!keys.has(key))return;
  if(values.has(key))throw Error('请先移除重复配置 '+key);
  values.set(key,{i,value:m[4],start:m[1]+m[2]+m[3],suffix:m[5]});
 });
 if(opening!==-1&&closing===-1)throw Error('配置块缺少结束括号');
 const value=k=>values.get(k)?.value||'';
 const process=value('master_resource_scope').toLowerCase()==='process';
 if(process)sections.splice(0,2,['master_','每个 worker 的额度（process 模式）']);
 function update(entries){
  const copy=lines.slice(),added=[];
  for(const [key,raw] of entries){
   const v=raw.trim(),old=values.get(key);
   if(!keys.has(key)||v===value(key))continue;
   if(v&&!/^[a-zA-Z0-9_.+-]+$/.test(v))throw Error(key+' 含有无效字符');
   if(old)copy[old.i]=v?old.start+v+old.suffix:old.suffix.trim()?indent+old.suffix.trim():null;
   else if(v)added.push(indent+key+' = '+v);
  }
  const at=closing>=0?closing:lines.length-Number(lines.at(-1)==='');
  copy.splice(at,0,...added);
  return copy.filter(line=>line!==null).join(newline);
 }
 return {group,sections,value,update,score:values.has('oom_score_adj')?'oom_score_adj':'master_oom_score_adj'};
}
function quotaForm(file,doc,draft){
 const model=quotaModel(draft);
 const {input,sections}=quotaControls(model);
 modal('资源设置 · '+file.id,`<form id="quota-settings">
  <p class="sub">${esc(node)} / ${esc(file.path)}</p>
  <p>100% 表示一个 CPU 核心。内存可填 256M、1G 等，纯数字为字节。清空已有值会删除对应配置。</p>
  ${model.group?'':`<div class="grid">${input('master_resource_group',['所属资源组','已存在的资源组名'])}${input(model.score,['OOM 分数调整','-1000 至 1000'])}</div>`}
  ${sections}
  <p class="sub">${doc.publish===1?'发布并重启后生效，可能短暂中断服务。':doc.publish===2?'发布时将执行节点发布程序。':'此文件仅支持保存，之后需按服务要求重启或重载。'}已有动态额度覆盖优先于配置。</p>
  <div class="alert-text" role="alert" id="quota-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">取消</button>
  <button class="primary" type="submit">校验并预览差异</button></div></form>`);
 const form=$('quota-settings');
 form.onsubmit=async e=>{
  e.preventDefault();
  const button=form.querySelector('[type=submit]');
  button.disabled=true;
  try{
   const content=model.update(new FormData(form));
   if(content===doc.content)throw Error('资源配置没有变化');
   await request('config_validate',{id:file.id,revision:doc.revision,content});
   if(form.isConnected&&$('dialog').open)fileEditor(file,doc,content);
  }catch(err){if(form.isConnected)$('quota-error').textContent=err.message}
  finally{button.disabled=false}
 };
}

function quotaControls(model){
 const input=(key,[label,hint])=>{
  const value=model.value(key);
  const field=hint==='yes / no'?
   `<select name="${key}">${['','yes','no'].map((v,i)=>`<option value="${v}" ${value.toLowerCase()===v?'selected':''}>${['未设置','是','否'][i]}</option>`).join('')}</select>`:
   `<input name="${key}" value="${esc(value)}" placeholder="${esc(hint)}" maxlength="128">`;
  return `<label title="${key}">${esc(label)}${field}</label>`;
 };
 const sections=model.sections.map(([prefix,label],i)=>{
  const fields=items=>`<div class="grid">${items.map(([key,desc])=>input(prefix+key,desc)).join('')}</div>`;
  const quota=Object.entries(quotaFields);
  return `<details class="quota-section" ${i?'':'open'}><summary>${label}</summary>
   ${fields(quota.slice(0,6))}
   <details><summary>高级限制</summary>${fields(quota.slice(6))}</details>
   <details><summary>告警阈值与 OOM 通知</summary>${fields(Object.entries(alertFields))}</details></details>`;
 }).join('');
 return {input,sections};
}

function groupTable(){
 if(!data.groups)return empty('资源组目录不可用，请检查节点的 groups 配置');
 const groups=[...data.groups].sort((a,b)=>a.lineage.localeCompare(b.lineage));
 const live=data.resources||[],running=live.filter(r=>r.kind==='group');
 const services=live.filter(r=>r.kind==='service');
 const rows=groups.filter(g=>match(g.lineage)).map(g=>{
  const r=running.find(r=>r.group===g.id);
  const info=quotaModel(g.content),cpu=info.value('resource_cpu_percent');
  const state=!r?'待加载':r.group_path!==g.lineage?'路径待更新':r.state==='active'?'运行中':'无活动服务';
  const ops=action('编辑','edit-group',g)+(data.batch?action('迁移整组','move-tree',g):'')+action('删除','delete-group',g,'link warn');
  return [cell(g.id,g.lineage,'stack',g.lineage.split('/').length-1),esc(g.parent||'—'),
   status(state,state==='运行中'?'':'grey'),services.filter(s=>s.group===g.id).length,
   esc(cpu?cpu+'%':'—'),esc(info.value('resource_memory_max')||'—'),esc(info.value('resource_tasks_max')||'—'),ops];
 });
 const bar=`<div class="actions">${data.online?'':action('重载实例','apply-groups',{},'')}${action('新建资源组','new-group',{},'primary')}</div>`;
 const table1=table(['资源组','父组','运行状态','直属服务','配置 CPU','配置内存','任务上限','操作'],rows,'暂无匹配的资源组');
 const registered=new Set([...services,...(data.catalog||[])].map(s=>s.conf));
 const members=(data.files||[]).filter(f=>registered.has(f.path)&&match(f.path,f.id)).map(f=>{
  const r=services.find(s=>s.conf===f.path);
  return [cell(f.id,f.path),esc(r?r.group_path||'未分组':'已停止'),f.publish? '可发布':'仅保存',action('设置所属组','assign-group',f)];
 });
 const removed=running.filter(r=>!groups.some(g=>g.id===r.group)).map(r=>r.group);
 return (data.online?'<p class="sub">在线管理已启用。组配置立即生效并保存，已有的动态额度覆盖仍优先。迁移前请核对目标组余量。</p>':'<p class="sub">组配置保存在磁盘。变更后请重载实例，再为服务设置所属组。实际额度以资源监控为准。</p>')+
  (removed.length?'<p class="warn">运行中仍有已删除的组，等待重载 · '+esc(removed.join('、'))+'</p>':'')+
  panel('资源组配置',table1,bar,rows.length)+
  panel('服务归属',table(['服务配置','当前运行组','发布策略','操作'],members,'没有匹配的已登记服务'),
   data.batch?action('批量迁移','move-many',{},'primary'):'<small>仅列出已登记配置的服务</small>',members.length);
}

function groupOptions(selected,exclude){
 return (data.groups||[]).filter(g=>!exclude||!g.lineage.split('/').includes(exclude))
  .sort((a,b)=>a.lineage.localeCompare(b.lineage))
  .map(g=>`<option value="${esc(g.id)}" ${selected===g.id?'selected':''}>${esc(g.lineage)}</option>`).join('');
}

function groupForm(g){
 const editing=!!g.id;
 const model=quotaModel(g.content||'resource_group = new_group\n');
 modal(editing?'修改资源组 · '+g.id:'新建资源组',`<form id="quota-settings">
  <div class="grid"><label>组名<input name="id" required maxlength="128" value="${esc(g.id||'')}" ${editing?'readonly':''} placeholder="例如 mail"></label>
  <label>父组<select name="resource_parent" ${editing&&data.online?'disabled':''}><option value="">无（顶层）</option>${groupOptions(g.parent,g.id)}</select></label></div>
  <p class="sub">父组额度由所有子组和直属服务共享。100% 为一个 CPU 核心，内存可填 256M 或 1G。留空表示不设置该项。</p>
  ${quotaControls(model).sections}
  <div class="alert-text" role="alert" id="admin-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">取消</button>
   <button class="primary" type="submit">${data.online?'保存并在线生效':'保存组配置'}</button></div></form>`);
 $('quota-settings').onsubmit=e=>{
  e.preventDefault();
  try{
   const entries=new FormData(e.target),id=entries.get('id').trim();
   if(!/^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,127}$/.test(id))throw Error('组名仅支持字母、数字、下划线、连字符和非开头的点');
   let content=model.update(entries);
   if(!editing)content=content.replace('resource_group = new_group','resource_group = '+id);
   if(content===g.content)throw Error('配置没有变化');
   adminWrite((data.online?'group_live_':'group_')+(editing?'update':'create'),{id,content,revision:g.revision});
  }catch(err){$('admin-error').textContent=err.message}
 };
}

function groupDelete(g){
 modal('删除资源组',`<p>确认删除 <b>${esc(g.lineage)}</b> 的配置？请先迁出服务、移除子组及额度覆盖。</p>
  <div id="admin-error" class="alert-text"></div><div class="actions">
  <button data-action="close">取消</button><button id="delete-group" class="danger">确认删除</button></div>`);
 $('delete-group').onclick=()=>adminWrite(data.online?'group_live_delete':'group_delete',{id:g.id,revision:g.revision});
}

async function assignGroup(file){
 modal('设置所属组',empty('读取服务配置…','refresh'));
 const epoch=generation;
 try{
  const doc=await request('config_read',{id:file.id});
  if(epoch!==generation||!$('dialog').open)return;
  const model=quotaModel(doc.content),current=model.value('master_resource_group');
  if(model.group)throw Error('请选择服务配置');
  const running=data.resources?.find(r=>r.kind==='service'&&r.conf===file.path);
  const online=data.online&&running&&doc.publish===1&&!doc.approval;
  modal('设置所属组 · '+file.id,`<form id="membership">
   <p class="sub">${esc(file.path)}</p><p>配置中的组 · ${esc(current||'未分组')}</p>
   <label>目标资源组<select name="group"><option value="">不加入资源组</option>${groupOptions(current)}</select></label>
   <p class="sub">${online?'在线迁移会保留进程、服务和 worker 额度，并保存配置。已分配的内存可能继续计入原组，直到释放。':'通过原配置发布流程修改归属，保留服务及 worker 自身额度。'}</p>
   <div class="alert-text" id="admin-error"></div><div class="actions">
   <button type="button" data-action="close">取消</button><button class="primary">${online?'迁移预检查':'校验并预览差异'}</button></div></form>`);
  $('membership').onsubmit=async e=>{
   e.preventDefault();
   const form=e.target,id=form.elements.group.value;
   try{
    const group=data.groups.find(g=>g.id===id);
    if(id&&!data.resources?.some(r=>r.kind==='group'&&r.group_path===group?.lineage))
     throw Error('目标组尚未加载，请先重载实例');
    const content=model.update([['master_resource_group',id]]);
    if(content===doc.content)throw Error('配置中的所属组没有变化');
    await request('config_validate',{id:file.id,revision:doc.revision,content});
    if(!form.isConnected||!$('dialog').open)return;
    if(!online)return fileEditor(file,doc,content);
    const payload={id:file.id,revision:doc.revision,group:id||'-'};
    await request('group_move_check',payload);
    if(!form.isConnected||!$('dialog').open)return;
    modal('确认在线迁移 · '+file.id,`<p>${esc(running.group_path||'未分组')} → ${esc(group?.lineage||'未分组')}</p>
     <p class="sub">预检查通过。迁移时会再次核实进程和目标额度。原组内存记账可能延迟释放。</p>
     ${diffText(doc.content,content)}<div id="admin-error" class="alert-text"></div>
     <div class="actions file-actions"><button data-action="close">取消</button>
     <button id="move-live" class="primary">在线迁移并保存</button></div>`);
    $('move-live').onclick=()=>adminWrite('group_service_move',payload);
   }catch(err){if(form.isConnected)$('admin-error').textContent=err.message}
  };
 }catch(err){if(epoch===generation&&$('dialog').open)modal('设置所属组',empty(err.message))}
}

async function applyGroups(){
 if(writing||!confirm('确认重载 '+node+' 的 acl_master？这会重新读取主配置、全部服务及资源组，可能拉起已停止的服务并短暂中断控制台和其他服务。'))return;
 writing=true;
 const host=node;
 try{
  await request('group_apply');
  toast('已请求重载，请核对资源监控中的实际额度');
 }catch(e){toast(e.status?e.message:'连接中断，请刷新核对实例状态')}
 finally{
  writing=false;
  setTimeout(()=>{if(user&&host===node&&page==='groups')refresh()},3000);
 }
}
function migrationForm(g){
 const tree=!!g,services=(data.resources||[]).filter(s=>s.kind==='service');
 const files=(data.files||[]).filter(f=>f.publish===1&&services.some(s=>s.conf===f.path));
 const affected=tree?services.filter(s=>(s.group_path||'').split('/').includes(g.id)):[];
 const title=tree?'迁移整组 · '+g.lineage:'批量迁移服务';
 const prefix=tree?'group_tree_':'group_batch_';
 const describe=s=>[esc(s.conf),esc(s.group_path||'未分组'),fmt(s.proc_total)];
 const choices=files.map((f,i)=>{
  const s=services.find(x=>x.conf===f.path);
  return `<label><input type="checkbox" name="members" value="${i}">${esc(f.id)} · ${esc(s.group_path||'未分组')}<small>${esc(f.path)}</small></label>`;
 }).join('');
 modal(title,`<form id="migration">
  ${tree?'<p>将同时迁移所有子组及以下服务，保留各层额度。</p>'+table(['配置路径','当前资源组','进程数'],affected.map(describe),'当前无运行服务'):
   '<fieldset><legend>选择 1 至 32 个服务</legend>'+ (choices||'没有可直接发布的服务')+'</fieldset>'}
  <label>${tree?'新父组':'目标资源组'}<select name="dest">
  <option value="-">${tree?'提升为顶层组':'移出资源组'}</option>${groupOptions(g?.parent,g?.id)}</select></label>
  <p class="sub">迁移会保存配置。已分配的内存可能继续计入原组，直到释放。</p>
  <div class="alert-text" id="admin-error"></div>
  <div class="actions file-actions"><button type="button" data-action="close">取消</button><button class="primary">迁移预检查</button></div></form>`);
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
    if(dest===(g.parent||'-'))throw Error('请选择不同的父组');
    Object.assign(args,{parent:dest,revision:g.revision});
   }else{
    if(!selected.length||selected.length>32)throw Error('请选择 1 至 32 个服务');
    const revisions=[];
    for(const f of selected){
     if(!form.isConnected||epoch!==generation)return;
     const doc=await request('config_read',{id:f.id});
     if(doc.approval)throw Error(f.id+' 需要审批，不能批量迁移');
     revisions.push(f.id+':'+doc.revision);
    }
    args.members=revisions.join(',');
   }
   if(!form.isConnected||epoch!==generation)return;
   const check=await request(prefix+'check',args);
   if(!form.isConnected||!$('dialog').open||epoch!==generation)return;
   const target=data.groups.find(x=>x.id===dest)?.lineage||(tree?'顶层':'未分组');
   const items=tree?affected:services.filter(s=>selected.some(f=>f.path===s.conf));
   modal(title,`<p>预检查通过 · ${esc(check.transaction)}</p>
    <p>${tree?'新父组':'目标资源组'} · <b>${esc(target)}</b></p>
    ${table(['服务配置','原组','进程数'],items.map(describe),'当前无运行服务')}
    <div id="admin-error" class="alert-text"></div><div class="actions file-actions">
    <button data-action="close">取消</button><button class="primary" id="commit-migration">确认迁移并保存</button></div>`);
   $('commit-migration').onclick=()=>adminWrite(prefix+'move',args);
  }catch(err){if(form.isConnected)$('admin-error').textContent=err.message}
  finally{button.disabled=false}
 };
}
