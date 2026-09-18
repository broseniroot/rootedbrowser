'use strict';
importScripts('omnibox-core.js');
let index = [];
self.onmessage = ({data}) => {
  if (data.type === 'sources') index = RootedOmniboxCore.prepare(data.sources);
  else if (data.type === 'query') self.postMessage({type:'result',id:data.id,rows:RootedOmniboxCore.suggest({...data,index})});
  else if (data.type === 'clear') index = [];
};
