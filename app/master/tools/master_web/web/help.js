'use strict';

// A translation pair is one entry in the library, even if one file is missing.
const manualTitles=new Map([
 ['README','文档索引'],
 ['master_web','Web 管理指南'],
 ['master_ctl','命令行指南'],
 ['resource_management','资源管理指南'],
 ['resource_limits','资源限制参考'],
 ['protocol','管理接口协议']
]);
const manualKey=file=>file.replace(/(?:_EN)?\.md$/,'');
const manualLanguage=file=>file.endsWith('_EN.md')?'en':'zh-CN';

function manualLibrary(files){
 const editions=new Map();
 for(const file of files){
  const key=manualKey(file);
  if(!editions.has(key)||manualLanguage(file)===locale)editions.set(key,file);
 }
 const library=new Map();
 for(const key of manualTitles.keys()){
  if(editions.has(key))library.set(key,editions.get(key));
 }
 return new Map([...library,...editions]);
}

function manualLinks(article,files,targets){
 for(const a of article.querySelectorAll('a')){
  const href=a.getAttribute('href')||'';
  if(/^https?:\/\//i.test(href)){
   a.target='_blank';
   a.rel='noopener noreferrer';
   continue;
  }
  // Never navigate to the console's filesystem or API via Markdown.
  let file,anchor;
  try{
   const [path,fragment='']=href.split('#');
   file=decodeURIComponent(path).replace(/^\.\//,'');
   anchor=decodeURIComponent(fragment);
  }catch{
   a.replaceWith(...a.childNodes);
   continue;
  }
  if(file?!files.includes(file):!anchor){
   a.replaceWith(...a.childNodes);
   continue;
  }
  a.href='#manual-'+encodeURIComponent(href);
  a.onclick=e=>{
   e.preventDefault();
   if(!file){
    const heading=targets.get(anchor);
    if(heading)heading.scrollIntoView();
    else toast(tr('当前版本未包含该章节。'));
   }else if(manualLanguage(file)!==locale){
    tab=manualKey(file);
    changeLanguage(manualLanguage(file));
   }else go('help',manualKey(file),anchor);
  };
 }
}

function manualArticle(article,source,files){
 // Disable raw HTML, image requests and automatic URL detection.
 const md=window.markdownit({html:false,linkify:false});
 md.renderer.rules.image=(tokens,i)=>esc(tokens[i].content);
 article.innerHTML=md.render(source);
 const targets=new Map();
 for(const h of article.querySelectorAll('h1,h2,h3,h4,h5,h6')){
  const slug=h.textContent.trim().toLowerCase()
   .replace(/[^\p{L}\p{N}\p{M}_ -]/gu,'').replaceAll(' ','-');
  let id=slug,n=0;
  while(targets.has(id))id=slug+'-'+(++n);
  targets.set(id,h);
 }
 manualLinks(article,files,targets);
 for(const table of article.querySelectorAll('table')){
  const wrap=document.createElement('div');
  wrap.className='manual-table';
  table.replaceWith(wrap);
  wrap.append(table);
 }
 return targets;
}

function showManual(files,library,file,source,anchor){
 const host=$('view');
 const links=Array.from(library,([key,value])=>{
  const label=manualTitles.has(key)?tr(manualTitles.get(key)):key;
  return `<button data-page="help" data-sub="${esc(key)}" title="${esc(value)}"
   ${value===file?'aria-current="page"':''}>${icon(key==='README'?'book':'config')}${esc(label)}</button>`;
 }).join('');
 host.innerHTML=`<div class="manual-layout">
  <div class="panel manual-side">
   <div class="manual-books">${links}</div>
   <details class="manual-outline" ${window.innerWidth>900?'open':''}>
    <summary>${tr('本页目录')}</summary>
   </details>
   <button class="manual-top">↑ ${tr('返回顶部')}</button>
  </div>
  <section class="panel manual-paper">
   <div class="manual-file">${icon('book')}${esc(file)}</div>
   <article lang="${manualLanguage(file)}"></article>
  </section>
 </div>`;
 const article=host.querySelector('article');
 const targets=manualArticle(article,source,files);
 const outline=host.querySelector('.manual-outline');
 for(const h of targets.values()){
  if(!h.matches('h2,h3'))continue;
  const button=document.createElement('button');
  button.textContent=h.textContent;
  button.className=h.tagName==='H3'?'subheading':'';
  button.onclick=()=>h.scrollIntoView();
  outline.append(button);
 }
 outline.hidden=!outline.querySelector('button');
 host.querySelector('.manual-top').onclick=()=>window.scrollTo(0,0);
 if(anchor){
  const heading=targets.get(anchor);
  if(heading)heading.scrollIntoView();
  else toast(tr('当前版本未包含该章节。'));
 }
}

async function loadHelp(epoch,anchor){
 const host=$('view'),warning=$('warning');
 $('state').textContent=tr('本地文档');
 $('state').className='';
 warning.hidden=true;
 const failure=tr('无法读取帮助文档，请检查控制台的 web_doc_root、文档文件和读取权限。');
 if(!window.markdownit){
  host.innerHTML=empty(tr('文档渲染组件未加载，请检查静态文件。'),'book');
  return;
 }
 if(!host.querySelector('article'))host.innerHTML=empty(tr('正在读取帮助文档…'),'book');
 try{
  const listing=await request('help_list');
  if(epoch!==generation)return;
  const files=listing.data.map(item=>item.name);
  const library=manualLibrary(files);
  if(!library.size)throw Error(failure);
  const key=library.has(tab)?tab:library.keys().next().value;
  const file=library.get(key);
  const source=await request('help_read',{doc:file});
  if(epoch!==generation)return;
  tab=key;
  if(manualLanguage(file)!==locale){
   warning.hidden=false;
   warning.textContent=tr('未找到对应语言的文档，已显示可用版本。');
  }
  showManual(files,library,file,source,anchor);
  lastUpdate=new Date();
  updateTimestamp();
 }catch(error){
  if(epoch!==generation)return;
  host.innerHTML=empty(failure,'book');
 }
}
