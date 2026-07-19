'use strict';

const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('api', {
  loadSettings: () => ipcRenderer.invoke('settings:load'),
  saveSettings: (partial) => ipcRenderer.invoke('settings:save', partial),

  selectSourceFolder: (currentPath) => ipcRenderer.invoke('dialog:selectSourceFolder', currentPath),
  selectOutputFolder: (currentPath) => ipcRenderer.invoke('dialog:selectOutputFolder', currentPath),

  saveConfig: (slaves) => ipcRenderer.invoke('config:save', slaves),
  loadConfig: () => ipcRenderer.invoke('config:load'),

  validateSlaves: (slaves) => ipcRenderer.invoke('validate:slaves', slaves),

  createProjects: (payload) => ipcRenderer.invoke('project:create', payload),

  openInFinder: (targetPath) => ipcRenderer.invoke('shell:openPath', targetPath),
});
