'use strict';

const { app, BrowserWindow, ipcMain, dialog, shell } = require('electron');
const fs = require('fs');
const path = require('path');
const os = require('os');

const validation = require('./services/validation');
const projectGenerator = require('./services/projectGenerator');

const DEBUG = process.env.SCG_DEBUG === '1';
function debugLog(...args) {
  if (DEBUG) console.log('[SlaveConfigGenerator]', ...args);
}

const SOURCE_PROJECT_NAME = 'CanBusSlave_next_gen';
const DEFAULT_WINDOW_SIZE = { width: 980, height: 760 };

let mainWindow = null;

function settingsPath() {
  return path.join(app.getPath('userData'), 'settings.json');
}

function defaultSourceProjectPath() {
  const candidates = [
    path.join(app.getAppPath(), '..', SOURCE_PROJECT_NAME),
    path.join(os.homedir(), 'Documents', 'Arduino', SOURCE_PROJECT_NAME),
  ];
  for (const candidate of candidates) {
    if (fs.existsSync(candidate)) return candidate;
  }
  return candidates[1];
}

function defaultOutputRoot() {
  const arduinoDir = path.join(os.homedir(), 'Documents', 'Arduino');
  return fs.existsSync(arduinoDir) ? arduinoDir : os.homedir();
}

function loadSettings() {
  try {
    const raw = fs.readFileSync(settingsPath(), 'utf8');
    const parsed = JSON.parse(raw);
    return {
      sourcePath: parsed.sourcePath || defaultSourceProjectPath(),
      outputPath: parsed.outputPath || defaultOutputRoot(),
      windowSize: parsed.windowSize || DEFAULT_WINDOW_SIZE,
    };
  } catch (err) {
    return {
      sourcePath: defaultSourceProjectPath(),
      outputPath: defaultOutputRoot(),
      windowSize: DEFAULT_WINDOW_SIZE,
    };
  }
}

function saveSettings(partial) {
  const current = loadSettings();
  const merged = { ...current, ...partial };
  fs.writeFileSync(settingsPath(), JSON.stringify(merged, null, 2), 'utf8');
  return merged;
}

