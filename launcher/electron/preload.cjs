const { contextBridge, ipcRenderer } = require('electron');
contextBridge.exposeInMainWorld('launcher', Object.freeze({
  run: (action, settings) => ipcRenderer.invoke('launcher:run', action, settings),
  cancel: () => ipcRenderer.invoke('launcher:cancel'),
  logs: () => ipcRenderer.invoke('launcher:logs'),
  window: command => ipcRenderer.invoke('launcher:window', command),
  restart: () => ipcRenderer.invoke('launcher:restart'),
  language: value => ipcRenderer.invoke('launcher:language', value),
  onEvent: listener => { const callback = (_event, data) => listener(data); ipcRenderer.on('launcher:event', callback); return () => ipcRenderer.removeListener('launcher:event', callback); }
}));
