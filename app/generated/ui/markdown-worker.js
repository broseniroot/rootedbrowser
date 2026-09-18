/* Local Markdown parsing only. HTML is always sanitized by chat-view.js. */
importScripts("markdown-it.min.js");
const md=markdownit({html:true,linkify:true,breaks:true,typographer:false});
onmessage=({data})=>{try{postMessage({id:data.id,html:md.render(data.text)});}catch{postMessage({id:data.id,error:true});}};