function createWindow() {
  const settings = loadSettings();

  mainWindow = new BrowserWindow({
    width: settings.windowSize.width,
    height: settings.windowSize.height,
    minWidth: 760,
    minHeight: 560,
    title: 'CAN Bus Slave Generator',
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });

  mainWindow.loadFile(path.join(__dirname, 'renderer', 'index.html'));

  let resizeTimer = null;
  mainWindow.on('resize', () => {
    clearTimeout(resizeTimer);
    resizeTimer = setTimeout(() => {
      if (!mainWindow) return;
      const [width, height] = mainWindow.getSize();
      saveSettings({ windowSize: { width, height } });
    }, 400);
  });

  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

app.whenReady().then(() => {
  createWindow();

  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') app.quit();
});

// ---------------------------------------------------------------------------
// IPC: settings
// ---------------------------------------------------------------------------
ipcMain.handle('settings:load', () => loadSettings());
ipcMain.handle('settings:save', (_event, partial) => saveSettings(partial));

// ---------------------------------------------------------------------------
// IPC: folder pickers
// ---------------------------------------------------------------------------
ipcMain.handle('dialog:selectSourceFolder', async (_event, currentPath) => {
  const result = await dialog.showOpenDialog(mainWindow, {
    title: 'Select the current CanBusSlave_next_gen project folder',
    defaultPath: currentPath || defaultSourceProjectPath(),
    properties: ['openDirectory'],
  });
  if (result.canceled || result.filePaths.length === 0) return null;
  return result.filePaths[0];
});

ipcMain.handle('dialog:selectOutputFolder', async (_event, currentPath) => {
  const result = await dialog.showOpenDialog(mainWindow, {
    title: 'Select output folder for generated Slave projects',
    defaultPath: currentPath || defaultOutputRoot(),
    properties: ['openDirectory', 'createDirectory'],
  });
  if (result.canceled || result.filePaths.length === 0) return null;
  return result.filePaths[0];
});

// ---------------------------------------------------------------------------
// IPC: save / load slave configuration JSON
// ---------------------------------------------------------------------------
ipcMain.handle('config:save', async (_event, slaves) => {
  const result = await dialog.showSaveDialog(mainWindow, {
    title: 'Save Slave configuration',
    defaultPath: 'slave-config.json',
    filters: [{ name: 'JSON', extensions: ['json'] }],
  });
  if (result.canceled || !result.filePath) return { saved: false };
  fs.writeFileSync(result.filePath, JSON.stringify({ slaves }, null, 2), 'utf8');
  return { saved: true, filePath: result.filePath };
});

ipcMain.handle('config:load', async () => {
  const result = await dialog.showOpenDialog(mainWindow, {
    title: 'Load Slave configuration',
    filters: [{ name: 'JSON', extensions: ['json'] }],
    properties: ['openFile'],
  });
  if (result.canceled || result.filePaths.length === 0) return { loaded: false };

  try {
    const raw = fs.readFileSync(result.filePaths[0], 'utf8');
    const parsed = JSON.parse(raw);
    if (!Array.isArray(parsed.slaves)) throw new Error('Configuration file has no "slaves" array.');
    return { loaded: true, slaves: parsed.slaves };
  } catch (err) {
    return { loaded: false, error: err.message };
  }
});

// ---------------------------------------------------------------------------
// IPC: validation (single source of truth also used for inline UI feedback)
// ---------------------------------------------------------------------------
ipcMain.handle('validate:slaves', (_event, slaves) => {
  return validation.validateAllSlaves(slaves);
});

// ---------------------------------------------------------------------------
// IPC: project creation
// ---------------------------------------------------------------------------
ipcMain.handle('project:create', async (_event, payload) => {
  const { sourcePath, outputPath, slaves } = payload;
  debugLog('project:create requested', { sourcePath, outputPath, slaveCount: slaves.length });

  try {
    projectGenerator.validateSourceProject(sourcePath);
  } catch (err) {
    return { success: false, stage: 'source', message: err.message };
  }

  if (!outputPath || !fs.existsSync(outputPath) || !fs.statSync(outputPath).isDirectory()) {
    return { success: false, stage: 'output', message: 'Output folder does not exist.' };
  }

  const check = validation.validateAllSlaves(slaves);
  if (!check.valid) {
    return { success: false, stage: 'validation', results: check.results };
  }

  // Resolve every destination path before copying anything, so a cancel never
  // leaves a partially-generated batch behind.
  const resolved = [];
  for (const slave of slaves) {
    const folderName = projectGenerator.folderNameForSlave(slave.slaveId, slave.slaveName);
    let destination = path.join(outputPath, folderName);

    try {
      projectGenerator.validateDestination(sourcePath, destination);
    } catch (err) {
      return { success: false, stage: 'destination', message: err.message };
    }

    if (fs.existsSync(destination)) {
      const choice = dialog.showMessageBoxSync(mainWindow, {
        type: 'warning',
        buttons: ['Cancel', 'Create Unique Folder', 'Overwrite'],
        defaultId: 1,
        cancelId: 0,
        message: `"${folderName}" already exists.`,
        detail: destination,
      });

      if (choice === 0) {
        return { success: false, stage: 'cancelled' };
      }
      if (choice === 1) {
        destination = projectGenerator.uniqueDestinationPath(destination);
      } else {
        fs.rmSync(destination, { recursive: true, force: true });
      }
    }

    resolved.push({ slave, destination });
  }

  const results = [];
  for (const { slave, destination } of resolved) {
    try {
      projectGenerator.generateSlaveProject(sourcePath, destination, slave);
      results.push({
        success: true,
        slaveId: slave.slaveId,
        slaveName: slave.slaveName,
        destination,
      });
      debugLog('generated slave project', destination);
    } catch (err) {
      results.push({
        success: false,
        slaveId: slave.slaveId,
        slaveName: slave.slaveName,
        destination,
        message: err.message,
      });
    }
  }

  const allSucceeded = results.every((r) => r.success);
  return { success: allSucceeded, stage: 'create', results };
});

// ---------------------------------------------------------------------------
// IPC: reveal in Finder
// ---------------------------------------------------------------------------
ipcMain.handle('shell:openPath', (_event, targetPath) => {
  shell.showItemInFolder(targetPath);
});
